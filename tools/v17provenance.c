/* tools/v17provenance.c — v0.16c（原 v0.17m：答案）→来源图证明链（C 级）
 *
 * 局限总表写"端到端来源图没有接到最终回答"。本工具补上这一环：
 * 对 ::gunify proof 生成的证明图，从空子句（结论/矛盾）出发，沿 derived_from
 * 反向遍历，输出到达的所有 input=1 事实（支持该结论的最小来源集合）。
 *
 * 不修改 ugraph.h / main.c（封存命令表不动）；直接读 ugraph.h 的 g_ug/g_uge 静态表。
 * 用法：gcc -std=c11 -O2 -Wall -Wextra -Werror -o build_v17prov tools/v17provenance.c -lm && ./build_v17prov
 */
#include "../agent.h"
#include <stdio.h>
#include <string.h>

#define VISIT_MAX 128

static int visit[VISIT_MAX];
static int nvisit = 0;

/* 从节点 id 出发，沿 derived_from 递归收集 input=1 的事实 */
static void trace(const char *id, int depth) {
    if (depth > 16 || nvisit >= VISIT_MAX) return;
    for (int i = 0; i < nvisit; ++i) if (visit[i] >= 0 && strcmp(g_ug[visit[i]].id, id) == 0) return;
    UGNode *n = ug_node(id);
    if (!n) return;
    visit[nvisit++] = (int)(n - g_ug);   /* 用索引记已访问 */
    if (strstr(n->attr, "input=1")) {
        printf("  [FACT] %s : %s\n", n->id, n->label);
        return;
    }
    for (int i = 0; i < g_ugen; ++i) {
        if (strcmp(g_uge[i].from, id) == 0 && strcmp(g_uge[i].kind, "derived_from") == 0)
            trace(g_uge[i].to, depth + 1);
    }
}

int main(void) {
    printf("== v0.16c（原 v0.17m） 答案→来源图证明链（C 级）==\n");
    ug_cmd("clear");
    ug_cmd("proof prove Q(a) | P(a) ; ~P(?x) v Q(?x)");

    /* 找空子句（结论节点） */
    const char *concl = NULL;
    for (int i = 0; i < g_ugn; ++i)
        if (strcmp(g_ug[i].kind, "empty_clause") == 0) { concl = g_ug[i].id; break; }
    if (!concl) { printf("[v17prov] 没有结论节点\n"); return 1; }
    printf("[v17prov] 结论=%s\n", concl);

    nvisit = 0;
    for (int i = 0; i < VISIT_MAX; ++i) visit[i] = -1;
    trace(concl, 0);

    /* 收集到的事实数 */
    int facts = 0;
    for (int i = 0; i < nvisit; ++i) {
        UGNode *n = &g_ug[visit[i]];
        if (strstr(n->attr, "input=1")) facts++;
    }
    printf("[v17prov] 访问节点=%d 支持事实=%d\n", nvisit, facts);

    /* 验证：事实数应等于图中 input=1 子句数（本例 3 个输入子句） */
    int all_inputs = 0;
    for (int i = 0; i < g_ugn; ++i)
        if (strcmp(g_ug[i].kind, "clause") == 0 && strstr(g_ug[i].attr, "input=1")) all_inputs++;
    printf("[v17prov] 图中输入子句=%d\n", all_inputs);
    return (facts >= 1 && facts == all_inputs) ? 0 : 1;
}
