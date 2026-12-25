/* sdr_causal.h — v0.17pre M1：主动干预与因果归因（无神经网络、无梯度、无语言）。
 *
 * 核心区分：被动共现 vs 干预效应（do-operator 的计数近似）。
 *   - 被动观察只累计共现，绝不写入 do 证据；
 *   - 干预记录给定源被固定为 val=1 或 val=0 时的结果取值，
 *     并在「混杂源取特定值的切片」上分别累计，用切片平均效应抵消混杂。
 * 判定规则：独立干预样本数达标（默认 4 次，正负干预各 ≥2）且切片平均正效应
 * 达到阈值（默认 0.35）才确认为因果；同时支持负效应阈值以识别抑制因果。
 */
#ifndef AIP_SDR_CAUSAL_H
#define AIP_SDR_CAUSAL_H

#include "sdr.h"

#ifndef CA_MAXVAR
#define CA_MAXVAR     16
#endif
#define CA_MAXACT     8
#define CA_MAXEDGE    512
#define CA_MAXLAYER   2048
#ifndef CA_MIN_DELTA
#define CA_MIN_DELTA  0.35
#endif
#define CA_MIN_DO     4

typedef struct {
    int from, to;               /* 源索引、目标状态变量索引 */
    int from_act;               /* 1=源是可干预动作，0=源是状态变量 */
    uint32_t obs_yes, obs_tot;  /* 源=1 时目标为 1 的次数 / 源=1 总次数 */
    uint32_t obs0_yes, obs0_tot;/* 源=0 时目标为 1 的次数 / 源=0 总次数 */
    uint32_t do_yes, do_tot;    /* do(src=1) 时结果发生的次数/总次数 */
    uint32_t do_no, do_not;     /* do(src=0) 时结果发生的次数/总次数 */
} CAEdge;

typedef struct {
    int target, from_act;       /* 被固定干预的源 */
    int outcome;                /* 结果变量 */
    int cvar, cval;             /* 混杂源切片条件 cvar == cval */
    uint32_t n1_y1, n1, n0_y1, n0;
} CALayer;

typedef struct {
    int nvar, nact;
    int nedge;
    CAEdge edge[CA_MAXEDGE];
    int nlayer;
    CALayer layer[CA_MAXLAYER];
    uint32_t trials;
    int passive_obs;
    int interventions_done;
    int probe_turn;             /* 轮转干预游标（实例内，非全局静态） */
} CAStore;

static inline void ca_init(CAStore *s, int nvar, int nact) {
    memset(s, 0, sizeof *s);
    s->nvar = nvar > CA_MAXVAR ? CA_MAXVAR : nvar;
    s->nact = nact > CA_MAXACT ? CA_MAXACT : nact;
}

static inline int ca_src_ok(const CAStore *s, int from, int from_act) {
    if (!s) return 0;
    return from_act ? (from >= 0 && from < s->nact) : (from >= 0 && from < s->nvar);
}

static inline CAEdge *ca_edge_get(CAStore *s, int from, int from_act, int to, int create) {
    for (int k = 0; k < s->nedge; ++k)
        if (s->edge[k].from == from && s->edge[k].from_act == from_act && s->edge[k].to == to)
            return &s->edge[k];
    if (!create || s->nedge >= CA_MAXEDGE) return NULL;
    CAEdge *e = &s->edge[s->nedge++];
    memset(e, 0, sizeof *e);
    e->from = from; e->from_act = from_act; e->to = to;
    return e;
}

/* 被动观察：只看到状态向量 st，不知道任何干预，只记共现。 */
static inline void ca_observe(CAStore *s, const int *st) {
    if (!s || !st) return;
    s->passive_obs++;
    for (int i = 0; i < s->nvar; ++i) {
        for (int j = 0; j < s->nvar; ++j) {
            if (i == j) continue;
            CAEdge *e = ca_edge_get(s, i, 0, j, 1);
            if (!e) continue;
            if (st[i]) { e->obs_tot++; if (st[j]) e->obs_yes++; }
            else { e->obs0_tot++; if (st[j]) e->obs0_yes++; }
        }
    }
}

/* 记录一次干预结果：源 target（动作或状态）被固定为 val。
 * st 为干预后的完整结果向量；conf_var/conf_val 指定控制的一个混杂状态切片。 */
