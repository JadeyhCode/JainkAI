/* v0.17pre：SDR 概念体系写入图（可选桥接）的验证。 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../agent.h"
#include "../sdr_graph.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

int main(void) {
    sdr_ctx_ready();
    Sdr x, y; sdr_encode("cat", &x); sdr_encode("animal", &y);
    am_learn(&g_sdr.mem, &x, &y);
    cn_observe(&g_sdr.cs, &y);
    cn_observe(&g_sdr.cs, &x);
    check(cn_live(&g_sdr.cs) >= 1, "概念已登记");
    sdr_graph_sync();
    int nodes = 0;
    for (int i = 0; i < g_ugn; ++i)
        if (!strcmp(g_ug[i].kind, "sdr_concept")) nodes++;
    check(nodes >= 1, "概念节点写入图");
    UGNode *n = ug_node("sdrc_0");
    check(n && !strcmp(n->kind, "sdr_concept"), "节点 id 稳定");
    printf("sdr_graph: nodes=%d %s\n", nodes, fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
