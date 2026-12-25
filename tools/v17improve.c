/* tools/v17improve.c — v0.16c（原 v0.17l：自动）发现的补丁 → C 引擎自改进闸门（C 级自测）
 *
 * 把 v0.16c（原 v0.17j） 的 rw 规格接到 ::gimprove 的 propose→test→accept→rollback：
 *   - semdebug 发现的真实补丁（H1/H2）作为提案 lhs => rhs
 *   - 真实改写样例作为自测（passed≥1 且 failed=0 才准 accept）
 *   - accept 写入 compose 宏表；rollback 使其 alive=0
 * 这补上了项目局限总表里"自改进…不是自动发现新行为"的一条：
 * 补丁是自动发现的，闸门是 C 引擎自带的，不是硬编码行为。
 *
 * 用法：gcc -std=c11 -O2 -Wall -Wextra -Werror -o build_v17improve tools/v17improve.c -lm && ./build_v17improve
 */
#include "../agent.h"
#include <stdio.h>
#include <string.h>

static int pass = 0, fail = 0;
static void ok(int c, const char *what) {
    if (c) { printf("  [OK]   %s\n", what); pass++; }
    else   { printf("  [FAIL] %s\n", what); fail++; }
}

int main(void) {
    printf("== v0.16c（原 v0.17l） 自动补丁 → gimprove 闸门（C 级）==\n");

    /* ① H1 边界补丁：两个真实样例 → 过闸门 accept */
    selfimprove_cmd("propose H1fix ?x < ?y => ?x <= ?y");
    selfimprove_cmd("test H1fix i < n => i <= n ; a < b => a <= b");
    SiProposal *p = si_find("H1fix");
    ok(p != NULL, "H1 提案已登记");
    ok(p && p->passed == 2 && p->failed == 0, "H1 自测 2 过 0 红");
    selfimprove_cmd("accept H1fix");
    ok(p && p->accepted == 1, "H1 过闸门 accept=1");
    ok(gcp_macro("H1fix") != NULL, "H1 写入 compose 宏表");

    /* ② 反例（no-match）单独测：不该把已正确句子再改一遍 */
    selfimprove_cmd("propose H1guard ?x < ?y => ?x <= ?y");
    selfimprove_cmd("test H1guard i <= n => i <= n");
    SiProposal *g = si_find("H1guard");
    ok(g && g->passed == 0 && g->failed == 1, "已正确句子被判失败（no-match 保护）");
    selfimprove_cmd("accept H1guard");
    ok(g && g->accepted == 0, "不过闸门的提案被拒 accept=0");

    /* ③ H2 算子补丁：真实样例 → accept */
    selfimprove_cmd("propose H2fix ?x + ?y => ?x * ?y");
    selfimprove_cmd("test H2fix n + n => n * n ; x + y => x * y");
    SiProposal *h = si_find("H2fix");
    ok(h && h->passed == 2 && h->failed == 0, "H2 自测 2 过 0 红");
    selfimprove_cmd("accept H2fix");
    ok(h && h->accepted == 1, "H2 过闸门 accept=1");

    /* ④ 回滚：宏 alive=0 */
    selfimprove_cmd("rollback H1fix");
    GcpMacro *m = gcp_macro("H1fix");
    ok(m && m->alive == 0, "rollback 后宏 alive=0");

    /* ⑤ 消融：AIP_NOSELFIMPROVE=1 时命令不执行 */
    setenv("AIP_NOSELFIMPROVE", "1", 1);
    ok(selfimprove_enabled() == 0, "AIP_NOSELFIMPROVE=1 时自改进关闭");
    unsetenv("AIP_NOSELFIMPROVE");

    printf("[v17improve] %d 过 / %d 红\n", pass, fail);
    return fail ? 1 : 0;
}
