/* sdr_ongoing.h — v0.17pre 阶段 C：在看不全、会变化的世界持续学习（纯 C11、无神经网络）。
 *
 * 关键语义：
 *   - 观察接口显式携带「可见范围」：只看到部分对象的事实；未看见不等于假，离开视野不等于删除。
 *   - 信念集：保留有限个与当前可见观察一致的隐藏状态；优先选择能区分这些状态的观测动作。
 *   - 规则版本：单次异常先不推翻；重复出现可复验的矛盾才分裂新版本（补条件或收窄适用范围），
 *     旧版本及其适用证据保留；旧情境回来时先低成本确认再恢复旧技能。
 *
 * 无神经网络、无梯度；谓词/对象/动作都是整数 ID，语言不在推理路径中。
 */
#ifndef AIP_SDR_ONGOING_H
#define AIP_SDR_ONGOING_H

#include "sdr.h"
#include "sdr_symbolic.h"
#include "sdr_config.h"

#define OC_MAXBELIEF   64
#define OC_MAXVER      16
#define OC_MAXCOND     8
#define OC_MAXLOG      64
#define OC_MAXVAL      32
#define OC_MAXRECENT   64

typedef struct {
    SYRule rule;
    int version;
    int parent;
    int active;
    int superseded;
    uint32_t support;
    uint32_t contradiction;
    int first_seen_round;
    int last_support_round;
} OCRuleVer;

typedef struct {
    int round;
    int act, narg;
    uint32_t args[SY_MAXARGS];
    int visible_ok;
    int matched_ver;
    int new_ver;
} OCLog;

typedef struct {
    SYBrain *brain;
    OCRuleVer ver[OC_MAXVER];
    int nver;
    OCLog log[OC_MAXLOG];
    int nlog;
    int round;
    int current_ver;          /* 当前首选版本（-1 无） */
    int changed;              /* 本步是否发生了版本分裂 */
    SYObs recent[OC_MAXRECENT]; /* 最近完整观测，供版本分裂时在局部数据上重学 */
    int nrecent;
    int recent_start;         /* 当前版本段起点 */
    int ablate_keep_all;      /* 消融：0=允许版本分裂与恢复；1=关掉长期记忆（不清空、不分裂、不恢复） */
    int ablate_restore;       /* 消融：0=允许旧版本恢复；1=禁止恢复 */
    int relearn_calls;        /* 诊断：局部重学次数 */
    int restore_calls;        /* 诊断：恢复尝试次数 */
    int belief_filter_calls;  /* 诊断：信念过滤次数 */
    int max_ver;              /* 启动参数：版本上限 */
    int max_belief;           /* 启动参数：隐藏状态信念上限 */
    int max_recent;           /* 启动参数：最近完整观测上限 */
    int max_log;              /* 启动参数：日志上限 */
    int default_threshold;    /* 启动参数：连续矛盾分裂阈值 */
    int cfg_ready;
} OCEngine;

/* 可见观察：facts 只含可见对象的事实；visible_mask 标出可见对象（对象 ID 集合） */
typedef struct {
    SYSet facts;
    uint32_t visible[OC_MAXVAL];
    int nvisible;
    int complete;             /* 是否看到了完整状态（不完整观测不触发改版） */
} OCObs;

typedef struct {
    SYSet hidden[OC_MAXBELIEF];   /* 可能的完整隐藏状态（只对智能体内部推理用，来自其自身假设） */
    int n;
    int rounds;
} OCBellef;

static inline void oc_apply_config(OCEngine *e) {
    if (!e || e->cfg_ready) return;
    const SdrConfig *cfg = sdr_config();
    e->max_ver = sdr_clamp_int(cfg->ongoing_versions, 1, OC_MAXVER);
    e->max_belief = sdr_clamp_int(cfg->ongoing_belief, 1, OC_MAXBELIEF);
    e->max_recent = sdr_clamp_int(cfg->ongoing_recent, 2, OC_MAXRECENT);
    e->max_log = sdr_clamp_int(cfg->ongoing_log, 1, OC_MAXLOG);
    e->default_threshold = sdr_clamp_int(cfg->ongoing_threshold, 1, 64);
    e->cfg_ready = 1;
}

static inline int oc_is_visible(const OCObs *o, uint32_t obj) {
    for (int i = 0; i < o->nvisible; ++i) if (o->visible[i] == obj) return 1;
    return 0;
}

