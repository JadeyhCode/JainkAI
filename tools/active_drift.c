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

int main(void) {
    const unsigned bits[] = {0xaaaa, 0xcccc, 0xf0f0, 0xff00};
    unsigned n = 0;
    for (unsigned i = 0; i < 8; ++i) {
        unsigned a = bits[i/2] ^ (i%2 ? 0xffff : 0);
        truth[n++] = a;
        for (unsigned j = 2 * (i/2 + 1); j < 8; ++j)
            truth[n++] = a & (bits[j/2] ^ (j%2 ? 0xffff : 0));
    }
    assert(n == RULES);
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
