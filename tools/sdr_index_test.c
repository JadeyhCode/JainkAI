/* v0.17pre 阶段一：关系索引 + 增量前向链（无全量组合枚举）。
 * 对照 lr_chain 全量结果，检验增量推理的完整性与连接次数优势。 */
#define _POSIX_C_SOURCE 200809L
#include "../sdr_index.h"
#include <time.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}
static double ms(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

int main(void) {
    LrStore rules; memset(&rules, 0, sizeof rules);
    lr_learn(&rules, "edge(?x,?y) => reach(?x,?y)");
    lr_learn(&rules, "edge(?x,?y) & reach(?y,?z) => reach(?x,?z)");
    lr_learn(&rules, "reach(?x,?y) & reach(?y,?z) => reach(?x,?z)");

    SIStore si; si_init(&si, &rules);
    LFactSet ref; memset(&ref, 0, sizeof ref);
    const int N = 10;
    for (int i = 0; i < N; ++i) {
        char t[64]; snprintf(t, sizeof t, "edge(p%d,p%d)", i, i + 1);
        LAtom a; lr_parse_atom(t, &a);
        si_observe(&si, &a, (uint64_t)i + 1);
        lr_fact_add(&ref, &a);
    }
    /* 全量参考 */
    LAtom refout[LR_FACTS]; int nref = 0;
    double t0 = ms();
    lr_chain(&rules, &ref, 40, refout, NULL, LR_FACTS, &nref);
    double t1 = ms();
    /* 增量推理 */
    LAtom siout[SI_MAXF];
    double t2 = ms();
    si_run(&si, siout, SI_MAXF);
    double t3 = ms();
    printf("  incremental: facts=%d derived=%d joins=%d steps=%d time=%.2fms\n",
           si.n, si.derived_n, si.joins, si.steps, t3 - t2);
    printf("  reference:   facts=%d derived=%d time=%.2fms\n",
           ref.n, nref, t1 - t0);
    check(!si.truncated, "未触发预算截断");
    check(si.derived_n == 55, "10 条边推出 55 条 reach（11*10/2）");
    check(si.f[0].derived == 0, "观察事实与推导结论分开保存");

    /* 逐条比较：增量集合 == 全量集合。 */
    int same = 0;
    for (int i = 0; i < ref.n; ++i) {
        int found = 0;
        for (int j = 0; j < si.n; ++j)
            if (lr_atom_eq(&ref.a[i], &si.f[j].a)) { found = 1; break; }
        same += found;
    }
    printf("  set equality: %d/%d\n", same, ref.n);
    check(same == ref.n && si.n == ref.n, "增量结果集合与全量参考完全一致");

    /* 重复观察去重。 */
    LAtom dup; lr_parse_atom("edge(p0,p1)", &dup);
    int before = si.n;
    si_observe(&si, &dup, 999);
    check(si.n == before, "重复观察不新增事实");
    int after = si_run(&si, siout, SI_MAXF); (void)after;
    check(after == 0 && si.derived_n == 55, "重复观察不重复计推导");

    /* 新事实增量加入：只处理新边，不重跑旧事实。 */
    int steps0 = si.steps;
    LAtom extra; lr_parse_atom("edge(p20,p21)", &extra);
    si_observe(&si, &extra, 1000);
    si_run(&si, siout, SI_MAXF);
    printf("  after new edge: steps=%d (+%d) derived=%d\n",
           si.steps, si.steps - steps0, si.derived_n);
    check(si.steps - steps0 == 1, "只处理新增事实（其余不重算）");
    check(si.derived_n == 56, "新边只推出 1 条 reach");

    /* 冲突检测：观察相反极性。 */
    LAtom neg; lr_parse_atom("~edge(p0,p1)", &neg);
    si_observe(&si, &neg, 1001);
    LAtom bad[8]; int nb = 0;
    LFactSet view; memset(&view, 0, sizeof view);
    for (int i = 0; i < si.n; ++i)
        if (!si.f[i].derived) view.a[view.n++] = si.f[i].a;
    check(lr_conflicts(&view, bad, 8, &nb) == 1, "观察中的矛盾可被检出");

    printf("sdr_index: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