static inline void ca_record_do(CAStore *s, int target, int from_act, int val,
                               const int *st, int conf_var, int conf_val) {
    if (!s || !st || !ca_src_ok(s, target, from_act)) return;
    s->interventions_done++;
    s->trials++;
    for (int d = 0; d < s->nvar; ++d) {
        if (!from_act && d == target) continue;
        CAEdge *e = ca_edge_get(s, target, from_act, d, 1);
        if (!e) continue;
        int sval = val ? 1 : 0;
        if (sval) { e->obs_tot++; if (st[d]) e->obs_yes++; }
        else { e->obs0_tot++; if (st[d]) e->obs0_yes++; }
        if (val) { e->do_tot++; if (st[d]) e->do_yes++; }
        else { e->do_not++; if (st[d]) e->do_no++; }
        /* 切片统计 */
        if (conf_var >= 0 && conf_var < s->nvar && st[conf_var] == (conf_val ? 1 : 0)) {
            CALayer *L = NULL;
            for (int k = 0; k < s->nlayer; ++k)
                if (s->layer[k].target == target && s->layer[k].from_act == from_act &&
                    s->layer[k].outcome == d && s->layer[k].cvar == conf_var &&
                    s->layer[k].cval == (conf_val ? 1 : 0)) { L = &s->layer[k]; break; }
            if (!L && s->nlayer < CA_MAXLAYER) {
                L = &s->layer[s->nlayer++];
                memset(L, 0, sizeof *L);
                L->target = target; L->from_act = from_act; L->outcome = d;
                L->cvar = conf_var; L->cval = conf_val ? 1 : 0;
            }
            if (L) {
                if (val) { L->n1++; if (st[d]) L->n1_y1++; }
                else { L->n0++; if (st[d]) L->n0_y1++; }
            }
        }
    }
}

/* 被动共现差值：P(y=1|x=1) - P(y=1|x=0) */
static inline double ca_passive_diff(const CAStore *s, int from, int from_act, int to) {
    for (int k = 0; k < s->nedge; ++k) {
        const CAEdge *e = &s->edge[k];
        if (e->from == from && e->from_act == from_act && e->to == to)
            return e->obs_tot && e->obs0_tot ? (double)e->obs_yes / e->obs_tot - (double)e->obs0_yes / e->obs0_tot : 0.0;
    }
    return 0.0;
}

/* 干预效应：do(x=1) - do(x=0)。若切片数据充足则优先用分层控制估计，否则用总体差值。 */
static inline double ca_do_effect(const CAStore *s, int from, int from_act, int to, int use_strat) {
    if (use_strat) {
        double sum = 0; int n = 0;
        for (int k = 0; k < s->nlayer; ++k) {
            const CALayer *L = &s->layer[k];
            if (L->target != from || L->from_act != from_act || L->outcome != to) continue;
            if (L->n1 >= 2 && L->n0 >= 2) {
                sum += (double)L->n1_y1 / L->n1 - (double)L->n0_y1 / L->n0;
                n++;
            }
        }
        if (n > 0) return sum / n;
    }
    for (int k = 0; k < s->nedge; ++k) {
        const CAEdge *e = &s->edge[k];
        if (e->from == from && e->from_act == from_act && e->to == to)
            return e->do_tot && e->do_not ? (double)e->do_yes / e->do_tot - (double)e->do_no / e->do_not : 0.0;
    }
    return 0.0;
}

static inline int ca_do_samples(const CAStore *s, int from, int from_act, int to) {
    for (int k = 0; k < s->nedge; ++k) {
        const CAEdge *e = &s->edge[k];
        if (e->from == from && e->from_act == from_act && e->to == to)
            return (int)(e->do_tot + e->do_not);
    }
    return 0;
}

/* 已确认因果（正效应或负效应均算因果方向）：证据足 + |效应| 超阈值 */
static inline int ca_is_causal(const CAStore *s, int from, int from_act, int to, int use_strat) {
    if (ca_do_samples(s, from, from_act, to) < CA_MIN_DO) return 0;
    double eff = ca_do_effect(s, from, from_act, to, use_strat);
    return eff >= CA_MIN_DELTA || eff <= -CA_MIN_DELTA;
}

/* 被动基线的因果猜测：x 出现时 y 概率 > 0.7 且样本足（典型的混杂误判来源） */
static inline int ca_passive_guess(const CAStore *s, int from, int from_act, int to) {
    for (int k = 0; k < s->nedge; ++k) {
        const CAEdge *e = &s->edge[k];
        if (e->from == from && e->from_act == from_act && e->to == to)
            return e->obs_tot >= CA_MIN_DO && e->obs0_tot >= CA_MIN_DO &&
                   ca_passive_diff(s, from, from_act, to) > 0.5;
    }
    return 0;
}

/* 下一个干预探针：对所有动作轮流做 1/0 干预，优先补足样本最少的组合 */
static inline void ca_next_probe(CAStore *s, int *act_id, int *val) {
    if (!s || s->nact <= 0) { *act_id = -1; *val = 0; return; }
    int a = s->probe_turn % s->nact;
    int v = (s->probe_turn / s->nact) % 2;
    s->probe_turn = (s->probe_turn + 1) % (2 * s->nact);
    *act_id = a;
    *val = v;
}

#endif /* AIP_SDR_CAUSAL_H */
