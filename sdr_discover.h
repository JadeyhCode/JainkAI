/* sdr_discover.h — v0.17pre 阶段二：从无标签观察中自主发现结构假设。
 *
 * 输入不是规则，也不是标注好的「前提 => 结论」，只是一个个观察窗口（事实集合）。
 * 系统自行：
 *   1. 轮换遮蔽窗口内每个命题，其余命题作为候选上下文；
 *   2. 用共享对象把候选上下文连接成长度为 1..2 的极小结构（路径）；
 *   3. 对来自不同窗口、结构对齐的样本做反合一（LGG），生成候选假设；
 *   4. 对每个假设，在后续独立窗口上先预测、再核验，分别累计支持与反例；
 *   5. 支持数 / 反例数只用于排序与暂缓；不把预测写成观察事实。
 *
 * 约束：无神经网络、无梯度、无反向传播、不依赖语言；无标签窗口内目标
 * 由「被遮蔽的命题」自然给出，无需人指出哪个是结论。
 */
#ifndef AIP_SDR_DISCOVER_H
#define AIP_SDR_DISCOVER_H

#include "sdr_logic.h"

#define SD_WIN       64          /* 观察窗口上限 */
#define SD_MAXF      16          /* 单窗口命题上限 */
#ifndef SD_MAXH
#define SD_MAXH      64          /* 候选假设上限 */
#endif
#define SD_MAXE      16          /* 每假设对齐样本上限 */
#define SD_MIN_SUP   2           /* 至少 2 个独立窗口共现才成为假设 */
#ifndef SD_MAXDEPTH
#define SD_MAXDEPTH  2           /* 前提链长度（1..SD_MAXDEPTH 个原子） */
#endif

typedef struct { LAtom a[SD_MAXF]; int n; uint64_t id; } SDWindow;

typedef struct {
    char rule[512];              /* 规范化后的假设规则文本 */
    LRule lr;                    /* 精确结构，供合一 */
    int windows[SD_MAXE];        /* 产生该假设的独立窗口 ID */
    int nwin;
    uint32_t support;            /* 独立窗口证实次数 */
    uint32_t contradiction;      /* 明确反例次数 */
    uint32_t predictions;        /* 已发出的预测数 */
    uint32_t pending;            /* 已发出但未核验的预测数 */
    uint64_t last_seen;
} SDHyp;

typedef struct {
    SDWindow w[SD_WIN];
    int nw;
    SDHyp h[SD_MAXH];
    int nh;
    uint64_t window_clock;
    uint64_t predict_clock;
    uint64_t max_window_id;
    int hypotheses_built;        /* 诊断：反合一生成的候选数 */
    int windows_scanned;         /* 诊断：扫描过的窗口数 */
} SDStore;

static inline void sd_init(SDStore *s) { memset(s, 0, sizeof *s); }

/* 记录一个观察窗口：只接收事实，不接收规则或标签。 */
static inline int sd_observe(SDStore *s, const char *text) {
    if (!s || !text || !*text) return -1;
    if (s->nw >= SD_WIN) return -2;
    SDWindow *w = &s->w[s->nw];
    memset(w, 0, sizeof *w);
    w->id = ++s->window_clock;
    if (w->id > s->max_window_id) s->max_window_id = w->id;
    /* 支持 & / ; / 空白分隔（无标签窗口不含语言，按原子边界切分）。 */
    char buf[512]; lr_copy(buf, sizeof buf, text);
    LAtom a[SD_MAXF]; int n = 0;
    char *p = buf;
    while (p && *p && n < SD_MAXF) {
        while (*p == ' ' || *p == '\t' || *p == '&' || *p == ';') p++;
        if (!*p) break;
        char *q = p;
        while (*q && *q != ' ' && *q != '\t' && *q != '&' && *q != ';') q++;
        char save = *q; *q = 0;
        if (!lr_parse_atom(p, &a[n])) return -3;
        n++;
        p = save ? q + 1 : q;
    }
    if (n <= 1) return -3;
    /* 窗口内按文本序去重，顺序本身不作为信号。 */
    int m = 0;
    for (int i = 0; i < n; ++i) {
        int dup = 0;
        for (int j = 0; j < m; ++j) if (lr_atom_eq(&w->a[j], &a[i])) { dup = 1; break; }
        if (!dup) w->a[m++] = a[i];
    }
    if (m <= 1) return -3;
    w->n = m;
    return s->nw++;
}

