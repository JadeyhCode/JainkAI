/* v0.17pre：逻辑核心规模化验证。
 * 1) 多条规则并存时，联想检索能否选对规则（不是查表：规则只按 SDR 检索 + 合一）。
 * 2) 传递闭包：20 条边经一条学到的规则推出全部祖先事实。
 * 3) 噪声/错误前提不产生结论。 */
#define _POSIX_C_SOURCE 200809L
#include "../sdr_logic.h"
#include <time.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}
static double now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

int main(void) {
    /* 1) 100 条规则并存，逐一用对应事实查询。 */
    LrStore st; memset(&st, 0, sizeof st);
    char rule[256];
    for (int i = 0; i < 100; ++i) {
        snprintf(rule, sizeof rule, "rel%d(?x,?y) & rel%d(?y,?z) => link%d(?x,?z)", i, i, i);
        if (lr_learn(&st, rule) < 0) { printf("  learn failed at %d\n", i); break; }
    }
    int correct = 0;
    double t0 = now_ms();
    for (int i = 0; i < 100; ++i) {
        LAtom pre[2];
        char f1[64], f2[64];
        snprintf(f1, sizeof f1, "rel%d(u,v)", i);
        snprintf(f2, sizeof f2, "rel%d(v,w)", i);
        lr_parse_atom(f1, &pre[0]);
        lr_parse_atom(f2, &pre[1]);
        LAtom con; int rid = -1; double sim = 0;
        if (!lr_derive(&st, pre, 2, &con, &rid, &sim)) continue;
        char want[64], got[128];
        snprintf(want, sizeof want, "link%d(u,w)", i);
        lr_atom_text(&con, got, sizeof got);
        if (!strcmp(got, want) && rid == i) correct++;
    }
    double t1 = now_ms();
    printf("  rules=100 retrieve=%d/100 time=%.1fms (%.3fms/query)\n",
           correct, t1 - t0, (t1 - t0) / 100.0);
    check(st.n == 100, "100 条规则全部登记");
    check(correct == 100, "规则检索 + 合一 100/100 选中正确规则");

    /* 2) 传递闭包：p0→p1→…→p12（13 节点，78 对）。 */
    LrStore st2; memset(&st2, 0, sizeof st2);
    check(lr_learn(&st2, "edge(?x,?y) => reach(?x,?y)") >= 0, "直接规则学习");
    check(lr_learn(&st2, "edge(?x,?y) & reach(?y,?z) => reach(?x,?z)") >= 0, "传递规则学习");
    LFactSet fs; memset(&fs, 0, sizeof fs);
    for (int i = 0; i < 12; ++i) {
        char f[64]; snprintf(f, sizeof f, "edge(p%d,p%d)", i, i + 1);
        LAtom a; lr_parse_atom(f, &a); lr_fact_add(&fs, &a);
    }
    LAtom out[LR_FACTS]; int nout = 0;
    double t2 = now_ms();
    lr_chain(&st2, &fs, 40, out, NULL, LR_FACTS, &nout);
    double t3 = now_ms();
    int reach = 0;
    for (int i = 0; i < fs.n; ++i) if (!strncmp(fs.a[i].pred, "reach", 5)) reach++;
    printf("  chain facts=%d derived=%d reach=%d time=%.1fms\n",
           fs.n, nout, reach, t3 - t2);
    check(fs.n == 90, "12 条边 + 78 条 reach 事实");
    check(reach == 78, "传递闭包推全 78 条祖先事实（13*12/2）");
    check(nout == 78, "推出的新事实全部记录");

    /* 3) 不成立的前提：没有边相连，不应产生 reach。 */
    LFactSet fs2; memset(&fs2, 0, sizeof fs2);
    LAtom a1, a2;
    lr_parse_atom("edge(p0,p1)", &a1); lr_fact_add(&fs2, &a1);
    lr_parse_atom("edge(p9,p10)", &a2); lr_fact_add(&fs2, &a2);
    nout = 0;
    lr_chain(&st2, &fs2, 8, out, NULL, LR_FACTS, &nout);
    int crossed = 0;
    for (int i = 0; i < fs2.n; ++i)
        if (!strncmp(fs2.a[i].pred, "reach", 5) && !strcmp(fs2.a[i].arg[0], "p0") &&
            !strcmp(fs2.a[i].arg[1], "p10")) crossed++;
    check(nout == 2 && !crossed, "不连通事实不产生跨链结论");

    /* 4) 规则中的常量：only child(a) & parent(a,?x) => child(?x) 只匹配 a。 */
    LrStore st3; memset(&st3, 0, sizeof st3);
    lr_learn(&st3, "parent(a,?x) => kidof(?x)");
    LFactSet fs3; memset(&fs3, 0, sizeof fs3);
    LAtom f3, f4;
    lr_parse_atom("parent(a,bob)", &f3); lr_fact_add(&fs3, &f3);
    lr_parse_atom("parent(carol,dan)", &f4); lr_fact_add(&fs3, &f4);
    nout = 0;
    lr_chain(&st3, &fs3, 4, out, NULL, 4, &nout);
    int okconst = 0, badconst = 0;
    for (int i = 0; i < nout; ++i) {
        char t[128]; lr_atom_text(&out[i], t, sizeof t);
        if (!strcmp(t, "kidof(bob)")) okconst = 1;
        if (!strcmp(t, "kidof(dan)")) badconst = 1;
    }
    check(okconst && !badconst, "规则常量只匹配指定对象");

    printf("sdr_logic_scale: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
