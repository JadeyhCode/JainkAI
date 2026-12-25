/* sdr_logic.h — v0.17pre：逻辑核心的 SDR 表示（语言不是核心）。
 *
 * 方向纠正：符号系统以逻辑为核心，语言只是逻辑推理之后的输出层。
 * 这里把「原子 / 关系 / 命题 / 推理步骤」编码成 SDR，
 * 用联想检索存「前提结构 → 结论结构」，不存词串。
 *
 * 结构编码按「首次出现的变量」规范化（alpha 等价）：
 *   parent(?x,?y) & parent(?y,?z)   与   parent(tom,bob) & parent(bob,ann)
 * 得到同一个 SDR，所以学一次规则就能用于任意常量实例。
 * 变量绑定由确定性的合一 / 代入完成，不靠任何可训练权重。
 *
 * 约定：规则里的参数以 `?` 开头是变量，裸名是常量；查询给的是具体事实（常量）。
 */
#ifndef AIP_SDR_LOGIC_H
#define AIP_SDR_LOGIC_H

#include "sdr.h"

#define LR_MAX     256
#define LR_MAXP    4
#define LR_MAXA    4
#define LR_LEN     48
#define LR_MAXV    16
#define LR_THRESH  0.60
#define LR_FACTS   512

typedef struct {
    char pred[LR_LEN];
    int nargs, neg;
    char arg[LR_MAXA][LR_LEN];
} LAtom;

typedef struct { char sym[LR_MAXV][LR_LEN]; int n; } LVars;

typedef struct {
    char pred[LR_LEN];
    int nargs, neg;
    char arg[LR_MAXA][LR_LEN];   /* 结论原始参数：?变量 或 常量 */
} LCon;

typedef struct {
    Sdr lhs, lhs_struct, rhs;    /* 前提（保留常量）/ 前提纯结构 / 结论结构 SDR */
    int np;
    LAtom pre[LR_MAXP];          /* 原始前提（变量名保留，供合一） */
    LCon con;
    char text[256];
    uint32_t uses;
    uint64_t last;
} LRule;

typedef struct {
    LRule r[LR_MAX];
    int n;
    uint64_t updates;
} LrStore;

typedef struct { char var[LR_MAXV][LR_LEN]; char val[LR_MAXV][LR_LEN]; int n; } LBind;

typedef struct { LAtom a[LR_FACTS]; int n; } LFactSet;

static inline void lr_copy(char *dst, size_t cap, const char *src) {
    if (!cap) return;
    size_t n = strlen(src ? src : "");
    if (n >= cap) n = cap - 1;
    memcpy(dst, src ? src : "", n);
    dst[n] = 0;
}

static inline void lr_trim(char *s) {
    char *p = s;
    while (*p == ' ' || *p == '\t') p++;
    memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
}

/* 解析原子：pred(a,b) / ~pred(a,b) / not pred(a,b)。不含嵌套项。 */
static inline int lr_parse_atom(const char *s, LAtom *a) {
    memset(a, 0, sizeof *a);
    char b[256];
    lr_copy(b, sizeof b, s ? s : "");
    lr_trim(b);
    if (b[0] == '~') { a->neg = 1; memmove(b, b + 1, strlen(b)); lr_trim(b); }
    else if (!strncmp(b, "not ", 4)) { a->neg = 1; memmove(b, b + 4, strlen(b + 4) + 1); lr_trim(b); }
    char *lp = strchr(b, '(');
    if (!lp) {
        lr_copy(a->pred, sizeof a->pred, b);
        a->nargs = 0;
        return a->pred[0] != 0;
    }
    char *rp = strrchr(b, ')');
    if (!rp || rp[1]) return 0;
    *lp = 0; *rp = 0;
    lr_copy(a->pred, sizeof a->pred, b);
    lr_trim(a->pred);
    char *p = lp + 1;
    while (*p) {
        char *c = strchr(p, ',');
        if (c) *c = 0;
        lr_trim(p);
        if (a->nargs >= LR_MAXA) return 0;       /* 元数超限：拒绝，不截断 */
        if (strchr(p, '(') || strchr(p, ')')) return 0;  /* 本层不支持嵌套项 */
        lr_copy(a->arg[a->nargs++], LR_LEN, p);
        if (!c) break;
        p = c + 1;
    }
    return a->pred[0] != 0 && a->nargs > 0;
}

