/* sdr_concept3.h — v0.17a 第五层：自主概念形成（从连续交互流中发现可复用的时间条件）。
 *
 * 不预写领域规则：只接收事件流（act, args, before, after）。系统自己：
 *   1. 从目标动作的成功/失败样本中，用稀疏索引（动作 + 对象）召回历史事件；
 *   2. 枚举候选时间条件：单一激活/取消动作、多动作合取（全部激活动作自上次取消后都出现）、
 *      动作序列（A 之后 B 才激活）；
 *   3. 在训练事件上拟合，再在后续事件与独立对象上验证（必须优于多数类基线）；
 *   4. 在另一条动作/任务上复用同一状态条件，才算提升为长期概念；
 *   5. 新观测与概念预测矛盾时累计反驳，超过支持则撤回（保留原始经历与定义）。
 *
 * 长期依赖：事件缓冲区淘汰旧事件时，把「每个对象各动作最后一次出现的时间」压缩为锚点，
 * 状态回看窗口之外仍可据此推断；窗口本身可由 cc_set_window 配置（0=不限）。
 *
 * 无神经网络、无梯度、无语言依赖；谓词/对象/动作均为整数 ID。
 */
#ifndef AIP_SDR_CONCEPT3_H
#define AIP_SDR_CONCEPT3_H

#include "sdr.h"
#include "sdr_symbolic.h"

#define CC_MAXEV    2048
#define CC_MAXCON   32
#define CC_MAXACT   32
#define CC_MAXOBJ   128
#define CC_MAXSEQ   4
#define CC_MAXANCHOR 512
#define CC_WINDOW   512

typedef struct {
    int clock;
    int act, narg;
    uint32_t args[SY_MAXARGS];
    SYSet before, after;
    int has_effect;
} CEvent;

typedef struct {
    int id;
    int target_act, target_narg;
    int arg_slot;              /* 目标动作中标识对象的参数槽 */
    int mode;                  /* 0=任一参数等于对象；1=仅 args[0] */
    int kind;                  /* 0=最近相关事件；1=多动作合取；2=动作序列 */
    int on_act[CC_MAXACT], non;   /* 激活动作集合 */
    int off_act[CC_MAXACT], noff; /* 取消动作集合 */
    int seq_act[CC_MAXSEQ], seq_len; /* kind=2 的有序动作模式 */
    SYRule effect;             /* 目标动作的效果模板 */
    uint32_t support, contradiction, reuse;
    int active, promoted;
    uint64_t last;
} CConcept;

/* 稀疏锚点：超出稠密表范围的对象/动作，仍记录最后一次出现时间（跨窗口长期依赖） */
typedef struct {
    uint32_t obj;
    int act;
    int clock_any;
    int clock_arg0;
} CCAnchor;

typedef struct {
    CEvent ev[CC_MAXEV];
    int nev;
    CConcept c[CC_MAXCON];
    int nc, next_id;
    int promotions, retractions;
    int last_hits, last_misses;
    int clock;
    int window;                /* 状态回看窗口，0=不限；默认 CC_WINDOW */
    /* 锚点：缓冲区之前每个对象各动作最后一次出现的时间（跨窗口长期依赖） */
    int anchor_any[CC_MAXOBJ][CC_MAXACT];
    int anchor_arg0[CC_MAXOBJ][CC_MAXACT];
    CCAnchor anchor_sp[CC_MAXANCHOR];
    int n_anchor_sp;
} CCStore;

static inline void cc_init(CCStore *s) {
    memset(s, 0, sizeof *s);
    s->window = CC_WINDOW;
}

static inline void cc_set_window(CCStore *s, int w) {
    if (s) s->window = w < 0 ? 0 : w;
}

static inline int cc_involves(const CEvent *e, uint32_t obj, int mode) {
    if (mode == 1) return e->narg >= 1 && e->args[0] == obj;
    for (int q = 0; q < e->narg; ++q) if (e->args[q] == obj) return 1;
    return 0;
}

static inline int cc_act_in(const int *arr, int n, int act) {
    for (int k = 0; k < n; ++k) if (arr[k] == act) return 1;
    return 0;
}

