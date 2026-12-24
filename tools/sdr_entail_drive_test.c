/* v0.17pre 阶段一：联想召回真正驱动候选选择（不是事后计算相似度）。
 * 验证：1) 同一前提多个后继全部由召回产生；2) 候选只来自 top-K；
 * 3) 召回未命中时不全表扫描；4) 规则注册顺序不影响结果；5) 诊断计数可追踪。 */
#include "../sdr_entail.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

static int has_out(const LAtom *out, int n, const char *want) {
    for (int i = 0; i < n; ++i) {
        char t[160]; lr_atom_text(&out[i], t, sizeof t);
        if (!strcmp(t, want)) return 1;
    }
    return 0;
}

int main(void) {
    LEntail e; check(le_init(&e), "初始化");
    check(le_learn(&e, "parent(?x,?y) & parent(?y,?z) => grandparent(?x,?z)") >= 0, "规则 1");
    check(le_learn(&e, "parent(?x,?y) & parent(?y,?z) => cousin(?x,?z)") >= 0, "规则 2");
    check(e.mem.n == 2, "同一前提结构对应 2 个独立联想条目");

    LAtom pre[2];
    lr_parse_atom("parent(tom,bob)", &pre[0]);
    lr_parse_atom("parent(bob,ann)", &pre[1]);
    LAtom out[8]; int rid[8]; double assoc = 0;
    int n = le_derive(&e, pre, 2, &out[0], rid, &assoc, 8);
    printf("  multi-successor n=%d", n);
    for (int i = 0; i < n; ++i) {
        char t[160]; lr_atom_text(&out[i], t, sizeof t);
        printf(" %s", t);
    }
    printf(" (calls=%d recalled=%d verified=%d)\n", e.recall_calls, e.recalled, e.verified);
    check(n == 2, "联想召回找到同一前提的两个后继");
    check(has_out(out, n, "grandparent(tom,ann)") && has_out(out, n, "cousin(tom,ann)"),
          "两个结论都正确且角色不变");
    check(e.recall_calls == 1 && e.recalled == 2 && e.verified == 2,
          "诊断：恰好召回并验证 2 个候选");

    /* 反向注册：顺序不应改变结论集合。 */
    LEntail e2; le_init(&e2);
    le_learn(&e2, "parent(?x,?y) & parent(?y,?z) => cousin(?x,?z)");
    le_learn(&e2, "parent(?x,?y) & parent(?y,?z) => grandparent(?x,?z)");
    int n2 = le_derive(&e2, pre, 2, out, rid, &assoc, 8);
    check(n2 == 2 && has_out(out, n2, "grandparent(tom,ann)") &&
          has_out(out, n2, "cousin(tom,ann)"), "规则注册顺序不影响结果");

    /* 预算限制：LE_K=8，学 20 条同结构规则只验证前 8 个候选。 */
    LEntail e3; le_init(&e3);
    for (int i = 0; i < 20; ++i) {
        char r[120];
        snprintf(r, sizeof r, "parent(?x,?y) & parent(?y,?z) => r%d(?x,?z)", i);
        le_learn(&e3, r);
    }
    int v0 = e3.verified;
    int n3 = le_derive(&e3, pre, 2, out, rid, &assoc, 16);
    printf("  budget: n=%d verified=%d recalled=%d\n", n3, e3.verified - v0, e3.recalled);
    check(n3 <= LE_K, "候选受 LE_K 预算约束，未做全表扫描");
    check(e3.verified - v0 == LE_K, "仅验证 top-K 候选");

    /* 无相关结构：倒排无命中直接返回 0，不遍历规则库。 */
    LEntail e4; le_init(&e4);
    le_learn(&e4, "r1(?x,?y) & r1(?y,?z) => t1(?x,?z)");
    LAtom other[2];
    lr_parse_atom("r2(a,b)", &other[0]);
    lr_parse_atom("r2(b,c)", &other[1]);
    int v1 = e4.verified;
    int n4 = le_derive(&e4, other, 2, out, rid, &assoc, 8);
    check(n4 == 0 && e4.verified == v1, "倒排无命中时不扫描规则库");

    /* 前提不成立：候选被合一校验拒绝，不产生结论。 */
    LAtom bad[2];
    lr_parse_atom("parent(tom,bob)", &bad[0]);
    lr_parse_atom("parent(carol,dave)", &bad[1]);
    int n5 = le_derive(&e, bad, 2, out, rid, &assoc, 8);
    check(n5 == 0, "合一失败时不产生结论");

    printf("sdr_entail_drive: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