static inline void lr_atom_text(const LAtom *a, char *out, size_t cap) {
    size_t off = 0;
    if (!cap) return;
    out[0] = 0;
    off += (size_t)snprintf(out + off, cap - off, "%s%s(", a->neg ? "~" : "", a->pred);
    for (int i = 0; i < a->nargs && off < cap; ++i)
        off += (size_t)snprintf(out + off, cap - off, "%s%s", i ? "," : "", a->arg[i]);
    snprintf(out + (off < cap ? off : cap - 1), off < cap ? cap - off : 1, ")");
}

/* 合取解析：以 & 或 ; 分隔。 */
static inline int lr_parse_conj(const char *text, LAtom *out, int max, int *np) {
    char buf[512];
    lr_copy(buf, sizeof buf, text);
    int n = 0;
    char *p = buf;
    while (p && *p) {
        char *sep = p;
        while (*sep && *sep != '&' && *sep != ';') sep++;
        char save = *sep;
        *sep = 0;
        lr_trim(p);
        if (*p) {
            if (n >= max) return 0;
            if (!lr_parse_atom(p, &out[n])) return 0;
            n++;
        }
        if (!save) break;
        p = sep + 1;
    }
    *np = n;
    return n > 0;
}

static inline int lr_parse_rule(const char *text, LAtom *pre, int *np, LAtom *con) {
    char buf[512];
    lr_copy(buf, sizeof buf, text);
    char *arrow = strstr(buf, "=>");
    if (!arrow) arrow = strstr(buf, "->");
    if (!arrow) return 0;
    *arrow = 0;
    const char *rhs = arrow + 2;
    if (!lr_parse_conj(buf, pre, LR_MAXP, np)) return 0;
    return lr_parse_atom(rhs, con);
}

static inline int lr_var(LVars *v, const char *name) {
    for (int i = 0; i < v->n; ++i) if (!strcmp(v->sym[i], name)) return i;
    if (v->n >= LR_MAXV) return -1;
    lr_copy(v->sym[v->n], LR_LEN, name);
    return v->n++;
}

/* 用给定的参数符号编码一个原子：角色置换绑定 + 并集 + 稀疏化 + 谓词置换。
 * 负号再用固定置换区分。 */
static inline void lr_encode_syms(const char *pred, char syms[][LR_LEN], int nargs,
                                  int neg, Sdr *out) {
    Sdr acc;
    sdr_clear(&acc);
    if (nargs <= 0) sdr_encode("@0", &acc);
    for (int i = 0; i < nargs; ++i) {
        Sdr x, p, u;
        sdr_encode(syms[i], &x);
        sdr_permute(&x, (i + 1) * 137, &p);
        sdr_union(&acc, &p, &u);
        acc = u;
    }
    Sdr t;
    sdr_thin(&acc, &t);
    int shift = (int)(sdr_hash(pred, 0x51f7u) % (unsigned)SDR_DIM);
    if (neg) shift = (shift + SDR_DIM / 3) % SDR_DIM;
    sdr_permute(&t, shift, out);
}

/* 一个原子在「变量规范化」下的 SDR。
 * abstract_all=1：所有参数都当变量（查询模式 0，纯结构）；
 * abstract_all=0：?变量规范化、裸名保留为常量（规则模式 / 查询模式 1）。 */
static inline int lr_encode_schema_atom(const LAtom *a, LVars *v, int abstract_all, Sdr *out) {
    char syms[LR_MAXA][LR_LEN];
    for (int i = 0; i < a->nargs; ++i) {
        const char *arg = a->arg[i];
        if (arg[0] == '?' || abstract_all) {
            int id = lr_var(v, arg);
            if (id < 0) id = LR_MAXV - 1;
            snprintf(syms[i], LR_LEN, "#%d", id);
        } else {
            syms[i][0] = '=';
            lr_copy(syms[i] + 1, LR_LEN - 1, arg);
        }
    }
    lr_encode_syms(a->pred, syms, a->nargs, a->neg, out);
    return 1;
}

static inline void lr_schema(const LAtom *pre, int np, int abstract_all, Sdr *out) {
    LVars v;
    memset(&v, 0, sizeof v);
    Sdr acc;
    sdr_clear(&acc);
    for (int k = 0; k < np; ++k) {
        Sdr a, u;
        lr_encode_schema_atom(&pre[k], &v, abstract_all, &a);
        sdr_union(&acc, &a, &u);
        acc = u;
    }
    sdr_thin(&acc, out);
}