/* 两个原子是否共享对象（用于连接极小结构）。 */
static inline int sd_shares(const LAtom *a, const LAtom *b) {
    for (int i = 0; i < a->nargs; ++i)
        for (int j = 0; j < b->nargs; ++j)
            if (!strcmp(a->arg[i], b->arg[j])) return 1;
    return 0;
}

/* 找到或新建一个候选假设（按规范化规则文本精确匹配）。 */
static inline SDHyp *sd_hyp_find(SDStore *s, const char *rule) {
    for (int i = 0; i < s->nh; ++i)
        if (!strcmp(s->h[i].rule, rule)) return &s->h[i];
    if (s->nh >= SD_MAXH) return NULL;
    LrStore tmp; memset(&tmp, 0, sizeof tmp);
    if (lr_learn(&tmp, rule) < 0) return NULL;
    SDHyp *h = &s->h[s->nh++];
    memset(h, 0, sizeof *h);
    lr_copy(h->rule, sizeof h->rule, rule);
    h->lr = tmp.r[0];
    return h;
}

/* 从一个窗口里构造所有「极小结构 -> 被遮蔽命题」样本。
 * 极小结构 = 窗口内与被遮蔽命题共享对象的 1~2 个其他命题。
 * 通过 sd_emit 回调收集，避免静态大数组。 */
typedef void (*sd_sample_fn)(void *ctx, const LExample *ex, uint64_t window_id);

static inline void sd_emit_arity(const SDWindow *w, int t, int max_pre, sd_sample_fn emit, void *ctx) {
    int idx[LR_MAXP];
    for (int k = 0; k < max_pre; ++k) idx[k] = -1;
    int k = 0;
    while (k >= 0) {
        if (k == max_pre) {
            LExample ex; memset(&ex, 0, sizeof ex);
            int ok = 1;
            for (int j = 0; j < max_pre; ++j) {
                if (idx[j] == t || !sd_shares(&w->a[idx[j]], &w->a[t])) { ok = 0; break; }
                ex.pre[j] = w->a[idx[j]];
            }
            if (ok) { ex.np = max_pre; ex.con = w->a[t]; emit(ctx, &ex, w->id); }
            k--;
            continue;
        }
        if (idx[k] < 0) idx[k] = 0; else idx[k]++;
        if (idx[k] >= w->n) { idx[k] = -1; k--; continue; }
        int dup = 0;
        for (int j = 0; j < k; ++j) if (idx[j] >= 0 && idx[j] == idx[k]) dup = 1;
        if (dup) continue;
        k++;
        if (k < max_pre) idx[k] = -1;
    }
}

static inline void sd_samples_from_window(const SDWindow *w, sd_sample_fn emit, void *ctx) {
    for (int np = 1; np <= SD_MAXDEPTH; ++np)
        for (int t = 0; t < w->n; ++t)
            sd_emit_arity(w, t, np, emit, ctx);
}

/* 样本收集器：按「结构签名」分组，每组内跨窗口反合一。 */
#ifndef SD_GRP
#define SD_GRP     256
#endif
#ifndef SD_GRPMAX
#define SD_GRPMAX  16
#endif

typedef struct {
    char sig[SD_GRP][384];
    LExample ex[SD_GRP][SD_GRPMAX];
    int n[SD_GRP];
    uint64_t wid[SD_GRP][SD_GRPMAX];
    int nw_g[SD_GRP];
    int ng;
    SDStore *store;
} SDCollector;