/* 读取锚点：稠密表优先，超出范围的对象/动作走稀疏表 */
static inline int cc_anchor_get(const CCStore *s, uint32_t obj, int act, int mode) {
    if (obj < CC_MAXOBJ && act >= 0 && act < CC_MAXACT)
        return mode == 1 ? s->anchor_arg0[obj][act] : s->anchor_any[obj][act];
    for (int i = 0; i < s->n_anchor_sp; ++i) {
        const CCAnchor *a = &s->anchor_sp[i];
        if (a->obj == obj && a->act == act)
            return mode == 1 ? a->clock_arg0 : a->clock_any;
    }
    return 0;
}

/* 记录锚点：稠密表放不下的对象/动作写入稀疏表（最多 CC_MAXANCHOR 条） */
static inline void cc_anchor_put(CCStore *s, uint32_t obj, int act, int clock, int arg0) {
    if (obj < CC_MAXOBJ && act >= 0 && act < CC_MAXACT) {
        if (clock > s->anchor_any[obj][act]) s->anchor_any[obj][act] = clock;
        if (arg0 && clock > s->anchor_arg0[obj][act]) s->anchor_arg0[obj][act] = clock;
        return;
    }
    for (int i = 0; i < s->n_anchor_sp; ++i) {
        CCAnchor *a = &s->anchor_sp[i];
        if (a->obj == obj && a->act == act) {
            if (clock > a->clock_any) a->clock_any = clock;
            if (arg0 && clock > a->clock_arg0) a->clock_arg0 = clock;
            return;
        }
    }
    if (s->n_anchor_sp >= CC_MAXANCHOR) return;
    CCAnchor *a = &s->anchor_sp[s->n_anchor_sp++];
    a->obj = obj;
    a->act = act;
    a->clock_any = clock;
    a->clock_arg0 = arg0 ? clock : 0;
}

/* 从锚点（缓冲区之前最后一次出现的动作时间）推断状态 */
static inline int cc_state_anchor(const CCStore *s, const CConcept *c, uint32_t obj) {
    int last_off = 0;
    for (int k = 0; k < c->noff; ++k) {
        int a = c->off_act[k];
        int t = cc_anchor_get(s, obj, a, c->mode);
        if (t > last_off) last_off = t;
    }
    if (c->kind == 1) {
        for (int k = 0; k < c->non; ++k) {
            int a = c->on_act[k];
            int t = cc_anchor_get(s, obj, a, c->mode);
            if (t == 0 || t <= last_off) return 0;
        }
        return c->non > 0;
    }
    if (c->kind == 2) {
        int prev = last_off;
        for (int k = 0; k < c->seq_len; ++k) {
            int a = c->seq_act[k];
            int t = cc_anchor_get(s, obj, a, c->mode);
            if (t == 0 || t <= prev) return 0;
            prev = t;
        }
        return c->seq_len > 0;
    }
    int latest = 0, latest_act = -1;
    for (int k = 0; k < c->non; ++k) {
        int a = c->on_act[k];
        int t = cc_anchor_get(s, obj, a, c->mode);
        if (t > latest) { latest = t; latest_act = a; }
    }
    for (int k = 0; k < c->noff; ++k) {
        int a = c->off_act[k];
        int t = cc_anchor_get(s, obj, a, c->mode);
        if (t > latest) { latest = t; latest_act = a; }
    }
    if (latest == 0) return 0;
    return cc_act_in(c->on_act, c->non, latest_act);
}

/* 状态：在事件流中向前（从 0 到 upto）应用状态机；若无任何相关事件则回退锚点。
 * kind 0：最近一个 on/off 事件决定；kind 1：所有 on 自上次 off 后都出现；
 * kind 2：seq_act 按序出现（off 重置）。 */
