/* sdr_experiment.h — v0.17pre 阶段 A：自主设计辨别竞争性假设的实验（纯 C11、无神经网络）。
 *
 * 给定动作 A 的一组观察（成功/失败的前后事实集），系统：
 *   1. 从观察中提取参数化效果模板与候选前置原子；
 *   2. 枚举竞争性假设（同一效果下不同的前置合取），保留多个解释而不是只留第一条；
 *   3. 用已学规则做有限深度可达搜索，选择「最坏情况下能排除最多假设」的动作；
 *   4. 先记录每个假设的预测，再在真实环境执行；只按真实观测淘汰矛盾假设；
 *   5. 若无法区分则保留多假设并标记 undetermined；若全部假设被淘汰则报告需要扩展候选。
 *
 * 无神经网络、无梯度、无预写领域规则；自然语言不在推理路径中。
 */
#ifndef AIP_SDR_EXPERIMENT_H
#define AIP_SDR_EXPERIMENT_H

#include "sdr_symbolic.h"
#include "sdr_config.h"

#define EX_MAXH        12
#define EX_MAXPOOL     64
#define EX_MAXSTATE    256
#define EX_MAXDEPTH    4
#define EX_MAXACT      16
#define EX_MAXLOG      32
#define EX_MAXVALS     32
#define EX_MAXSAMPLE   256

typedef struct {
    int id;
    SYRule rule;
    uint32_t support;
    uint32_t contradiction;
    int eliminated;
    int eliminated_by;
} EXHyp;

typedef struct {
    int round;
    int nh_before, nh_after;
    int act, narg;
    uint32_t args[SY_MAXARGS];
    int path_len;
    int path_act[EX_MAXDEPTH];
    uint32_t path_args[EX_MAXDEPTH][SY_MAXARGS];
    int observed_ok;
    int n_elim;
    int elim_id[EX_MAXH];
    int consistent[EX_MAXH];
} EXLog;

typedef struct {
    SYBrain *brain;
    EXHyp h[EX_MAXH];
    int nh;
    EXLog log[EX_MAXLOG];
    int nlog;
    int next_id;
    uint32_t vals[EX_MAXVALS];
    int nvals;
    int act_list[EX_MAXACT], act_narg[EX_MAXACT], nact;
    int max_depth;
    int max_nodes;
    int max_hyp;
    int max_act;
    int max_log;
    int max_samples;
    int max_pool;
    int max_candidates;
    int undetermined;
    int exhausted;
    int ablate_active;        /* 消融：0=正常主动选择；1=同预算随机选择实验 */
    unsigned ablate_seed;
    int nodes_expanded;       /* 诊断：可达搜索展开节点数 */
} EXEngine;

typedef struct {
    int nh;
    int ngroup;
    int worst_left;
    int best_elim;
    int pred_ok[EX_MAXH];
    uint64_t pred_hash[EX_MAXH];
    int pred_group[EX_MAXH];
    int valid[EX_MAXH];
} EXDisc;

typedef struct {
    int found;
    int elim;
    int cost;
    int path_len;
    int path_act[EX_MAXDEPTH];
    int path_narg[EX_MAXDEPTH];
    uint32_t path_args[EX_MAXDEPTH][SY_MAXARGS];
    int act, narg;
    uint32_t args[SY_MAXARGS];
    SYSet state;
    EXDisc disc;
} EXPlan;

typedef struct {
    SYSet s;
    int depth;
    int parent;
    int act, narg;
    uint32_t args[SY_MAXARGS];
} EXNode;

static inline void ex_init(EXEngine *e, SYBrain *b) {
    memset(e, 0, sizeof *e);
    e->brain = b;
    const SdrConfig *cfg = sdr_config();
    e->max_depth = sdr_clamp_int(cfg->exp_depth, 1, EX_MAXDEPTH);
    e->max_nodes = sdr_clamp_int(cfg->exp_states, 1, EX_MAXSTATE);
    e->max_hyp = sdr_clamp_int(cfg->exp_hypotheses, 1, EX_MAXH);
    e->max_act = sdr_clamp_int(cfg->exp_actions, 1, EX_MAXACT);
    e->max_log = sdr_clamp_int(cfg->exp_log, 1, EX_MAXLOG);
    e->max_samples = sdr_clamp_int(cfg->exp_samples, 1, EX_MAXSAMPLE);
    e->max_pool = sdr_clamp_int(cfg->exp_pool, 1, EX_MAXPOOL);
    e->max_candidates = sdr_clamp_int(cfg->exp_candidates, 1, 12);
}

static inline void ex_add_action(EXEngine *e, int act, int narg) {
    if (e->nact >= e->max_act) return;
    for (int i = 0; i < e->nact; ++i) if (e->act_list[i] == act) return;
    e->act_list[e->nact] = act;
    e->act_narg[e->nact] = narg;
    e->nact++;
}

static inline void ex_set_values(EXEngine *e, const uint32_t *vals, int n) {
    if (n > EX_MAXVALS) n = EX_MAXVALS;
    if (n > 0) memcpy(e->vals, vals, sizeof(uint32_t) * (size_t)n);
    e->nvals = n;
}

static inline int ex_factset_eq(const SYFact *a, int na, const SYFact *b, int nb) {
    if (na != nb) return 0;
    for (int i = 0; i < na; ++i) {
        int found = 0;
        for (int j = 0; j < nb; ++j) if (sy_f_eq(&a[i], &b[j])) { found = 1; break; }
        if (!found) return 0;
    }
    return 1;
}

static inline void ex_shape(const SYBrain *b, const SYObs *o, SYFact *add, int *na, SYFact *del, int *nd) {
    sy_eff_template(b, o, add, na, del, nd);
    sy_canon_eff(add, na, del, nd);
}

static inline int ex_same_effect(const SYBrain *b, const SYObs *seed, const SYObs *o) {
    SYFact sa[SY_MAXADD], sd[SY_MAXDEL], oa[SY_MAXADD], od[SY_MAXDEL];
    int sna = 0, snd = 0, ona = 0, ond = 0;
    ex_shape(b, seed, sa, &sna, sd, &snd);
    ex_shape(b, o, oa, &ona, od, &ond);
    return ex_factset_eq(sa, sna, oa, ona) && ex_factset_eq(sd, snd, od, ond);
}

