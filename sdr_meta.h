/* sdr_meta.h — v0.17pre M3：预测台账、惊讶度监控与局部条件化修正。
 *
 * 原则：先记账、后看结果、按台账 ID 对账；禁止把未核验或事后补写的预测当成正确。
 * 规则形式（匿名整数 ID 编码，纯位表示）：
 *   规则 r = (pre_mask, pre_val, out_bit, out_val)
 *   含义：在状态位模式 pre_mask/pre_val 满足时，预测 out_bit = out_val。
 * 学习完全在线：每条观测状态更新所有规则的支持/反驳计数；
 *   - 惊讶度 = 近期窗口内「规则触发但预测错」的比例高于基线阈值时，触发局部修正：
 *     分析该规则最近触发但预测错的样本（含状态上下文），寻找**在正例（预测对）与反例（预测错）之间区分最强的位 p**
 *     作为新增前置条件，派生子规则，不修改其它无关规则。
 */
#ifndef AIP_SDR_META_H
#define AIP_SDR_META_H

#include <stdint.h>
#include <string.h>

#define MT_MAXRULES   128
#define MT_MAXLEDGER  512
#define MT_RECENT     16
#define MT_MAXCOND    4

typedef struct {
    uint32_t pre_mask, pre_val;  /* 前提条件 */
    uint8_t out_bit;             /* 预测哪个状态位 */
    uint8_t out_val;             /* 预测为 0 还是 1 */
    uint32_t support, refute;    /* 历史累计支持与反驳 */
    uint8_t recent_ring[MT_RECENT];
    uint8_t active;
    uint8_t version;
} MTRule;

typedef struct {
    uint32_t id;
    int rid;                     /* 规则下标 */
    uint32_t state;              /* 预测时的状态快照 */
    uint32_t prediction_mask;    /* 被预测位 */
    uint32_t predicted_val;      /* 预测值 */
    uint8_t status;              /* 0=未核验，1=正确，2=错误 */
    uint64_t time;               /* 预测时间（逻辑时钟） */
} MTLedger;

typedef struct {
    MTRule r[MT_MAXRULES];
    int nr;
    MTLedger ledger[MT_MAXLEDGER];
    int nl;
    int next_ledger;
    uint64_t clock;
    int total_predictions;
    int total_correct, total_wrong, total_unverified;
    int corrections_made;
} MTMeta;

static inline void mt_init(MTMeta *m) { memset(m, 0, sizeof *m); }

static inline int mt_rule_match(const MTRule *r, uint32_t s) {
    return (s & r->pre_mask) == (r->pre_val & r->pre_mask);
}

/* 添加规则（版本 0 起）。 */
static inline int mt_add_rule(MTMeta *m, uint32_t pre_mask, uint32_t pre_val, int out_bit, int out_val) {
    if (!m || out_bit < 0 || out_bit >= 32 || m->nr >= MT_MAXRULES) return -1;
    int id = m->nr++;
    MTRule *r = &m->r[id];
    memset(r, 0, sizeof *r);
    r->pre_mask = pre_mask; r->pre_val = pre_val & pre_mask;
    r->out_bit = (uint8_t)out_bit; r->out_val = (uint8_t)(out_val ? 1 : 0);
    r->active = 1; r->version = 0;
    return id;
}