static inline int cc_state(const CCStore *s, const CConcept *c, int upto, uint32_t obj) {
    if (upto > s->nev) upto = s->nev;
    int lo = 0;
    if (s->window > 0 && upto - s->window > lo) lo = upto - s->window;
    int relevant = 0;
    int state = 0, mask = 0, progress = 0;
    for (int j = lo; j < upto; ++j) {
        const CEvent *e = &s->ev[j];
        if (!cc_involves(e, obj, c->mode)) continue;
        int a = e->act;
        int is_on = cc_act_in(c->on_act, c->non, a);
        int is_off = cc_act_in(c->off_act, c->noff, a);
        if (c->kind == 2) {
            if (is_off) { progress = 0; relevant = 1; }
            else if (cc_act_in(c->seq_act, c->seq_len, a)) {
                if (c->seq_len > 0 && a == c->seq_act[0] && progress > 0) progress = 1;
                else if (progress < c->seq_len && a == c->seq_act[progress]) progress++;
                relevant = 1;
            }
        } else if (c->kind == 1) {
            if (is_off) { mask = 0; relevant = 1; }
            else if (is_on) {
                for (int k = 0; k < c->non; ++k) if (c->on_act[k] == a) mask |= (1 << k);
                relevant = 1;
            }
        } else {
            if (is_on || is_off) { state = is_on ? 1 : 0; relevant = 1; }
        }
    }
    if (!relevant) return cc_state_anchor(s, c, obj);
    if (c->kind == 2) return progress >= c->seq_len && c->seq_len > 0;
    if (c->kind == 1) return mask == ((1 << c->non) - 1) && c->non > 0;
    return state;
}

/* 从事件的效果差分构造参数化效果模板（参数 -> ?0..） */
static inline void cc_effect_from_event(const CEvent *e, int narg, SYRule *r) {
    memset(r, 0, sizeof *r);
    r->act = (uint16_t)e->act;
    r->narg = (uint8_t)narg;
    r->active = 1;
    r->support = 1;
    for (int i = 0; i < e->after.n && r->na < SY_MAXADD; ++i) {
        if (sy_set_has(&e->before, &e->after.f[i])) continue;
        SYFact f = e->after.f[i];
        for (int j = 0; j < f.nargs; ++j)
            for (int p = 0; p < narg; ++p) if (f.a[j] == e->args[p]) f.a[j] = SY_VAR_BASE + (uint32_t)p;
        r->add[r->na++] = f;
    }
    for (int i = 0; i < e->before.n && r->nd < SY_MAXDEL; ++i) {
        if (sy_set_has(&e->after, &e->before.f[i])) continue;
        SYFact f = e->before.f[i];
        for (int j = 0; j < f.nargs; ++j)
            for (int p = 0; p < narg; ++p) if (f.a[j] == e->args[p]) f.a[j] = SY_VAR_BASE + (uint32_t)p;
        r->del[r->nd++] = f;
    }
}

/* 在 [from,to) 的 target 事件上评估给定概念定义：返回命中数并写 total */
static inline int cc_eval_def(const CCStore *s, const CConcept *c, int from, int to,
                              int *out_hits, int *out_total) {
    int hits = 0, total = 0;
    for (int i = from; i < to && i < s->nev; ++i) {
        const CEvent *e = &s->ev[i];
        if (e->act != c->target_act || e->narg != c->target_narg) continue;
        uint32_t obj = e->args[c->arg_slot];
        int pred = cc_state(s, c, i, obj);
        total++;
        if (pred == e->has_effect) hits++;
    }
    if (out_hits) *out_hits = hits;
    if (out_total) *out_total = total;
    return hits;
}

/* 记录一个通过完全区分检验的候选：按「更简单优先」保留（kind 小优先，
 * 同 kind 下动作数少优先，再取消动作少优先）。 */
static inline void cc_consider(const CConcept *cand, CConcept *best, int *best_hits,
                               int *best_kind, int *best_n, int *best_off, int hits) {
    int n = cand->kind == 2 ? cand->seq_len : cand->non;
    if (*best_hits < 0 || cand->kind < *best_kind ||
        (cand->kind == *best_kind && n < *best_n) ||
        (cand->kind == *best_kind && n == *best_n && cand->noff < *best_off)) {
        *best = *cand;
        *best_hits = hits;
        *best_kind = cand->kind;
        *best_n = n;
        *best_off = cand->noff;
    }
}

/* 生成候选概念：在 [0, train_end) 上拟合，要求完全区分目标动作的成功/失败样本。
 * 依次尝试：单一动作（kind 0）→ 多动作合取（kind 1，2 或 3 个激活动作）→
 * 动作序列（kind 2，长度 2 或 3，顺序敏感）；自动尝试两种对象涉及方式
 * （任一参数 / 仅 args[0]）。返回概念下标，失败 -1。 */