static inline int ex_predict(const EXHyp *h, const SYSet *state, int act, int narg,
                             const uint32_t *args, SYSet *out) {
    sy_set_init(out);
    if (h->eliminated) return -1;
    if (h->rule.act != act || h->rule.narg != narg) return -1;
    SYBind sb; sy_bind_init(&sb);
    for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, args[q]);
    SYPre pre = { h->rule.pos, h->rule.np, h->rule.neg, h->rule.nn };
    if (!sy_pre_match(&pre, state, &sb, NULL)) { *out = *state; return 0; }
    SYSet tmp;
    if (!sy_apply_rule(&h->rule, state, &sb, &tmp)) { *out = *state; return 0; }
    *out = tmp;
    return 1;
}

static inline void ex_discriminate(const EXEngine *e, const SYSet *state, int act, int narg,
                                   const uint32_t *args, EXDisc *d) {
    memset(d, 0, sizeof *d);
    int idx[EX_MAXH], n = 0;
    for (int i = 0; i < e->nh; ++i) if (!e->h[i].eliminated) idx[n++] = i;
    d->nh = n;
    if (n == 0) return;
    SYSet outs[EX_MAXH];
    for (int k = 0; k < EX_MAXH; ++k) sy_set_init(&outs[k]);
    int oks[EX_MAXH], valid[EX_MAXH];
    int ninv = 0;
    for (int k = 0; k < n; ++k) {
        const EXHyp *h = &e->h[idx[k]];
        if (h->rule.act != act || h->rule.narg != narg) {
            valid[k] = 0; ninv++;
            oks[k] = -1;
            outs[k] = *state;
            continue;
        }
        valid[k] = 1;
        oks[k] = ex_predict(h, state, act, narg, args, &outs[k]);
    }
    int gid[EX_MAXH];
    int sizes[EX_MAXH];
    memset(sizes, 0, sizeof sizes);
    int ng = 0;
    for (int k = 0; k < n; ++k) {
        if (!valid[k]) { gid[k] = -1; continue; }
        int g = -1;
        for (int j = 0; j < k; ++j)
            if (valid[j] && oks[j] == oks[k] && sy_set_eq(&outs[j], &outs[k])) { g = gid[j]; break; }
        if (g < 0) g = ng++;
        gid[k] = g;
        sizes[g]++;
    }
    d->ngroup = ng;
    d->worst_left = ninv;
    for (int g = 0; g < ng; ++g) if (sizes[g] + ninv > d->worst_left) d->worst_left = sizes[g] + ninv;
    d->best_elim = n - d->worst_left;
    for (int k = 0; k < n; ++k) {
        int i = idx[k];
        if (!valid[k]) { d->valid[i] = 0; continue; }
        d->valid[i] = 1;
        d->pred_ok[i] = oks[k];
        d->pred_hash[i] = sy_set_hash(&outs[k]);
        d->pred_group[i] = gid[k];
    }
}

static inline int ex_choose_experiment(EXEngine *e, const SYSet *start, EXPlan *best) {
    memset(best, 0, sizeof *best);
    best->elim = -1;
    best->cost = 1 << 30;
    if (e->nh == 0) return 0;
    static EXNode nodes[EX_MAXSTATE];
    int nn = 1, head = 0;
    nodes[0].s = *start;
    nodes[0].depth = 0;
    nodes[0].parent = -1;
    nodes[0].act = -1;
    nodes[0].narg = 0;
    e->nodes_expanded = 0;
    while (head < nn && head < e->max_nodes) {
        int ci = head++;
        e->nodes_expanded++;
        EXNode *cur = &nodes[ci];
        for (int ai = 0; ai < e->nact; ++ai) {
            int act = e->act_list[ai], narg = e->act_narg[ai];
            int any = 0;
            for (int hi = 0; hi < e->nh; ++hi)
                if (!e->h[hi].eliminated && e->h[hi].rule.act == act &&
                    e->h[hi].rule.narg == narg) { any = 1; break; }
            if (!any) continue;
            int ncomb = 1;
            for (int q = 0; q < narg; ++q) ncomb *= e->nvals;
            for (int cb = 0; cb < ncomb; ++cb) {
                uint32_t av[SY_MAXARGS] = {0, 0, 0};
                int t = cb;
                for (int q = 0; q < narg; ++q) { av[q] = e->vals[t % e->nvals]; t /= e->nvals; }
                int dup = 0;
                for (int q1 = 0; q1 < narg; ++q1)
                    for (int q2 = q1 + 1; q2 < narg; ++q2)
                        if (av[q1] == av[q2]) dup = 1;
                if (dup) continue;
                EXDisc d;
                ex_discriminate(e, &cur->s, act, narg, av, &d);
                if (d.best_elim <= 0) continue;
                int cost = cur->depth + 1;
                if (d.best_elim > best->elim || (d.best_elim == best->elim && cost < best->cost)) {
                    best->found = 1;
                    best->elim = d.best_elim;
                    best->cost = cost;
                    best->path_len = cur->depth;
                    int p = ci, k = cur->depth - 1;
                    while (p > 0 && k >= 0) {
                        best->path_act[k] = nodes[p].act;
                        best->path_narg[k] = nodes[p].narg;
                        for (int q = 0; q < 3; ++q) best->path_args[k][q] = nodes[p].args[q];
                        k--;
                        p = nodes[p].parent;
                    }
                    best->act = act;
                    best->narg = narg;
                    for (int q = 0; q < 3; ++q) best->args[q] = av[q];
                    best->state = cur->s;
                    best->disc = d;
                }
            }
        }
        if (cur->depth >= e->max_depth) continue;
        for (int ai = 0; ai < e->nact; ++ai) {
            int act = e->act_list[ai], narg = e->act_narg[ai];
            int ncomb = 1;
            for (int q = 0; q < narg; ++q) ncomb *= e->nvals;
            for (int cb = 0; cb < ncomb; ++cb) {
                uint32_t av[SY_MAXARGS] = {0, 0, 0};
                int t = cb;
                for (int q = 0; q < narg; ++q) { av[q] = e->vals[t % e->nvals]; t /= e->nvals; }
                int dup = 0;
                for (int q1 = 0; q1 < narg; ++q1)
                    for (int q2 = q1 + 1; q2 < narg; ++q2)
                        if (av[q1] == av[q2]) dup = 1;
                if (dup) continue;
                SYBind sb;
                sy_bind_init(&sb);
                for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, av[q]);
                for (int ri = 0; ri < e->brain->nr; ++ri) {
                    const SYRule *r = &e->brain->rules[ri];
                    if (!r->active || r->act != act || r->narg != narg) continue;
                    SYSet nx;
                    if (!sy_apply_rule(r, &cur->s, &sb, &nx)) continue;
                    if (sy_set_eq(&nx, &cur->s)) continue;
                    int seen = 0;
                    for (int k = 0; k < nn; ++k) if (sy_set_eq(&nodes[k].s, &nx)) { seen = 1; break; }
                    if (seen || nn >= EX_MAXSTATE) continue;
                    nodes[nn].s = nx;
                    nodes[nn].depth = cur->depth + 1;
                    nodes[nn].parent = ci;
                    nodes[nn].act = act;
                    nodes[nn].narg = narg;
                    for (int q = 0; q < 3; ++q) nodes[nn].args[q] = av[q];
                    nn++;
                }
            }
        }
    }
    return best->found;
}