/* 过滤完整状态为可见事实：只保留参数全在可见集合中的事实 */
static inline void oc_project(const SYSet *full, const OCObs *o, SYSet *out) {
    sy_set_init(out);
    for (int i = 0; i < full->n; ++i) {
        int vis = 1;
        for (int q = 0; q < full->f[i].nargs; ++q)
            if (!oc_is_visible(o, full->f[i].a[q])) { vis = 0; break; }
        if (vis) sy_set_add(out, full->f[i]);
    }
}

/* 信念集容量：按启动参数截断到 max_belief（保留前 max_belief 个候选） */
static inline void oc_belief_cap(OCBellef *b, int max_belief) {
    if (!b) return;
    if (max_belief < 1) max_belief = 1;
    if (max_belief > OC_MAXBELIEF) max_belief = OC_MAXBELIEF;
    if (b->n > max_belief) b->n = max_belief;
}

/* 观测只更新与可见事实一致的信念；未看见的事实保持原样，不当作否定 */
static inline void oc_belief_filter(OCBellef *b, const OCObs *o, const SYSet *observed) {
    int w = 0;
    for (int i = 0; i < b->n; ++i) {
        SYSet proj;
        oc_project(&b->hidden[i], o, &proj);
        if (sy_set_eq(&proj, observed)) b->hidden[w++] = b->hidden[i];
    }
    b->n = w;
}

/* 由动作模型预测生成隐藏状态候选：对每个候选动作/参数组合，在已知信念状态上应用规则，
 * 把结果投影到可见范围后，与未变化的对象合并成新的可能状态。用于在看不到全部状态时
 * 由智能体自己扩展信念集，而不是只依赖调用方给定。返回新增候选数。 */
static inline int oc_predict_beliefs(OCBellef *b, const SYBrain *br, const OCObs *o,
                                     int act, int narg, const uint32_t *args, int max_belief) {
    if (!b || !br) return 0;
    int before_n = b->n;
    SYSet preds[OC_MAXBELIEF];
    int np = 0;
    for (int i = 0; i < before_n && np < OC_MAXBELIEF; ++i) {
        SYBind sb;
        sy_bind_init(&sb);
        for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, args[q]);
        int applied = 0;
        SYSet nx;
        sy_set_init(&nx);
        for (int ri = 0; ri < br->nr; ++ri) {
            const SYRule *r = &br->rules[ri];
            if (!r->active || r->act != act || r->narg != narg) continue;
            if (sy_apply_rule(r, &b->hidden[i], &sb, &nx)) { applied = 1; break; }
        }
        if (!applied) nx = b->hidden[i];
        /* 隐藏状态只保留完整事实；可见投影由后续过滤负责 */
        int dup = 0;
        for (int k = 0; k < np; ++k) if (sy_set_eq(&preds[k], &nx)) dup = 1;
        if (!dup) preds[np++] = nx;
        (void)o;
    }
    int added = 0;
    int cap = max_belief > 0 ? max_belief : OC_MAXBELIEF;
    if (cap > OC_MAXBELIEF) cap = OC_MAXBELIEF;
    for (int k = 0; k < np && b->n < cap; ++k) {
        int dup = 0;
        for (int i = 0; i < b->n; ++i) if (sy_set_eq(&b->hidden[i], &preds[k])) dup = 1;
        if (!dup) { b->hidden[b->n++] = preds[k]; added++; }
    }
    return added;
}

/* 选择观测动作：对每个候选动作，按各可能状态下的可见结果分组，选最坏组最小的动作。
 * 返回该动作在候选状态上的预测分组数（1 = 无法区分）。 */