static inline int cc_generate(CCStore *s, int target_act, int target_narg, int arg_slot, int train_end) {
    if (!s || arg_slot < 0 || arg_slot >= target_narg) return -1;
    if (train_end > s->nev) train_end = s->nev;
    int npos = 0, nneg = 0;
    for (int i = 0; i < train_end; ++i) {
        const CEvent *e = &s->ev[i];
        if (e->act != target_act || e->narg != target_narg) continue;
        if (e->has_effect) npos++; else nneg++;
    }
    if (npos < 2 || nneg < 2) return -1;
    /* 收集动作（按出现频率降序，最多 5 个用于组合枚举） */
    int acts[CC_MAXACT], freq[CC_MAXACT], nact = 0;
    for (int i = 0; i < train_end; ++i) {
        const CEvent *e = &s->ev[i];
        if (e->act == target_act && e->narg == target_narg) continue;
        int a = e->act, found = -1;
        for (int k = 0; k < nact; ++k) if (acts[k] == a) { found = k; break; }
        if (found >= 0) freq[found]++;
        else if (nact < CC_MAXACT) { acts[nact] = a; freq[nact] = 1; nact++; }
    }
    if (nact == 0) return -1;
    for (int i = 0; i < nact; ++i) {
        int bi = i;
        for (int j = i + 1; j < nact; ++j) if (freq[j] > freq[bi]) bi = j;
        int t = acts[i]; acts[i] = acts[bi]; acts[bi] = t;
        t = freq[i]; freq[i] = freq[bi]; freq[bi] = t;
    }
    int nuse = nact > 8 ? 8 : nact;
    int total_targets = npos + nneg;
    CConcept best;
    memset(&best, 0, sizeof best);
    int best_hits = -1, best_kind = 99, best_n = 99, best_off = 99;
    CConcept cand;
    for (int mode = 0; mode <= 1; ++mode) {
        /* kind 0: 单一激活动作，可选取消动作 */
        for (int ai = 0; ai < nuse; ++ai)
            for (int oi = -1; oi < nuse; ++oi) {
                if (oi == ai) continue;
                memset(&cand, 0, sizeof cand);
                cand.target_act = target_act; cand.target_narg = target_narg;
                cand.arg_slot = arg_slot; cand.mode = mode; cand.kind = 0;
                cand.on_act[0] = acts[ai]; cand.non = 1;
                if (oi >= 0) { cand.off_act[0] = acts[oi]; cand.noff = 1; }
                int h = 0, tot = 0;
                cc_eval_def(s, &cand, 0, train_end, &h, &tot);
                if (tot == total_targets && h == total_targets)
                    cc_consider(&cand, &best, &best_hits, &best_kind, &best_n, &best_off, h);
            }
        /* kind 1: 2 或 3 个激活动作合取（自上次取消后都出现），可选取消动作 */
        for (int sz = 2; sz <= 3 && sz <= nuse; ++sz) {
            if (sz == 2) {
                for (int ai = 0; ai < nuse; ++ai)
                    for (int bi = ai + 1; bi < nuse; ++bi)
                        for (int oi = -1; oi < nuse; ++oi) {
                            if (oi == ai || oi == bi) continue;
                            memset(&cand, 0, sizeof cand);
                            cand.target_act = target_act; cand.target_narg = target_narg;
                            cand.arg_slot = arg_slot; cand.mode = mode; cand.kind = 1;
                            cand.on_act[0] = acts[ai]; cand.on_act[1] = acts[bi]; cand.non = 2;
                            if (oi >= 0) { cand.off_act[0] = acts[oi]; cand.noff = 1; }
                            int h = 0, tot = 0;
                            cc_eval_def(s, &cand, 0, train_end, &h, &tot);
                            if (tot == total_targets && h == total_targets)
                                cc_consider(&cand, &best, &best_hits, &best_kind, &best_n, &best_off, h);
                        }
            } else {
                for (int ai = 0; ai < nuse; ++ai)
                    for (int bi = ai + 1; bi < nuse; ++bi)
                        for (int ci = bi + 1; ci < nuse; ++ci)
                            for (int oi = -1; oi < nuse; ++oi) {
                                if (oi == ai || oi == bi || oi == ci) continue;
                                memset(&cand, 0, sizeof cand);
                                cand.target_act = target_act; cand.target_narg = target_narg;
                                cand.arg_slot = arg_slot; cand.mode = mode; cand.kind = 1;
                                cand.on_act[0] = acts[ai]; cand.on_act[1] = acts[bi];
                                cand.on_act[2] = acts[ci]; cand.non = 3;
                                if (oi >= 0) { cand.off_act[0] = acts[oi]; cand.noff = 1; }
                                int h = 0, tot = 0;
                                cc_eval_def(s, &cand, 0, train_end, &h, &tot);
                                if (tot == total_targets && h == total_targets)
                                    cc_consider(&cand, &best, &best_hits, &best_kind, &best_n, &best_off, h);
                            }
            }
        }
        /* kind 2: 2 或 3 步动作序列（顺序敏感），可选取消动作 */
        for (int len = 2; len <= 3 && len <= nuse; ++len) {
            if (len == 2) {
                for (int ai = 0; ai < nuse; ++ai)
                    for (int bi = 0; bi < nuse; ++bi) {
                        if (ai == bi) continue;
                        for (int oi = -1; oi < nuse; ++oi) {
                            if (oi == ai || oi == bi) continue;
                            memset(&cand, 0, sizeof cand);
                            cand.target_act = target_act; cand.target_narg = target_narg;
                            cand.arg_slot = arg_slot; cand.mode = mode; cand.kind = 2;
                            cand.seq_act[0] = acts[ai]; cand.seq_act[1] = acts[bi]; cand.seq_len = 2;
                            if (oi >= 0) { cand.off_act[0] = acts[oi]; cand.noff = 1; }
                            int h = 0, tot = 0;
                            cc_eval_def(s, &cand, 0, train_end, &h, &tot);
                            if (tot == total_targets && h == total_targets)
                                cc_consider(&cand, &best, &best_hits, &best_kind, &best_n, &best_off, h);
                        }
                    }
            } else {
                for (int ai = 0; ai < nuse; ++ai)
                    for (int bi = 0; bi < nuse; ++bi) {
                        if (ai == bi) continue;
                        for (int ci = 0; ci < nuse; ++ci) {
                            if (ci == ai || ci == bi) continue;
                            for (int oi = -1; oi < nuse; ++oi) {
                                if (oi == ai || oi == bi || oi == ci) continue;
                                memset(&cand, 0, sizeof cand);
                                cand.target_act = target_act; cand.target_narg = target_narg;
                                cand.arg_slot = arg_slot; cand.mode = mode; cand.kind = 2;
                                cand.seq_act[0] = acts[ai]; cand.seq_act[1] = acts[bi];
                                cand.seq_act[2] = acts[ci]; cand.seq_len = 3;
                                if (oi >= 0) { cand.off_act[0] = acts[oi]; cand.noff = 1; }
                                int h = 0, tot = 0;
                                cc_eval_def(s, &cand, 0, train_end, &h, &tot);
                                if (tot == total_targets && h == total_targets)
                                    cc_consider(&cand, &best, &best_hits, &best_kind, &best_n, &best_off, h);
                            }
                        }
                    }
            }
        }
    }
    if (best_hits < 0) return -1;
    if (s->nc >= CC_MAXCON) return -1;
    CConcept *c = &s->c[s->nc];
    *c = best;
    c->id = ++s->next_id;
    c->active = 1;
    for (int i = 0; i < train_end; ++i) {
        const CEvent *e = &s->ev[i];
        if (e->act == target_act && e->narg == target_narg && e->has_effect) {
            cc_effect_from_event(e, target_narg, &c->effect);
            break;
        }
    }
    s->nc++;
    return s->nc - 1;
}