/* 消融对照：同预算下随机选择一个能触发某假设的动作（不做预测分组比较）。
 * 与 ex_choose_experiment 使用相同可达搜索与节点预算，只是选择不依据预测信息量。 */
static inline int ex_choose_experiment_random(EXEngine *e, const SYSet *start, EXPlan *best) {
    memset(best, 0, sizeof *best);
    if (e->nh == 0) return 0;
    static EXNode nodes[EX_MAXSTATE];
    int nn = 1, head = 0;
    nodes[0].s = *start;
    nodes[0].depth = 0;
    nodes[0].parent = -1;
    nodes[0].act = -1;
    nodes[0].narg = 0;
    int choices = 0;
    e->nodes_expanded = 0;
    while (head < nn && head < e->max_nodes) {
        int ci = head++;
        e->nodes_expanded++;
        EXNode *cur = &nodes[ci];
        for (int ai = 0; ai < e->nact; ++ai) {
            int act = e->act_list[ai], narg = e->act_narg[ai];
            int ncomb = 1;
            for (int q = 0; q < narg; ++q) ncomb *= e->nvals;
            for (int cb = 0; cb < ncomb; ++cb) {
                uint32_t av[SY_MAXARGS] = {0, 0, 0};
                int t = cb;
                for (int q = 0; q < narg; ++q) { av[q] = e->vals[t % e->nvals]; t /= e->nvals; }
                int dup = 0;
                for (int q1 = 0; q1 < narg; ++q1)
                    for (int q2 = q1 + 1; q2 < narg; ++q2)
                        if (av[q1] == av[q2]) dup = 1;
                if (dup) continue;
                int any = 0;
                for (int hi = 0; hi < e->nh; ++hi)
                    if (!e->h[hi].eliminated && e->h[hi].rule.act == act && e->h[hi].rule.narg == narg) any = 1;
                if (!any) continue;
                choices++;
                e->ablate_seed = (unsigned)sdr_mix((uint64_t)e->ablate_seed + 1u);
                if ((int)(e->ablate_seed % (unsigned)choices) == 0) {
                    best->found = 1;
                    best->act = act;
                    best->narg = narg;
                    for (int q = 0; q < 3; ++q) best->args[q] = av[q];
                    best->state = cur->s;
                    best->path_len = cur->depth;
                    int p = ci, k = cur->depth - 1;
                    while (p > 0 && k >= 0) {
                        best->path_act[k] = nodes[p].act;
                        best->path_narg[k] = nodes[p].narg;
                        for (int q = 0; q < 3; ++q) best->path_args[k][q] = nodes[p].args[q];
                        k--;
                        p = nodes[p].parent;
                    }
                    ex_discriminate(e, &cur->s, act, narg, av, &best->disc);
                }
            }
        }
        if (cur->depth >= e->max_depth) continue;
        for (int ai = 0; ai < e->nact; ++ai) {
            int act = e->act_list[ai], narg = e->act_narg[ai];
            int ncomb = 1;
            for (int q = 0; q < narg; ++q) ncomb *= e->nvals;
            for (int cb = 0; cb < ncomb; ++cb) {
                uint32_t av[SY_MAXARGS] = {0, 0, 0};
                int t = cb;
                for (int q = 0; q < narg; ++q) { av[q] = e->vals[t % e->nvals]; t /= e->nvals; }
                int dup = 0;
                for (int q1 = 0; q1 < narg; ++q1)
                    for (int q2 = q1 + 1; q2 < narg; ++q2)
                        if (av[q1] == av[q2]) dup = 1;
                if (dup) continue;
                SYBind sb;
                sy_bind_init(&sb);
                for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, av[q]);
                for (int ri = 0; ri < e->brain->nr; ++ri) {
                    const SYRule *r = &e->brain->rules[ri];
                    if (!r->active || r->act != act || r->narg != narg) continue;
                    SYSet nx;
                    if (!sy_apply_rule(r, &cur->s, &sb, &nx)) continue;
                    if (sy_set_eq(&nx, &cur->s)) continue;
                    int seen = 0;
                    for (int k = 0; k < nn; ++k) if (sy_set_eq(&nodes[k].s, &nx)) { seen = 1; break; }
                    if (seen || nn >= EX_MAXSTATE) continue;
                    nodes[nn].s = nx;
                    nodes[nn].depth = cur->depth + 1;
                    nodes[nn].parent = ci;
                    nodes[nn].act = act;
                    nodes[nn].narg = narg;
                    for (int q = 0; q < 3; ++q) nodes[nn].args[q] = av[q];
                    nn++;
                }
            }
        }
    }
    return best->found;
}