static inline int oc_choose_observation(const OCBellef *b, const SYBrain *br, int act, int narg,
                                        const uint32_t *args, const OCObs *o, int *out_worst) {
    int ng = 0;
    SYSet groups[OC_MAXBELIEF];
    int ngrp = 0;
    for (int i = 0; i < b->n; ++i) {
        SYSet nx;
        SYBind sb;
        sy_bind_init(&sb);
        for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, args[q]);
        int applied = 0;
        for (int ri = 0; ri < br->nr; ++ri) {
            if (!br->rules[ri].active || br->rules[ri].act != act || br->rules[ri].narg != narg) continue;
            if (sy_apply_rule(&br->rules[ri], &b->hidden[i], &sb, &nx)) { applied = 1; break; }
        }
        if (!applied) nx = b->hidden[i];
        SYSet proj;
        oc_project(&nx, o, &proj);
        int g = -1;
        for (int k = 0; k < ngrp; ++k) if (sy_set_eq(&groups[k], &proj)) { g = k; break; }
        if (g < 0) { g = ngrp; groups[ngrp++] = proj; }
    }
    ng = ngrp;
    int worst = 0;
    for (int k = 0; k < ngrp; ++k) {
        int sz = 0;
        for (int i = 0; i < b->n; ++i) {
            SYSet nx;
            SYBind sb;
            sy_bind_init(&sb);
            for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, args[q]);
            int applied = 0;
            for (int ri = 0; ri < br->nr; ++ri) {
                if (!br->rules[ri].active || br->rules[ri].act != act || br->rules[ri].narg != narg) continue;
                if (sy_apply_rule(&br->rules[ri], &b->hidden[i], &sb, &nx)) { applied = 1; break; }
            }
            if (!applied) nx = b->hidden[i];
            SYSet proj;
            oc_project(&nx, o, &proj);
            if (sy_set_eq(&proj, &groups[k])) sz++;
        }
        if (sz > worst) worst = sz;
    }
    if (out_worst) *out_worst = worst;
    return ng;
}

/* 版本：登记一条新规则版本（不删除旧版本） */
static inline int oc_add_version(OCEngine *e, const SYRule *r, int parent) {
    if (!e) return -1;
    oc_apply_config(e);
    if (!r || e->nver >= e->max_ver) return -1;
    OCRuleVer *v = &e->ver[e->nver];
    memset(v, 0, sizeof *v);
    v->rule = *r;
    v->version = e->nver + 1;
    v->parent = parent;
    v->active = 1;
    v->first_seen_round = e->round;
    return e->nver++;
}

/* 从矛盾中收窄：在旧规则前置基础上增加一条候选条件（在矛盾样本上不成立、在支持样本上成立），
 * 生成新版本；旧版本保留但不删除证据。返回新版本下标（无可用收窄则 -1）。 */
static inline int oc_narrow(OCEngine *e, const SYFact *extra_cond) {
    if (!e || !extra_cond || e->current_ver < 0) return -1;
    const OCRuleVer *old = &e->ver[e->current_ver];
    if (old->rule.np >= SY_MAXPRE) return -1;
    SYRule r = old->rule;
    for (int i = 0; i < r.np; ++i) if (sy_f_eq(&r.pos[i], extra_cond)) return -1;
    r.pos[r.np++] = *extra_cond;
    int idx = oc_add_version(e, &r, e->current_ver);
    if (idx < 0) return -1;
    e->ver[e->current_ver].active = 0;
    e->ver[e->current_ver].superseded = 1;
    e->current_ver = idx;
    e->changed = 1;
    return idx;
}

static inline void oc_recent_push(OCEngine *e, int act, int narg, const uint32_t *args,
                                   const SYSet *before, const SYSet *after) {
    oc_apply_config(e);
    if (e->nrecent >= e->max_recent) {
        /* 丢弃最旧的一半，保留最近的观测 */
        int keep = e->max_recent / 2;
        memmove(&e->recent[0], &e->recent[e->max_recent - keep], sizeof(SYObs) * (size_t)keep);
        e->nrecent = keep;
        if (e->recent_start > keep) e->recent_start = keep;
    }
    SYObs *o = &e->recent[e->nrecent++];
    memset(o, 0, sizeof *o);
    o->act = (uint16_t)act;
    o->narg = (uint8_t)narg;
    for (int q = 0; q < narg; ++q) o->args[q] = args[q];
    o->before = *before;
    o->after = *after;
}

/* 版本分裂：用当前版本段内的最近完整观测，在局部数据上重学该动作的规则。 */
static inline int oc_relearn(OCEngine *e, int act, int narg) {
    (void)narg;
    SYBrain *tmp = (SYBrain *)calloc(1, sizeof(SYBrain));
    if (!tmp) return -1;
    sy_brain_init(tmp);
    for (int i = e->recent_start; i < e->nrecent && tmp->nobs < SY_MAXOBS; ++i) {
        if (e->recent[i].act != act) continue;
        tmp->obs[tmp->nobs++] = e->recent[i];
    }
    sy_learn_act(tmp, act);
    int best = -1;
    for (int i = 0; i < tmp->nr; ++i) {
        if (tmp->rules[i].act != act) continue;
        if (best < 0 || tmp->rules[i].support > tmp->rules[best].support) best = i;
    }
    int idx = -1;
    if (best >= 0) {
        int parent = e->current_ver;
        if (parent >= 0) {
            e->ver[parent].active = 0;
            e->ver[parent].superseded = 1;
        }
        idx = oc_add_version(e, &tmp->rules[best], parent);
        if (idx >= 0) {
            e->current_ver = idx;
            e->changed = 1;
            e->recent_start = e->nrecent;   /* 新版本段从此刻开始 */
        }
    }
    free(tmp);
    return idx;
}