/* 学一条规则：<前提> & <前提> => <结论>，前提里 ?x 是变量、裸名是常量。 */
static inline int lr_learn(LrStore *st, const char *text) {
    LAtom pre[LR_MAXP], con;
    int np = 0;
    if (!st || !lr_parse_rule(text, pre, &np, &con)) return -1;
    LVars v;
    memset(&v, 0, sizeof v);
    Sdr acc;
    sdr_clear(&acc);
    for (int k = 0; k < np; ++k) {
        Sdr a, u;
        lr_encode_schema_atom(&pre[k], &v, 0, &a);
        sdr_union(&acc, &a, &u);
        acc = u;
    }
    Sdr lhs;
    sdr_thin(&acc, &lhs);
    Sdr lhs_struct;
    lr_schema(pre, np, 1, &lhs_struct);

    LCon lc;
    memset(&lc, 0, sizeof lc);
    lr_copy(lc.pred, sizeof lc.pred, con.pred);
    lc.nargs = con.nargs;
    lc.neg = con.neg;
    char syms[LR_MAXA][LR_LEN];
    for (int i = 0; i < con.nargs; ++i) {
        const char *arg = con.arg[i];
        lr_copy(lc.arg[i], LR_LEN, arg);
        if (arg[0] == '?') {
            int id = -1;
            for (int k = 0; k < v.n; ++k)
                if (!strcmp(v.sym[k], arg)) { id = k; break; }
            if (id < 0) return -2;         /* 结论变量必须出现在前提里 */
            snprintf(syms[i], LR_LEN, "#%d", id);
        } else {
            syms[i][0] = '=';
            lr_copy(syms[i] + 1, LR_LEN - 1, arg);
        }
    }
    Sdr rhs;
    lr_encode_syms(con.pred, syms, con.nargs, con.neg, &rhs);

    for (int i = 0; i < st->n; ++i)
        if (st->r[i].np == np && !memcmp(&st->r[i].lhs, &lhs, sizeof lhs) &&
            !memcmp(&st->r[i].rhs, &rhs, sizeof rhs)) {
            st->r[i].uses++;
            st->r[i].last = ++st->updates;
            return i;
        }
    if (st->n >= LR_MAX) return -3;
    LRule *r = &st->r[st->n];
    memset(r, 0, sizeof *r);
    r->lhs = lhs;
    r->lhs_struct = lhs_struct;
    r->rhs = rhs;
    r->np = np;
    for (int k = 0; k < np; ++k) r->pre[k] = pre[k];
    r->con = lc;
    lr_copy(r->text, sizeof r->text, text);
    r->uses = 1;
    r->last = ++st->updates;
    return st->n++;
}

static inline const char *lr_bind_get(const LBind *b, const char *v) {
    for (int i = 0; i < b->n; ++i) if (!strcmp(b->var[i], v)) return b->val[i];
    return NULL;
}

static inline int lr_bind_set(LBind *b, const char *v, const char *val) {
    const char *old = lr_bind_get(b, v);
    if (old) return strcmp(old, val) == 0;
    if (b->n >= LR_MAXV) return 0;
    lr_copy(b->var[b->n], LR_LEN, v);
    lr_copy(b->val[b->n], LR_LEN, val);
    b->n++;
    return 1;
}


/* 把结论（LCon）转成原子（用于结构编码）。 */
static inline void lr_con_atom(const LCon *c, LAtom *a) {
    memset(a, 0, sizeof *a);
    lr_copy(a->pred, sizeof a->pred, c->pred);
    a->nargs = c->nargs;
    a->neg = c->neg;
    for (int i = 0; i < c->nargs; ++i) lr_copy(a->arg[i], LR_LEN, c->arg[i]);
}

/* 规则前提（?变量/常量）对事实（常量）的匹配。 */
static inline int lr_match(const LAtom *pat, const LAtom *fact, LBind *b) {
    if (strcmp(pat->pred, fact->pred) || pat->nargs != fact->nargs || pat->neg != fact->neg) return 0;
    for (int i = 0; i < pat->nargs; ++i) {
        if (pat->arg[i][0] == '?') {
            if (!lr_bind_set(b, pat->arg[i], fact->arg[i])) return 0;
        } else if (strcmp(pat->arg[i], fact->arg[i])) return 0;
    }
    return 1;
}