static inline int ex_run(EXEngine *e, void *env, const EXPlan *plan, sy_exec_fn exec_fn,
                         SYSet *cur_state) {
    if (!plan->found || !exec_fn) return -1;
    SYSet st = *cur_state;
    for (int k = 0; k < plan->path_len; ++k) {
        SYSet aft;
        sy_set_init(&aft);
        exec_fn(env, plan->path_act[k], plan->path_args[k], &aft);
        st = aft;
    }
    SYSet aft;
    sy_set_init(&aft);
    int ok = exec_fn(env, plan->act, plan->args, &aft);
    EXLog *lg;
    if (e->nlog < e->max_log) lg = &e->log[e->nlog];
    else lg = &e->log[e->max_log - 1];
    memset(lg, 0, sizeof *lg);
    lg->round = e->nlog + 1;
    lg->nh_before = e->nh;
    lg->act = plan->act;
    lg->narg = plan->narg;
    for (int q = 0; q < 3; ++q) lg->args[q] = plan->args[q];
    lg->path_len = plan->path_len;
    for (int k = 0; k < plan->path_len && k < EX_MAXDEPTH; ++k) {
        lg->path_act[k] = plan->path_act[k];
        for (int q = 0; q < 3; ++q) lg->path_args[k][q] = plan->path_args[k][q];
    }
    lg->observed_ok = ok;
    int elim = 0, remain = 0;
    for (int i = 0; i < e->nh; ++i) {
        if (e->h[i].eliminated) { lg->consistent[i] = 1; continue; }
        if (e->h[i].rule.act != plan->act || e->h[i].rule.narg != plan->narg) {
            lg->consistent[i] = 1;
            continue;
        }
        SYSet pred; sy_set_init(&pred);
        int pok = ex_predict(&e->h[i], &st, plan->act, plan->narg, plan->args, &pred);
        int consistent = (pok == ok) && sy_set_eq(&pred, &aft);
        lg->consistent[i] = consistent;
        if (consistent) e->h[i].support++;
        else {
            e->h[i].contradiction++;
            e->h[i].eliminated = 1;
            e->h[i].eliminated_by = lg->round;
            lg->elim_id[elim++] = e->h[i].id;
        }
        if (!e->h[i].eliminated) remain++;
    }
    lg->n_elim = elim;
    lg->nh_after = remain;
    if (e->nlog < e->max_log) e->nlog++;
    *cur_state = aft;
    e->exhausted = (remain == 0);
    if (remain > 1) {
        EXPlan next;
        if (!ex_choose_experiment(e, &st, &next)) e->undetermined = 1;
        else e->undetermined = 0;
    } else {
        e->undetermined = 0;
    }
    return remain;
}