/* 共享对象拓扑签名：把每个原子中的对象按首次出现编号，
 * 输出「每个原子各角色的对象编号」与「Premise 间共享对象编号」。
 * 这等价于无变量名的结构骨架，保证只有真正同构的样本才被分到一组。 */
static inline void sd_topology(const LExample *ex, char *out, size_t cap) {
    char obj[LR_MAXP][LR_MAXA][LR_LEN];
    int seen[LR_MAXP][LR_MAXA];
    int nobj = 0;
    size_t off = 0;
    out[0] = 0;
    const LAtom *all[LR_MAXP + 1];
    for (int k = 0; k < ex->np; ++k) all[k] = &ex->pre[k];
    all[ex->np] = &ex->con;
    int nall = ex->np + 1;
    for (int k = 0; k < nall && off < cap; ++k) {
        for (int j = 0; j < all[k]->nargs; ++j) {
            int id = -1;
            for (int a = 0; a < nobj; ++a)
                if (!strcmp(obj[a / LR_MAXA][a % LR_MAXA], all[k]->arg[j])) { id = a; break; }
            if (id < 0) {
                if (nobj >= LR_MAXP * LR_MAXA) id = LR_MAXP * LR_MAXA - 1;
                else {
                    id = nobj++;
                    lr_copy(obj[id / LR_MAXA][id % LR_MAXA], LR_LEN, all[k]->arg[j]);
                }
            }
            seen[k][j] = id;
        }
    }
    for (int k = 0; k < nall && off < cap; ++k) {
        off += (size_t)snprintf(out + off, cap - off, "%s%s%d[",
                                k ? "|" : "", all[k]->pred, all[k]->neg);
        for (int j = 0; j < all[k]->nargs && off < cap; ++j)
            off += (size_t)snprintf(out + off, cap - off, "%s%d", j ? "," : "", seen[k][j]);
        if (off < cap) out[off++] = ']';
    }
    if (off < cap) out[off] = 0;
}

static inline void sd_collect(void *ctx, const LExample *ex, uint64_t wid) {
    SDCollector *c = (SDCollector *)ctx;
    /* 签名包含共享对象拓扑：同谓词组合但共享关系不同（如 R1(a,b)&R1(b,c)
     * 与 R1(a,b)&R1(a,c)）不能混入同一组反合一，否则会把不同对象误合并为同一变量。 */
    char sig[384] = {0};
    size_t off = 0;
    for (int k = 0; k < ex->np; ++k)
        off += (size_t)snprintf(sig + off, sizeof sig - off, "%s%s%d",
                                k ? "|" : "", ex->pre[k].pred, ex->pre[k].neg);
    char topo[256];
    sd_topology(ex, topo, sizeof topo);
    lr_copy(sig + off, sizeof sig - off, topo);
    int g = -1;
    for (int i = 0; i < c->ng; ++i) if (!strcmp(c->sig[i], sig)) { g = i; break; }
    if (g < 0) {
        if (c->ng >= SD_GRP) return;
        g = c->ng++;
        lr_copy(c->sig[g], sizeof c->sig[g], sig);
    }
    if (c->n[g] >= SD_GRPMAX) return;
    /* 同一窗口内不重复收集同一签名 */
    for (int i = 0; i < c->n[g]; ++i)
        if (c->wid[g][i] == wid) return;
    c->ex[g][c->n[g]] = *ex;
    c->wid[g][c->n[g]] = wid;
    c->n[g]++;
}



/* 结构原型：把每个原子里的对象按其「跨原子共享关系」赋予结构角色，
 * 再按首次出现顺序编号。这样不同对象 ID 但同构的样本得到完全相同的原型。
 * 例如 R1(a,b) & R1(b,c) => R2(a,c) 与 R1(u,v) & R1(v,w) => R2(u,w)
 * 都得到 R1(?g0,?g1)&R1(?g1,?g2)=>R2(?g0,?g2)，
 * 而 R1(a,b) & R1(a,c) => R2(b,c) 得到不同原型。 */