static inline int lr_inst_con(const LRule *r, const LBind *b, LAtom *out) {
    memset(out, 0, sizeof *out);
    lr_copy(out->pred, sizeof out->pred, r->con.pred);
    out->nargs = r->con.nargs;
    out->neg = r->con.neg;
    for (int i = 0; i < out->nargs; ++i) {
        if (r->con.arg[i][0] == '?') {
            const char *v = lr_bind_get(b, r->con.arg[i]);
            if (!v) return 0;
            lr_copy(out->arg[i], LR_LEN, v);
        } else {
            lr_copy(out->arg[i], LR_LEN, r->con.arg[i]);
        }
    }
    return 1;
}

/* 前提与规则前提的排列一致化（合取可交换）。 */
static inline int lr_unify_rec(const LRule *r, const LAtom *pre, int np, int k, int used, LBind *b) {
    if (k == r->np) return 1;   /* 规则前提全部绑定完毕；np 是查询事实数（可多于规则前提） */
    for (int i = 0; i < np; ++i) {
        if (used & (1 << i)) continue;
        LBind nb = *b;
        if (!lr_match(&r->pre[k], &pre[i], &nb)) continue;
        if (lr_unify_rec(r, pre, np, k + 1, used | (1 << i), &nb)) {
            *b = nb;
            return 1;
        }
    }
    return 0;
}

/* 联想检索：用前提结构的 SDR 找最相似的规则，合一成功后实例化结论。
 * 返回 1=推出，0=没有规则匹配（不猜测）。 */
/* 候选收集：把可尝试的前提数限制在 want_np（0 表示全部 <= np）。 */
static inline int lr_collect_cand(LrStore *st, const Sdr *q0, const Sdr *q1, int np,
                                  int want_np, int *cand, double *sc) {
    int nc = 0;
    for (int i = 0; i < st->n; ++i) {
        int rnp = st->r[i].np;
        if (rnp <= 0 || rnp > np) continue;
        if (want_np > 0 && rnp != want_np) continue;
        double s0 = sdr_sim(q0, &st->r[i].lhs_struct);
        double s1 = sdr_sim(q1, &st->r[i].lhs);
        double s = s0 > s1 ? s0 : s1;

        int j = nc;
        while (j > 0 && sc[j - 1] < s) {
            sc[j] = sc[j - 1];
            cand[j] = cand[j - 1];
            j--;
        }
        sc[j] = s;
        cand[j] = i;
        nc++;
    }
    return nc;
}

static inline int lr_try_cand(LrStore *st, const int *cand, int nc, const double *sc,
                              const LAtom *pre, int np, LAtom *out, int *rid,
                              double *simout) {
    for (int k = 0; k < nc; ++k) {
        const LRule *r = &st->r[cand[k]];
        LBind b;
        memset(&b, 0, sizeof b);
        if (!lr_unify_rec(r, pre, np, 0, 0, &b)) continue;
        if (!lr_inst_con(r, &b, out)) continue;
        st->r[cand[k]].uses++;
        st->r[cand[k]].last = ++st->updates;
        if (rid) *rid = cand[k];
        if (simout) *simout = sc[k];
        return 1;
    }
    return 0;
}

/* 规则检索 + 合一推导：
 *  1) 先用前提数完全相等的候选做精确结构匹配（只按 SDR 相似度排序，
 *     不用 LR_THRESH 硬截断，避免正确结构在检索阶段被误拒）；
 *  2) 若前提数相等仍无合一成功，再回退到「规则前提数是查询子集」（r->np < np），
 *     允许查询携带额外上下文事实。
 * 匹配合一由确定性 lr_unify_rec 决定，不成立不返回。 */
static inline int lr_derive(LrStore *st, const LAtom *pre, int np, LAtom *out,
                            int *rid, double *simout) {
    if (!st || !out || np <= 0 || np > LR_MAXP) return 0;
    Sdr q0, q1;
    lr_schema(pre, np, 1, &q0);
    lr_schema(pre, np, 0, &q1);
    int cand[LR_MAX];
    double sc[LR_MAX];
    int nc = lr_collect_cand(st, &q0, &q1, np, np, cand, sc);
    if (nc > 0 && lr_try_cand(st, cand, nc, sc, pre, np, out, rid, simout)) return 1;
    /* 子集回退按前提数从多到少（np-1, np-2, ...）逐层尝试，优先利用更多上下文 */
    for (int want = np - 1; want >= 1; --want) {
        nc = lr_collect_cand(st, &q0, &q1, np, want, cand, sc);
        if (nc > 0 && lr_try_cand(st, cand, nc, sc, pre, np, out, rid, simout)) return 1;
    }
    return 0;
}