/* 从观察中生成竞争性假设：选正例最多的效果组，枚举候选前置的 1..3 元合取。 */
static inline int ex_gen_hypotheses(EXEngine *e, int act, int narg) {
    SYBrain *b = e->brain;
    if (!b || e->nh > 0) return 0;
    int seed_idx = -1, best_pos = 0;
    for (int i = 0; i < b->nobs; ++i) {
        if (b->obs[i].act != act || b->obs[i].narg != narg) continue;
        SYFact ad[SY_MAXADD], dl[SY_MAXDEL];
        int na = 0, nd = 0;
        sy_eff_template(b, &b->obs[i], ad, &na, dl, &nd);
        if (na == 0 && nd == 0) continue;
        int pos = 0;
        for (int j = 0; j < b->nobs; ++j) {
            if (b->obs[j].act != act || b->obs[j].narg != narg) continue;
            if (ex_same_effect(b, &b->obs[i], &b->obs[j])) pos++;
        }
        if (pos > best_pos) { best_pos = pos; seed_idx = i; }
    }
    if (seed_idx < 0 || best_pos < 2) return 0;
    int pos[EX_MAXSAMPLE], neg[EX_MAXSAMPLE];
    int max_samples = e->max_samples > 0 ? e->max_samples : EX_MAXSAMPLE;
    int npos = 0, nneg = 0;
    for (int j = 0; j < b->nobs; ++j) {
        if (b->obs[j].act != act || b->obs[j].narg != narg) continue;
        if (ex_same_effect(b, &b->obs[seed_idx], &b->obs[j])) {
            if (npos < max_samples) pos[npos++] = j;
        } else {
            if (nneg < max_samples) neg[nneg++] = j;
        }
    }
    if (npos < 2) return 0;
    SYFact cand[64];
    SYFact add[SY_MAXADD], del[SY_MAXDEL];
    int na = 0, nd = 0;
    int nc = sy_seed_pre(b, &b->obs[seed_idx], cand, 64, add, &na, del, &nd);
    if (nc <= 0) return 0;
    int p_hit[64], n_hit[64];
    int pool[EX_MAXPOOL], npool = 0;
    int max_pool = e->max_pool > 0 ? e->max_pool : EX_MAXPOOL;
    for (int c = 0; c < nc && npool < max_pool; ++c) {
        int ph = 0, nh = 0;
        for (int k = 0; k < npos; ++k) {
            const SYObs *o = &b->obs[pos[k]];
            SYBind sb; sy_bind_init(&sb);
            for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, o->args[q]);
            SYPre pre = { &cand[c], 1, NULL, 0 };
            if (sy_pre_match(&pre, &o->before, &sb, NULL)) ph++;
        }
        for (int k = 0; k < nneg; ++k) {
            const SYObs *o = &b->obs[neg[k]];
            SYBind sb; sy_bind_init(&sb);
            for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, o->args[q]);
            SYPre pre = { &cand[c], 1, NULL, 0 };
            if (sy_pre_match(&pre, &o->before, &sb, NULL)) nh++;
        }
        if (ph * 10 >= npos * 9) {
            p_hit[c] = ph;
            n_hit[c] = nh;
            pool[npool++] = c;
        }
    }
    if (npool == 0) return 0;
    for (int i = 0; i < npool; ++i) {
        int bi = i;
        for (int j = i + 1; j < npool; ++j) {
            int a = pool[j], bb = pool[bi];
            if (n_hit[a] < n_hit[bb] || (n_hit[a] == n_hit[bb] && p_hit[a] > p_hit[bb])) bi = j;
        }
        int t = pool[i];
        pool[i] = pool[bi];
        pool[bi] = t;
    }
    int max_cand = e->max_candidates > 0 ? e->max_candidates : 12;
    int nuse = npool > max_cand ? max_cand : npool;
    typedef struct {
        int idx[3];
        int n;
        int pos_hit, neg_hit;
        SYRule rule;
    } EXCand;
    EXCand ch[256];
    int nch = 0;
    for (int size = 1; size <= 3 && size <= nuse; ++size) {
        if (size == 1) {
            for (int i = 0; i < nuse && nch < 256; ++i) {
                int idx[3] = { i, 0, 0 };
                int n = 1;
                SYRule r;
                memset(&r, 0, sizeof r);
                r.act = (uint16_t)act;
                r.narg = (uint8_t)narg;
                r.na = (uint8_t)na;
                r.nd = (uint8_t)nd;
                r.np = (uint8_t)n;
                r.active = 1;
                for (int k = 0; k < na; ++k) r.add[k] = add[k];
                for (int k = 0; k < nd; ++k) r.del[k] = del[k];
                for (int k = 0; k < n; ++k) r.pos[k] = cand[pool[idx[k]]];
                int ph = 0, nh = 0;
                for (int k = 0; k < npos; ++k) {
                    const SYObs *o = &b->obs[pos[k]];
                    SYBind sb; sy_bind_init(&sb);
                    for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, o->args[q]);
                    SYPre pre = { r.pos, r.np, NULL, 0 };
                    if (sy_pre_match(&pre, &o->before, &sb, NULL)) ph++;
                }
                for (int k = 0; k < nneg; ++k) {
                    const SYObs *o = &b->obs[neg[k]];
                    SYBind sb; sy_bind_init(&sb);
                    for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, o->args[q]);
                    SYPre pre = { r.pos, r.np, NULL, 0 };
                    if (sy_pre_match(&pre, &o->before, &sb, NULL)) nh++;
                }
                if (ph * 10 < npos * 9) continue;
                ch[nch].idx[0] = idx[0]; ch[nch].idx[1] = 0; ch[nch].idx[2] = 0;
                ch[nch].n = n; ch[nch].pos_hit = ph; ch[nch].neg_hit = nh;
                ch[nch].rule = r;
                nch++;
            }
        } else if (size == 2) {
            for (int i = 0; i < nuse && nch < 256; ++i)
                for (int j = i + 1; j < nuse && nch < 256; ++j) {
                    int idx[3] = { i, j, 0 };
                    int n = 2;
                    SYRule r;
                    memset(&r, 0, sizeof r);
                    r.act = (uint16_t)act;
                    r.narg = (uint8_t)narg;
                    r.na = (uint8_t)na;
                    r.nd = (uint8_t)nd;
                    r.np = (uint8_t)n;
                    r.active = 1;
                    for (int k = 0; k < na; ++k) r.add[k] = add[k];
                    for (int k = 0; k < nd; ++k) r.del[k] = del[k];
                    for (int k = 0; k < n; ++k) r.pos[k] = cand[pool[idx[k]]];
                    int ph = 0, nh = 0;
                    for (int k = 0; k < npos; ++k) {
                        const SYObs *o = &b->obs[pos[k]];
                        SYBind sb; sy_bind_init(&sb);
                        for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, o->args[q]);
                        SYPre pre = { r.pos, r.np, NULL, 0 };
                        if (sy_pre_match(&pre, &o->before, &sb, NULL)) ph++;
                    }
                    for (int k = 0; k < nneg; ++k) {
                        const SYObs *o = &b->obs[neg[k]];
                        SYBind sb; sy_bind_init(&sb);
                        for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, o->args[q]);
                        SYPre pre = { r.pos, r.np, NULL, 0 };
                        if (sy_pre_match(&pre, &o->before, &sb, NULL)) nh++;
                    }
                    if (ph * 10 < npos * 9) continue;
                    ch[nch].idx[0] = idx[0]; ch[nch].idx[1] = idx[1]; ch[nch].idx[2] = 0;
                    ch[nch].n = n; ch[nch].pos_hit = ph; ch[nch].neg_hit = nh;
                    ch[nch].rule = r;
                    nch++;
                }
        } else {
            for (int i = 0; i < nuse && nch < 256; ++i)
                for (int j = i + 1; j < nuse && nch < 256; ++j)
                    for (int k = j + 1; k < nuse && nch < 256; ++k) {
                        int idx[3] = { i, j, k };
                        int n = 3;
                        SYRule r;
                        memset(&r, 0, sizeof r);
                        r.act = (uint16_t)act;
                        r.narg = (uint8_t)narg;
                        r.na = (uint8_t)na;
                        r.nd = (uint8_t)nd;
                        r.np = (uint8_t)n;
                        r.active = 1;
                        for (int q = 0; q < na; ++q) r.add[q] = add[q];
                        for (int q = 0; q < nd; ++q) r.del[q] = del[q];
                        for (int q = 0; q < n; ++q) r.pos[q] = cand[pool[idx[q]]];
                        int ph = 0, nh = 0;
                        for (int kk = 0; kk < npos; ++kk) {
                            const SYObs *o = &b->obs[pos[kk]];
                            SYBind sb; sy_bind_init(&sb);
                            for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, o->args[q]);
                            SYPre pre = { r.pos, r.np, NULL, 0 };
                            if (sy_pre_match(&pre, &o->before, &sb, NULL)) ph++;
                        }
                        for (int kk = 0; kk < nneg; ++kk) {
                            const SYObs *o = &b->obs[neg[kk]];
                            SYBind sb; sy_bind_init(&sb);
                            for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, o->args[q]);
                            SYPre pre = { r.pos, r.np, NULL, 0 };
                            if (sy_pre_match(&pre, &o->before, &sb, NULL)) nh++;
                        }
                        if (ph * 10 < npos * 9) continue;
                        ch[nch].idx[0] = idx[0]; ch[nch].idx[1] = idx[1]; ch[nch].idx[2] = idx[2];
                        ch[nch].n = n; ch[nch].pos_hit = ph; ch[nch].neg_hit = nh;
                        ch[nch].rule = r;
                        nch++;
                    }
        }
    }
    if (nch == 0) return 0;
    /* 排序：反例触发少优先，正例覆盖高优先，前置简洁优先 */
    for (int i = 0; i < nch; ++i) {
        int bi = i;
        for (int j = i + 1; j < nch; ++j) {
            EXCand *a = &ch[j], *bb = &ch[bi];
            if (a->neg_hit < bb->neg_hit ||
                (a->neg_hit == bb->neg_hit && a->pos_hit > bb->pos_hit) ||
                (a->neg_hit == bb->neg_hit && a->pos_hit == bb->pos_hit && a->n < bb->n)) bi = j;
        }
        EXCand t = ch[i];
        ch[i] = ch[bi];
        ch[bi] = t;
    }
    e->nh = 0;
    int max_h = e->max_hyp > 0 ? e->max_hyp : EX_MAXH;
    int take = nch < max_h ? nch : max_h;
    for (int i = 0; i < take; ++i) {
        EXHyp *h = &e->h[e->nh++];
        memset(h, 0, sizeof *h);
        h->id = ++e->next_id;
        h->rule = ch[i].rule;
        h->support = (uint32_t)ch[i].pos_hit;
        h->contradiction = (uint32_t)ch[i].neg_hit;
        h->eliminated = 0;
        h->eliminated_by = 0;
    }
    e->exhausted = 0;
    e->undetermined = 0;
    return e->nh;
}