/* 追加事件并按当前激活概念更新支持/反驳；预测与真实不符累计到阈值后撤回概念 */
static inline int cc_observe(CCStore *s, int act, int narg, const uint32_t *args,
                             const SYSet *before, const SYSet *after) {
    if (!s || !before || !after || narg > SY_MAXARGS) return -1;
    if (s->nev >= CC_MAXEV) {
        int keep = CC_MAXEV / 2;
        /* 淘汰旧事件前，把它们压缩进锚点（跨窗口长期依赖） */
        for (int i = 0; i < CC_MAXEV - keep; ++i) {
            const CEvent *e = &s->ev[i];
            if (e->act < 0) continue;
            for (int q = 0; q < e->narg; ++q) {
                uint32_t o = e->args[q];
                cc_anchor_put(s, o, e->act, e->clock, q == 0);
            }
        }
        memmove(&s->ev[0], &s->ev[CC_MAXEV - keep], sizeof(CEvent) * (size_t)keep);
        s->nev = keep;
    }
    CEvent *e = &s->ev[s->nev];
    memset(e, 0, sizeof *e);
    e->clock = ++s->clock;
    e->act = act;
    e->narg = narg;
    for (int q = 0; q < narg; ++q) e->args[q] = args[q];
    e->before = *before;
    e->after = *after;
    e->has_effect = !sy_set_eq(before, after);
    int idx = s->nev++;
    for (int ci = 0; ci < s->nc; ++ci) {
        CConcept *c = &s->c[ci];
        if (!c->active || c->target_act != act || c->target_narg != narg) continue;
        uint32_t obj = args[c->arg_slot];
        int pred = cc_state(s, c, idx, obj);
        if (pred == e->has_effect) c->support++;
        else {
            c->contradiction++;
            if (c->contradiction >= 3 && c->contradiction * 2 >= c->support) {
                c->active = 0;
                s->retractions++;
            }
        }
        c->last = (uint64_t)s->clock;
    }
    return idx;
}