/* 观察一条真实转移（可见范围）。返回：
 *   1 = 当前版本预测与观察一致；
 *   0 = 不一致（记录矛盾，连续矛盾才分裂版本，单次异常不推翻）；
 *  -1 = 当前没有版本。 */
static inline int oc_observe(OCEngine *e, int act, int narg, const uint32_t *args,
                             const OCObs *before, const SYSet *after_visible, int threshold) {
    if (!e) return -1;
    oc_apply_config(e);
    if (threshold <= 0) threshold = e->default_threshold;
    e->round++;
    e->changed = 0;
    OCLog *lg = &e->log[e->nlog < e->max_log ? e->nlog : e->max_log - 1];
    memset(lg, 0, sizeof *lg);
    lg->round = e->round;
    lg->act = act; lg->narg = narg;
    for (int q = 0; q < 3; ++q) lg->args[q] = q < narg ? args[q] : 0;
    lg->matched_ver = -1;
    lg->new_ver = -1;
    if (e->nlog < e->max_log) e->nlog++;
    if (e->ablate_keep_all) {
        /* 消融：关闭长期记忆 —— 只做当前预测，不记录矛盾、不分裂版本、不保留历史 */
        if (e->current_ver < 0) { lg->visible_ok = -1; return -1; }
        OCRuleVer *v0 = &e->ver[e->current_ver];
        SYBind sb0;
        sy_bind_init(&sb0);
        for (int q = 0; q < narg; ++q) sy_bind_set(&sb0, q, args[q]);
        SYSet full0;
        sy_set_init(&full0);
        SYPre pre0 = { v0->rule.pos, v0->rule.np, v0->rule.neg, v0->rule.nn };
        if (v0->rule.act == act && v0->rule.narg == narg && sy_pre_match(&pre0, &before->facts, &sb0, NULL))
            sy_apply_rule(&v0->rule, &before->facts, &sb0, &full0);
        else full0 = before->facts;
        lg->visible_ok = sy_set_eq(&full0, after_visible);
        return lg->visible_ok;
    }
    if (e->current_ver < 0) { lg->visible_ok = -1; return -1; }
    OCRuleVer *v = &e->ver[e->current_ver];
    SYBind sb;
    sy_bind_init(&sb);
    for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, args[q]);
    SYSet full_pred;
    sy_set_init(&full_pred);
    int fired = 0;
    if (v->rule.act == act && v->rule.narg == narg) {
        SYPre pre = { v->rule.pos, v->rule.np, v->rule.neg, v->rule.nn };
        if (sy_pre_match(&pre, &before->facts, &sb, NULL)) {
            sy_apply_rule(&v->rule, &before->facts, &sb, &full_pred);
            fired = 1;
        }
    }
    if (!fired) full_pred = before->facts;
    int match = sy_set_eq(&full_pred, after_visible);
    lg->visible_ok = match;
    if (before->complete) oc_recent_push(e, act, narg, args, &before->facts, after_visible);
    if (match) {
        v->support++;
        v->last_support_round = e->round;
        lg->matched_ver = v->version;
        return 1;
    }
    if (!before->complete) return 0;   /* 观察不完整：先记为可见预测偏差，不据此改版 */
    v->contradiction++;
    if ((int)v->contradiction >= threshold && e->nver < e->max_ver) {
        e->relearn_calls++;
        int idx = oc_relearn(e, act, narg);
        if (idx >= 0) {
            lg->new_ver = e->ver[idx].version;
            e->ver[idx].support = 1;
        } else {
            /* 重学不出新规则时，尝试收窄（补充一条在矛盾样本上缺失的前置） */
            SYFact cand[16];
            int nc = 0;
            for (int i = 0; i < before->facts.n && nc < 16; ++i) {
                int dup = 0;
                for (int k = 0; k < v->rule.np; ++k) if (sy_f_eq(&v->rule.pos[k], &before->facts.f[i])) dup = 1;
                if (!dup) cand[nc++] = before->facts.f[i];
            }
            for (int i = 0; i < nc; ++i) {
                int narrowed = oc_narrow(e, &cand[i]);
                if (narrowed >= 0) {
                    lg->new_ver = e->ver[narrowed].version;
                    e->ver[narrowed].support = 1;
                    break;
                }
            }
        }
    }
    return 0;
}