static inline int lr_atom_eq(const LAtom *a, const LAtom *b) {
    if (strcmp(a->pred, b->pred) || a->nargs != b->nargs || a->neg != b->neg) return 0;
    for (int i = 0; i < a->nargs; ++i) if (strcmp(a->arg[i], b->arg[i])) return 0;
    return 1;
}

static inline int lr_fact_add(LFactSet *fs, const LAtom *a) {
    for (int i = 0; i < fs->n; ++i) if (lr_atom_eq(&fs->a[i], a)) return 0;
    if (fs->n >= LR_FACTS) return -1;
    fs->a[fs->n++] = *a;
    return 1;
}

/* —— 矛盾检测：同一原子既被断言又被否定（P 与 ~P 同时存在） ——
 * 逻辑核心必须能发现不一致，而不是把冲突当两个普通事实。 */
static inline int lr_conflicts(const LFactSet *fs, LAtom *out, int maxout, int *nout) {
    int n = 0;
    for (int i = 0; i < fs->n; ++i) {
        for (int j = i + 1; j < fs->n; ++j) {
            LAtom a = fs->a[i], b = fs->a[j];
            if (a.neg == b.neg) continue;
            a.neg = 0; b.neg = 0;
            if (!lr_atom_eq(&a, &b)) continue;
            if (n < maxout) out[n] = fs->a[i];
            n++;
        }
    }
    if (nout) *nout = n;
    return n;
}


/* 从 base 条事实里取 np 条（组合，不重复）尝试所有规则。 */
static inline void lr_chain_combos(LrStore *st, LFactSet *fs, int base, int np, int depth,
                                   int start, int *idx, int *n, LAtom *out, int *ruleout,
                                   int maxout, int *added) {
    if (depth == np) {
        LAtom pre[LR_MAXP];
        for (int i = 0; i < np; ++i) pre[i] = fs->a[idx[i]];
        LAtom con;
        int rid = -1;
        double sim = 0;
        if (!lr_derive(st, pre, np, &con, &rid, &sim)) return;
        int rc = lr_fact_add(fs, &con);
        if (rc > 0) {
            (*added)++;
            if (*n < maxout) {
                out[*n] = con;
                if (ruleout) ruleout[*n] = rid;
                (*n)++;
            }
        }
        return;
    }
    for (int i = start; i < base; ++i) {
        idx[depth] = i;
        lr_chain_combos(st, fs, base, np, depth + 1, i + 1, idx, n, out, ruleout, maxout, added);
    }
}

/* 前向链：1..LR_MAXP 前提规则，按轮推到不动点或步数上限。 */
static inline int lr_chain(LrStore *st, LFactSet *fs, int maxsteps,
                           LAtom *out, int *ruleout, int maxout, int *nout) {
    int n = 0;
    for (int step = 0; step < maxsteps; ++step) {
        int base = fs->n;
        int added = 0;
        int idx[LR_MAXP];
        for (int np = 1; np <= LR_MAXP; ++np) {
            if (np > base) break;
            /* 没有该前提数的规则就跳过整层组合（4 前提 C(n,4) 会爆炸）。 */
            int any = 0;
            for (int r = 0; r < st->n; ++r) if (st->r[r].np == np) { any = 1; break; }
            if (!any) continue;
            lr_chain_combos(st, fs, base, np, 0, 0, idx, &n, out, ruleout, maxout, &added);
        }
        if (!added) break;
    }
    if (nout) *nout = n;
    return n;
}


/* —— 查询：枚举全部解（findall），不是只返回第一个 ——
 * 目标可含 ?变量；对当前事实库 + 前向链推出的结论做匹配，去重后逐个给出绑定。
 * 只做确定性的匹配/合一，不排序、不评分、不猜测。 */
#define LQ_MAX 128

typedef struct {
    LBind bind[LQ_MAX];
    int n;
} LQuery;