/* 在 [from,to) 上验证概念（必须命中且无遗漏）；写 hits/misses */
static inline int cc_validate(const CCStore *s, int ci, int from, int to, int *hits, int *misses) {
    if (!s || ci < 0 || ci >= s->nc) return 0;
    const CConcept *c = &s->c[ci];
    int h = 0, m = 0;
    for (int i = from; i < to && i < s->nev; ++i) {
        const CEvent *e = &s->ev[i];
        if (e->act != c->target_act || e->narg != c->target_narg) continue;
        uint32_t obj = e->args[c->arg_slot];
        int pred = cc_state(s, c, i, obj);
        if (pred == e->has_effect) h++; else m++;
    }
    if (hits) *hits = h;
    if (misses) *misses = m;
    return (h > 0 && m == 0);
}

/* 多数类基线命中数（只用当前事实/历史都不看时能猜对多少） */
static inline int cc_baseline(const CCStore *s, int target_act, int target_narg, int from, int to) {
    int p = 0, n = 0;
    for (int i = from; i < to && i < s->nev; ++i) {
        const CEvent *e = &s->ev[i];
        if (e->act != target_act || e->narg != target_narg) continue;
        if (e->has_effect) p++; else n++;
    }
    return p > n ? p : n;
}

/* 提升为长期概念：验证通过且优于多数类基线 */
static inline int cc_promote(CCStore *s, int ci, int from, int to) {
    if (!s || ci < 0 || ci >= s->nc) return 0;
    CConcept *c = &s->c[ci];
    int h = 0, m = 0;
    if (!cc_validate(s, ci, from, to, &h, &m)) return 0;
    int base = cc_baseline(s, c->target_act, c->target_narg, from, to);
    if (h <= base) return 0;
    c->promoted = 1;
    s->promotions++;
    return 1;
}

/* 复用：同一状态条件能否预测另一动作的效果（在新动作上验证） */
static inline int cc_reuse(CCStore *s, int ci, int other_act, int other_narg, int arg_slot,
                           int from, int to, int *hits, int *misses) {
    if (!s || ci < 0 || ci >= s->nc) return 0;
    CConcept *c = &s->c[ci];
    int h = 0, m = 0;
    for (int i = from; i < to && i < s->nev; ++i) {
        const CEvent *e = &s->ev[i];
        if (e->act != other_act || e->narg != other_narg) continue;
        uint32_t obj = e->args[arg_slot];
        int pred = cc_state(s, c, i, obj);
        if (pred == e->has_effect) h++; else m++;
    }
    if (hits) *hits = h;
    if (misses) *misses = m;
    if (h > 0 && m == 0) c->reuse++;
    return (h > 0 && m == 0);
}