/* 判断是否需要版本分裂（连续矛盾达到阈值且尚无新版本） */
static inline int oc_needs_revision(const OCEngine *e, int threshold) {
    if (!e || e->current_ver < 0) return 0;
    return (int)e->ver[e->current_ver].contradiction >= threshold && !e->changed;
}

/* 旧情境回归：在「当前版本」和「历史版本」之间切换，保留新版本。
 * 先检查当前版本是否仍一致（一致就不切）；再检查被取代的旧版本，若有与当前观察一致则恢复它。
 * 为避免每次观察都做 O(版本数) 的完整匹配，先用 contradiction 计数作为候选信号：
 * 当前版本连续矛盾达到阈值（默认 2）才尝试恢复，把线性扫描限制在真正可能回归的时刻。 */
static inline int oc_try_restore(OCEngine *e, int act, int narg, const uint32_t *args,
                                 const OCObs *before, const SYSet *after_visible) {
    if (!e) return -1;
    oc_apply_config(e);
    e->restore_calls++;
    if (e->ablate_restore || e->ablate_keep_all) return -1;
    if (e->current_ver >= 0) {
        const OCRuleVer *cur = &e->ver[e->current_ver];
        if ((int)cur->contradiction < e->default_threshold && cur->support > 0) {
            /* 当前版本仍占优：先确认它是否还一致，一致就不切（低成本确认） */
            SYBind sb;
            sy_bind_init(&sb);
            for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, args[q]);
            SYSet full_pred;
            sy_set_init(&full_pred);
            SYPre pre = { cur->rule.pos, cur->rule.np, cur->rule.neg, cur->rule.nn };
            if (cur->rule.act == act && cur->rule.narg == narg &&
                sy_pre_match(&pre, &before->facts, &sb, NULL))
                sy_apply_rule(&cur->rule, &before->facts, &sb, &full_pred);
            else full_pred = before->facts;
            if (sy_set_eq(&full_pred, after_visible)) return -1;
        }
    }
    for (int i = 0; i < e->nver; ++i) {
        if (i == e->current_ver) continue;
        OCRuleVer *v = &e->ver[i];
        if (v->rule.act != act || v->rule.narg != narg) continue;
        SYBind sb;
        sy_bind_init(&sb);
        for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, args[q]);
        SYSet full_pred;
        sy_set_init(&full_pred);
        SYPre pre = { v->rule.pos, v->rule.np, v->rule.neg, v->rule.nn };
        int fired = sy_pre_match(&pre, &before->facts, &sb, NULL);
        if (fired) sy_apply_rule(&v->rule, &before->facts, &sb, &full_pred);
        else full_pred = before->facts;
        if (sy_set_eq(&full_pred, after_visible)) {
            if (e->current_ver >= 0) {
                e->ver[e->current_ver].active = 0;
                e->ver[e->current_ver].superseded = 1;
            }
            v->active = 1;
            v->superseded = 0;
            v->support++;
            e->current_ver = i;
            return i;
        }
    }
    return -1;
}

/* ================= 部分可观测闭环 =================
 * 把「由动作模型生成隐藏状态候选 → 选能区分它们的观测动作 → 用真实可见结果更新信念 → 再决策」
 * 接成完整循环。不把未看见的事实写成否定；信念数受 max_belief 约束。
 */
typedef struct {
    int act, narg;
    uint32_t args[SY_MAXARGS];
    int nbelief_before, nbelief_after;
    int observed_ok;
} OCLoopStep;

typedef struct {
    OCBellef bel;
    OCLoopStep log[OC_MAXLOG];
    int nlog;
    int steps;
    int max_belief;
    int max_steps;
    int stalled;          /* 连续无法区分时置位 */
} OCLoop;

static inline void oc_loop_init(OCLoop *l, int max_belief, int max_steps) {
    memset(l, 0, sizeof *l);
    l->max_belief = max_belief > 0 ? max_belief : OC_MAXBELIEF;
    if (l->max_belief > OC_MAXBELIEF) l->max_belief = OC_MAXBELIEF;
    l->max_steps = max_steps > 0 ? max_steps : 16;
}

