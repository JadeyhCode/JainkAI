/* v0.16c: rotate the source rule, not only the target. Run separately from
 * regression tests: a policy losing to a baseline is a measurement. */
#include "../learn.h"
#include <assert.h>

enum { RULES = 32, BLOCK = 16, PHASES = 3 };
static unsigned truth[RULES];
static IlSession tasks[2];

static int answer(unsigned rule, unsigned x) {
    return (truth[rule] & (1u << x)) ? 1 : -1;
}

static int episode(int mode, unsigned id, unsigned rule) {
    IlSession *dst = tasks + 1;
    memset(dst, 0, sizeof *dst);
    dst->nf = 4;
    dst->automatic = mode;
    dst->episode = id;
    il_rebuild(dst);
    int steps = 0;
    while (dst->count > 1) {
        const char *chosen;
        int x = mode ? il_auto_query(dst, tasks, 2, &chosen) : il_query(dst);
        assert(x >= 0 && x < 16 && !dst->label[x] && steps < 16);
        il_feedback(dst, tasks, 2, (unsigned)x, answer(rule, (unsigned)x));
        ++steps;
    }
    assert(dst->count == 1);
    for (unsigned x = 0; x < 16; ++x)
        assert(il_votes(dst, x) == (answer(rule, x) > 0));
    return steps;
}

/* Two-arm partial-feedback experiment. Independent and guided query costs
 * are observed on different tasks, never by replaying a target's truth table. */
enum { WINDOW = 16, SEEDS = 8, COST_MODE = IL_ADAPT + 1 };
typedef struct {
    unsigned rng, rounds;
    int arm[WINDOW], cost[WINDOW];
} CostHistory;

static unsigned draw(unsigned *state) {
    *state ^= *state << 13;
    *state ^= *state >> 17;
    *state ^= *state << 5;
    return *state;
}

static int choose_cost(CostHistory *h) {
    int sum[2] = {0}, count[2] = {0};
    for (unsigned i = 0; i < WINDOW && i < h->rounds; ++i) {
        int arm = h->arm[i];
        sum[arm] += h->cost[i];
        ++count[arm];
    }
    unsigned r = draw(&h->rng);
    if (!h->rounds) return (int)(r >> 31);
    if (!count[0] || !count[1]) return !count[1];
    if ((r & 7u) == 0) return (int)(r >> 31);
    return sum[1] * count[0] < sum[0] * count[1];
}

static void record_cost(CostHistory *h, int arm, int steps) {
    unsigned pos = h->rounds++ % WINDOW;
    h->arm[pos] = arm;
    h->cost[pos] = steps;
}

/* Replay uses only the target's learned function, not the environment.
 * In this experiment the target is guaranteed to be in the atomic class.
 * Never use this estimate on ambiguous or provisionally identified DNF. */
static int replay_steps(const IlSession *learned, const IlSession *source, int mode) {
    assert(!learned->compose && learned->count == 1);
    IlSession sim = {.nf = learned->nf, .automatic = mode};
    il_rebuild(&sim);
    int steps = 0;
    while (sim.count > 1) {
        const char *chosen;
        int x = mode ? il_auto_query(&sim, source, 1, &chosen) : il_query(&sim);
        assert(x >= 0 && !sim.label[x]);
        sim.label[x] = il_votes(learned, (unsigned)x) ? 1 : -1;
        il_rebuild(&sim);
        ++steps;
    }
    assert(sim.count == 1);
    return steps;
}

