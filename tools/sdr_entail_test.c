/* v0.17pre：联想蕴含（召回驱动 + 确定性合一校验）。 */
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
    LAtom con[8]; int rid[8]; double assoc = 0;
    int d = le_derive(&e, pre, 2, con, rid, &assoc, 8);
    char t[128]; lr_atom_text(&con[0], t, sizeof t);
    printf("  derive=%d rid=%d %s assoc=%.3f\n", d, rid[0], t, assoc);
    check(d == 1 && !strcmp(t, "grandparent(tom,ann)") && rid[0] == 0,
          "检索 + 合一推出正确结论");
    check(assoc > 0.5, "联想记忆学到的关联指向同一结论");

    LAtom bad[2];
    lr_parse_atom("parent(tom,bob)", &bad[0]);
    lr_parse_atom("parent(carol,dave)", &bad[1]);
    d = le_derive(&e, bad, 2, con, rid, &assoc, 8);
    check(d == 0, "前提不成立时拒绝（不猜）");

    check(le_learn(&e, "parent(?x,?y) => ancestor(?x,?y)") >= 0, "在线补学单前提规则");
    LAtom one[1];
    lr_parse_atom("parent(zed,yan)", &one[0]);
    d = le_derive(&e, one, 1, con, rid, &assoc, 8);
    lr_atom_text(&con[0], t, sizeof t);
    printf("  single=%s rule=%d\n", t, rid[0]);
    check(d == 1 && !strcmp(t, "ancestor(zed,yan)"), "新规则立即可用");

    LEntail e2; le_init(&e2);
    le_learn(&e2, "r1(?x,?y) & r1(?y,?z) => t1(?x,?z)");
    le_learn(&e2, "r2(?x,?y) & r2(?y,?z) => t2(?x,?z)");
    LAtom p2[2];
    lr_parse_atom("r2(a,b)", &p2[0]);
    lr_parse_atom("r2(b,c)", &p2[1]);
    d = le_derive(&e2, p2, 2, con, rid, &assoc, 8);
    lr_atom_text(&con[0], t, sizeof t);
    printf("  two-rules=%s rule=%d\n", t, rid[0]);
    check(d == 1 && !strcmp(t, "t2(a,c)") && rid[0] == 1, "相似结构按谓词区分规则");

    printf("sdr_entail: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
