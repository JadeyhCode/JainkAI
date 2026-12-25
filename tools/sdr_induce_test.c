/* v0.17pre：从逻辑实例归纳规则（反合一 LGG），不搜索假设空间。 */
#include "../sdr_logic.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

int main(void) {
    LExample ex[4];
    check(lr_parse_example("parent(tom,bob) & parent(bob,ann) => grandparent(tom,ann)", &ex[0]),
          "解析正例 1");
    check(lr_parse_example("parent(a,b) & parent(b,c) => grandparent(a,c)", &ex[1]),
          "解析正例 2");
    char rule[512];
    check(lr_induce(ex, 2, rule, sizeof rule), "反合一归纳");
    printf("  induced: %s\n", rule);
    check(!strcmp(rule, "parent(?g0,?g1) & parent(?g1,?g2) => grandparent(?g0,?g2)"),
          "归纳出最一般规则（共享变量正确）");

    LrStore st; memset(&st, 0, sizeof st);
    check(lr_learn(&st, rule) >= 0, "归纳规则入库");
    check(lr_covers(&st, &ex[0]) && lr_covers(&st, &ex[1]), "规则覆盖全部正例");

    /* 未见实例：不同常量、不同结构顺序（合取可交换）。 */
    LExample un;
    lr_parse_example("parent(zed,yan) & parent(yan,xi) => grandparent(zed,xi)", &un);
    check(lr_covers(&st, &un), "覆盖未见实例");

    /* 过泛检查：反例（缺一条边）不应被推出。 */
    LExample neg;
    lr_parse_example("parent(zed,yan) & parent(carol,xi) => grandparent(zed,xi)", &neg);
    check(!lr_covers(&st, &neg), "反例不被覆盖（不过泛）");

    /* 不同谓词的正例不能归纳成同一规则。 */
    LExample x1, x2;
    lr_parse_example("r1(a,b) => t(a,b)", &x1);
    lr_parse_example("r2(a,b) => t(a,b)", &x2);
    check(!lr_induce(&x1, 2, rule, sizeof rule), "谓词不同则拒绝归纳");
    LExample exs[2] = { x1, x2 };
    check(!lr_induce(exs, 2, rule, sizeof rule), "谓词不同则拒绝归纳（数组形式）");

    printf("sdr_induce: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