static void cost_streams(int paired) {
    const char *names[] = {"repeat", "unrelated", "switch", "uniform"};
    for (unsigned stream = 0; stream < 4; ++stream) {
        int totals[COST_MODE+1] = {0}, phases[PHASES] = {0}, guided[PHASES] = {0};
        int wins = 0, losses = 0;
        int simulated = 0;
        for (unsigned seed = 1; seed <= SEEDS; ++seed) {
            int costs[COST_MODE+1] = {0};
            for (unsigned i = 0; i < RULES; ++i) {
                int reference[2][PHASES * BLOCK]; /* checks only, not selection */
                unsigned env = 0xa3b1245du ^ (seed * 257u + i);
                unsigned targets[PHASES * BLOCK];
                for (unsigned t = 0; t < PHASES * BLOCK; ++t) {
                    unsigned r = draw(&env);
                    unsigned other = (i + 1 + r % (RULES-1)) % RULES;
                    targets[t] = stream == 0 ? i : stream == 1 ? other :
                        stream == 2 ? (t / BLOCK == 1 ? other : i) : r % RULES;
                }
                for (int mode = 0; mode <= COST_MODE; ++mode) {
                    CostHistory h = {.rng = 0x6b37c9efu ^ (seed * 101u + i)};
                    int delta[WINDOW] = {0}, savings = 0;
                    IlSession *src = tasks;
                    memset(src, 0, sizeof *src);
                    src->nf = 4; src->episode = 1;
                    strcpy(src->name, "source");
                    for (unsigned x = 0; x < 16; ++x) src->label[x] = (signed char)answer(i, x);
                    il_rebuild(src);
                    for (unsigned t = 0; t < PHASES * BLOCK; ++t) {
                        int arm = mode;
                        if (mode == COST_MODE) arm = paired ? (savings > 0 ? IL_AUTO : 0) : choose_cost(&h);
                        int steps = episode(arm, t + 2, targets[t]);
                        if (mode == 0 || mode == IL_AUTO) reference[mode][t] = steps;
                        if (mode == COST_MODE) {
                            if (paired) {
                                int other = replay_steps(tasks + 1, src, !arm);
                                assert(other == reference[!arm][t] && steps == reference[arm][t]);
                                simulated += other;
                                int gain = arm == IL_AUTO ? other - steps : steps - other;
                                savings += gain - delta[t % WINDOW];
                                delta[t % WINDOW] = gain;
                            } else record_cost(&h, arm, steps);
                            phases[t/BLOCK] += steps;
                            guided[t/BLOCK] += arm == IL_AUTO;
                        }
                        costs[mode] += steps;
                        for (unsigned x = 0; x < 16; ++x)
                            assert(il_votes(src, x) == (answer(i, x) > 0));
                    }
                }
            }
            for (int m = 0; m <= COST_MODE; ++m) totals[m] += costs[m];
            wins += costs[COST_MODE] < costs[0];
            losses += costs[COST_MODE] > costs[0];
        }
        if (paired) printf("paired simulated_queries=%d ", simulated);
        printf("%s n=%d independent=%d auto=%d cautious=%d adapt=%d cost=%d wins=%d losses=%d "
               "steps=%d/%d/%d guided=%d/%d/%d\n", names[stream], SEEDS*RULES*BLOCK*PHASES,
               totals[0], totals[1], totals[2], totals[3], totals[4], wins, losses,
               phases[0], phases[1], phases[2], guided[0], guided[1], guided[2]);
    }
}

int main(int argc, char **argv) {
    const unsigned bits[] = {0xaaaa, 0xcccc, 0xf0f0, 0xff00};
    unsigned n = 0;
    for (unsigned i = 0; i < 8; ++i) {
        unsigned a = bits[i/2] ^ (i%2 ? 0xffff : 0);
        truth[n++] = a;
        for (unsigned j = 2 * (i/2 + 1); j < 8; ++j)
            truth[n++] = a & (bits[j/2] ^ (j%2 ? 0xffff : 0));
    }
    assert(n == RULES);
    if (argc == 2 && !strcmp(argv[1], "--cost")) { cost_streams(0); return 0; }
    if (argc == 2 && !strcmp(argv[1], "--paired")) { cost_streams(1); return 0; }
    if (argc != 1) return 2;
    int cold[RULES][PHASES][BLOCK];
    for (int mode = 0; mode <= IL_ADAPT; ++mode) {
        int cost[PHASES] = {0}, slower = 0, faster = 0;
        int switches[PHASES] = {0}, delay[PHASES] = {0};
        for (unsigned i = 0; i < RULES; ++i) {
            IlSession *src = tasks;
            memset(src, 0, sizeof *src);
            src->nf = 4;
            src->episode = 1;
            strcpy(src->name, "source");
            for (unsigned x = 0; x < 16; ++x) src->label[x] = (signed char)answer(i, x);
            il_rebuild(src);
            assert(src->count == 1);
            for (int phase = 0; phase < PHASES; ++phase) {
                int desired = phase != 1;
                int pending = il_trusted(src) != desired;
                for (int t = 0; t < BLOCK; ++t) {
                    /* Every source sees 16 distinct nonmatching rules. */
                    unsigned rule = desired ? i : (i + 1 + (7*t) % (RULES-1)) % RULES;
                    int steps = episode(mode, 2 + phase*BLOCK + t, rule);
                    cost[phase] += steps;
                    if (!mode) cold[i][phase][t] = steps;
                    slower += steps > cold[i][phase][t];
                    faster += steps < cold[i][phase][t];
                    if (pending && il_trusted(src) == desired) {
                        ++switches[phase]; delay[phase] += t + 1; pending = 0;
                    }
                    for (unsigned x = 0; x < 16; ++x)
                        assert(il_votes(src, x) == (answer(i, x) > 0));
                }
            }
        }
        printf("mode=%d blocks=%d/%d/%d total=%d faster=%d slower=%d\n", mode,
               cost[0], cost[1], cost[2], cost[0]+cost[1]+cost[2], faster, slower);
        if (mode == IL_ADAPT)
            for (int p = 0; p < PHASES; ++p)
                printf("phase=%d switches=%d delay_sum=%d\n", p, switches[p], delay[p]);
    }
    return 0;
}