/* 清空概念的证据计数（复用/新任务时重置，不改定义与来源） */
static inline void cc_reset_evidence(CCStore *s, int ci) {
    if (!s || ci < 0 || ci >= s->nc) return;
    s->c[ci].support = 0;
    s->c[ci].contradiction = 0;
}

/* 撤回概念（保留定义与原始经历） */
static inline int cc_retract(CCStore *s, int ci) {
    if (!s || ci < 0 || ci >= s->nc) return 0;
    if (!s->c[ci].active) return 0;
    s->c[ci].active = 0;
    s->retractions++;
    return 1;
}

/* 预测：在事件流 [0, upto) 之后，对象 obj 执行该概念的目标动作是否产生效果 */
static inline int cc_predict(const CCStore *s, int ci, int upto, uint32_t obj) {
    if (!s || ci < 0 || ci >= s->nc) return -1;
    return cc_state(s, &s->c[ci], upto, obj);
}

/* 内建演示：匿名世界（A 激活、B 取消、T 依赖激活状态、Other 复用同一状态） */
static inline int sy_demo_concept_cli(void) {
    CCStore *s = (CCStore *)calloc(1, sizeof(CCStore));
    if (!s) return 0;
    cc_init(s);
    enum { P_F = 1, P_G = 2, P_H = 3 };
    enum { A_SET = 0, A_CLR = 1, A_T = 2, A_NOISE = 3, A_OTHER = 4 };
    unsigned char flag[10];
    unsigned char g[10], hh[10];
    memset(flag, 0, sizeof flag);
    memset(g, 0, sizeof g);
    memset(hh, 0, sizeof hh);
    unsigned r = 0x1234u;
    for (int t = 0; t < 400; ++t) {
        r = (unsigned)sdr_mix(r + 1u);
        int obj = 1 + (int)(r % 6u);
        int act = (int)((r >> 8) % 5u);
        SYSet bef, aft;
        sy_set_init(&bef);
        sy_set_add(&bef, sy_f(P_F, 1, (uint32_t)obj, 0, 0));
        if (g[obj]) sy_set_add(&bef, sy_f(P_G, 1, (uint32_t)obj, 0, 0));
        if (hh[obj]) sy_set_add(&bef, sy_f(P_H, 1, (uint32_t)obj, 0, 0));
        if (act == A_SET) flag[obj] = 1;
        else if (act == A_CLR) flag[obj] = 0;
        else if (act == A_T) { if (flag[obj]) g[obj] = (unsigned char)!g[obj]; }
        else if (act == A_OTHER) { if (flag[obj]) hh[obj] = (unsigned char)!hh[obj]; }
        sy_set_init(&aft);
        sy_set_add(&aft, sy_f(P_F, 1, (uint32_t)obj, 0, 0));
        if (g[obj]) sy_set_add(&aft, sy_f(P_G, 1, (uint32_t)obj, 0, 0));
        if (hh[obj]) sy_set_add(&aft, sy_f(P_H, 1, (uint32_t)obj, 0, 0));
        uint32_t args[1] = { (uint32_t)obj };
        cc_observe(s, act, 1, args, &bef, &aft);
    }
    int train_end = s->nev * 3 / 4;
    int ci = cc_generate(s, A_T, 1, 0, train_end);
    printf("[sdr] concept demo generated=%d\n", ci);
    if (ci < 0) { free(s); return 0; }
    CConcept *c = &s->c[ci];
    printf("[sdr] concept demo rule: kind=%d on_act=%d off_act=%d mode=%d\n",
           c->kind, c->non ? c->on_act[0] : -1, c->noff ? c->off_act[0] : -1, c->mode);
    int h = 0, m = 0;
    cc_validate(s, ci, train_end, s->nev, &h, &m);
    int prom = cc_promote(s, ci, train_end, s->nev);
    printf("[sdr] concept demo validate hits=%d misses=%d promoted=%d\n", h, m, prom);
    int rh = 0, rm = 0;
    int reuse = cc_reuse(s, ci, A_OTHER, 1, 0, train_end, s->nev, &rh, &rm);
    printf("[sdr] concept demo reuse hits=%d misses=%d ok=%d\n", rh, rm, reuse);
    printf("[sdr] concept demo done ok=%d\n", prom && reuse);
    free(s);
    return prom && reuse;
}

#endif /* AIP_SDR_CONCEPT3_H */