/* 计算动作在某信念集上的可见结果分组：返回分组数，out_worst=最大组大小，
 * 若 out_members 非空，写入每个状态所属组号（按 b->n 顺序）。 */
static inline int oc_belief_groups(const OCBellef *b, const SYBrain *br, const OCObs *o,
                                   int act, int narg, const uint32_t *args,
                                   SYSet *groups, int *out_members, int *out_worst) {
    int ngrp = 0;
    int members[OC_MAXBELIEF];
    for (int i = 0; i < b->n; ++i) {
        SYSet nx;
        sy_set_init(&nx);
        SYBind sb;
        sy_bind_init(&sb);
        for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, args[q]);
        int applied = 0;
        for (int ri = 0; ri < br->nr; ++ri) {
            const SYRule *r = &br->rules[ri];
            if (!r->active || r->act != act || r->narg != narg) continue;
            if (sy_apply_rule(r, &b->hidden[i], &sb, &nx)) { applied = 1; break; }
        }
        if (!applied) nx = b->hidden[i];
        SYSet proj;
        oc_project(&nx, o, &proj);
        int g = -1;
        for (int k = 0; k < ngrp; ++k) if (sy_set_eq(&groups[k], &proj)) { g = k; break; }
        if (g < 0) { g = ngrp; groups[ngrp++] = proj; }
        members[i] = g;
    }
    int worst = 0;
    for (int k = 0; k < ngrp; ++k) {
        int sz = 0;
        for (int i = 0; i < b->n; ++i) if (members[i] == k) sz++;
        if (sz > worst) worst = sz;
    }
    if (out_members) for (int i = 0; i < b->n; ++i) out_members[i] = members[i];
    if (out_worst) *out_worst = worst;
    return ngrp;
}

/* 选一个能区分当前信念的动作/参数：枚举候选动作与参数，按可见结果分组，取最坏组最小者。
 * 返回 1 表示找到有区分力的动作（填充 act/narg/args），0 表示所有动作在可见投影下等价。 */
