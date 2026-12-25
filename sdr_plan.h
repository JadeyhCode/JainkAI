/* sdr_plan.h — v0.17pre M2：从在线动作观察自学模型 + 多步目标规划（无神经网络、无语言）。
 *
 * 状态：32 位二进制向量（位 i 即匿名状态变量 i）。
 * 动作：匿名整数 0..nact-1，纯符号。
 *
 * 在线模型学习（无训练/推理两阶段）：
 *  每次观察到 `(prev_state, act, next_state)` 即更新：
 *   - eff_set[a][b]：动作 a 执行后 b 位为 1 的次数（无条件统计）；
 *   - 前置条件检测：对前状态每个位 p，统计「当 p=1 时，动作 a 是否总是使目标位
 *     b 设为 1（或 0）」，若 `P(b=1 | p=1) >= 0.85` 且 `P(b=1 | p=0) < 0.3`，
 *     则位 p 是学习到的前置条件（req1）。类似地检测 `p=0` 为前置条件（req0）。
 *   该模型是非确定性/条件效应模型的最简表示：一个动作可有多条效果分支（由不同前置组合触发）。
 *
 * 为了支持通用的多步规划且不硬编码领域知识，采用「动作实例化效果表」：
 *   对每个动作 a 保存至多 PL_RULES 条条件效果规则（pre_mask/pre_val, add_mask/del_mask）。
 *   观察合并规则：若新转移匹配已有规则（pre_mask 兼容）则更新统计；否则归纳新条件。
 *   最简可靠表示：把前状态**整体相关位集合**不穷举，而用「与效果共同变化的前状态位」
 *   逐步求精条件。这里采用可证明正确的保守方式：记录动作在特定前状态下实际产生的
 *   确定性转移样本 + 从条件化关联归纳出的 add/del 规则。
 *
 * 规划：
 *   - PL_GREEDY：贪心基线（每步选使目标满足位增加最多的动作，找不到改善就停或随机步）；
 *   - PL_MODEL：前向模拟搜索（在内存临时副本 uint32_t 上运行模型 apply，不碰真实状态），
 *     支持启发式 A*（剩余未满足目标位为启发函数）与预算上限（最大展开节点数）。
 *     搜索只返回在**模型中模拟能达成全部目标**的计划；若模型未知（obs 不足），
 *     规划器明确返回 unknown。
 */
#ifndef AIP_SDR_PLAN_H
#define AIP_SDR_PLAN_H

#include <stdint.h>
#include <string.h>
#include <stdio.h>

#define PL_MAXBITS    32
#define PL_MAXACT     16
#define PL_MAXRULES   64          /* 每个动作的已学条件规则数 */
#define PL_MAXDEPTH   10
#define PL_MAXPLAN    10
#define PL_MAXNODES   8192        /* 搜索状态表容量 */
#define PL_DEFBUDGET  2000

typedef enum { PL_GREEDY = 0, PL_MODEL = 1 } PlMode;

/* 在线最小合取前提模型（纯位运算，无梯度）：
 * 对每个动作 act 保存已见过的效果规则列表。每条规则含前置条件掩码/取值与效果 add/del。
 * 学习一条新转移 (before -> after)：
 *   1. 若已有规则的 add/del 与本次相同且前置兼容，则尝试逐位放宽前置条件（最小化）：
 *      对规则前置中的每个候选位 p，若去掉 p 后该规则不会在「已知的相反效果样本」上误触发，
 *      则删去 p。这样无关位（如偶然缺失的背景）不会被锁进条件。
 *   2. 若新转移与已有匹配规则的 add/del 冲突，说明存在前置条件区分：
 *      为当前新转移生成一条「最小前置条件」规则——以「与所有相反规则保持不一致的最少位集合」
 *      作为前置掩码（具体实现：找出当前 before 与所有匹配该效果规则的 before 差异位，取能区分二者的最小位集）。
 *
 * 为简单且完全正确，采用标准「条件表 (CPT 式局部计数)」做预测：
 *  对每个动作 a 与每个效果位 b，统计在每个前状态位 p 取值 v 下 b 变为 1 或 0 的条件频率，
 *  构造「决定性前置位」：若 P(effect_b | p=v) >= 0.9 且样本 ≥4，记 p=v 为前置条件；
 *  对目标位 b 本身不约束 b 的前值（效果位可重复执行）。这样前置条件只含对效果有显著因果影响的位。 */
#define PL_MAXCONJ 32