static inline int ex_remaining(const EXEngine *e) {
    int n = 0;
    for (int i = 0; i < e->nh; ++i) if (!e->h[i].eliminated) n++;
    return n;
}

/* ================= 无外部指令时的自主提问循环 =================
 * 触发来源（不编造外部目标、不预写领域规则）：
 *   - 反复出现的未解释变化：某动作的观测里存在规则未覆盖的效果差分；
 *   - 失败差分：某动作的成功/失败样本差异无法用现有规则解释；
 *   - 目标分歧：目标当前不可达，且多个假设对「能否到达」预测不同。
 * 选择原则：优先调查能影响最多后续计划的分歧；连续无进展达到阈值则暂停该问题。
 */
#define EX_QMAX 16

typedef struct {
    int act, narg;
    int reason;              /* 0=未解释变化 1=失败差分 2=目标分歧 */
    int interest;            /* 影响后续计划的分歧数/估计价值 */
    int progress;            /* 已取得的进展次数 */
    int stagnant;            /* 连续无进展次数 */
    int paused;              /* 连续无进展达到阈值后暂停 */
    int resolved;            /* 已消解 */
} EXQuestion;

typedef struct {
    EXQuestion q[EX_QMAX];
    int nq;
    int max_stagnant;
    int steps;
} EXCuriosity;

static inline void ex_curiosity_init(EXCuriosity *c) {
    memset(c, 0, sizeof *c);
    c->max_stagnant = 3;
}

/* 估计一个问题对后续计划的影响：该动作未解释观察中出现的谓词，若也出现在其它动作的规则里，
 * 学会它就可能影响那些动作的规划。返回 1 + 受影响的其他动作数（至少 1）。 */
static inline int ex_curiosity_interest(const EXEngine *e, int act, int narg) {
    const SYBrain *b = e->brain;
    uint16_t preds[64];
    int np = 0;
    for (int i = 0; i < b->nobs; ++i) {
        const SYObs *o = &b->obs[i];
        if (o->act != act || o->narg != narg) continue;
        for (int pass = 0; pass < 2; ++pass) {
            const SYSet *st = pass ? &o->after : &o->before;
            for (int k = 0; k < st->n; ++k) {
                int found = 0;
                for (int j = 0; j < np; ++j) if (preds[j] == st->f[k].pred) found = 1;
                if (!found && np < 64) preds[np++] = st->f[k].pred;
            }
        }
    }
    int affected = 0;
    for (int ai = 0; ai < e->nact; ++ai) {
        int other = e->act_list[ai];
        if (other == act) continue;
        int hit = 0;
        for (int ri = 0; ri < b->nr && !hit; ++ri) {
            const SYRule *r = &b->rules[ri];
            if (r->act != other) continue;
            for (int pass = 0; pass < 4 && !hit; ++pass) {
                const SYFact *arr = pass == 0 ? r->pos : (pass == 1 ? r->neg : (pass == 2 ? r->add : r->del));
                int cnt = pass == 0 ? r->np : (pass == 1 ? r->nn : (pass == 2 ? r->na : r->nd));
                for (int k = 0; k < cnt && !hit; ++k)
                    for (int j = 0; j < np; ++j) if (arr[k].pred == preds[j]) { hit = 1; break; }
            }
        }
        if (hit) affected++;
    }
    return 1 + affected;
}

/* 扫描观察，登记尚未解释的变化/失败差分问题；不修改规则，不把猜测当事实。 */
static inline int ex_curiosity_scan(EXCuriosity *c, const EXEngine *e) {
    if (!c || !e || !e->brain) return 0;
    SYBrain *b = e->brain;
    int added = 0;
    for (int i = 0; i < b->nobs; ++i) {
        const SYObs *o = &b->obs[i];
        int has_eff = 0;
        for (int k = 0; k < o->after.n; ++k)
            if (!sy_set_has(&o->before, &o->after.f[k])) has_eff = 1;
        for (int k = 0; k < o->before.n; ++k)
            if (!sy_set_has(&o->after, &o->before.f[k])) has_eff = 1;
        if (!has_eff) continue;
        /* 已有规则能解释这条观察吗？ */
        int explained = 0;
        for (int ri = 0; ri < b->nr; ++ri) {
            const SYRule *r = &b->rules[ri];
            if (r->act != o->act || r->narg != o->narg || !r->active) continue;
            SYBind sb;
            sy_bind_init(&sb);
            for (int q = 0; q < o->narg; ++q) sy_bind_set(&sb, q, o->args[q]);
            SYPre pre = { r->pos, r->np, r->neg, r->nn };
            if (!sy_pre_match(&pre, &o->before, &sb, NULL)) continue;
            SYSet nx;
            if (sy_apply_rule(r, &o->before, &sb, &nx) && sy_set_eq(&nx, &o->after)) { explained = 1; break; }
        }
        if (explained) continue;
        /* 区分触发原因：规则触发但预测与观察不符 -> 失败差分；否则 -> 未解释变化 */
        int rule_fired = 0;
        for (int ri = 0; ri < b->nr && !rule_fired; ++ri) {
            const SYRule *r = &b->rules[ri];
            if (r->act != o->act || r->narg != o->narg || !r->active) continue;
            SYBind sb;
            sy_bind_init(&sb);
            for (int q = 0; q < o->narg; ++q) sy_bind_set(&sb, q, o->args[q]);
            SYPre pre = { r->pos, r->np, r->neg, r->nn };
            if (sy_pre_match(&pre, &o->before, &sb, NULL)) rule_fired = 1;
        }
        int found = 0;
        for (int k = 0; k < c->nq; ++k)
            if (c->q[k].act == o->act && c->q[k].narg == o->narg) found = 1;
        if (found) continue;
        if (c->nq >= EX_QMAX) break;
        EXQuestion *q = &c->q[c->nq++];
        memset(q, 0, sizeof *q);
        q->act = o->act;
        q->narg = o->narg;
        q->reason = rule_fired ? 1 : 0;
        q->interest = ex_curiosity_interest(e, o->act, o->narg);
        added++;
    }
    return added;
}