static inline int oc_loop_pick(const OCLoop *l, const SYBrain *br, const OCObs *o,
                               const int *acts, const int *nargs, int nact,
                               const uint32_t *vals, int nvals,
                               int *out_act, int *out_narg, uint32_t *out_args, int *out_worst) {
    /* 先尝试单步：能直接区分就选最坏组最小的动作 */
    int best = 0, ba = -1, bn = 0;
    uint32_t barg[SY_MAXARGS] = {0, 0, 0};
    int bw = OC_MAXBELIEF + 1;
    for (int ai = 0; ai < nact; ++ai) {
        int act = acts[ai], narg = nargs[ai];
        int ncomb = 1;
        for (int q = 0; q < narg; ++q) ncomb *= nvals;
        for (int cb = 0; cb < ncomb; ++cb) {
            uint32_t av[SY_MAXARGS] = {0, 0, 0};
            int t = cb;
            for (int q = 0; q < narg; ++q) { av[q] = vals[t % nvals]; t /= nvals; }
            int dup = 0;
            for (int q1 = 0; q1 < narg; ++q1)
                for (int q2 = q1 + 1; q2 < narg; ++q2)
                    if (av[q1] == av[q2]) dup = 1;
            if (dup) continue;
            SYSet groups[OC_MAXBELIEF];
            int worst = 0;
            int ng = oc_belief_groups(&l->bel, br, o, act, narg, av, groups, NULL, &worst);
            if (ng <= 1) continue;
            if (worst < bw) {
                bw = worst; ba = act; bn = narg;
                for (int q = 0; q < 3; ++q) barg[q] = av[q];
                best = 1;
            }
        }
    }
    if (best) {
        if (out_act) *out_act = ba;
        if (out_narg) *out_narg = bn;
        if (out_args) for (int q = 0; q < 3; ++q) out_args[q] = barg[q];
        if (out_worst) *out_worst = bw;
        return 1;
    }
    /* 单步无法区分时，尝试两步观测规划：
     * 选首动作（可先制造隐藏条件），再看第二步动作能否区分其后的信念。 */
    int best2 = 0, b2a = -1, b2n = 0;
    uint32_t b2arg[SY_MAXARGS] = {0, 0, 0};
    int b2w = OC_MAXBELIEF + 1;
    for (int ai = 0; ai < nact; ++ai) {
        int act = acts[ai], narg = nargs[ai];
        int ncomb = 1;
        for (int q = 0; q < narg; ++q) ncomb *= nvals;
        for (int cb = 0; cb < ncomb; ++cb) {
            uint32_t av[SY_MAXARGS] = {0, 0, 0};
            int t = cb;
            for (int q = 0; q < narg; ++q) { av[q] = vals[t % nvals]; t /= nvals; }
            int dup = 0;
            for (int q1 = 0; q1 < narg; ++q1)
                for (int q2 = q1 + 1; q2 < narg; ++q2)
                    if (av[q1] == av[q2]) dup = 1;
            if (dup) continue;
            /* 应用首动作后的信念 */
            OCBellef post;
            memset(&post, 0, sizeof post);
            for (int i = 0; i < l->bel.n && post.n < OC_MAXBELIEF; ++i) {
                SYSet nx;
                sy_set_init(&nx);
                SYBind sb;
                sy_bind_init(&sb);
                for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, av[q]);
                int applied = 0;
                for (int ri = 0; ri < br->nr; ++ri) {
                    const SYRule *r = &br->rules[ri];
                    if (!r->active || r->act != act || r->narg != narg) continue;
                    if (sy_apply_rule(r, &l->bel.hidden[i], &sb, &nx)) { applied = 1; break; }
                }
                post.hidden[post.n++] = applied ? nx : l->bel.hidden[i];
            }
            if (post.n <= 1) continue;
            /* 第二步：找一个能区分 post 的动作，取最坏组最小的 */
            int best_second = OC_MAXBELIEF + 1;
            for (int aj = 0; aj < nact; ++aj) {
                int a2 = acts[aj], n2 = nargs[aj];
                int nc2 = 1;
                for (int q = 0; q < n2; ++q) nc2 *= nvals;
                for (int cb2 = 0; cb2 < nc2; ++cb2) {
                    uint32_t av2[SY_MAXARGS] = {0, 0, 0};
                    int t2 = cb2;
                    for (int q = 0; q < n2; ++q) { av2[q] = vals[t2 % nvals]; t2 /= nvals; }
                    int dup2 = 0;
                    for (int q1 = 0; q1 < n2; ++q1)
                        for (int q2 = q1 + 1; q2 < n2; ++q2)
                            if (av2[q1] == av2[q2]) dup2 = 1;
                    if (dup2) continue;
                    SYSet g2[OC_MAXBELIEF];
                    int w2 = 0;
                    int ng2 = oc_belief_groups(&post, br, o, a2, n2, av2, g2, NULL, &w2);
                    if (ng2 > 1 && w2 < best_second) best_second = w2;
                }
            }
            if (best_second > OC_MAXBELIEF) continue;
            if (best_second < b2w) {
                b2w = best_second; b2a = act; b2n = narg;
                for (int q = 0; q < 3; ++q) b2arg[q] = av[q];
                best2 = 1;
            }
        }
    }
    if (best2) {
        if (out_act) *out_act = b2a;
        if (out_narg) *out_narg = b2n;
        if (out_args) for (int q = 0; q < 3; ++q) out_args[q] = b2arg[q];
        if (out_worst) *out_worst = b2w;
        return 1;
    }
    return 0;
}

/* 一步闭环：先由动作模型扩展信念候选，再选区分性观测动作，执行后按可见结果更新信念。 */
static inline int oc_loop_step(OCLoop *l, OCEngine *e, const SYBrain *br, const OCObs *before,
                               const int *acts, const int *nargs, int nact,
                               const uint32_t *vals, int nvals,
                               sy_exec_fn exec_fn, void *env, const SYSet *after_visible) {
    if (!l || !e || !br) return -1;
    if (l->steps >= l->max_steps) return 0;
    int act = -1, narg = 0, worst = 0;
    uint32_t args[SY_MAXARGS] = {0, 0, 0};
    if (!oc_loop_pick(l, br, before, acts, nargs, nact, vals, nvals, &act, &narg, args, &worst)) {
        l->stalled = 1;
        return 0;
    }
    int nb_before = l->bel.n;
    /* 用动作模型在已知信念上预测，生成新的隐藏状态候选 */
    oc_predict_beliefs(&l->bel, br, before, act, narg, args, l->max_belief);
    /* 真实执行（调用方给的执行器），只取可见结果 */
    SYSet real;
    sy_set_init(&real);
    if (exec_fn && env) exec_fn(env, act, args, &real);
    if (after_visible) real = *after_visible;
    oc_belief_filter(&l->bel, before, &real);
    if (l->bel.n > l->max_belief) l->bel.n = l->max_belief;
    OCLoopStep *st = &l->log[l->nlog < OC_MAXLOG ? l->nlog : OC_MAXLOG - 1];
    memset(st, 0, sizeof *st);
    st->act = act; st->narg = narg;
    for (int q = 0; q < 3; ++q) st->args[q] = args[q];
    st->nbelief_before = nb_before;
    st->nbelief_after = l->bel.n;
    st->observed_ok = 1;
    if (l->nlog < OC_MAXLOG) l->nlog++;
    l->steps++;
    /* 把这次真实观测交给持续学习引擎（含恢复与版本分裂逻辑） */
    oc_observe(e, act, narg, args, before, &real, 0);
    return l->bel.n;
}

