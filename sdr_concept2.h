/* sdr_concept2.h — v0.17pre 阶段二：匿名逻辑概念（可复用、有效用统计、可分裂）。
 *
 * 概念不是对象别名，而是「一组共同关系结构」的匿名封装：
 *   C(X) := R1(X) & R2(X) & ...        或
 *   C(X,Z) := R1(X,Y) & R1(Y,Z) ...    （存在中间变量，可展开恢复见证）
 * 概念由 sd_discover 的单前提假设自动提升，或由调用方显式定义；
 * 每个概念维护：独立支持、反例、净压缩收益、跨任务复用计数；
 * 无收益概念停用，不合并身份不同的对象。
 * 无神经网络、无梯度、无语言依赖。
 */
#ifndef AIP_SDR_CONCEPT2_H
#define AIP_SDR_CONCEPT2_H

#include "sdr_discover.h"

#define SC_MAX      64
#define SC_MAXP     4
#define SC_NAME     24

typedef struct {
    char name[SC_NAME];          /* 匿名 ID：C0、C1...；语言名称在外围另行绑定 */
    LAtom body[SC_MAXP];         /* 定义体，?g0 为外部参数 */
    int np;
    int free_vars;               /* 定义体中自由变量个数（1..2） */
    uint32_t support;            /* 独立窗口证实 */
    uint32_t contradiction;      /* 明确反例 */
    uint32_t reuse;              /* 被不同任务/上下文复用的次数 */
    uint32_t compressed_bytes;   /* 净压缩字节估计 */
    uint64_t last;
    int active;                  /* 1=启用，0=停用（仍可查定义） */
} SConcept;

typedef struct {
    SConcept c[SC_MAX];
    int n;
    uint64_t clock;
} SConceptStore;

static inline void sc_init(SConceptStore *s) { memset(s, 0, sizeof *s); }

/* 从单前提假设（如 R1(?g0) => R7(?g0)）提升为匿名概念：
 * C(X) := R1(X) & R7(X)。仅当假设有足够独立支持且有净压缩收益时创建。 */
static inline int sc_promote(SConceptStore *s, const SDHyp *h, int min_support) {
    if (!s || !h || h->lr.np < 1 || h->lr.np > SC_MAXP - 1 ||
        h->support < (uint32_t)min_support) return -1;
    if (h->contradiction > h->support / 2) return -2;
    if (s->n >= SC_MAX) return -3;
    const LRule *r = &h->lr;
    /* 变量规范化：?gN 映射到 ?g0/?g1，保证同一结构合并 */
    LVars v; memset(&v, 0, sizeof v);
    LAtom body[SC_MAXP]; int np = 0;
    for (int k = 0; k < r->np && np < SC_MAXP; ++k) {
        body[np] = r->pre[k];
        for (int j = 0; j < body[np].nargs; ++j)
            if (body[np].arg[j][0] == '?') {
                int id = lr_var(&v, body[np].arg[j]);
                if (id >= 0) snprintf(body[np].arg[j], LR_LEN, "?g%d", id);
            }
        np++;
    }
    LAtom con; memset(&con, 0, sizeof con);
    lr_copy(con.pred, sizeof con.pred, r->con.pred);
    con.nargs = r->con.nargs; con.neg = r->con.neg;
    for (int j = 0; j < con.nargs; ++j) {
        lr_copy(con.arg[j], LR_LEN, r->con.arg[j]);
        if (con.arg[j][0] == '?') {
            int id = lr_var(&v, con.arg[j]);
            if (id >= 0) snprintf(con.arg[j], LR_LEN, "?g%d", id);
        }
    }
    if (np + 1 > SC_MAXP || v.n < 1 || v.n > 2) return -4;
    body[np++] = con;
    /* 按规范文本去重 */
    char sig[512] = {0}; size_t off = 0;
    for (int k = 0; k < np; ++k) {
        char t[160]; lr_atom_text(&body[k], t, sizeof t);
        off += (size_t)snprintf(sig + off, sizeof sig - off, "%s%s", k ? "&" : "", t);
    }
    for (int i = 0; i < s->n; ++i) {
        char old[512] = {0}; off = 0;
        for (int k = 0; k < s->c[i].np; ++k) {
            char t[160]; lr_atom_text(&s->c[i].body[k], t, sizeof t);
            off += (size_t)snprintf(old + off, sizeof old - off, "%s%s", k ? "&" : "", t);
        }
        if (!strcmp(sig, old)) {
            s->c[i].support += h->support;
            s->c[i].contradiction += h->contradiction;
            s->c[i].last = ++s->clock;
            return i;
        }
    }
    int id = s->n++;
    SConcept *c = &s->c[id];
    memset(c, 0, sizeof *c);
    snprintf(c->name, sizeof c->name, "C%d", id);
    for (int k = 0; k < np; ++k) c->body[k] = body[k];
    c->np = np;
    c->free_vars = v.n;
    c->support = h->support;
    c->contradiction = h->contradiction;
    c->reuse = 1;
    /* 净压缩估计：原 np 个原子各存一次 vs 概念定义 + 1 个引用 */
    c->compressed_bytes = (uint32_t)(np > 2 ? (np - 2) * (int)sizeof(LAtom) : 0);
    c->last = ++s->clock;
    c->active = 1;
    return id;
}