/* 枚举目标在「事实 + 推导结论」上的全部解。 */
static inline int lr_findall(LrStore *st, LFactSet *fs, const LAtom *goal, LQuery *q,
                             int maxsteps) {
    if (!st || !fs || !goal || !q) return 0;
    q->n = 0;
    /* 先保证已有推导完成（不改 fs 的顺序）。 */
    LAtom derived[LR_FACTS]; int nd = 0;
    lr_chain(st, fs, maxsteps, derived, NULL, LR_FACTS, &nd);
    LAtom pool[LR_FACTS * 2];
    int np = 0;
    for (int i = 0; i < fs->n && np < LR_FACTS * 2; ++i) pool[np++] = fs->a[i];
    for (int i = 0; i < nd && np < LR_FACTS * 2; ++i) pool[np++] = derived[i];
    for (int i = 0; i < np; ++i) {
        LBind b; memset(&b, 0, sizeof b);
        if (!lr_match(goal, &pool[i], &b)) continue;
        int dup = 0;
        for (int k = 0; k < q->n && !dup; ++k) {
            dup = q->bind[k].n == b.n;
            for (int j = 0; dup && j < b.n; ++j)
                dup = !strcmp(q->bind[k].var[j], b.var[j]) &&
                      !strcmp(q->bind[k].val[j], b.val[j]);
        }
        if (!dup && q->n < LQ_MAX) q->bind[q->n++] = b;
    }
    return q->n;
}

/* —— 从实例归纳规则（最小一般泛化 LGG，反合一） ——
 * 输入若干正例（前提合取 => 结论，常量），把「同一位置上的不同常量」抽象成
 * 同一个变量，得到最一般的规则；相同常量保留为常量。
 * 不搜索假设空间、不做评分：只是对实例做反合一，然后交给 lr_learn 存储。
 * 归纳后可用 lr_chain 验证覆盖所有正例，也可在反例上检验是否过泛。 */
typedef struct { LAtom pre[LR_MAXP]; int np; LAtom con; } LExample;

typedef struct {
    char a[LR_LEN], b[LR_LEN];   /* 已见的一对常量 */
    int var;
} LAntiPair;

typedef struct {
    LAntiPair p[LR_MAXV];
    int n;
    int next;
} LAnti;

static inline int lr_anti_var(LAnti *m, const char *a, const char *b) {
    for (int i = 0; i < m->n; ++i)
        if (!strcmp(m->p[i].a, a) && !strcmp(m->p[i].b, b)) return m->p[i].var;
    if (m->n >= LR_MAXV) return LR_MAXV - 1;
    m->p[m->n].var = m->next++;
    lr_copy(m->p[m->n].a, LR_LEN, a);
    lr_copy(m->p[m->n].b, LR_LEN, b);
    m->n++;
    return m->p[m->n - 1].var;
}

/* 反合一两个原子（同一谓词/元数）：返回 1 成功。 */
static inline int lr_lgg_atom(const LAtom *a, const LAtom *b, LAnti *m, LAtom *out) {
    if (strcmp(a->pred, b->pred) || a->nargs != b->nargs || a->neg != b->neg) return 0;
    memset(out, 0, sizeof *out);
    lr_copy(out->pred, sizeof out->pred, a->pred);
    out->nargs = a->nargs;
    out->neg = a->neg;
    for (int i = 0; i < a->nargs; ++i) {
        if (!strcmp(a->arg[i], b->arg[i])) lr_copy(out->arg[i], LR_LEN, a->arg[i]);
        else snprintf(out->arg[i], LR_LEN, "?g%d", lr_anti_var(m, a->arg[i], b->arg[i]));
    }
    return 1;
}


/* 从正例数组归纳一条规则（文本），返回 1 成功。
 * 例子的前提数必须一致且按同一顺序排列。 */
static inline int lr_induce(const LExample *ex, int ne, char *ruleout, size_t cap) {
    if (ne <= 0 || !ruleout || cap < 8) return 0;
    LAnti m; memset(&m, 0, sizeof m);
    LAtom pre[LR_MAXP];
    for (int k = 0; k < ex[0].np; ++k) pre[k] = ex[0].pre[k];
    for (int e = 1; e < ne; ++e) {
        if (ex[e].np != ex[0].np) return 0;
        for (int k = 0; k < ex[0].np; ++k) {
            LAtom t;
            if (!lr_lgg_atom(&pre[k], &ex[e].pre[k], &m, &t)) return 0;
            pre[k] = t;
        }
    }
    LAtom con = ex[0].con;
    for (int e = 1; e < ne; ++e) {
        LAtom t;
        if (!lr_lgg_atom(&con, &ex[e].con, &m, &t)) return 0;
        con = t;
    }
    size_t off = 0;
    ruleout[0] = 0;
    for (int k = 0; k < ex[0].np && off < cap; ++k) {
        char t[160]; lr_atom_text(&pre[k], t, sizeof t);
        off += (size_t)snprintf(ruleout + off, cap - off, "%s%s", k ? " & " : "", t);
    }
    char ct[160]; lr_atom_text(&con, ct, sizeof ct);
    snprintf(ruleout + (off < cap ? off : cap - 1), off < cap ? cap - off : 1, " => %s", ct);
    return 1;
}

