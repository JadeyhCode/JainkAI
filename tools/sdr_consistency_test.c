/* v0.17pre：逻辑一致性检查（P 与 ~P 同时存在即冲突）。 */
#include "../sdr_logic.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

int main(void) {
    LFactSet fs; memset(&fs, 0, sizeof fs);
    LAtom a, b, c;
    lr_parse_atom("parent(tom,bob)", &a); lr_fact_add(&fs, &a);
    lr_parse_atom("parent(tom,ann)", &b); lr_fact_add(&fs, &b);
    LAtom bad[8]; int nb = 0;
    check(lr_conflicts(&fs, bad, 8, &nb) == 0, "无矛盾时为 0");

    lr_parse_atom("~parent(tom,bob)", &c); lr_fact_add(&fs, &c);
    nb = 0;
    int n = lr_conflicts(&fs, bad, 8, &nb);
    printf("  conflicts=%d\n", n);
    check(n == 1, "P 与 ~P 同时存在被检出");
    check(nb == 1, "冲突项列出");
    check(!strcmp(bad[0].pred, "parent") && !strcmp(bad[0].arg[0], "tom"), "冲突内容正确");

    /* 同一原子重复断言不算矛盾。 */
    LAtom d; lr_parse_atom("parent(tom,ann)", &d); lr_fact_add(&fs, &d);
    check(lr_conflicts(&fs, bad, 8, &nb) == 1, "重复断言不算新矛盾");

    /* 不同对象的否定不算矛盾。 */
    LAtom e; lr_parse_atom("~parent(tom,ann)", &e); lr_fact_add(&fs, &e);
    check(lr_conflicts(&fs, bad, 8, &nb) == 2, "不同对象各自成矛盾");

    printf("sdr_consistency: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