/* 选当前最值得调查的问题：未暂停、未消解，interest 最高（同等取 progress 少者）。 */
static inline int ex_curiosity_pick(const EXCuriosity *c) {
    int best = -1;
    for (int i = 0; i < c->nq; ++i) {
        const EXQuestion *q = &c->q[i];
        if (q->paused || q->resolved) continue;
        if (best < 0 || q->interest > c->q[best].interest ||
            (q->interest == c->q[best].interest && q->progress < c->q[best].progress)) best = i;
    }
    return best;
}

/* 无外部任务时的自主提问一步：对选中的问题生成竞争性假设并选择辨别实验；
 * 没有可区分实验或连续无进展达到阈值时暂停该问题。返回 1=有实验计划，0=无进展/暂停。 */
static inline int ex_curiosity_step(EXCuriosity *c, EXEngine *e, const SYSet *state, EXPlan *out) {
    if (!c || !e || !state) return 0;
    int qi = ex_curiosity_pick(c);
    if (qi < 0) return 0;
    EXQuestion *q = &c->q[qi];
    e->nh = 0;
    e->nlog = 0;
    e->exhausted = 0;
    e->undetermined = 0;
    int nh = ex_gen_hypotheses(e, q->act, q->narg);
    c->steps++;
    if (nh < 2) {
        q->stagnant++;
        if (q->stagnant >= c->max_stagnant) q->paused = 1;
        return 0;
    }
    int found = ex_choose_experiment(e, state, out);
    if (!found) {
        q->stagnant++;
        if (q->stagnant >= c->max_stagnant) q->paused = 1;
        return 0;
    }
    q->progress++;
    q->stagnant = 0;
    return 1;
}

/* 目标分歧触发：给定起始状态与目标，若当前规则下规划失败，则登记一个「目标分歧」问题，
 * 指向规则最不完整的动作（观察最多但未被完全解释）。不凭空编造目标，目标由调用方给出。 */
static inline int ex_curiosity_note_goal(EXCuriosity *c, EXEngine *e, const SYSet *start,
                                         const SYGoal *goal, const uint32_t *objs, int nobjs,
                                         int maxdepth) {
    if (!c || !e || !e->brain || !start || !goal) return 0;
    if (e->nvals <= 0) return 0;
    SYPlan p = sy_plan(e->brain, start, goal, objs, nobjs, e->vals, e->nvals, maxdepth);
    if (p.found) return 0;
    int best_act = -1, best_narg = 0, best_count = 0;
    for (int i = 0; i < e->brain->nobs; ++i) {
        const SYObs *o = &e->brain->obs[i];
        int cnt = 0;
        for (int j = 0; j < e->brain->nobs; ++j)
            if (e->brain->obs[j].act == o->act && e->brain->obs[j].narg == o->narg) cnt++;
        if (cnt > best_count) { best_count = cnt; best_act = o->act; best_narg = o->narg; }
    }
    if (best_act < 0) return 0;
    for (int k = 0; k < c->nq; ++k)
        if (c->q[k].act == best_act && c->q[k].reason == 2) return 0;
    if (c->nq >= EX_QMAX) return 0;
    EXQuestion *q = &c->q[c->nq++];
    memset(q, 0, sizeof *q);
    q->act = best_act;
    q->narg = best_narg;
    q->reason = 2;
    q->interest = 2 + ex_curiosity_interest(e, best_act, best_narg);
    return 1;
}

#endif /* AIP_SDR_EXPERIMENT_H */

/* 内建演示：匿名可控世界（谓词 1=P, 2=Q, 3=Done；动作 0=SetP,1=ClearP,2=SetQ,3=ClearQ,4=Act）。
 * 学习器只通过观察差分归纳，不接收真值；演示打印竞争假设、辨别实验与淘汰日志。 */