static inline int sd_role_of(const LExample *ex, int atom, int arg, char role[LR_MAXV][LR_LEN], int *nr) {
    const LAtom *a = atom == ex->np ? &ex->con : &ex->pre[atom];
    const char *obj = a->arg[arg];
    /* 签名：该对象在哪些原子、哪些位置出现 */
    char sig[256] = {0}; size_t off = 0;
    const LAtom *all[LR_MAXP + 1];
    for (int k = 0; k < ex->np; ++k) all[k] = &ex->pre[k];
    all[ex->np] = &ex->con;
    int nall = ex->np + 1;
    for (int k = 0; k < nall; ++k) {
        for (int j = 0; j < all[k]->nargs; ++j)
            if (!strcmp(all[k]->arg[j], obj))
                off += (size_t)snprintf(sig + off, sizeof sig - off, "%d:%d;", k, j);
    }
    for (int i = 0; i < *nr; ++i) if (!strcmp(role[i], sig)) return i;
    if (*nr >= LR_MAXV) return LR_MAXV - 1;
    lr_copy(role[*nr], LR_LEN, sig);
    return (*nr)++;
}

static inline void sd_prototype(const LExample *ex, char *out, size_t cap) {
    char role[LR_MAXV][LR_LEN]; memset(role, 0, sizeof role); int nr = 0;
    const LAtom *all[LR_MAXP + 1];
    for (int k = 0; k < ex->np; ++k) all[k] = &ex->pre[k];
    all[ex->np] = &ex->con;
    size_t off = 0; out[0] = 0;
    for (int k = 0; k < ex->np && off < cap; ++k) {
        off += (size_t)snprintf(out + off, cap - off, "%s%s%s(",
                                k ? " & " : "", all[k]->neg ? "~" : "", all[k]->pred);
        for (int j = 0; j < all[k]->nargs && off < cap; ++j)
            off += (size_t)snprintf(out + off, cap - off, "%s?g%d",
                                    j ? "," : "", sd_role_of(ex, k, j, role, &nr));
        if (off < cap) out[off++] = ')';
    }
    if (off < cap) off += (size_t)snprintf(out + off, cap - off, " => ");
    const LAtom *con = &ex->con;
    if (off < cap) off += (size_t)snprintf(out + off, cap - off, "%s%s(",
                                           con->neg ? "~" : "", con->pred);
    for (int j = 0; j < con->nargs && off < cap; ++j)
        off += (size_t)snprintf(out + off, cap - off, "%s?g%d",
                                j ? "," : "", sd_role_of(ex, ex->np, j, role, &nr));
    if (off < cap) out[off++] = ')';
    if (off < cap) out[off] = 0;
}

/* 规则文本变量规范化：按首次出现顺序把 ?gN 重命名为 ?g0/?g1...。 */
static inline void sd_norm_rule(char *rule) {
    char out[512]; size_t o = 0;
    char idmap[LR_MAXV][16]; int nm = 0;
    char *p = rule;
    while (*p && o < sizeof out - 8) {
        if (p[0] == '?' && p[1] == 'g') {
            int id = 0, len = 0;
            if (sscanf(p + 2, "%d%n", &id, &len) == 1) {
                int slot = -1;
                char tok[16];
                snprintf(tok, sizeof tok, "?g%d", id);
                for (int k = 0; k < nm; ++k) if (!strcmp(idmap[k], tok)) { slot = k; break; }
                if (slot < 0 && nm < LR_MAXV) {
                    slot = nm++;
                    lr_copy(idmap[slot], sizeof idmap[slot], tok);
                }
                o += (size_t)snprintf(out + o, sizeof out - o, "?g%d", slot < 0 ? 0 : slot);
                p += 2 + len;
                continue;
            }
        }
        out[o++] = *p++;
    }
    out[o] = 0;
    lr_copy(rule, 512, out);
}


