/* v0.17pre：逻辑核心的多规则亲属推理（纯逻辑结构，不涉及语言）。
 * 规则全部用 SDR 结构检索 + 合一；事实是常量原子。
 * 验证：多规则叠加、变量共享、查询枚举、否定（不匹配不猜）。 */
#include "../sdr_logic.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

static int has(const LFactSet *fs, const char *pred, const char *a0, const char *a1) {
    for (int i = 0; i < fs->n; ++i)
        if (!strcmp(fs->a[i].pred, pred) && fs->a[i].nargs == 2 &&
            !strcmp(fs->a[i].arg[0], a0) && !strcmp(fs->a[i].arg[1], a1)) return 1;
    return 0;
}

int main(void) {
    LrStore st; memset(&st, 0, sizeof st);
    check(lr_learn(&st, "parent(?x,?y) & male(?x) => father(?x,?y)") >= 0, "学 father 规则");
    check(lr_learn(&st, "parent(?x,?y) & female(?x) => mother(?x,?y)") >= 0, "学 mother 规则");
    check(lr_learn(&st, "parent(?x,?y) & parent(?y,?z) => grandparent(?x,?z)") >= 0,
          "学 grandparent 规则");
    check(lr_learn(&st, "parent(?x,?y) & parent(?y,?z) & male(?x) => grandfather(?x,?z)") >= 0,
          "学 grandfather 规则（三前提）");
    check(lr_learn(&st, "parent(?x,?y) & parent(?x,?z) & male(?y) & male(?z) => brothers(?y,?z)") >= 0,
          "学 brothers 规则（四前提，含不相等约束的简化）");

    LFactSet fs; memset(&fs, 0, sizeof fs);
    const char *facts[] = {
        "parent(john,mary)", "parent(john,paul)", "male(john)",
        "parent(mary,ann)", "female(mary)", "parent(paul,sue)",
        "male(paul)", "male(sue)", "female(ann)", "female(sue)",
        "parent(john,tom)", "male(tom)"
    };
    for (int i = 0; i < 12; ++i) {
        LAtom a; lr_parse_atom(facts[i], &a); lr_fact_add(&fs, &a);
    }
    LAtom out[LR_FACTS]; int nout = 0;
    lr_chain(&st, &fs, 8, out, NULL, LR_FACTS, &nout);
    printf("  facts=%d derived=%d\n", fs.n, nout);
    check(has(&fs, "father", "john", "mary") && has(&fs, "father", "john", "paul"),
          "father 推出两条");
    check(has(&fs, "mother", "mary", "ann"), "mother 推出");
    check(has(&fs, "grandparent", "john", "ann") && has(&fs, "grandparent", "john", "sue"),
          "grandparent 推出两条");
    check(has(&fs, "grandfather", "john", "ann") && has(&fs, "grandfather", "john", "sue"),
          "grandfather 三前提推出两条");
    check(has(&fs, "brothers", "paul", "tom") || has(&fs, "brothers", "tom", "paul"),
          "brothers 四前提推出");

    /* 查询枚举：john 的孙辈。 */
    LAtom goal; lr_parse_atom("grandparent(john,?who)", &goal);
    LQuery q; memset(&q, 0, sizeof q);
    int n = lr_findall(&st, &fs, &goal, &q, 8);
    printf("  john grandchildren=%d:", n);
    for (int i = 0; i < n; ++i) {
        const char *w = lr_bind_get(&q.bind[i], "?who");
        printf(" %s", w ? w : "?");
    }
    printf("\n");
    check(n == 2, "查询枚举 john 的两个孙辈");

    /* 反例：不是所有父子关系都能推出 brothers。 */
    LAtom bad; lr_parse_atom("brothers(paul,sue)", &bad);
    LQuery q2; memset(&q2, 0, sizeof q2);
    check(lr_findall(&st, &fs, &bad, &q2, 8) == 0, "无依据的关系不被推出");

    printf("sdr_puzzle: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
