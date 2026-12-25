/* v0.17pre：lr_derive 检索阈值误拒修复与子集上下文回归。 */
#include "../sdr_logic.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

int main(void) {
    /* 1. 1 前提规则对 4 个查询事实（含大量无关上下文）也能推出结论。 */
    LrStore st; memset(&st, 0, sizeof st);
    lr_learn(&st, "b0(?x) => out(?x)");
    LAtom pre[4];
    lr_parse_atom("b0(o1)", &pre[0]);
    lr_parse_atom("~b1(o1)", &pre[1]);
    lr_parse_atom("b2(o1)", &pre[2]);
    lr_parse_atom("~b3(o1)", &pre[3]);
    LAtom out; int rid = -1; double sim = 0;
    int d = lr_derive(&st, pre, 4, &out, &rid, &sim);
    char t[128]; lr_atom_text(&out, t, sizeof t);
    printf("  4-fact query -> %s (sim=%.3f rid=%d)\n", t, sim, rid);
    check(d && !strcmp(t, "out(o1)"), "额外上下文事实不阻挡正确规则");

    /* 2. 完全不匹配仍返回 0（不猜测）。 */
    LAtom neg[2];
    lr_parse_atom("~b0(o2)", &neg[0]); lr_parse_atom("b1(o2)", &neg[1]);
    int d2 = lr_derive(&st, neg, 2, &out, &rid, NULL);
    check(d2 == 0, "前提不满足时不猜测");

    /* 3. 多候选排序：相同输入同时命中 1 前提和 2 前提规则时，优先精确前提数。 */
    LrStore st2; memset(&st2, 0, sizeof st2);
    lr_learn(&st2, "b0(?x) => r1(?x)");
    lr_learn(&st2, "b0(?x) & b2(?x) => r2(?x)");
    int r3 = lr_derive(&st2, pre, 4, &out, &rid, NULL);
    lr_atom_text(&out, t, sizeof t);
    printf("  multi-premise -> %s rid=%d\n", t, rid);
    check(r3 && !strcmp(out.pred, "r2"), "上下文齐全时优先多前提精确匹配");

    /* 4. 前提数严格相同但 SDR 相似度因角色关系略低于旧阈值（如共享变量结构不同）：
     *    只要确定性合一成立就应推出。 */
    LrStore st3; memset(&st3, 0, sizeof st3);
    lr_learn(&st3, "R(a,b) & S(?z,a) => T(?z)");
    LAtom q[2]; lr_parse_atom("S(k,a)", &q[0]); lr_parse_atom("R(a,b)", &q[1]);
    int d4 = lr_derive(&st3, q, 2, &out, &rid, NULL);
    lr_atom_text(&out, t, sizeof t);
    printf("  const+var query -> %s\n", t);
    check(d4 && !strcmp(t, "T(k)"), "混合常量与变量前提仍能推出");

    printf("sdr_derive_regress: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