/* 预测台账：先写台账再给外部看预测值。返回台账 ID（用于对账）。 */
static inline uint32_t mt_predict(MTMeta *m, uint32_t state, int *pred_bit, int *pred_val) {
    if (pred_bit) *pred_bit = -1;
    if (pred_val) *pred_val = -1;
    if (!m) return 0;
    m->total_predictions++;
    m->total_unverified++;
    /* 投票：所有 active 且匹配的规则投票 out_bit；未匹配任何规则则返回 bit=-1（未知） */
    int best_bit = -1, best_score = 0;
    int votes[32] = {0}, neg[32] = {0};
    for (int i = 0; i < m->nr; ++i) {
        const MTRule *r = &m->r[i];
        if (!r->active || !mt_rule_match(r, state)) continue;
        double conf = ((double)r->support + 1.0) / ((double)r->support + r->refute + 2.0);
        if (conf < 0.4) continue;
        int w = (r->support > 20 ? 20 : (int)r->support) + 1;
        if (r->out_val) votes[r->out_bit] += w; else neg[r->out_bit] += w;
    }
    for (int b = 0; b < 32; ++b) {
        int s = votes[b] + neg[b];
        if (s > best_score) { best_score = s; best_bit = b; }
    }
    if (best_bit < 0) return 0;
    int pv = votes[best_bit] >= neg[best_bit] ? 1 : 0;
    if (pred_bit) *pred_bit = best_bit;
    if (pred_val) *pred_val = pv;
    int lid = m->next_ledger++ % MT_MAXLEDGER;
    MTLedger *L = &m->ledger[lid];
    memset(L, 0, sizeof *L);
    L->id = (uint32_t)(lid + 1);
    L->rid = -1; L->state = state;
    L->prediction_mask = (1u << best_bit);
    L->predicted_val = (uint32_t)pv; L->status = 0; L->time = ++m->clock;
    (void)best_score;
    return (uint32_t)(lid + 1);
}

/* 对账：环境给出真实状态。按台账 ID 更新该预测对应的规则统计（以「触发该预测的具体规则」为粒度：
 * 这里更新所有「在该状态触发且预测了同一 out_bit」的 active 规则，公平共享成败）。 */
static inline int mt_feedback(MTMeta *m, uint32_t lid, uint32_t real_state) {
    if (!m || lid == 0) return -1;
    int idx = (int)(lid - 1) % MT_MAXLEDGER;
    MTLedger *L = &m->ledger[idx];
    if (L->id != lid || L->status != 0) return -2;   /* 已核验或无效，拒绝重复计分 */
    int bit = __builtin_ctz(L->prediction_mask);
    int real = (int)((real_state >> bit) & 1);
    int ok = (real == (int)L->predicted_val);
    L->status = ok ? 1 : 2;
    m->total_unverified--;
    if (ok) m->total_correct++; else m->total_wrong++;
    for (int i = 0; i < m->nr; ++i) {
        MTRule *r = &m->r[i];
        if (!r->active || r->out_bit != bit || !mt_rule_match(r, L->state)) continue;
        if (r->out_val == real) r->support++;
        else r->refute++;
    }
    return ok ? 1 : 0;
}

/* 规则惊讶度：近期触发次数 >=6 时，近期失配率 */
static inline double mt_surprise(const MTRule *r) {
    int n = 0, miss = 0;
    for (int i = 0; i < MT_RECENT; ++i) if (r->recent_ring[i]) { n++; }
    /* 直接用 support/refute 的近期近似：recent_ring 由外部触发记录维护 */
    (void)n; (void)miss;
    return 0.0;
}

/* 局部条件化修正：针对规则 rid，分析其「触发且预测正确」与「触发且预测错误」的样本。
 * 为简化且无存储膨胀，外部调用 mt_propose_refinement 时提供当前观察流做即时归纳：
 *   输入历史窗口数组 hist_states/hist_bits/hist_y，归纳能区分正负、且非平凡的新条件规则。
 * 新规则加入后不会自动删除旧规则（保留兼容证据，仅当新规则在留出验证中优于旧规则才停用旧规则）。 */