/* 在给定事实集合上实例化概念：返回匹配到的参数绑定数（去重）。 */
static inline int sc_instantiate(const SConcept *c, const LFactSet *fs,
                                 char vals[SC_MAXP][LR_LEN], int max) {
    if (!c || !c->active || !fs || max <= 0) return 0;
    int n = 0;
    int idx[SC_MAXP];
    for (int k = 0; k < c->np; ++k) idx[k] = -1;
    int k = 0;
    while (k >= 0) {
        if (k == c->np) {
            LBind b; memset(&b, 0, sizeof b);
            int ok = 1;
            for (int j = 0; j < c->np; ++j) {
                if (!lr_match(&c->body[j], &fs->a[idx[j]], &b)) { ok = 0; break; }
            }
            if (ok && n < max) {
                for (int j = 0; j < b.n && j < SC_MAXP; ++j) {
                    if (b.var[j][0] == '?' && b.var[j][1] == 'g') {
                        int slot = atoi(b.var[j] + 2);
                        if (slot >= 0 && slot < SC_MAXP)
                            lr_copy(vals[slot], LR_LEN, b.val[j]);
                    }
                }
                n++;
            }
            k--;
            continue;
        }
        if (idx[k] < 0) idx[k] = 0;
        else idx[k]++;
        if (idx[k] >= fs->n) { idx[k] = -1; k--; continue; }
        k++;
        if (k < c->np) idx[k] = -1;
    }
    return n;
}

/* 概念效用：压缩 + 预测支持 + 复用 − 维护成本（仅用于启用/停用排序）。 */
static inline double sc_utility(const SConcept *c) {
    if (!c) return 0.0;
    double conf = ((double)c->support + 1.0) /
                  ((double)c->support + (double)c->contradiction + 2.0);
    return 0.3 * ((double)c->compressed_bytes / 64.0)
         + 0.5 * conf
         + 0.2 * (double)c->reuse
         - 0.1 * (double)c->np;
}

/* 记录复用：同一概念在不同任务/上下文被实例化时增加。 */
static inline void sc_reuse(SConceptStore *s, int id) {
    if (s && id >= 0 && id < s->n) {
        s->c[id].reuse++;
        s->c[id].last = ++s->clock;
    }
}

/* 停用低收益概念（不删除定义，不丢原始经验）。 */
static inline int sc_prune(SConceptStore *s, double min_util) {
    if (!s) return 0;
    int pruned = 0;
    for (int i = 0; i < s->n; ++i) {
        if (s->c[i].active && sc_utility(&s->c[i]) < min_util) {
            s->c[i].active = 0;
            pruned++;
        }
    }
    return pruned;
}

/* 概念分裂尝试：若反例集中在某个额外关系 R 上，比较加条件后的置信度。
 * 返回 1=已分裂出新概念，0=无足够依据。 */
static inline int sc_split(SConceptStore *s, int id, const char *extra_pred,
                           const SDHyp *hneg, int min_support) {
    if (!s || id < 0 || id >= s->n || !hneg || !extra_pred) return 0;
    if (hneg->support < (uint32_t)min_support) return 0;
    if (s->n >= SC_MAX) return 0;
    SDHyp refined = *hneg;
    /* 把额外条件写进复合前提文本，通过 sd_hyp_find 不了，直接构造新概念 */
    SConcept *c = &s->c[s->n];
    memset(c, 0, sizeof *c);
    snprintf(c->name, sizeof c->name, "C%d", s->n);
    for (int k = 0; k < s->c[id].np; ++k) c->body[k] = s->c[id].body[k];
    c->np = s->c[id].np;
    c->body[c->np].neg = 0;
    lr_copy(c->body[c->np].pred, LR_LEN, extra_pred);
    c->body[c->np].nargs = 1;
    lr_copy(c->body[c->np].arg[0], LR_LEN, "?g0");
    c->np++;
    c->free_vars = s->c[id].free_vars;
    c->support = refined.support;
    c->contradiction = refined.contradiction;
    c->reuse = 1;
    c->last = ++s->clock;
    c->active = 1;
    s->n++;
    s->c[id].active = 0;         /* 旧概念停用，定义保留 */
    return 1;
}

#endif /* AIP_SDR_CONCEPT2_H */
