/* tools/v17rw_exec.c — v0.16c（原 v0.17i：图上）补丁 rewrite 的**执行**（C 级自测）
 *
 * v0.16c（原 v0.17h） 把补丁建成图节点（可审计）；v0.16c（原 v0.17i） 让它真正执行：
 *   补丁假设(H1/H2) → 从 rw.h 重写规则取 lhs/rhs → rw_apply 作用在故障句子上
 *   → 输出变换结果 + cost，验证改写后句子 == 预期。
 *
 * 闭环：semdebug 给出「哪个补丁修好了 bug」→ patch_graph 上图 → 本工具用 C 引擎
 * 的 rw_apply 真正执行那条 rewrite，证明补丁不是纸面事实，而是可运行的图重写。
 *
 * 不改 main.c（封存命令表不动）；直接用 agent.h 头链里的 rw.h。
 * 用法：gcc -std=c11 -O2 -Wall -Wextra -Werror -o build_v17rw tools/v17rw_exec.c -lm && ./build_v17rw
 */
#include "../agent.h"
#include <stdio.h>
#include <string.h>

static int pass = 0, fail = 0;
static void ok(int c, const char *what) {
    if (c) { printf("  [OK]   %s\n", what); pass++; }
    else   { printf("  [FAIL] %s\n", what); fail++; }
}

/* 补丁假设 → rw.h 规则（与 v17patch_graph.py 的 rewrite_for 对齐） */
typedef struct { const char *lhs, *rhs, *cost_s, *broken, *fixed; } Case;

int main(void) {
    printf("== v0.16c（原 v0.17i） 图上补丁 rewrite 执行（C 级）==\n");

    /* H1 循环边界：?< ? => ?x <= ?y；故障句 i < n → i <= n */
    Case h1 = {"?x < ?y", "?x <= ?y", "cost=1", "i < n", "i <= n"};
    RwResult r1 = rw_apply(h1.lhs, h1.rhs, h1.broken, 1);
    ok(r1.status == RW_OK, "H1 rewrite 命中（status=ok）");
    ok(strcmp(r1.out, h1.fixed) == 0, "H1 把 i < n 改写成 i <= n");
    ok(r1.cost == 1, "H1 cost=1");

    /* H2 算子：?x + ?y => ?x * ?y；故障句 n + n → n * n */
    Case h2 = {"?x + ?y", "?x * ?y", "cost=2", "n + n", "n * n"};
    RwResult r2 = rw_apply(h2.lhs, h2.rhs, h2.broken, 2);
    ok(r2.status == RW_OK, "H2 rewrite 命中（status=ok）");
    ok(strcmp(r2.out, h2.fixed) == 0, "H2 把 n + n 改写成 n * n");
    ok(r2.cost == 2, "H2 cost=2");

    /* 边界：句子不匹配 → 不改写（保护正确程序不被误改） */
    RwResult r3 = rw_apply(h1.lhs, h1.rhs, "i <= n", 1);
    ok(r3.status == RW_NO_MATCH, "已正确句子不被 H1 重复改写（no_match）");

    /* 边界：rhs 用未绑定变量 → RW_UNBOUND（rw.h 契约） */
    RwResult r4 = rw_apply("?x < ?y", "?z <= ?y", "i < n", 1);
    ok(r4.status == RW_BAD_PAT || r4.status == RW_UNBOUND,
       "未绑定变量 ?z 被拒绝（bad_pat/unbound）");

    /* 边界：禁用开关 AIP_NORW=1 → 不执行（消融） */
    setenv("AIP_NORW", "1", 1);
    ok(rw_enabled() == 0, "AIP_NORW=1 时 rw 关闭");
    unsetenv("AIP_NORW");
    ok(rw_enabled() == 1, "默认 rw 开启");

    printf("[v17rw] %d 过 / %d 红\n", pass, fail);
    return fail ? 1 : 0;
}
