/* v0.17pre：逻辑核心边界/畸形输入健壮性（不崩溃、不越界、不猜测）。 */
#include "../sdr_logic.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

int main(void) {
    LAtom a;
    check(!lr_parse_atom("", &a), "空原子拒绝");
    check(!lr_parse_atom("parent(", &a), "缺右括号拒绝");
    check(!lr_parse_atom("parent(a,b))", &a), "多余右括号拒绝");
    check(!lr_parse_atom("parent(a,b,c,d,e)", &a), "超过最大元数拒绝");
    check(lr_parse_atom("parent(a,b)", &a), "正常原子解析");

    /* 过长谓词/参数不溢出：截断但结构有效。 */
    char big[1024];
    memset(big, 'p', sizeof big - 1); big[sizeof big - 1] = 0;
    char text[1200];
    snprintf(text, sizeof text, "%s(a,b)", big);
    check(lr_parse_atom(text, &a), "超长谓词仍解析（截断）");
    check(strlen(a.pred) < LR_LEN, "谓词长度受限");

    LrStore st; memset(&st, 0, sizeof st);
    check(lr_learn(&st, "not a rule") < 0, "无 => 拒绝");
    check(lr_learn(&st, "p(?x) => q(?y)") < 0, "结论变量不在前提里拒绝");
    check(lr_learn(&st, "p(?x) => p(?x)") >= 0, "同谓词递归规则可存");
    check(lr_learn(&st, "") < 0, "空规则拒绝");

    /* 变量数超限：不越界（返回错误或截断），不崩溃。 */
    char many[1024]; size_t off = 0;
    for (int i = 0; i < 20; ++i)
        off += (size_t)snprintf(many + off, sizeof many - off, "%sp(?v%d)", i ? " & " : "", i);
    snprintf(many + off, sizeof many - off, " => q(?v0)");
    int r = lr_learn(&st, many);
    printf("  many-vars learn=%d rules=%d\n", r, st.n);
    check(r < 0 || st.n > 0, "变量过多不崩溃");

    /* 畸形查询不崩溃。 */
    LFactSet fs; memset(&fs, 0, sizeof fs);
    LAtom f; lr_parse_atom("p(a)", &f); lr_fact_add(&fs, &f);
    LAtom goal; memset(&goal, 0, sizeof goal);
    LQuery q; memset(&q, 0, sizeof q);
    check(lr_findall(&st, &fs, &goal, &q, 4) == 0, "空目标查询返回 0");
    check(!lr_parse_atom("p(?x,?y,?z,?w,?u)", &goal), "超元数目标拒绝");

    /* 事实库满：返回 -1，不越界。 */
    LFactSet bigfs; memset(&bigfs, 0, sizeof bigfs);
    int added = 0, rejected = 0;
    for (int i = 0; i < LR_FACTS + 10; ++i) {
        char t[64]; snprintf(t, sizeof t, "f(%d)", i);
        LAtom x; lr_parse_atom(t, &x);
        int rc = lr_fact_add(&bigfs, &x);
        if (rc > 0) added++; else if (rc < 0) rejected++;
    }
    printf("  facts added=%d rejected=%d cap=%d\n", added, rejected, LR_FACTS);
    check(added == LR_FACTS && rejected == 10, "事实库容量上限生效");

    printf("sdr_logic_edges: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
