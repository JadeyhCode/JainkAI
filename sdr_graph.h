/* sdr_graph.h — v0.17pre：把 SDR 概念体系写入 typed graph（可选桥接）。
 * 学习主体仍是 sdr.h/am.h/concepts.h；图只是外部记录，便于查询与审计，
 * 不参与学习。必须在 ugraph.h 之后包含。 */
#ifndef AIP_SDR_GRAPH_H
#define AIP_SDR_GRAPH_H

#include "sdr_cmd.h"
#include "ugraph.h"

/* 写一个概念节点：id=sdrc_<i>，kind=sdr_concept，attr 存 nf/uses/时钟。 */
static inline void sdr_graph_sync(void) {
    sdr_ctx_ready();
    if (!g_sdr.ready) return;
    for (int i = 0; i < CN_MAX; ++i) {
        if (!g_sdr.cs.c[i].alive) continue;
        char id[32], label[48], attr[64];
        snprintf(id, sizeof id, "sdrc_%d", i);
        snprintf(label, sizeof label, "%s", g_sdr.cs.c[i].name);
        snprintf(attr, sizeof attr, "uses=%u last=%llu", g_sdr.cs.c[i].uses,
                 (unsigned long long)g_sdr.cs.c[i].last);
        ug_add_node(id, "sdr_concept", label);
        UGNode *n = ug_node(id);
        if (n) snprintf(n->attr, sizeof n->attr, "%.63s", attr);
    }
}

#endif