/* 按结构原型分组的收集器（同构样本跨窗口汇总）。 */
static inline void sd_proto_collect(void *ctx, const LExample *ex, uint64_t wid) {
    SDCollector *c = (SDCollector *)ctx;
    char sig[384];
    sd_prototype(ex, sig, sizeof sig);
    int g = -1;
    for (int i = 0; i < c->ng; ++i) if (!strcmp(c->sig[i], sig)) { g = i; break; }
    if (g < 0) {
        if (c->ng >= SD_GRP) return;
        g = c->ng++;
        lr_copy(c->sig[g], sizeof c->sig[g], sig);
    }
    if (c->n[g] >= SD_GRPMAX) return;
    for (int i = 0; i < c->n[g]; ++i)
        if (c->wid[g][i] == wid) return;
    c->ex[g][c->n[g]] = *ex;
    c->wid[g][c->n[g]] = wid;
    c->n[g]++;
}

/* 从已积累窗口构建候选假设（反合一，无需人工指定前提/结论）。 */
static inline int sd_build(SDStore *s) {
    if (!s) return 0;
    SDCollector *cp = (SDCollector *)calloc(1, sizeof(SDCollector));
    if (!cp) return 0;
    SDCollector *c = cp;
    c->store = s;
    /* 同构条件：即使精确对象拓扑不同，只要「变量共享拓扑」相同，
     * 就归为同一结构假设。用变量化后的规则（而非具体对象 ID）作二次聚类。 */
    char (*proto)[512] = (char (*)[512])calloc((size_t)SD_GRP, sizeof *proto);
    int *pn = (int *)calloc((size_t)SD_GRP, sizeof *pn);
    int (*pwid)[SD_GRPMAX] = (int (*)[SD_GRPMAX])calloc((size_t)SD_GRP * SD_GRPMAX, sizeof **pwid);
    if (!proto || !pn || !pwid) { free(cp); free(proto); free(pn); free(pwid); return 0; }
    int nproto = 0;

    /* 先把所有窗口的极小结构样本按「结构原型」聚类，再按原型分组做反合一。
     * 这样同一结构在不同对象 ID 下会汇总到同一组，而不是被具体对象签名拆散。 */
    for (int i = 0; i < s->nw; ++i) {
        s->windows_scanned++;
        sd_samples_from_window(&s->w[i], sd_proto_collect, c);
    }
    for (int g = 0; g < c->ng; ++g) {
        if (c->n[g] < SD_MIN_SUP) continue;
        /* 直接用结构原型作为规则：原型已保证同组样本共享变量拓扑，
         * 避免 lr_induce 的成对常量表在多样本时累积漂移。 */
        char rule[512];
        lr_copy(rule, sizeof rule, c->sig[g]);
        for (char *q = rule; *q; ++q) if (*q == '?' && q[1] >= '0' && q[1] <= '9') *q = 'g';
        int p = -1;
        for (int k = 0; k < nproto; ++k) if (!strcmp(proto[k], rule)) { p = k; break; }
        if (p < 0) {
            if (nproto >= SD_GRP) continue;
            p = nproto++;
            lr_copy(proto[p], sizeof proto[p], rule);
        }
        for (int i = 0; i < c->n[g] && pn[p] < SD_GRPMAX; ++i) {
            int dup = 0;
            for (int k = 0; k < pn[p]; ++k) if (pwid[p][k] == (int)c->wid[g][i]) { dup = 1; break; }
            if (!dup) pwid[p][pn[p]++] = (int)c->wid[g][i];
        }
    }
    int created = 0;
    for (int g = 0; g < nproto; ++g) {
        if (pn[g] < SD_MIN_SUP) continue;
        const char *rule = proto[g];
        int nwin = pn[g];
        const int *wids = pwid[g];
        SDHyp *h = sd_hyp_find(s, rule);
        if (!h) continue;
        int fresh = 0;
        for (int i = 0; i < nwin; ++i) {
            int seen = 0;
            for (int k = 0; k < h->nwin; ++k)
                if (h->windows[k] == wids[i]) { seen = 1; break; }
            if (seen) continue;
            if (h->nwin < SD_MAXE) { h->windows[h->nwin++] = wids[i]; fresh = 1; }
        }
        if (fresh || h->nwin == 0) {
            if (!fresh) h->nwin = 1;
            s->hypotheses_built++;
            created++;
        }
    }
    free(cp);
    free(proto); free(pn); free(pwid);
    return created;
}

