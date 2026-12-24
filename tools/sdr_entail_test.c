/* v0.17pre：联想记忆学「前提结构 → 结论结构」，推理时检索 + 确定性合一校验。 */
#include "../sdr_entail.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

int main(void) {
    LEntail e; check(le_init(&e), "初始化联想蕴含库");
    check(le_learn(&e, "parent(?x,?y) & parent(?y,?z) => grandparent(?x,?z)") >= 0,
          "学习蕴含（同时写联想条目）");
    check(e.mem.n == 1 && e.st.n == 1, "联想条目与规则各 1 条");

    LAtom pre[2];
    lr_parse_atom("parent(tom,bob)", &pre[0]);
    lr_parse_atom("parent(bob,ann)", &pre[1]);
    LAtom con; int rid = -1; double assoc = 0;
    int d = le_derive(&e, pre, 2, &con, &rid, &assoc);
    char t[128]; lr_atom_text(&con, t, sizeof t);
    printf("  derive=%d rid=%d %s\n", d, rid, t);
    check(d && !strcmp(t, "grandparent(tom,ann)") && rid == 0, "检索 + 合一推出正确结论");
    printf("  assoc=%.3f\n", assoc);
    check(assoc > 0.5, "联想记忆学到的关联指向同一结论");

    /* 不成立的前提：联想记忆可能给出猜测，但确定性校验必须拒绝。 */
    LAtom bad[2];
    lr_parse_atom("parent(tom,bob)", &bad[0]);
    lr_parse_atom("parent(carol,dave)", &bad[1]);
    d = le_derive(&e, bad, 2, &con, &rid, &assoc);
    check(d == 0, "前提不成立时拒绝（不猜）");

    /* 在线补学：新规则立刻可用。 */
    check(le_learn(&e, "parent(?x,?y) => ancestor(?x,?y)") >= 0, "在线补学单前提规则");
    LAtom one[1];
    lr_parse_atom("parent(zed,yan)", &one[0]);
    d = le_derive(&e, one, 1, &con, &rid, &assoc);
    lr_atom_text(&con, t, sizeof t);
    printf("  single=%s rule=%d\n", t, rid);
    check(d && !strcmp(t, "ancestor(zed,yan)"), "新规则立即可用");

    /* 多条规则：相似结构不同谓词，检索能区分。 */
    LEntail e2; le_init(&e2);
    le_learn(&e2, "r1(?x,?y) & r1(?y,?z) => t1(?x,?z)");
    le_learn(&e2, "r2(?x,?y) & r2(?y,?z) => t2(?x,?z)");
    LAtom p2[2];
    lr_parse_atom("r2(a,b)", &p2[0]);
    lr_parse_atom("r2(b,c)", &p2[1]);
    d = le_derive(&e2, p2, 2, &con, &rid, &assoc);
    lr_atom_text(&con, t, sizeof t);
    printf("  two-rules=%s rule=%d\n", t, rid);
    check(d && !strcmp(t, "t2(a,c)") && rid == 1, "相似结构按谓词区分规则");

    printf("sdr_entail: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
