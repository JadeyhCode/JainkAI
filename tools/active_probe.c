/* v0.16c: price one diagnostic query before committing to a policy.
 * The planner sees the identified source and the learner, not target labels. */
#include "../learn.h"
#include <assert.h>

enum { N = 32, X = 16 };
typedef struct { int x, use[2], cost[N], regret, sum; } Probe;

static void tree(const IlSession *s, const IlSession *src, int *cost) {
    unsigned budget = 2000000;
    int ids[N];
    for (int i = 0; i < s->count; ++i) ids[i] = i;
    int ok = il_cost_tree(s, src, ids, s->count, 0, cost, &budget);
    assert(ok);
}

static Probe choose(const IlSession *s, const IlSession *src) {
    int cold[N], guided[N];
    tree(s, NULL, cold); tree(s, src, guided);
    Probe best = {.regret = X+1};
    /* x=-1 means no diagnostic; never force a paid experiment. */
    for (int x = -1; x < X; ++x) {
        int costs[2][N];
        for (int b = 0; b < (x < 0 ? 1 : 2); ++b) {
            IlSession branch = *s;
            if (x >= 0) {
                branch.label[x] = b ? 1 : -1;
                il_rebuild(&branch);
            }
            int a[N], g[N];
            tree(&branch, NULL, a);
            int valid = x < 0 || il_votes(src, (unsigned)x) == b;
            tree(&branch, valid ? src : NULL, g);
            int j = 0;
            for (int i = 0; i < N; ++i) {
                if (x >= 0 && il_vote_at(s, i, (unsigned)x) != b) continue;
                assert(j < branch.count && branch.live[j].mask == s->live[i].mask &&
                       branch.live[j].value == s->live[i].value);
                costs[0][i] = a[j] + (x >= 0);
                costs[1][i] = g[j] + (x >= 0);
                ++j;
            }
            assert(j == branch.count);
        }
        for (int policy = 0; policy < (x < 0 ? 2 : 4); ++policy) {
            Probe p = {.x=x, .use={policy & 1, policy >> 1}};
            for (int i = 0; i < N; ++i) {
                int b = x < 0 ? 0 : il_vote_at(s, i, (unsigned)x);
                p.cost[i] = costs[p.use[b]][i];
                int regret = p.cost[i] - (cold[i] < guided[i] ? cold[i] : guided[i]);
                if (regret > p.regret) p.regret = regret;
                p.sum += p.cost[i];
            }
            if (p.regret < best.regret || (p.regret == best.regret && p.sum < best.sum)) best = p;
        }
    }
    return best;
}

static int run(const IlSession *src, unsigned truth, int x, int neg, int pos) {
    IlSession s = {.nf=4};
    int steps = 0, use = neg;
    if (x >= 0) {
        int b = (truth >> x) & 1;
        s.label[x] = b ? 1 : -1;
        use = b ? pos : neg;
        ++steps;
    }
    il_rebuild(&s);
    if (use) assert(il_transfer(&s, src));
    while (s.count > 1) {
        int q = il_query(&s);
        assert(q >= 0 && !s.label[q]);
        s.label[q] = (truth >> q) & 1 ? 1 : -1;
        il_rebuild(&s);
        ++steps;
    }
    assert(s.count == 1);
    for (unsigned i = 0; i < X; ++i) assert(il_votes(&s, i) == (int)((truth >> i) & 1));
    return steps;
}

int main(void) {
    IlSession initial = {.nf=4};
    il_rebuild(&initial);
    assert(initial.count == N);
    int totals[3] = {0}, regrets[3] = {0}, paid = 0, split = 0, win = 0, loss = 0;
    for (int i = 0; i < N; ++i) {
        IlSession src = {.nf=4};
        for (unsigned x = 0; x < X; ++x) src.label[x] = il_vote_at(&initial, i, x) ? 1 : -1;
        il_rebuild(&src);
        assert(src.count == 1);
        Probe p = choose(&initial, &src);
        paid += p.x >= 0;
        split += p.x >= 0 && p.use[0] != p.use[1];
        for (int j = 0; j < N; ++j) {
            unsigned truth = 0;
            for (unsigned x = 0; x < X; ++x) truth |= (unsigned)il_vote_at(&initial, j, x) << x;
            int c[] = {run(&src, truth, -1, 0, 0), run(&src, truth, -1, 1, 1),
                       run(&src, truth, p.x, p.use[0], p.use[1])};
            assert(c[2] == p.cost[j]);
            int better = c[0] < c[1] ? c[0] : c[1];
            for (int k = 0; k < 3; ++k) {
                totals[k] += c[k];
                if (c[k]-better > regrets[k]) regrets[k] = c[k]-better;
            }
            win += c[2] < c[0]; loss += c[2] > c[0];
        }
    }
    printf("paid=%d split=%d totals=%d/%d/%d worst_regret=%d/%d/%d wins=%d losses=%d\n",
           paid, split, totals[0], totals[1], totals[2], regrets[0], regrets[1], regrets[2], win, loss);
    return 0;
}
