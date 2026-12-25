/* sdr_macro2.h — v0.17pre 宏概念自动归纳与效用淘汰（无神经网络、无梯度、无语言）。
 *
 * 与 sdr_macro.h 的区别（后者依赖外部调用方手动提议序列、无淘汰）：
 *   1. 自动归纳：从 Agent 的探索轨迹与规划轨迹中统计「连续动作子序列」的出现频率，
 *      对满足最短长度（>=3）且高频出现的子序列自动建宏候选（不依赖人工或外部指定序列）。
 *   2. 效用评估与淘汰：每个宏维护：
 *        uses    — 宏观规划中被选用并成功展开的次数；
 *        fails   — 尝试模拟时因前置不满足或展开后无进展而失败/被放弃的次数；
 *        gain    — 累计节省的原子搜索深度（每次用于规划成功时 += 宏内原子步数 - 1）。
 *      效用 U = w1 * 归一化复用收益 + w2 * gain − w3 * fails 惩罚。
 *      低于淘汰阈值或超过容量上限时淘汰最不利宏（停用定义、释放活跃位置）。
 *   3. 展开计划长度上限放宽到 64 个原子动作，支持深目标（>10 原子步）场景。
 * 正确性保证：宏的模拟严格调用底层动作模型 PLMem 逐条预测，任何一步模型预测无进展或未知
 * 则该宏在当前状态下不可用；输出的计划永远是纯原子动作序列，可在真实世界逐步验证。
 */
#ifndef AIP_SDR_MACRO2_H
#define AIP_SDR_MACRO2_H

#include "sdr_plan.h"

#define M2_MAXMACRO   48
#define M2_MAXLEN     8
#define M2_PLANMAX    64
#define M2_MINLEN     3

typedef struct {
    int seq[M2_MAXLEN];
    int len;
    uint32_t freq;              /* 从历史轨迹中观察到的频次 */
    uint32_t uses;              /* 在宏观规划中被成功展开的次数 */
    uint32_t fails;             /* 模拟中失败/无进展次数 */
    uint32_t gain;              /* 累计节省的原子层搜索深度 */
    int active;
    uint32_t gen;
} Macro2;

typedef struct {
    Macro2 m[M2_MAXMACRO];
    int nm;
    int min_len;                /* 自动抽取最短长度 */
    uint32_t min_freq;          /* 自动抽取最低出现频次 */
    int pruned_total;           /* 累计被淘汰宏数 */
    uint32_t generation;        /* 槽位写入代次：防止同一轮内覆盖新槽 */
} Macro2Store;

static inline void m2_init(Macro2Store *s, int min_len, uint32_t min_freq) {
    memset(s, 0, sizeof *s);
    s->min_len = min_len > 0 ? min_len : M2_MINLEN;
    s->min_freq = min_freq;
}

/* 从一段动作轨迹 `(seq, n)` 自动统计 n-gram 子序列频次并提议新宏。
 * 返回新创建/更新的宏数（不重复创建完全相同的序列）。 */
static inline int m2_learn_traj(Macro2Store *s, const int *seq, int n) {
    if (!s || !seq || n < s->min_len) return 0;
    int added = 0;
    uint32_t cur_gen = ++s->generation;
    /* 滑窗统计长度在 [min_len, min(M2_MAXLEN, n)] 的子序列 */
    for (int len = s->min_len; len <= n && len <= M2_MAXLEN; ++len) {
        for (int i = 0; i + len <= n; ++i) {
            int found = -1;
            for (int k = 0; k < s->nm; ++k)
                if (s->m[k].len == len && !memcmp(s->m[k].seq, seq + i, (size_t)len * sizeof(int))) {
                    found = k; break;
                }
            if (found >= 0) {
                s->m[found].freq++;
                if (!s->m[found].active && s->m[found].freq >= s->min_freq) s->m[found].active = 1;
            } else {
                int slot = -1;
                for (int k = 0; k < s->nm; ++k)
                    if (!s->m[k].active && s->m[k].gen != cur_gen) { slot = k; break; }
                if (slot >= 0) {
                    int k = slot;
                    memset(&s->m[k], 0, sizeof(Macro2));
                    memcpy(s->m[k].seq, seq + i, (size_t)len * sizeof(int));
                    s->m[k].len = len; s->m[k].freq = 1;
                    s->m[k].gen = cur_gen;
                    s->m[k].active = 0;   /* 新序列要第二次被观察到 freq>=min_freq 才激活 */
                    added++;
                } else if (s->nm < M2_MAXMACRO) {
                    int k = s->nm++;
                    memset(&s->m[k], 0, sizeof(Macro2));
                    memcpy(s->m[k].seq, seq + i, (size_t)len * sizeof(int));
                    s->m[k].len = len; s->m[k].freq = 1;
                    s->m[k].gen = cur_gen;
                    s->m[k].active = (s->m[k].freq >= s->min_freq);
                    added++;
                }
            }
        }
    }
    return added;
}