typedef struct {
    uint32_t pre_mask, pre_val;
    uint32_t add, del;
    uint32_t count;
} PLConj;

#define PL_EXACT 2048
typedef struct {
    uint32_t before, after;
    uint16_t act;
    uint32_t hits;              /* 该 (act, before) 观察到的次数 */
} PLExact;

typedef struct {
    int nbits, nact;
    PLExact ex[PL_EXACT];
    int nex;
    PLConj rule[PL_MAXACT][PL_MAXCONJ];
    int nr[PL_MAXACT];
    uint32_t tot_obs[PL_MAXACT];
    int online_obs, nrules;
} PLMem;

static inline void plm_init(PLMem *m, int nbits, int nact) {
    memset(m, 0, sizeof *m);
    m->nbits = nbits > PL_MAXBITS ? PL_MAXBITS : (nbits > 0 ? nbits : 1);
    m->nact = nact > PL_MAXACT ? PL_MAXACT : (nact > 0 ? nact : 1);
}

static inline uint32_t plm_fullmask(const PLMem *m) {
    return m->nbits >= 32 ? 0xFFFFFFFFu : ((1u << m->nbits) - 1u);
}

static inline void plm_rebuild_act(PLMem *m, int a) {
    m->nr[a] = 0;
    for (int b = 0; b < m->nbits && m->nr[a] < PL_MAXCONJ; ++b) {
        for (int target_val = 1; target_val >= 0; --target_val) {
            uint32_t base_tot = 0, base_hit = 0;
            for (int i = 0; i < m->nex; ++i) {
                if (m->ex[i].act != a) continue;
                uint32_t bf = m->ex[i].before, af = m->ex[i].after, w = m->ex[i].hits;
                int relevant = target_val ? !((bf >> b) & 1) : ((bf >> b) & 1);
                if (!relevant) continue;
                base_tot += w;
                if ((int)((af >> b) & 1) == target_val) base_hit += w;
            }
            if (base_tot < 4) continue;
            if ((double)base_hit / base_tot >= 0.85) {
                PLConj *r = &m->rule[a][m->nr[a]++];
                r->pre_mask = 0; r->pre_val = 0;
                r->add = target_val ? (1u << b) : 0; r->del = target_val ? 0 : (1u << b); r->count = base_tot;
                continue;
            }
            for (int p = 0; p < m->nbits; ++p) {
                if (p == b) continue;
                int found = 0;
                for (int pv = 0; pv < 2; ++pv) {
                    uint32_t t = 0, h = 0, ti = 0, hi = 0;
                    for (int i = 0; i < m->nex; ++i) {
                        if (m->ex[i].act != a) continue;
                        uint32_t bf = m->ex[i].before, af = m->ex[i].after, w = m->ex[i].hits;
                        int relevant = target_val ? !((bf >> b) & 1) : ((bf >> b) & 1);
                        if (!relevant) continue;
                        uint32_t hit = ((int)((af >> b) & 1) == target_val) ? w : 0;
                        if ((int)((bf >> p) & 1) == pv) { t += w; h += hit; }
                        else { ti += w; hi += hit; }
                    }
                    if (t >= 4 && ti >= 4 && (double)h / t >= 0.85 && (double)hi / ti <= 0.30) {
                        PLConj *r = &m->rule[a][m->nr[a]++];
                        r->pre_mask = (1u << p); r->pre_val = pv ? (1u << p) : 0;
                        r->add = target_val ? (1u << b) : 0; r->del = target_val ? 0 : (1u << b); r->count = t;
                        found = 1;
                        break;
                    }
                }
                if (found) break;
            }
            /* 双前置合取 */
            for (int p1 = 0; p1 < m->nbits && m->nr[a] < PL_MAXCONJ; ++p1) {
                if (p1 == b) continue;
                int found2 = 0;
                for (int p2 = p1 + 1; p2 < m->nbits; ++p2) {
                    if (p2 == b) continue;
                    for (int v1 = 0; v1 < 2 && !found2; ++v1) for (int v2 = 0; v2 < 2; ++v2) {
                        uint32_t t = 0, h = 0, ti = 0, hi = 0;
                        for (int i = 0; i < m->nex; ++i) {
                            if (m->ex[i].act != a) continue;
                            uint32_t bf = m->ex[i].before, af = m->ex[i].after, w = m->ex[i].hits;
                            int relevant = target_val ? !((bf >> b) & 1) : ((bf >> b) & 1);
                            if (!relevant) continue;
                            uint32_t hit = ((int)((af >> b) & 1) == target_val) ? w : 0;
                            int match = ((int)((bf >> p1) & 1) == v1) && ((int)((bf >> p2) & 1) == v2);
                            if (match) { t += w; h += hit; } else { ti += w; hi += hit; }
                        }
                        if (t >= 4 && ti >= 4 && (double)h / t >= 0.85 && (double)hi / ti <= 0.30) {
                            PLConj *r = &m->rule[a][m->nr[a]++];
                            r->pre_mask = (1u << p1) | (1u << p2);
                            r->pre_val = (v1 ? (1u << p1) : 0) | (v2 ? (1u << p2) : 0);
                            r->add = target_val ? (1u << b) : 0; r->del = target_val ? 0 : (1u << b); r->count = t;
                            found2 = 1;
                            break;
                        }
                    }
                    if (found2) break;
                }
                if (found2) break;
            }
        }
    }
}

