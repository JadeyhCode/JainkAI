/* sdr_index.h — v0.17pre 阶段一：关系索引与增量前向链。
 *
 * 目标：消除前向链对事实集合的全量组合枚举。
 *   - 事实按 (谓词, 极性, 元数) 入桶，桶内用链表（无桶容量上限）；
 *   - 新事实进入 agenda，增量链只从「包含该事实」的推导出发：
 *     先与某条规则的一个前提合一得到部分绑定，再用已绑定槽位经索引
 *     查找其余前提的候选事实；
 *   - 观察事实与推导结论分开保存；重复观察去重；结论去重；
 *   - 记录连接次数、推导步数与预算截断，充分预算下与全量链结果一致。
 * 无神经网络、无梯度、无反向传播；只有索引与确定性合一。
 */
#ifndef AIP_SDR_INDEX_H
#define AIP_SDR_INDEX_H

#include "sdr_logic.h"

#define SI_MAXF      8192         /* 事实总量上限 */
#define SI_MAXR      256          /* 规则总量上限 */
#define SI_MAXQ      16384        /* agenda 上限 */
#define SI_MAXCONN   200000       /* 单次连接预算 */

typedef struct {
    LAtom a;
    uint64_t source;              /* 观察来源/事件 ID */
    int derived;                  /* 1=推导结论，0=直接观察 */
    int next;                     /* 桶内链表下一个（-1 结束） */
    int used;                     /* 是否已作为触发事实处理 */
} SIFact;

typedef struct {
    SIFact f[SI_MAXF];
    int n;
    int head[SI_MAXR];            /* 桶链表头 */
    int q[SI_MAXQ];               /* 待处理事实下标队列 */
    int qh, qt;
    const LrStore *rules;         /* 规则库（外部持有） */
    int joins;                    /* 诊断：实际尝试的合一次数 */
    int steps;                    /* 诊断：增量步数 */
    int derived_n;                /* 诊断：推出的新结论数 */
    int truncated;                /* 1=达到预算或容量限制 */
    uint64_t clock;
} SIStore;

static inline int si_bucket_of(const LAtom *a) {
    if (!a || a->nargs <= 0 || a->nargs > LR_MAXA) return -1;
    uint64_t h = sdr_hash(a->pred, 0x71ab3ull);
    return (int)((h + (uint64_t)a->neg * 17 + (uint64_t)a->nargs) % SI_MAXR);
}

static inline void si_init(SIStore *s, const LrStore *rules) {
    memset(s, 0, sizeof *s);
    for (int i = 0; i < SI_MAXR; ++i) s->head[i] = -1;
    s->rules = rules;
}

static inline void si_index(SIStore *s, int id) {
    int b = si_bucket_of(&s->f[id].a);
    if (b < 0) { s->truncated = 1; return; }
    s->f[id].next = s->head[b];
    s->head[b] = id;
}

static inline void si_enqueue(SIStore *s, int id) {
    if (s->qt >= SI_MAXQ) { s->truncated = 1; return; }
    s->q[s->qt++] = id;
}

static inline int si_add(SIStore *s, const LAtom *a, int derived, uint64_t source) {
    if (!s || !a || a->nargs <= 0 || a->nargs > LR_MAXA) return -1;
    for (int i = 0; i < s->n; ++i)
        if (lr_atom_eq(&s->f[i].a, a)) return i;   /* 精确相同，去重 */
    if (s->n >= SI_MAXF) { s->truncated = 1; return -1; }
    int id = s->n++;
    memset(&s->f[id], 0, sizeof s->f[id]);
    s->f[id].a = *a;
    s->f[id].derived = derived;
    s->f[id].source = source ? source : ++s->clock;
    s->f[id].next = -1;
    si_index(s, id);
    si_enqueue(s, id);
    if (derived) s->derived_n++;
    return id;
}

static inline int si_observe(SIStore *s, const LAtom *a, uint64_t source) {
    return si_add(s, a, 0, source);
}

/* 检索：给定谓词/极性/元数与已绑定槽位，返回候选事实下标。
 * 优先走「已绑定参数位置 + 对象」的线性扫描；无绑定时走桶扫描。 */