/* 解析一个正例文本 "pre & pre => con"（常量）。 */
static inline int lr_parse_example(const char *text, LExample *ex) {
    memset(ex, 0, sizeof *ex);
    return lr_parse_rule(text, ex->pre, &ex->np, &ex->con);
}

/* 检查规则在给定正例上成立（前提推出结论）。 */
static inline int lr_covers(LrStore *st, const LExample *ex) {
    LAtom out; int rid = -1;
    if (!lr_derive(st, ex->pre, ex->np, &out, &rid, NULL)) return 0;
    return lr_atom_eq(&out, &ex->con);
}

/* —— ::sdr logic 子命令（逻辑核心入口） ——
 *   logic rule <前提 & 前提 => 结论>   学一条规则（变量 ?x，裸名常量）
 *   logic fact <原子 & 原子>           加入事实
 *   logic derive <目标>               前向链 + 目标匹配；目标可含 ?x
 *   logic list / stats                 看规则与事实
 * 与语言无关：输入输出都是逻辑结构。 */
static inline void lr_cmd(const char *arg, LrStore *st, LFactSet *fs) {
    if (!arg) { printf("[sdr] logic 用法：rule <... => ...> | fact <...> | derive <goal> | list | stats\n"); return; }
    char buf[512];
    lr_copy(buf, sizeof buf, arg);
    char *sp = buf;
    while (*sp == ' ' || *sp == '\t') sp++;
    char *rest = sp;
    while (*rest && *rest != ' ' && *rest != '\t') rest++;
    if (*rest) { *rest++ = 0; while (*rest == ' ' || *rest == '\t') rest++; }
    if (!strcmp(sp, "rule")) {
        int id = lr_learn(st, rest);
        if (id < 0) { printf("[sdr] logic rule error=%d\n", id); return; }
        char pre[256] = {0};
        lr_atom_text(&st->r[id].pre[0], pre, sizeof pre);
        printf("[sdr] logic rule id=%d premises=%d head=%s uses=%u\n", id, st->r[id].np,
               st->r[id].con.pred, st->r[id].uses);
        return;
    }
    if (!strcmp(sp, "fact")) {
        LAtom a[LR_MAXP]; int np = 0;
        if (!lr_parse_conj(rest, a, LR_MAXP, &np)) { puts("[sdr] logic fact parse=error"); return; }
        int added = 0;
        for (int i = 0; i < np; ++i) if (lr_fact_add(fs, &a[i]) > 0) added++;
        printf("[sdr] logic fact added=%d total=%d\n", added, fs->n);
        return;
    }
    if (!strcmp(sp, "derive")) {
        LAtom goal; memset(&goal, 0, sizeof goal);
        if (!lr_parse_atom(rest, &goal)) { puts("[sdr] logic derive parse=error"); return; }
        LAtom out[LR_FACTS]; int rid[LR_FACTS]; int nout = 0;
        int steps = 0;
        int nall = lr_chain(st, fs, 8, out, rid, LR_FACTS, &nout);
        (void)steps;
        int hit = -1;
        LBind b; memset(&b, 0, sizeof b);
        for (int i = 0; i < nall; ++i) if (lr_match(&goal, &out[i], &b)) { hit = i; break; }
        if (hit < 0) {
            /* 目标也可能是已有事实。 */
            for (int i = 0; i < fs->n; ++i) if (lr_match(&goal, &fs->a[i], &b)) { hit = -2; break; }
        }
        if (hit == -1) { printf("[sdr] logic derive=none derived=%d facts=%d\n", nall, fs->n); return; }
        char t[160];
        if (hit >= 0) {
            lr_atom_text(&out[hit], t, sizeof t);
            printf("[sdr] logic derive=%s derived=%d rule=%d\n", t, nall, rid[hit]);
        } else {
            lr_atom_text(&goal, t, sizeof t);
            printf("[sdr] logic derive=%s derived=%d rule=fact\n", t, nall);
        }
        for (int i = 0; i < b.n; ++i) printf("[sdr] logic bind %s=%s\n", b.var[i], b.val[i]);
        return;
    }
    if (!strcmp(sp, "induce")) {
        LExample ex[8]; int ne = 0;
        char buf2[1024]; lr_copy(buf2, sizeof buf2, rest);
        char *p = buf2;
        while (p && *p && ne < 8) {
            char *sep = strchr(p, ';');
            if (sep) *sep = 0;
            lr_trim(p);
            if (*p && !lr_parse_example(p, &ex[ne])) { puts("[sdr] logic induce parse=error"); return; }
            if (*p) ne++;
            p = sep ? sep + 1 : NULL;
        }
        if (ne <= 0) { puts("[sdr] logic induce 用法：induce <例1> ; <例2> ; ..."); return; }
        char rule[512];
        if (!lr_induce(ex, ne, rule, sizeof rule)) { puts("[sdr] logic induce=error"); return; }
        int id = lr_learn(st, rule);
        if (id < 0) { printf("[sdr] logic induce error=%d\n", id); return; }
        printf("[sdr] logic induce id=%d rule=%s examples=%d\n", id, rule, ne);
        return;
    }
    if (!strcmp(sp, "findall")) {
        LAtom goal; memset(&goal, 0, sizeof goal);
        if (!lr_parse_atom(rest, &goal)) { puts("[sdr] logic findall parse=error"); return; }
        LQuery q; memset(&q, 0, sizeof q);
        int nq = lr_findall(st, fs, &goal, &q, 8);
        printf("[sdr] logic findall n=%d\n", nq);
        for (int i = 0; i < nq; ++i) {
            printf("[sdr] logic solution %d", i);
            for (int k = 0; k < q.bind[i].n; ++k)
                printf(" %s=%s", q.bind[i].var[k], q.bind[i].val[k]);
            printf("\n");
        }
        return;
    }
    if (!strcmp(sp, "check")) {
        LAtom bad[16]; int nb = 0;
        int n = lr_conflicts(fs, bad, 16, &nb);
        printf("[sdr] logic check conflicts=%d\n", n);
        for (int i = 0; i < nb; ++i) {
            char t[160]; lr_atom_text(&bad[i], t, sizeof t);
            printf("[sdr] logic conflict %s\n", t);
        }
        return;
    }
    if (!strcmp(sp, "list")) {
        for (int i = 0; i < st->n; ++i)
            printf("[sdr] logic rule %d %s\n", i, st->r[i].text);
        for (int i = 0; i < fs->n; ++i) {
            char t[160]; lr_atom_text(&fs->a[i], t, sizeof t);
            printf("[sdr] logic fact %d %s\n", i, t);
        }
        return;
    }
    if (!strcmp(sp, "stats")) {
        printf("[sdr] logic rules=%d facts=%d updates=%llu\n", st->n, fs->n,
               (unsigned long long)st->updates);
        return;
    }
    printf("[sdr] logic 未知子命令：%s\n", sp);
}