static inline void plm_observe(PLMem *m, uint32_t before, int act, uint32_t after) {
    if (!m || act < 0 || act >= m->nact) return;
    before &= plm_fullmask(m); after &= plm_fullmask(m);
    m->online_obs++;
    m->tot_obs[act]++;
    /* 同一 (act, before) 若新观察到不同的 after，用最新真实观察覆盖（环境漂移自适应） */
    int found_ex = 0;
    for (int i = 0; i < m->nex; ++i) {
        if (m->ex[i].act == act && m->ex[i].before == before) {
            if (m->ex[i].hits < 100000u) m->ex[i].hits++;
            m->ex[i].after = after;
            found_ex = 1;
            break;
        }
    }
    if (!found_ex && m->nex < PL_EXACT) {
        m->ex[m->nex].before = before; m->ex[m->nex].after = after;
        m->ex[m->nex].act = (uint16_t)act; m->ex[m->nex].hits = 1; m->nex++;
    }
    plm_rebuild_act(m, act);
    int tot_r = 0; for (int a = 0; a < m->nact; ++a) tot_r += m->nr[a];
    m->nrules = tot_r;
}

/* 合并所有匹配的前置规则得到预测状态（只改变被预测到的位，其余保持不变） */
static inline int plm_predict(const PLMem *m, uint32_t s, int act, uint32_t *next, int *dist_out) {
    s &= plm_fullmask(m);
    if (dist_out) *dist_out = 0;
    if (act < 0 || act >= m->nact) { *next = s; return 0; }
    /* 1) 精确见过的 (act, before) 直接返回真实观测结果（包括无变化！） */
    for (int i = 0; i < m->nex; ++i)
        if (m->ex[i].act == act && m->ex[i].before == s) {
            *next = m->ex[i].after;
            return 1;
        }
    /* 2) 未见过的前状态：用归纳的条件合取规则泛化，无规则触发时保持原状（nx=s，不猜新效果） */
    uint32_t out = s;
    int fired = 0;
    for (int i = 0; i < m->nr[act]; ++i) {
        const PLConj *r = &m->rule[act][i];
        if ((s & r->pre_mask) != (r->pre_val & r->pre_mask)) continue;
        /* 无前置的条件规则只是兜底：若存在同效果的带前置规则且当前前置未满足，不应用 */
        if (r->pre_mask == 0) {
            int better = 0;
            for (int j = 0; j < m->nr[act]; ++j) {
                if (i == j) continue;
                const PLConj *r2 = &m->rule[act][j];
                if ((r2->add & r->add) || (r2->del & r->del)) {
                    /* 若该同效果前置规则在当前状态不满足，说明无前置规则概括过度，跳过 */
                    if ((s & r2->pre_mask) != (r2->pre_val & r2->pre_mask)) better = 1;
                }
            }
            if (better) continue;
        }
        out = (out | r->add) & ~r->del;
        fired = 1;
    }
    *next = out & plm_fullmask(m);
    return fired;
}

typedef struct {
    PlMode mode;
    int found;
    int nact;                   /* 计划动作序列长度 */
    int plan[PL_MAXPLAN];
    uint32_t goal_mask, goal_val;
    uint32_t keep_mask, keep_val;
    int expanded, simulated;    /* 诊断：展开状态数与模拟次数 */
    uint32_t end_state;
} PLResult;