static inline int si_candidates(const SIStore *s, const LAtom *pat, const LBind *b,
                                int *out, int max) {
    int n = 0;
    int pos = -1;
    const char *obj = NULL;
    for (int j = 0; j < pat->nargs; ++j) {
        if (pat->arg[j][0] == '?') {
            const char *v = lr_bind_get(b, pat->arg[j]);
            if (v) { pos = j; obj = v; break; }
        } else {
            pos = j; obj = pat->arg[j]; break;
        }
    }
    if (pos >= 0) {
        for (int i = 0; i < s->n && n < max; ++i) {
            const LAtom *a = &s->f[i].a;
            if (a->neg != pat->neg || a->nargs != pat->nargs ||
                strcmp(a->pred, pat->pred)) continue;
            if (strcmp(a->arg[pos], obj)) continue;
            out[n++] = i;
        }
        return n;
    }
    int bucket = si_bucket_of(pat);
    if (bucket < 0) return 0;
    for (int id = s->head[bucket]; id >= 0 && n < max; id = s->f[id].next) {
        const LAtom *a = &s->f[id].a;
        if (a->neg != pat->neg || a->nargs != pat->nargs ||
            strcmp(a->pred, pat->pred)) continue;
        out[n++] = id;
    }
    return n;
}

/* 递归扩展：从规则第 rpos 个前提（已与触发事实合一）继续连接其余前提。 */
static inline int si_extend(SIStore *s, const LRule *r, int rpos, int done_mask,
                            LBind b, const int *used, int nused, int trigger_id,
                            LAtom *out, int maxout, int *nout, int *added) {
    if (s->joins >= SI_MAXCONN) { s->truncated = 1; return 0; }
    if (done_mask == ((1 << r->np) - 1)) {
        LAtom con;
        if (!lr_inst_con(r, &b, &con)) return 0;
        int id = si_add(s, &con, 1, 0);
        if (id >= 0) {
            (*added)++;
            if (s->qh < s->qt && s->q[s->qh] == id) s->qh++;  /* 已在队首，直接消费 */
            if (*nout < maxout) out[(*nout)++] = con;
        }
        return 1;
    }
    int cand[SI_MAXF];
    for (int k = 0; k < r->np; ++k) {
        if (done_mask & (1 << k)) continue;
        int nc = si_candidates(s, &r->pre[k], &b, cand, SI_MAXF);
        for (int i = 0; i < nc; ++i) {
            int id = cand[i];
            if (id == trigger_id) continue;      /* 同一事实不重复满足两个前提 */
            int dup = 0;
            for (int u = 0; u < nused; ++u) if (used[u] == id) { dup = 1; break; }
            if (dup) continue;
            s->joins++;
            if (s->joins >= SI_MAXCONN) { s->truncated = 1; return 0; }
            LBind nb = b;
            if (!lr_match(&r->pre[k], &s->f[id].a, &nb)) continue;
            int nused2[LR_MAXP];
            for (int u = 0; u < nused; ++u) nused2[u] = used[u];
            nused2[nused] = id;
            si_extend(s, r, rpos, done_mask | (1 << k), nb, nused2, nused + 1,
                      trigger_id, out, maxout, nout, added);
            if (s->truncated) return 0;
        }
        /* 只沿第一个未完成前提分支（其余分支在递归中覆盖） */
        return 0;
    }
    return 0;
}

/* 增量前向链：处理 agenda 中尚未处理的事实，返回新推出的结论数。 */
static inline int si_run(SIStore *s, LAtom *out, int maxout) {
    if (!s || !s->rules) return 0;
    int nout = 0;
    while (s->qh < s->qt) {
        if (s->joins >= SI_MAXCONN) { s->truncated = 1; break; }
        int tid = s->q[s->qh++];
        if (s->f[tid].used) continue;
        s->f[tid].used = 1;
        s->steps++;
        const LrStore *st = s->rules;
        for (int ri = 0; ri < st->n; ++ri) {
            const LRule *r = &st->r[ri];
            for (int rp = 0; rp < r->np; ++rp) {
                s->joins++;
                if (s->joins >= SI_MAXCONN) { s->truncated = 1; break; }
                LBind b; memset(&b, 0, sizeof b);
                if (!lr_match(&r->pre[rp], &s->f[tid].a, &b)) continue;
                int used[LR_MAXP] = { tid };
                int added = 0;
                si_extend(s, r, rp, 1 << rp, b, used, 1, tid,
                          out, maxout, &nout, &added);
                if (s->truncated) break;
            }
            if (s->truncated) break;
        }
        if (s->truncated) break;
    }
    return nout;
}

#endif /* AIP_SDR_INDEX_H */