/* —— 逻辑库持久化：规则 + 事实（文本行格式，可读、可审计、可手工改） ——
 * 规则行：`rule <前提 & 前提 => 结论>`；事实行：`fact <原子>`。
 * 加载走与在线学习完全相同的 lr_learn / lr_fact_add，所以重新加载后
 * 结构 SDR 与变量合一行为与保存前一致。 */
static inline int lr_save(const LrStore *st, const LFactSet *fs, const char *path) {
    if (!st || !fs || !path) return 0;
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    fputs("# SDRLOGIC1\n", f);
    for (int i = 0; i < st->n; ++i) fprintf(f, "rule %s\n", st->r[i].text);
    for (int i = 0; i < fs->n; ++i) {
        char t[256]; lr_atom_text(&fs->a[i], t, sizeof t);
        fprintf(f, "fact %s\n", t);
    }
    return fclose(f) == 0;
}

static inline int lr_load(LrStore *st, LFactSet *fs, const char *path) {
    if (!st || !fs || !path) return 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    LrStore ts; memset(&ts, 0, sizeof ts);
    LFactSet tf; memset(&tf, 0, sizeof tf);
    char line[512];
    int ok = 1, lines = 0;
    while (fgets(line, sizeof line, f)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        if (!line[0] || line[0] == '#') continue;
        lines++;
        if (!strncmp(line, "rule ", 5)) {
            if (lr_learn(&ts, line + 5) < 0) { ok = 0; break; }
        } else if (!strncmp(line, "fact ", 5)) {
            LAtom a; memset(&a, 0, sizeof a);
            if (!lr_parse_atom(line + 5, &a) || lr_fact_add(&tf, &a) < 0) { ok = 0; break; }
        } else { ok = 0; break; }
    }
    fclose(f);
    if (!ok) return 0;
    *st = ts; *fs = tf;
    return lines >= 0;
}


#endif /* AIP_SDR_LOGIC_H */
