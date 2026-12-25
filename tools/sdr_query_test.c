/* v0.17pre：逻辑查询枚举全部解（findall），确定、去重、不猜。 */
#include "../sdr_logic.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

int main(void) {
    LrStore st; memset(&st, 0, sizeof st);
    lr_learn(&st, "parent(?x,?y) => ancestor(?x,?y)");
    lr_learn(&st, "parent(?x,?y) & ancestor(?y,?z) => ancestor(?x,?z)");
    LFactSet fs; memset(&fs, 0, sizeof fs);
    const char *facts[] = {
        "parent(tom,bob)", "parent(bob,ann)", "parent(ann,lee)",
        "parent(bob,sue)", "parent(carol,dan)"
    };
    for (int i = 0; i < 5; ++i) {
        LAtom a; lr_parse_atom(facts[i], &a); lr_fact_add(&fs, &a);
    }
    LAtom goal; lr_parse_atom("ancestor(tom,?who)", &goal);
    LQuery q; memset(&q, 0, sizeof q);
    int n = lr_findall(&st, &fs, &goal, &q, 8);
    printf("  ancestor(tom,?) solutions=%d:", n);
    int has_bob = 0, has_ann = 0, has_lee = 0, has_sue = 0, bad = 0;
    for (int i = 0; i < n; ++i) {
        const char *w = lr_bind_get(&q.bind[i], "?who");
        printf(" %s", w ? w : "?");
        if (w && !strcmp(w, "bob")) has_bob = 1;
        if (w && !strcmp(w, "ann")) has_ann = 1;
        if (w && !strcmp(w, "lee")) has_lee = 1;
        if (w && !strcmp(w, "sue")) has_sue = 1;
        if (w && (!strcmp(w, "tom") || !strcmp(w, "carol") || !strcmp(w, "dan"))) bad = 1;
    }
    printf("\n");
    check(n == 4, "解的数量正确（4 个后代）");
    check(has_bob && has_ann && has_lee && has_sue, "每个解都正确");
    check(!bad, "没有无关对象混入");

    /* 另一分支不受影响。 */
    LAtom g2; lr_parse_atom("ancestor(carol,?who)", &g2);
    LQuery q2; memset(&q2, 0, sizeof q2);
    int n2 = lr_findall(&st, &fs, &g2, &q2, 8);
    const char *w = n2 == 1 ? lr_bind_get(&q2.bind[0], "?who") : NULL;
    check(n2 == 1 && w && !strcmp(w, "dan"), "另一分支独立正确");

    /* 无解时返回 0，不猜。 */
    LAtom g3; lr_parse_atom("ancestor(carol,tom)", &g3);
    LQuery q3; memset(&q3, 0, sizeof q3);
    check(lr_findall(&st, &fs, &g3, &q3, 8) == 0, "无解返回 0");

    printf("sdr_query: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
