/* tools/v17patch_replay.c — v0.16c（原 v0.17h：补丁）在 C 图引擎里的上图与 replay（C 级自测）
 *
 * 目标：把 v17g 的补丁假设（H1 循环边界 / H2 算子 / H3 起点）在 **C 侧** 建成
 * typed graph 节点与边，然后 replay 验证：每条补丁事实都有 类型/假设/位置/改写/来源
 * 五条边，且 audit=pass。补丁不再是 Python 字符串替换，而是图里的可审计 rewrite。
 *
 * 不改 main.c（不碰封存命令表）：直接用 ugraph.h 的 ug_add_node / ug_add_edge / ug_cmd。
 * 用法：gcc -std=c11 -O2 -Wall -Wextra -o build_v17patch tools/v17patch_replay.c -lm && ./build_v17patch
 */
#include "../agent.h"  /* 完整头链：ugraph.h 依赖 RsClause/GProof 等；必须最先 include（POSIX 特性宏） */
#include "../ugraph.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int pass = 0, fail = 0;
static void ok(int c, const char *what) {
    if (c) { printf("  [OK]   %s\n", what); pass++; }
    else   { printf("  [FAIL] %s\n", what); fail++; }
}

int main(void) {
    printf("== v0.16c（原 v0.17h） 补丁上图 replay（C 级）==\n");

    /* 用 ug_graph 原语建 H1 补丁节点 + 五个属性节点 + 五条边 */
    ug_cmd("clear");
    ug_cmd("add node p95 patch <-><= cost=1");
    ug_cmd("add node k_type patch_type");
    ug_cmd("add node k_hyp patch_hypothesis");
    ug_cmd("add node k_pos patch_position");
    ug_cmd("add node k_rw patch_rewrite");
    ug_cmd("add node k_src patch_source");
    ug_cmd("add node h1 H1_loop_bound");
    ug_cmd("add node v95 95");
    ug_cmd("add node rw '< -> <='");
    ug_cmd("add node src bug_sum_broken.c");
    ug_cmd("add edge p95 k_type 类型");
    ug_cmd("add edge p95 k_hyp 假设");
    ug_cmd("add edge p95 k_pos 位置");
    ug_cmd("add edge p95 k_rw 改写");
    ug_cmd("add edge p95 k_src 来源");
    ug_cmd("add edge k_hyp h1 取值");
    ug_cmd("add edge k_pos v95 取值");
    ug_cmd("add edge k_rw rw 取值");
    ug_cmd("add edge k_src src 取值");

    /* 验证：节点/边真的建出来了 */
    ok(ug_node("p95") != NULL, "补丁节点 p95 存在");
    ok(ug_node("h1") != NULL && ug_node("rw") != NULL, "假设/改写属性节点存在");
    ok(g_ugn >= 10, "节点数 >= 10");
    ok(g_ugen >= 9, "边数 >= 9");

    /* replay 检查：补丁节点的五类事实边都在 */
    int facts = 0;
    const char *kinds[] = {"类型", "假设", "位置", "改写", "来源"};
    for (int k = 0; k < 5; ++k) {
        for (int i = 0; i < g_ugen; ++i)
            if (strcmp(g_uge[i].from, "p95") == 0 && strcmp(g_uge[i].kind, kinds[k]) == 0) { facts++; break; }
    }
    ok(facts == 5, "补丁五类事实边齐全（类型/假设/位置/改写/来源）");

    /* audit：图一致 */
    ug_cmd("audit");
    int bad = 0;
    for (int i = 0; i < g_ugen; ++i)
        if (!ug_node(g_uge[i].from) || !ug_node(g_uge[i].to)) bad++;
    ok(bad == 0, "audit=pass 无悬空边");

    /* H2 算子补丁同样上图 */
    ug_cmd("clear");
    ug_cmd("add node p88 patch +->* cost=2");
    ug_cmd("add node k_hyp patch_hypothesis");
    ug_cmd("add node h2 H2_arith");
    ug_cmd("add edge p88 k_hyp 假设");
    ug_cmd("add edge k_hyp h2 取值");
    ok(ug_node("p88") != NULL, "H2 补丁节点存在");
    ok(g_ugen == 2, "H2 补丁两条边");
    ug_cmd("audit");

    printf("[v17patch] %d 过 / %d 红\n", pass, fail);
    return fail ? 1 : 0;
}