/* 假设的估计置信度（仅用于排序与暂缓，不是逻辑真值）。 */
static inline double sd_confidence(const SDHyp *h) {
    return ((double)h->support + 1.0) /
           ((double)h->support + (double)h->contradiction + 2.0);
}

/* 在一个窗口上检验假设：遮蔽结论后，用规则前提实例能否推出该结论。
 * 返回 1=观察到匹配结论（支持），0=未观察到（不记反例），-1=观察到相反极性（反例）。 */
static inline int sd_check_window(const SDHyp *h, const SDWindow *w) {
    const LRule *r = &h->lr;
    /* 枚举所有「满足规则前提」的事实组合，得到预测结论；
     * 再与窗口中的结论对照：同极性证实、相反极性为反例、缺失不评分。 */
    int idx[LR_MAXP];
    for (int k = 0; k < r->np; ++k) idx[k] = -1;
    int k = 0;
    int seen_pred = 0, seen_support = 0, seen_contra = 0;
    while (k >= 0) {
        if (k == r->np) {
            LAtom pre[LR_MAXP];
            for (int j = 0; j < r->np; ++j) pre[j] = w->a[idx[j]];
            LBind b; memset(&b, 0, sizeof b);
            if (lr_unify_rec(r, pre, r->np, 0, 0, &b)) {
                LAtom con;
                if (lr_inst_con(r, &b, &con)) {
                    seen_pred++;
                    for (int t = 0; t < w->n; ++t) {
                        if (lr_atom_eq(&con, &w->a[t])) seen_support++;
                        LAtom neg = con; neg.neg = !con.neg;
                        if (lr_atom_eq(&neg, &w->a[t])) seen_contra++;
                    }
                }
            }
            k--;
            continue;
        }
        if (idx[k] < 0) idx[k] = 0;
        else idx[k]++;
        if (idx[k] >= w->n) { idx[k] = -1; k--; continue; }
        k++;
        if (k < r->np) idx[k] = -1;
    }
    if (!seen_pred) return 0;
    if (seen_contra) return -1;
    return seen_support ? 1 : 0;
}

/* 在线核验：对每个假设，在尚未核验的独立窗口上先预测再比对。
 * 只用产生该假设的窗口之外的窗口；缺失不作反例。 */
static inline int sd_verify(SDStore *s, uint64_t from_window) {
    if (!s) return 0;
    int changed = 0;
    for (int i = 0; i < s->nh; ++i) {
        SDHyp *h = &s->h[i];
        for (int w = 0; w < s->nw; ++w) {
            if (s->w[w].id <= from_window) continue;   /* 不用训练窗口自证 */
            int trained = 0;
            for (int k = 0; k < h->nwin; ++k)
                if (h->windows[k] == (int)s->w[w].id) { trained = 1; break; }
            if (trained) continue;
            int rc = sd_check_window(h, &s->w[w]);
            if (rc == 0) continue;
            h->predictions++;
            h->last_seen = ++s->predict_clock;
            if (rc > 0) h->support++;
            else h->contradiction++;
            changed++;
        }
    }
    return changed;
}

#endif /* AIP_SDR_DISCOVER_H */