static inline int sy_demo_experiment_cli(void) {
    enum { EP_P = 1, EP_Q = 2, EP_DONE = 3 };
    enum { EA_SETP = 0, EA_CLRP = 1, EA_SETQ = 2, EA_CLRQ = 3, EA_ACT = 4 };
    SYBrain *b = (SYBrain *)calloc(1, sizeof(SYBrain));
    if (!b) return 0;
    sy_brain_init(b);
    /* 训练：SetP/ClearP/SetQ/ClearQ 在 4 种组合上；Act 仅「都真」「都假」样本，使 P/Q 共现 */
    for (int i = 1; i <= 6; ++i) {
        for (int mask = 0; mask < 4; ++mask) {
            int p = mask & 1, q = (mask >> 1) & 1;
            SYSet bef;
            sy_set_init(&bef);
            if (p) sy_set_add(&bef, sy_f(EP_P, 1, (uint32_t)i, 0, 0));
            if (q) sy_set_add(&bef, sy_f(EP_Q, 1, (uint32_t)i, 0, 0));
            uint32_t args[1] = { (uint32_t)i };
            for (int act = 0; act < 4; ++act) {
                SYSet a = bef;
                int pp = p, qq = q;
                if (act == EA_SETP) pp = 1;
                if (act == EA_CLRP) pp = 0;
                if (act == EA_SETQ) qq = 1;
                if (act == EA_CLRQ) qq = 0;
                sy_set_init(&a);
                if (pp) sy_set_add(&a, sy_f(EP_P, 1, (uint32_t)i, 0, 0));
                if (qq) sy_set_add(&a, sy_f(EP_Q, 1, (uint32_t)i, 0, 0));
                sy_observe(b, act, 1, args, &bef, &a);
            }
        }
    }
    for (int rep = 0; rep < 2; ++rep) {
        for (int i = 1; i <= 6; ++i) {
            int p = (i == 1 || i == 2), q = (i == 1 || i == 2);
            SYSet bef, aft;
            sy_set_init(&bef);
            if (p) sy_set_add(&bef, sy_f(EP_P, 1, (uint32_t)i, 0, 0));
            if (q) sy_set_add(&bef, sy_f(EP_Q, 1, (uint32_t)i, 0, 0));
            sy_set_init(&aft);
            if (p && q) sy_set_add(&aft, sy_f(EP_DONE, 1, (uint32_t)i, 0, 0));
            uint32_t args[1] = { (uint32_t)i };
            sy_observe(b, EA_ACT, 1, args, &bef, &aft);
        }
    }
    sy_rebuild_all(b);

    EXEngine e;
    ex_init(&e, b);
    ex_add_action(&e, EA_SETP, 1); ex_add_action(&e, EA_CLRP, 1);
    ex_add_action(&e, EA_SETQ, 1); ex_add_action(&e, EA_CLRQ, 1);
    ex_add_action(&e, EA_ACT, 1);
    uint32_t vals[6] = {1, 2, 3, 4, 5, 6};
    ex_set_values(&e, vals, 6);
    int nh = ex_gen_hypotheses(&e, EA_ACT, 1);
    printf("[sdr] exp demo hypotheses=%d\n", nh);
    SYNAMES nm;
    memset(&nm, 0, sizeof nm);
    nm.pred_names[1] = "P"; nm.pred_names[2] = "Q"; nm.pred_names[3] = "Done";
    nm.act_names[0] = "SetP"; nm.act_names[1] = "ClearP"; nm.act_names[2] = "SetQ";
    nm.act_names[3] = "ClearQ"; nm.act_names[4] = "Act";
    for (int i = 0; i < e.nh; ++i) {
        char buf[256];
        sy_format_rule(&e.h[i].rule, &nm, buf, sizeof buf);
        printf("[sdr] hyp %d: %s\n", i, buf);
    }
    /* 匿名世界：1,2 都真；3 仅 P；4 仅 Q；5,6 都无 */
    unsigned char wp[8] = {0}, wq[8] = {0}, wd[8] = {0};
    wp[1] = wq[1] = 1; wp[2] = wq[2] = 1; wp[3] = 1; wq[4] = 1;
    SYSet st;
    sy_set_init(&st);
    for (int i = 1; i <= 6; ++i) {
        if (wp[i]) sy_set_add(&st, sy_f(EP_P, 1, (uint32_t)i, 0, 0));
        if (wq[i]) sy_set_add(&st, sy_f(EP_Q, 1, (uint32_t)i, 0, 0));
    }
    int rounds = 0;
    while (ex_remaining(&e) > 1 && rounds < 8) {
        EXPlan plan;
        if (!ex_choose_experiment(&e, &st, &plan)) { e.undetermined = 1; break; }
        /* 真实执行：Act 成功当且仅当 P&&Q */
        SYSet aft;
        for (int k = 0; k < plan.path_len; ++k) {
            int a = plan.path_act[k], x = (int)plan.path_args[k][0];
            if (a == EA_SETP) wp[x] = 1;
            if (a == EA_CLRP) wp[x] = 0;
            if (a == EA_SETQ) wq[x] = 1;
            if (a == EA_CLRQ) wq[x] = 0;
        }
        int x = (int)plan.args[0];
        sy_set_init(&aft);
        for (int i = 1; i <= 6; ++i) {
            if (wp[i]) sy_set_add(&aft, sy_f(EP_P, 1, (uint32_t)i, 0, 0));
            if (wq[i]) sy_set_add(&aft, sy_f(EP_Q, 1, (uint32_t)i, 0, 0));
            if (wd[i]) sy_set_add(&aft, sy_f(EP_DONE, 1, (uint32_t)i, 0, 0));
        }
        int ok = 1;
        if (plan.act == EA_ACT) {
            if (wp[x] && wq[x]) { wd[x] = 1; ok = 1; }
            else ok = 0;
            sy_set_init(&aft);
            for (int i = 1; i <= 6; ++i) {
                if (wp[i]) sy_set_add(&aft, sy_f(EP_P, 1, (uint32_t)i, 0, 0));
                if (wq[i]) sy_set_add(&aft, sy_f(EP_Q, 1, (uint32_t)i, 0, 0));
                if (wd[i]) sy_set_add(&aft, sy_f(EP_DONE, 1, (uint32_t)i, 0, 0));
            }
        }
        for (int k = 0; k < plan.path_len; ++k) {
            int a = plan.path_act[k];
            (void)a;
        }
        /* 复用 ex_run 的日志逻辑：直接内联一个简化执行 */
        EXLog *lg = &e.log[e.nlog < e.max_log ? e.nlog : e.max_log - 1];
        memset(lg, 0, sizeof *lg);
        lg->round = e.nlog + 1;
        lg->nh_before = e.nh;
        lg->act = plan.act; lg->narg = plan.narg;
        for (int q = 0; q < 3; ++q) lg->args[q] = plan.args[q];
        lg->path_len = plan.path_len;
        for (int k = 0; k < plan.path_len; ++k) {
            lg->path_act[k] = plan.path_act[k];
            for (int q = 0; q < 3; ++q) lg->path_args[k][q] = plan.path_args[k][q];
        }
        lg->observed_ok = ok;
        int remain = 0;
        for (int i = 0; i < e.nh; ++i) {
            if (e.h[i].eliminated) continue;
            if (e.h[i].rule.act != plan.act) { remain++; lg->consistent[i] = 1; continue; }
            SYSet pred;
            int pok = ex_predict(&e.h[i], &st, plan.act, plan.narg, plan.args, &pred);
            int consistent = (pok == ok) && sy_set_eq(&pred, &aft);
            lg->consistent[i] = consistent;
            if (!consistent) { e.h[i].eliminated = 1; e.h[i].contradiction++; lg->elim_id[lg->n_elim++] = e.h[i].id; }
            else { e.h[i].support++; remain++; }
        }
        lg->nh_after = remain;
        if (e.nlog < e.max_log) e.nlog++;
        st = aft;
        rounds++;
    }
    printf("[sdr] exp demo rounds=%d remaining=%d undetermined=%d\n",
           rounds, ex_remaining(&e), e.undetermined);
    int survivor = -1;
    for (int i = 0; i < e.nh; ++i) if (!e.h[i].eliminated) survivor = i;
    if (survivor >= 0) {
        char buf[256];
        sy_format_rule(&e.h[survivor].rule, &nm, buf, sizeof buf);
        printf("[sdr] exp demo survivor: %s\n", buf);
    }
    free(b);
    return ex_remaining(&e) == 1;
}