/* 目标匹配：goal_mask 内位等于 goal_val，且 keep_mask 内位等于 keep_val */
static inline int pl_goal_met(uint32_t s, uint32_t gm, uint32_t gv, uint32_t km, uint32_t kv) {
    return ((s & gm) == (gv & gm)) && ((s & km) == (kv & km));
}

static inline int pl_heur(uint32_t s, uint32_t gm, uint32_t gv) {
    return __builtin_popcount((s ^ gv) & gm);
}

/* 贪心基线：每步只选使目标位满足数增加最多的动作（不考虑副作用、不向后看）。 */
static inline PLResult pl_run_greedy(const PLMem *m, uint32_t start,
                                     uint32_t gm, uint32_t gv, uint32_t km, uint32_t kv,
                                     int max_steps) {
    PLResult r; memset(&r, 0, sizeof r);
    r.mode = PL_GREEDY; r.goal_mask = gm; r.goal_val = gv; r.keep_mask = km; r.keep_val = kv;
    uint32_t cur = start;
    for (int step = 0; step < max_steps; ++step) {
        if (pl_goal_met(cur, gm, gv, km, kv)) { r.found = 1; r.end_state = cur; break; }
        int best_a = -1, best_gain = 0;
        for (int a = 0; a < m->nact; ++a) {
            uint32_t nx; int d;
            plm_predict(m, cur, a, &nx, &d);
            r.simulated++;
            int gain = pl_heur(cur, gm, gv) - pl_heur(nx, gm, gv);
            if (gain > best_gain) { best_gain = gain; best_a = a; }
        }
        if (best_a < 0) break;
        uint32_t nx; int d;
        plm_predict(m, cur, best_a, &nx, &d);
        cur = nx;
        if (r.nact < PL_MAXPLAN) r.plan[r.nact++] = best_a;
    }
    if (pl_goal_met(cur, gm, gv, km, kv)) { r.found = 1; r.end_state = cur; }
    return r;
}

/* 模型多步规划：在临时状态内存空间做 A* 搜索（启发=未满足目标位数），
 * 搜索图完全在栈/局部缓冲上进行，不修改任何外部世界状态。
 * 状态节点只保留 PL_MAXNODES 个不同 uint32_t 状态。 */
typedef struct { uint32_t s; int g, parent, act; } PLNode;

static inline PLResult pl_run_model(const PLMem *m, uint32_t start,
                                    uint32_t gm, uint32_t gv, uint32_t km, uint32_t kv,
                                    int maxdepth, int budget) {
    PLResult r; memset(&r, 0, sizeof r);
    r.mode = PL_MODEL; r.goal_mask = gm; r.goal_val = gv; r.keep_mask = km; r.keep_val = kv;
    if (m->online_obs == 0) return r;
    /* 按层 BFS（步数递增），按 g+h 在当层及下层优先级排开，保证找到最短可达计划。
     * 用 small state table 存已访问最佳 g。 */
    static PLNode nodes[PL_MAXNODES];
    int nn = 1;
    nodes[0] = (PLNode){ start, 0, -1, -1 };
    unsigned char closed[PL_MAXNODES]; memset(closed, 0, sizeof closed);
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
            for (int i = n - 1; i >= 0; --i) r.plan[r.nact++] = seq[i];
            r.found = 1; r.end_state = cur;
            return r;
        }
        if (nodes[best].g >= maxdepth) continue;
        for (int a = 0; a < m->nact; ++a) {
            if (r.simulated >= budget) return r;
            uint32_t nx; int dist = 0;
            int known = plm_predict(m, cur, a, &nx, &dist);
            r.simulated++;
            (void)dist;
                    if (!known && nx == cur) { /* 无变化操作允许进入搜索（BFS 按状态去重） */ }
            int dup = 0;
            for (int i = 0; i < nn; ++i) {
                if (nodes[i].s == nx) { dup = 1; break; }
            }
            if (!dup && nn < PL_MAXNODES) {
                nodes[nn] = (PLNode){ nx, nodes[best].g + 1, best, a };
                nn++;
            }
        }
    }
    return r;
}

/* 在真实模拟世界上执行计划：由外部回调执行一个动作并返回新状态 */
typedef uint32_t (*pl_exec_fn)(void *env, int act);

static inline int pl_execute_plan(void *env, pl_exec_fn exec, PLResult *r) {
    if (!exec || !r) return 0;
    for (int i = 0; i < r->nact; ++i) exec(env, r->plan[i]);
    return r->nact;
}

#endif /* AIP_SDR_PLAN_H */