/* 宏效用：综合节省深度、使用频次、失败惩罚 */
static inline double m2_utility(const Macro2 *m) {
    if (!m || m->len < 2) return -100.0;
    double u = 0.5 * (double)m->gain + 0.2 * (double)m->freq
             + 0.3 * (double)(m->uses * (uint32_t)m->len)
             - 1.5 * (double)m->fails;
    return u;
}

/* 效用淘汰：停用效用低于阈值或负效用（fails > uses）的宏，释放为可复用槽位 */
static inline int m2_prune(Macro2Store *s, double min_utility) {
    if (!s) return 0;
    int pruned = 0;
    for (int i = 0; i < s->nm; ) {
        if (s->m[i].active && (m2_utility(&s->m[i]) < min_utility ||
                               (s->m[i].fails > s->m[i].uses && s->m[i].uses > 0))) {
            s->m[i].active = 0;   /* 标记停用，下一次 learn 同序列可重新激活 */
            s->pruned_total++;
            pruned++;
        }
        i++;
    }
    return pruned;
}

/* 宏模拟：严格调用底层动作模型 PLMem 逐条推进；任一步无进展或模型不支持则失败并计一次 fails。 */
static inline int m2_sim(const Macro2 *mc, const PLMem *m, uint32_t cur, uint32_t *out) {
    uint32_t st = cur;
    for (int i = 0; i < mc->len; ++i) {
        uint32_t nx;
        if (!plm_predict(m, st, mc->seq[i], &nx, NULL) || nx == st) return 0;
        st = nx;
    }
    *out = st;
    return 1;
}

typedef struct {
    int found;
    int nact;
    int plan[M2_PLANMAX];
    int expanded, simulated, macros_used;
} Macro2Result;

/* 自动宏层规划：动作空间 = 原子动作 + 所有活跃宏概念。
 * 搜索在宏观步数（max_macro_depth）上推进，但输出展开后的纯原子动作序列。 */
static inline Macro2Result m2_plan(const Macro2Store *s, const PLMem *m, uint32_t start,
                                   uint32_t gm, uint32_t gv, uint32_t km, uint32_t kv,
                                   int max_macro_depth, int budget, int use_macros) {
    Macro2Result r; memset(&r, 0, sizeof r);
    if (m->online_obs == 0) return r;
    /* 节点里额外存父指针用于回溯宏索引序列，展开在找到目标时进行 */
    static PLNode nodes[PL_MAXNODES];
    static int nused[PL_MAXNODES];
    int nn = 1;
    nodes[0] = (PLNode){ start, 0, -1, -1 }; nused[0] = 0;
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
            /* 回溯操作序列再展开 */
            int ops[PL_MAXPLAN], nops = 0, p = best;
            while (p > 0 && nops < PL_MAXPLAN) { ops[nops++] = nodes[p].act; p = nodes[p].parent; }
            r.found = 1;
            for (int i = nops - 1; i >= 0; --i) {
                int op = ops[i];
                if (op < m->nact) {
                    if (r.nact < M2_PLANMAX) r.plan[r.nact++] = op;
                } else if (s) {
                    Macro2 *mc = (Macro2 *)&s->m[op - m->nact];
                    for (int k = 0; k < mc->len && r.nact < M2_PLANMAX; ++k)
                        r.plan[r.nact++] = mc->seq[k];
                    r.macros_used++;
                    mc->uses++;
                    mc->gain += (uint32_t)(mc->len > 1 ? mc->len - 1 : 0);
                }
            }
            return r;
        }
        if (nodes[best].g >= max_macro_depth) continue;
        for (int op = 0; op < total_ops; ++op) {
            if (r.simulated >= budget) return r;
            uint32_t nx;
            int ok = 0;
            if (op < m->nact) {
                ok = plm_predict(m, cur, op, &nx, NULL);
                if (nx == cur) ok = 0;
            } else {
                const Macro2 *mc = &s->m[op - m->nact];
                if (!mc->active) continue;
                ok = m2_sim(mc, m, cur, &nx);
                /* 统计宏模拟失败次数（仅作局部统计更新，s 内部计数通过指针安全更新） */
                if (!ok && s) ((Macro2 *)mc)->fails++;
            }
            r.simulated++;
            if (!ok) continue;
            int dup = 0;
            for (int i = 0; i < nn; ++i) if (nodes[i].s == nx) { dup = 1; break; }
            if (!dup && nn < PL_MAXNODES) {
                nodes[nn] = (PLNode){ nx, nodes[best].g + 1, best, op };
                nused[nn] = nodes[best].g; (void)nused[nn];
                nn++;
            }
        }
    }
    return r;
}

#endif /* AIP_SDR_MACRO2_H */