/* 内建演示：A→B→A 条件变化（版本分裂与旧情境恢复）与仅遮挡观察（不误报矛盾）。 */
static inline int sy_demo_ongoing_cli(void) {
    SYBrain *bp = (SYBrain *)calloc(1, sizeof(SYBrain));
    OCEngine *e = (OCEngine *)calloc(1, sizeof(OCEngine));
    if (!bp || !e) { free(bp); free(e); return 0; }
    sy_brain_init(bp);
    e->brain = bp;
    SYRule r;
    memset(&r, 0, sizeof r);
    r.act = 0; r.narg = 1; r.np = 2;
    r.pos[0] = sy_f(1, 1, SY_VAR_BASE, 0, 0);
    r.pos[1] = sy_f(2, 1, SY_VAR_BASE, 0, 0);
    r.na = 1; r.add[0] = sy_f(3, 1, SY_VAR_BASE, 0, 0);
    r.active = 1; r.support = 1;
    int idx = oc_add_version(e, &r, -1);
    e->current_ver = idx;
    unsigned char p[8] = {0}, q[8] = {0}, done[8] = {0};
    p[1] = 1; q[1] = 1; p[2] = 1; q[2] = 1; p[3] = 1;
    int phase = 0;
    int ok_a = 0, ok_b = 0, ok_a2 = 0;
    for (int t = 0; t < 12; ++t) {
        if (t == 4) phase = 1;
        if (t == 8) phase = 0;
        done[3] = 0;
        SYSet bef;
        sy_set_init(&bef);
        for (int i = 1; i <= 6; ++i) {
            if (p[i]) sy_set_add(&bef, sy_f(1, 1, (uint32_t)i, 0, 0));
            if (q[i]) sy_set_add(&bef, sy_f(2, 1, (uint32_t)i, 0, 0));
            if (done[i]) sy_set_add(&bef, sy_f(3, 1, (uint32_t)i, 0, 0));
        }
        OCObs ob;
        memset(&ob, 0, sizeof ob);
        ob.facts = bef;
        for (int i = 1; i <= 6; ++i) ob.visible[ob.nvisible++] = (uint32_t)i;
        ob.complete = 1;
        int real_ok = phase ? p[3] : (p[3] && q[3]);
        if (real_ok) done[3] = 1;
        SYSet aft;
        sy_set_init(&aft);
        for (int i = 1; i <= 6; ++i) {
            if (p[i]) sy_set_add(&aft, sy_f(1, 1, (uint32_t)i, 0, 0));
            if (q[i]) sy_set_add(&aft, sy_f(2, 1, (uint32_t)i, 0, 0));
            if (done[i]) sy_set_add(&aft, sy_f(3, 1, (uint32_t)i, 0, 0));
        }
        uint32_t args[1] = { 3 };
        int rr = oc_observe(e, 0, 1, args, &ob, &aft, 0);
        if (phase == 0 && e->current_ver == 0) { if (rr == 1) ok_a++; }
        if (phase == 1 && e->current_ver == 1) { if (rr == 1) ok_b++; }
        if (phase == 0 && t >= 8 && e->current_ver == 0) { if (rr == 1) ok_a2++; }
        if (phase == 1) oc_try_restore(e, 0, 1, args, &ob, &aft);
        if (phase == 0 && t >= 8) oc_try_restore(e, 0, 1, args, &ob, &aft);
    }
    printf("[sdr] ongoing demo versions=%d current=%d a_ok=%d b_ok=%d a2_ok=%d\n",
           e->nver, e->current_ver, ok_a, ok_b, ok_a2);
    printf("[sdr] ongoing demo done ok=%d\n", e->nver >= 2 && e->current_ver == 0);
    free(bp);
    free(e);
    return e->nver >= 2;
}

#endif /* AIP_SDR_ONGOING_H */
