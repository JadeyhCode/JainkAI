/* sdr_macro.h — v0.17pre M3：宏概念（打包的多步原子动作序列）进入规划层。
 *
 * 一个宏概念 = 一串原子动作序列 `steps[0..n-1]`，无语言名字（ID 即名称）。
 * 它不是新逻辑，而是**规划的压缩层**：在宏观搜索中一步就等于执行完整个宏序列。
 * 性质：只要底层动作模型 `PLMem` 不变，宏概念展开结果严格等于逐步执行原子动作，
 * 因此永远不会因为压缩而产生底层模型不支持的效果（可展开、可验证）。
 * 学习宏概念：规划器自己找到的「干净、无 keep 破坏」的长路径自动被提议为宏概念候选；
 * 若某宏概念在后续执行中频繁出现偏差（底层状态不匹配预测），停用该宏概念。
 */
#ifndef AIP_SDR_MACRO_H
#define AIP_SDR_MACRO_H

#include "sdr_plan.h"

#define MC_MAXMACRO   32
#define MC_STEPS      8

typedef struct {
    int steps[MC_STEPS];
    int n;
    uint32_t uses, fails;
    uint8_t active;
} MacroConcept;

typedef struct {
    MacroConcept m[MC_MAXMACRO];
    int nm;
} MacroStore;

static inline void mc_init(MacroStore *s) { memset(s, 0, sizeof *s); }

/* 提议一个宏概念：长度 ≥2 且不与已有宏完全相同 */
static inline int mc_propose(MacroStore *s, const int *steps, int n) {
    if (!s || n < 2 || n > MC_STEPS || s->nm >= MC_MAXMACRO) return -1;
    for (int i = 0; i < s->nm; ++i) {
        if (s->m[i].n == n && !memcmp(s->m[i].steps, steps, (size_t)n * sizeof(int)))
            return i;   /* 已存在，不重复建 */
    }
    int id = s->nm++;
    memset(&s->m[id], 0, sizeof(MacroConcept));
    for (int i = 0; i < n; ++i) s->m[id].steps[i] = steps[i];
    s->m[id].n = n;
    s->m[id].active = 1;
    return id;
}

/* 在模型中模拟宏概念：逐步应用底层动作模型，返回是否所有步都有已知模型支持 */
static inline int mc_simulate(const MacroStore *s, int mid, const PLMem *m,
                              uint32_t cur, uint32_t *out) {
    if (!s || mid < 0 || mid >= s->nm || !s->m[mid].active) return 0;
    const MacroConcept *mc = &s->m[mid];
    uint32_t st = cur;
    for (int i = 0; i < mc->n; ++i) {
        uint32_t nx;
        if (!plm_predict(m, st, mc->steps[i], &nx, NULL)) return 0;
        if (nx == st) return 0;   /* 无进展（如前置不满足）则该宏在该状态不适用 */
        st = nx;
    }
    *out = st;
    return 1;
}

/* 带宏概念层的规划：在「原子动作 + 活跃宏概念」的混合动作空间做层序 BFS。
 * 找到路径后，输出展开后的**纯原子动作计划**，保证外部执行接口完全不变。 */
static inline PLResult mc_plan(const MacroStore *s, const PLMem *m, uint32_t start,
                               uint32_t gm, uint32_t gv, uint32_t km, uint32_t kv,
                               int maxdepth, int budget, int use_macros) {
    PLResult r; memset(&r, 0, sizeof r);
    r.mode = PL_MODEL; r.goal_mask = gm; r.goal_val = gv; r.keep_mask = km; r.keep_val = kv;
    if (m->online_obs == 0) return r;
    static PLNode nodes[PL_MAXNODES];
    int nn = 1;
    nodes[0] = (PLNode){ start, 0, -1, -1 };
    unsigned char closed[PL_MAXNODES]; memset(closed, 0, sizeof closed);
    int nmac = (use_macros && s) ? s->nm : 0;
    int total_ops = m->nact + nmac;
    while (nn > 0) {
        int best = -1, best_g = 0x7fffffff, best_h = 0x7fffffff;
        for (int i = 0; i < nn; ++i) {
            if (closed[i]) continue;
            int g = nodes[i].g, h = pl_heur(nodes[i].s, gm, gv);
            if (g < best_g || (g == best_g && h < best_h)) { best_g = g; best_h = h; best = i; }
        }
        if (best < 0) break;
        closed[best] = 1;
        r.expanded++;
        uint32_t cur = nodes[best].s;
        if (pl_goal_met(cur, gm, gv, km, kv)) {
            int seq[PL_MAXPLAN], n = 0, p = best;
            while (p > 0 && n < PL_MAXPLAN) { seq[n++] = nodes[p].act; p = nodes[p].parent; }
            r.found = 1; r.end_state = cur;
            /* 逆序回填并展开宏概念为原子动作序列 */
            int order[PL_MAXPLAN];
            for (int i = 0; i < n; ++i) order[i] = seq[n - 1 - i];
            for (int i = 0; i < n; ++i) {
                int op = order[i];
                if (op < m->nact) {
                    if (r.nact < PL_MAXPLAN) r.plan[r.nact++] = op;
                } else if (s) {
                    const MacroConcept *mc = &s->m[op - m->nact];
                    for (int k = 0; k < mc->n && r.nact < PL_MAXPLAN; ++k)
                        r.plan[r.nact++] = mc->steps[k];
                }
            }
            return r;
        }
        if (nodes[best].g >= maxdepth) continue;
        for (int op = 0; op < total_ops; ++op) {
            if (r.simulated >= budget) return r;
            uint32_t nx;
            int ok = 0;
            if (op < m->nact) {
                ok = plm_predict(m, cur, op, &nx, NULL);
                if (nx == cur) ok = 0;   /* 搜索中只展开产生状态转移的操作 */
            } else {
                ok = mc_simulate(s, op - m->nact, m, cur, &nx);
            }
            r.simulated++;
            if (!ok) continue;
            int dup = 0;
            for (int i = 0; i < nn; ++i) if (nodes[i].s == nx) { dup = 1; break; }
            if (!dup && nn < PL_MAXNODES) {
                nodes[nn] = (PLNode){ nx, nodes[best].g + 1, best, op };
                nn++;
            }
        }
    }
    return r;
}

#endif /* AIP_SDR_MACRO_H */