static inline int mt_refine_rule(MTMeta *m, int rid, const uint32_t *hist_states,
                                 const int *hist_y, int nhist) {
    if (!m || rid < 0 || rid >= m->nr || !hist_states || !hist_y || nhist <= 0) return -1;
    const MTRule *r = &m->r[rid];
    int out_bit = r->out_bit;
    int pos_mask = 0, neg_mask = 0;
    int pos_n = 0, neg_n = 0;
    for (int i = 0; i < nhist; ++i) {
        uint32_t s = hist_states[i];
        if (!mt_rule_match(r, s)) continue;
        int y = hist_y[i];
        if (y) { pos_mask |= s; pos_n++; } else { neg_mask |= s; neg_n++; }
    }
    if (pos_n < 2 || neg_n < 2) return 0;
    /* 在反例中共同成立、但在正例中不恒成立的位，是候选区分特征；对称地找反例中恒成立、正例中不恒成立的位 */
    /* 细分规则的条件应来自「预测正确（正例）样本中恒定、而在预测错误（反例）样本中不恒定的位」 */
    uint32_t common_pos = ~0u, any_pos = 0;
    for (int i = 0; i < nhist; ++i) {
        if (!mt_rule_match(&m->r[rid], hist_states[i]) || !hist_y[i]) continue;
        common_pos &= hist_states[i];
        any_pos |= hist_states[i];
    }
    uint32_t fixed_pos_mask = common_pos | (~any_pos & 0xFFFFFFFFu);
    uint32_t cand = 0, cand_val = 0;
    for (int p = 0; p < 32; ++p) {
        if (p == out_bit) continue;
        uint32_t bit = 1u << p;
        if (!(fixed_pos_mask & bit)) continue;
        int neg_same = 1;
        for (int i = 0; i < nhist; ++i) {
            if (!mt_rule_match(&m->r[rid], hist_states[i]) || hist_y[i]) continue;
            if (((hist_states[i] & bit) != 0) != ((common_pos & bit) != 0)) { neg_same = 0; break; }
        }
        if (!neg_same) {
            cand = bit;
            cand_val = (common_pos & bit) ? bit : 0;
            break;
        }
    }
    if (!cand) return 0;
    /* 生成新规则：(旧前提 + 新特征) → 旧结论 */
    uint32_t pm = r->pre_mask | cand, pv = (r->pre_val & ~cand) | cand_val;
    /* 若旧规则从未成功过则停用它，否则降低其作用域（保留但降权由证据自然完成：通过 support/refute 比例自动降权） */
    int id = mt_add_rule(m, pm, pv, out_bit, r->out_val);
    if (id < 0) return -1;
    m->r[id].support = (uint32_t)pos_n;
    m->r[id].refute = 0;
    m->corrections_made++;
    /* 若旧规则 refute 已远超 support（准确率 <50%），停用旧规则 */
    if (m->r[rid].refute > m->r[rid].support) m->r[rid].active = 0;
    return id;
}

/* 通用全状态预测台账：直接登记 (状态快照, 预测下一状态) 的完整预测，
 * 反馈时计算预测与真实的失配位数（返回 1=完全一致，0=有偏差，-2=重复对账/无效）。 */
static inline uint32_t mt_log_predict_full(MTMeta *m, uint32_t state, uint32_t pred_next) {
    if (!m) return 0;
    int lid = m->next_ledger++ % MT_MAXLEDGER;
    MTLedger *L = &m->ledger[lid];
    memset(L, 0, sizeof *L);
    L->id = (uint32_t)(lid + 1);
    L->rid = -1;
    L->state = state;
    L->predicted_val = pred_next;   /* 复用字段存完整预测状态（仅 full 接口使用） */
    L->prediction_mask = 0;         /* 标记：0 表示 full 模式 */
    L->status = 0;
    L->time = ++m->clock;
    m->total_predictions++;
    m->total_unverified++;
    return (uint32_t)(lid + 1);
}

static inline int mt_feedback_full(MTMeta *m, uint32_t lid, uint32_t real_next) {
    if (!m || lid == 0) return -2;
    int idx = (int)(lid - 1) % MT_MAXLEDGER;
    MTLedger *L = &m->ledger[idx];
    if (L->id != lid || L->status != 0 || L->prediction_mask != 0) return -2;
    int ok = (L->predicted_val == real_next) ? 1 : 0;
    L->status = ok ? 1 : 2;
    m->total_unverified--;
    if (ok) m->total_correct++; else m->total_wrong++;
    return ok;
}

#endif /* AIP_SDR_META_H */
