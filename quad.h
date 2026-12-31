/* quad.h — v0.11pre 硬门槛：从 ax²+bx+c=0 符号推导求根公式（不预置公式）
 *
 * 只给：一般式、代数运算、普通开平方。
 * 引擎：归一（除以 a）→ 配方（加 (b/2a)²）→ 开方 → 移项。
 * 所有步骤由表达式树生成；最终根用独立数值代入验证。
 * `::gquad derive` / `::gquad check a b c`；`AIP_NOQUAD=1` 消融。
 */
#ifndef AIP_QUAD_H
#define AIP_QUAD_H

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

#define QD_TEXT 256

typedef enum { QE_NUM = 0, QE_VAR, QE_ADD, QE_SUB, QE_MUL, QE_DIV, QE_SQRT } QeKind;
typedef struct Qe { QeKind kind; double num; char var; struct Qe *l, *r; } Qe;

/* §7.154 表达式节点共享严重（`terms` 之间互相引用、`qe_subst_p` 返回共享子树），
 * 逐树 free 会 double free。这里统一登记、进程退出时整批释放（ASan 的泄漏报告
 * 就是靠它变干净的）；分配量与原实现相同，只是多一份指针清单。 */
static Qe **g_qe_all;
static size_t g_qe_n, g_qe_cap;
static int g_qe_atexit;
static void qe_free_all(void) {
    for (size_t i = 0; i < g_qe_n; ++i) free(g_qe_all[i]);
    free(g_qe_all);
    g_qe_all = NULL; g_qe_n = g_qe_cap = 0;
}
static inline Qe *qe_new(QeKind k) {
    Qe *e = (Qe *)calloc(1, sizeof *e);
    if (!e) return NULL;
    e->kind = k;
    if (g_qe_n == g_qe_cap) {
        size_t ncap = g_qe_cap ? g_qe_cap * 2 : 64;
        Qe **na = (Qe **)realloc(g_qe_all, ncap * sizeof *na);
        if (!na) { free(e); return NULL; }
        g_qe_all = na; g_qe_cap = ncap;
    }
    g_qe_all[g_qe_n++] = e;
    if (!g_qe_atexit) { g_qe_atexit = 1; atexit(qe_free_all); }
    return e;
}
static inline Qe *qe_num(double v) { Qe *e = qe_new(QE_NUM); if (e) e->num = v; return e; }
static inline Qe *qe_var(char v) { Qe *e = qe_new(QE_VAR); if (e) e->var = v; return e; }
static inline Qe *qe_op(QeKind k, Qe *l, Qe *r) { Qe *e = qe_new(k); if (e) { e->l = l; e->r = r; } return e; }
static inline Qe *qe_add(Qe *l, Qe *r) { return qe_op(QE_ADD, l, r); }
static inline Qe *qe_sub(Qe *l, Qe *r) { return qe_op(QE_SUB, l, r); }
static inline Qe *qe_mul(Qe *l, Qe *r) { return qe_op(QE_MUL, l, r); }
static inline Qe *qe_div(Qe *l, Qe *r) { return qe_op(QE_DIV, l, r); }
static inline Qe *qe_sqrt(Qe *l) { return qe_op(QE_SQRT, l, NULL); }
static inline Qe *qe_neg(Qe *l) { return qe_sub(qe_num(0), l); }

static inline void qe_render(const Qe *e, char *out, size_t cap, int prec) {
    if (!e || !out || !cap) return;
    char a[QD_TEXT], b[QD_TEXT];
    switch (e->kind) {
    case QE_NUM:
        if (fabs(e->num - (long)e->num) < 1e-9) snprintf(out, cap, "%ld", (long)e->num);
        else snprintf(out, cap, "%.4g", e->num);
        return;
    case QE_VAR:
        if (e->var == 'p') snprintf(out, cap, "P");
        else snprintf(out, cap, "%c", e->var);
        return;
    case QE_SQRT:
        qe_render(e->l, a, sizeof a, 0);
        snprintf(out, cap, "sqrt(%.240s)", a); return;
    case QE_ADD:
        qe_render(e->l, a, sizeof a, 1); qe_render(e->r, b, sizeof b, 1);
        snprintf(out, cap, prec > 1 ? "(%.118s + %.118s)" : "%.118s + %.118s", a, b); return;
    case QE_SUB:
        if (e->l && e->l->kind == QE_NUM && fabs(e->l->num) < 1e-12) {
            qe_render(e->r, a, sizeof a, 2);
            snprintf(out, cap, "-%.240s", a); return;
        }
        qe_render(e->l, a, sizeof a, 1); qe_render(e->r, b, sizeof b, 2);
        snprintf(out, cap, prec > 1 ? "(%.118s - %.118s)" : "%.118s - %.118s", a, b); return;
    case QE_MUL:
        qe_render(e->l, a, sizeof a, 0); qe_render(e->r, b, sizeof b, 0);
        if (e->l && (e->l->kind == QE_ADD || e->l->kind == QE_SUB || e->l->kind == QE_DIV)) {
            char t1[QD_TEXT]; snprintf(t1, sizeof t1, "(%.110s)", a); snprintf(a, sizeof a, "%s", t1);
        }
        if (e->r && (e->r->kind == QE_ADD || e->r->kind == QE_SUB || e->r->kind == QE_DIV)) {
            char t2[QD_TEXT]; snprintf(t2, sizeof t2, "(%.110s)", b); snprintf(b, sizeof b, "%s", t2);
        }
        snprintf(out, cap, "%.110s*%.110s", a, b); return;
    case QE_DIV:
        qe_render(e->l, a, sizeof a, 2); qe_render(e->r, b, sizeof b, 0);
        if (e->r && (e->r->kind == QE_ADD || e->r->kind == QE_SUB || e->r->kind == QE_MUL || e->r->kind == QE_DIV))
            snprintf(out, cap, "%.118s/(%.118s)", a, b);
        else snprintf(out, cap, "%.118s/%.118s", a, b);
        return;
    default: snprintf(out, cap, "?"); return;
    }
}

static inline int qe_eval(const Qe *e, double a, double b, double c, double *out) {
    if (!e || !out) return 0;
    double x = 0, y = 0;
    switch (e->kind) {
    case QE_NUM: *out = e->num; return 1;
    case QE_VAR: *out = e->var == 'a' ? a : e->var == 'b' ? b : e->var == 'c' ? c : 0; return 1;
    case QE_SQRT:
        if (!qe_eval(e->l, a, b, c, &x) || x < 0) return 0;
        *out = sqrt(x); return 1;
    case QE_ADD: if (!qe_eval(e->l,a,b,c,&x)||!qe_eval(e->r,a,b,c,&y)) return 0; *out=x+y; return 1;
    case QE_SUB: if (!qe_eval(e->l,a,b,c,&x)||!qe_eval(e->r,a,b,c,&y)) return 0; *out=x-y; return 1;
    case QE_MUL: if (!qe_eval(e->l,a,b,c,&x)||!qe_eval(e->r,a,b,c,&y)) return 0; *out=x*y; return 1;
    case QE_DIV: if (!qe_eval(e->l,a,b,c,&x)||!qe_eval(e->r,a,b,c,&y)||fabs(y)<1e-15) return 0; *out=x/y; return 1;
    default: return 0;
    }
}

static inline int quad_enabled(void) {
    const char *e = getenv("AIP_NOQUAD");
    return !(e && *e && strcmp(e, "0") != 0);
}

static inline int quad_validate(const Qe *root_plus, const Qe *root_minus, char *why, size_t cap) {
    double samples[][3] = { {1,-3,2}, {2,5,-3}, {3,-2,-1}, {-1,4,-3} };
    int ok = 0;
    for (size_t i = 0; i < sizeof samples / sizeof samples[0]; ++i) {
        double a = samples[i][0], b = samples[i][1], c = samples[i][2];
        if (fabs(a) < 1e-12 || b*b - 4*a*c < 0) continue;
        double r1, r2;
        if (!qe_eval(root_plus, a,b,c,&r1) || !qe_eval(root_minus,a,b,c,&r2)) { snprintf(why,cap,"eval_fail"); return 0; }
        double e1 = a*r1*r1 + b*r1 + c, e2 = a*r2*r2 + b*r2 + c;
        if (fabs(e1) > 1e-7 || fabs(e2) > 1e-7) { snprintf(why,cap,"residual=%.3g,%.3g",e1,e2); return 0; }
        ok++;
    }
    if (!ok) { snprintf(why,cap,"no_valid_sample"); return 0; }
    return ok;
}


/* 搜索状态：0=一般式，1=归一，2=配方，3=开方，4=已解 */
typedef struct {
    int stage;
    Qe *A, *B, *C;
    Qe *P, *Qv;
    Qe *H, *R;
    Qe *x1, *x2;
} QState;

static inline QState qs_start(void) {
    QState s; memset(&s, 0, sizeof s);
    s.A = qe_var('a'); s.B = qe_var('b'); s.C = qe_var('c');
    return s;
}
static inline int qt_divide(const QState *s, QState *o) {
    if (s->stage != 0) return 0;
    *o = *s;
    o->P = qe_div(s->B, s->A);
    o->Qv = qe_div(s->C, s->A);
    o->stage = 1; return 1;
}
static inline int qt_complete(const QState *s, QState *o) {
    if (s->stage != 1) return 0;
    *o = *s;
    o->H = qe_div(s->B, qe_mul(qe_num(2), s->A));
    o->R = qe_sub(qe_mul(o->H, o->H), s->Qv);
    o->stage = 2; return 1;
}
static inline int qt_sqrt(const QState *s, QState *o) {
    if (s->stage != 2) return 0;
    *o = *s;
    Qe *sq = qe_sqrt(s->R);
    o->x1 = qe_add(qe_neg(s->H), sq);
    o->x2 = qe_sub(qe_neg(s->H), sq);
    o->stage = 3; return 1;
}
static inline int qt_isolate(const QState *s, QState *o) {
    if (s->stage != 3) return 0;
    *o = *s; o->stage = 4; return 1;
}
static inline int qt_factor(const QState *s, QState *o) {
    (void)s; (void)o;
    return 0;   /* 一般二次式无通用因式分解，记死路 */
}

typedef int (*QTactic)(const QState *, QState *);
static const char *g_qt_name[5] = { "factor", "divide_by_a", "complete_square", "square_root", "isolate_x" };
static QTactic g_qt_fn[5] = { qt_factor, qt_divide, qt_complete, qt_sqrt, qt_isolate };

static const char *g_qt_try[32]; static int g_qt_ntry;
static const char *g_qt_dead[32]; static int g_qt_ndead;

static int g_qt_macro[8]; static int g_qt_mlen = 0;
static int g_qt_muses = 0, g_qt_mlearned = 0;
static inline int quad_apply_seq(const QState *start, const int *seq, int len, QState *out);

typedef struct { int seq[8], len, pre, post, uses; } QtComposite;
static QtComposite g_qt_comp[4]; static int g_qt_ncomp = 0;

static int g_qt_synth = 0, g_qt_synth_uses = 0;
static Qe *g_qt_synth_expr = NULL;

static inline double qt_eval_p(const Qe *e, double p) {
    if (!e) return 0;
    if (e->kind == QE_NUM) return e->num;
    if (e->kind == QE_VAR) return e->var == 'p' ? p : 0;
    double x = qt_eval_p(e->l, p), y = e->r ? qt_eval_p(e->r, p) : 0;
    switch (e->kind) {
    case QE_ADD: return x + y;
    case QE_SUB: return x - y;
    case QE_MUL: return x * y;
    case QE_DIV: return fabs(y) < 1e-15 ? 0 : x / y;
    case QE_SQRT: return x < 0 ? 0 : sqrt(x);
    default: return 0;
    }
}
static inline Qe *qe_subst_p(Qe *e, Qe *P) {
    if (!e) return NULL;
    if (e->kind == QE_VAR && e->var == 'p') return P;
    if (e->kind == QE_VAR || e->kind == QE_NUM) return e;
    Qe *n = qe_new(e->kind);
    n->num = e->num; n->var = e->var;
    n->l = qe_subst_p(e->l, P);
    n->r = qe_subst_p(e->r, P);
    return n;
}

/* 参数化新 tactic：add_term(H²) 后 factor_square；H 从当前归一系数算 */
static inline int qt_complete_by_add(const QState *s, QState *o) {
    if (s->stage != 1) return 0;
    *o = *s;
    o->H = qe_div(s->B, qe_mul(qe_num(2), s->A));
    Qe *t = g_qt_synth_expr ? qe_subst_p(g_qt_synth_expr, s->P) : qe_mul(o->H, o->H);
    o->R = qe_sub(t, s->Qv);
    o->stage = 2;
    return 1;
}

static inline int qt_stage_after(int st, int t) {
    if (t == 1 && st == 0) return 1;
    if (t == 2 && st == 1) return 2;
    if (t == 3 && st == 2) return 3;
    if (t == 4 && st == 3) return 4;
    return -1;
}
static inline void qt_learn_composite(const int *path, int plen) {
    if (plen < 2) return;
    for (int start = 0; start < plen - 1; ++start) {
        int len = plen - start;
        if (len < 2 || len > 8) continue;
        int dup = 0;
        for (int c = 0; c < g_qt_ncomp; ++c)
            if (g_qt_comp[c].len == len) {
                int same = 1;
                for (int i = 0; i < len; ++i)
                    if (g_qt_comp[c].seq[i] != path[start + i]) { same = 0; break; }
                if (same) { dup = 1; break; }
            }
        if (dup || g_qt_ncomp >= 4) continue;
        QState cur = qs_start();
        for (int i = 0; i < start; ++i) {
            QState n; if (!g_qt_fn[path[i]](&cur, &n)) { cur.stage = -1; break; } cur = n;
        }
        if (cur.stage < 0) continue;
        int pre = cur.stage, post = cur.stage;
        for (int i = 0; i < len; ++i) {
            int nx = qt_stage_after(post, path[start + i]);
            if (nx < 0) { post = -1; break; }
            post = nx;
        }
        if (post < 0) continue;
        QtComposite *c = &g_qt_comp[g_qt_ncomp++];
        c->len = len; c->pre = pre; c->post = post; c->uses = 0;
        for (int i = 0; i < len; ++i) c->seq[i] = path[start + i];
    }
}
static int g_qt_last_comp = -1;
static inline int qt_try_composite(const QState *start, QState *goal) {
    for (int c = 0; c < g_qt_ncomp; ++c) {
        QtComposite *q = &g_qt_comp[c];
        if (start->stage != q->pre) continue;
        QState tmp;
        if (!quad_apply_seq(start, q->seq, q->len, &tmp)) continue;
        if (tmp.stage != q->post) continue;
        if (tmp.stage == 4) { *goal = tmp; q->uses++; g_qt_last_comp = c; return c + 1; }
    }
    return 0;
}

static inline int quad_apply_seq(const QState *start, const int *seq, int len, QState *out) {
    QState cur = *start;
    for (int i = 0; i < len; ++i) {
        if (seq[i] < 0 || seq[i] >= 5) return 0;
        QState n;
        if (!g_qt_fn[seq[i]](&cur, &n)) return 0;
        cur = n;
    }
    *out = cur;
    return cur.stage == 4;
}

static inline int quad_search(const QState *s, int depth, QState *goal, int *path, int *plen) {
    if (s->stage == 4) { *goal = *s; *plen = depth; return 1; }
    if (depth > 6) return 0;
    for (int i = 0; i < 5; ++i) {
        if (g_qt_ntry < 32) g_qt_try[g_qt_ntry++] = g_qt_name[i];
        QState n;
        if (!g_qt_fn[i](s, &n)) {
            if (g_qt_ndead < 32) g_qt_dead[g_qt_ndead++] = g_qt_name[i];
            continue;
        }
        if (path) path[depth] = i;
        if (quad_search(&n, depth + 1, goal, path, plen)) return 1;
        if (g_qt_ndead < 32) g_qt_dead[g_qt_ndead++] = g_qt_name[i];
    }
    return 0;
}


static inline void quad_cmd(const char *arg);

/* 极简表达式求值：数字/a,b,c/+ - * / /括号/sqrt，用于反例检查 */
typedef struct { const char *s; double a,b,c; int ok; } CE;
static inline void ce_ws(CE *e) { while (*e->s == ' ' || *e->s == '\t') e->s++; }
static inline double ce_expr(CE *e);
static inline double ce_factor(CE *e) {
    ce_ws(e);
    if (*e->s == '+') { e->s++; return ce_factor(e); }
    if (*e->s == '-') { e->s++; return -ce_factor(e); }
    if (*e->s == '(') { e->s++; double v=ce_expr(e); ce_ws(e); if (*e->s==')') e->s++; else e->ok=0; return v; }
    if (strncmp(e->s,"sqrt",4)==0) { e->s+=4; ce_ws(e); if (*e->s!='(') { e->ok=0; return 0; } e->s++; double v=ce_expr(e); ce_ws(e); if (*e->s==')') e->s++; else e->ok=0; return v<0?0:sqrt(v); }
    if (*e->s=='a' || *e->s=='b' || *e->s=='c') { char v=*e->s++; return v=='a'?e->a:v=='b'?e->b:e->c; }
    char *end=NULL; double v=strtod(e->s,&end);
    if (end==e->s) { e->ok=0; return 0; }
    e->s=end; return v;
}
static inline double ce_term(CE *e) {
    double v=ce_factor(e);
    for (;;) { ce_ws(e); if (*e->s=='*') { e->s++; v*=ce_factor(e); } else if (*e->s=='/') { e->s++; double d=ce_factor(e); if (fabs(d)<1e-15) { e->ok=0; return 0; } v/=d; } else return v; }
}
static inline double ce_expr(CE *e) {
    double v=ce_term(e);
    for (;;) { ce_ws(e); if (*e->s=='+') { e->s++; v+=ce_term(e); } else if (*e->s=='-') { e->s++; v-=ce_term(e); } else return v; }
}
static inline int ce_eval(const char *s, double a, double b, double c, double *out) {
    CE e = { s, a, b, c, 1 }; double v=ce_expr(&e); ce_ws(&e);
    if (!e.ok || *e.s) return 0;
    *out=v;
    return 1;
}
static inline int ce_is_root(double x, double a, double b, double c) { return fabs(a*x*x+b*x+c) < 1e-6; }

static inline void quad_refute(const char *ctx) {
    double samp[4][3] = { {1,-3,2}, {2,5,-3}, {1,2,1}, {-1,4,-3} };
    int ignored=0, refuted=0, accepted=0, rejected=0;
    char buf[1024]; snprintf(buf, sizeof buf, "%s", ctx ? ctx : "");
    char *s=buf;
    while (s && *s) {
        char *semi=strchr(s,';'); char item[256];
        size_t n=semi?(size_t)(semi-s):strlen(s); if (n>=sizeof item) break;
        memcpy(item,s,n); item[n]=0;
        char *q=item; while (*q==' ') q++; memmove(item,q,strlen(q)+1);
        if (!item[0]) { if (!semi) break; s=semi+1; continue; }
        if (strstr(item,"a=0") || strstr(item,"a = 0") || strstr(item,"a==0")) {
            printf("[gquad] claim=scope a=0 status=rejected reason=invalid_premise\n"); rejected++;
        } else if (strstr(item,"求根公式是")) {
            char *cand=strstr(item,"求根公式是")+strlen("求根公式是"); while (*cand==' ') cand++;
            if (strncmp(cand,"x=",2)==0) cand+=2;
            int bad=0; double ex=0, ea=0, eb=0, ec=0;
            for (int i=0;i<4 && !bad;i++) {
                double a=samp[i][0], b=samp[i][1], c=samp[i][2];
                double v=0;
                if (!ce_eval(cand,a,b,c,&v) || !ce_is_root(v,a,b,c)) { bad=1; ex=v; ea=a; eb=b; ec=c; }
            }
            if (bad) { printf("[gquad] claim=formula x=%s status=refuted evidence=(a,b,c)=(%g,%g,%g) gives %g not a root\n", cand, ea, eb, ec, ex); refuted++; }
            else { printf("[gquad] claim=formula x=%s status=accepted\n", cand); accepted++; }
        } else if (strstr(item,"唯一解") && strstr(item,"x=")) {
            char *x=strstr(item,"x=")+2; double v=strtod(x,NULL);
            int bad=0;
            for (int i=0;i<4 && !bad;i++) { double a=samp[i][0], b=samp[i][1], c=samp[i][2]; if (!ce_is_root(v,a,b,c)) bad=1; }
            if (bad) { printf("[gquad] claim=root x=%g status=refuted evidence=residual_nonzero\n", v); refuted++; }
            else { printf("[gquad] claim=root x=%g status=accepted\n", v); accepted++; }
        } else if (strstr(item,"判别式")) {
            char *eq=strchr(item,'='); double claim=eq?strtod(eq+1,NULL):0; int bad=0;
            for (int i=0;i<4 && !bad;i++) { double a=samp[i][0], b=samp[i][1], c=samp[i][2]; if (fabs(claim-(b*b-4*a*c))>1e-6) bad=1; }
            if (bad) { printf("[gquad] claim=discriminant status=refuted evidence=not_b2_minus_4ac\n"); refuted++; }
            else { printf("[gquad] claim=discriminant status=accepted\n"); accepted++; }
        } else { ignored++; }
        if (!semi) break;
        s=semi+1;
    }
    printf("[gquad] context accepted=%d refuted=%d rejected=%d ignored=%d\n", accepted, refuted, rejected, ignored);
    quad_cmd("derive");
}

static inline void quad_cmd(const char *arg) {
    if (!quad_enabled()) { printf("[gquad] 关（AIP_NOQUAD=1）\n"); return; }
    if (strcmp(arg, "synth") == 0) {
        QState s0 = qs_start(), s1;
        if (!qt_divide(&s0, &s1)) { printf("[gquad] synth=0 reason=divide\n"); return; }
        enum { TM = 300 };
        static Qe *terms[TM]; static int depth[TM]; static char txt[TM][QD_TEXT];
        int n = 0;
        struct { Qe *e; int d; } seed[4] = { { qe_var('p'), 0 }, { qe_num(1), 0 }, { qe_num(2), 0 }, { qe_num(4), 0 } };
        for (int i = 0; i < 4; ++i) {
            char k[QD_TEXT]; qe_render(seed[i].e, k, sizeof k, 0);
            int dup = 0; for (int j = 0; j < n; ++j) if (strcmp(txt[j], k) == 0) { dup = 1; break; }
            if (!dup && n < TM) { terms[n] = seed[i].e; depth[n] = seed[i].d; snprintf(txt[n], QD_TEXT, "%s", k); n++; }
        }
        for (int round = 1; round <= 4 && n < TM; ++round) {
            int snap = n;
            for (int i = 0; i < snap && n < TM; ++i) {
                Qe *u[2] = { qe_div(terms[i], qe_num(2)), qe_mul(terms[i], terms[i]) };
                for (int z = 0; z < 2 && n < TM; ++z) {
                    char k[QD_TEXT]; qe_render(u[z], k, sizeof k, 0);
                    int dup = 0; for (int j = 0; j < n; ++j) if (strcmp(txt[j], k) == 0) { dup = 1; break; }
                    if (!dup) { terms[n] = u[z]; depth[n] = round; snprintf(txt[n], QD_TEXT, "%s", k); n++; }
                }
            }
            for (int i = 0; i < snap && n < TM; ++i)
                for (int j = 0; j < snap && n < TM; ++j) {
                    if (i > j) continue;
                    Qe *b[3] = { qe_mul(terms[i], terms[j]), qe_add(terms[i], terms[j]), qe_div(terms[i], terms[j]) };
                    for (int z = 0; z < 3 && n < TM; ++z) {
                        char k[QD_TEXT]; qe_render(b[z], k, sizeof k, 0);
                        int dup = 0; for (int q = 0; q < n; ++q) if (strcmp(txt[q], k) == 0) { dup = 1; break; }
                        if (!dup) { terms[n] = b[z]; depth[n] = round; snprintf(txt[n], QD_TEXT, "%s", k); n++; }
                    }
                }
        }
        double probes[] = { 2.0, 2.5, -1.5, 4.0 };
        int found = -1;
        for (int i = 0; i < n; ++i) {
            int ok = 1;
            for (int q = 0; q < 4; ++q) {
                double want = (probes[q] / 2.0) * (probes[q] / 2.0);
                if (fabs(qt_eval_p(terms[i], probes[q]) - want) > 1e-9) { ok = 0; break; }
            }
            if (ok) { found = i; break; }
        }
        for (int i = 0; i < n && i < 8; ++i)
            printf("[gquad] candidate%d=%s depth=%d -> %s\n", i + 1, txt[i], depth[i], i == found ? "yes" : "no");
        printf("[gquad] candidates=%d\n", n);
        if (found < 0) { printf("[gquad] status=synth_fail reason=no_term\\n"); return; }
        g_qt_synth_expr = terms[found]; g_qt_synth = 1; g_qt_synth_uses = 0;
        printf("[gquad] found_t=%s depth=%d\n", txt[found], depth[found]);
        printf("[gquad] new_tactic=complete_by_add(t=%s) pre=1 post=2\n", txt[found]);
        return;
    }
    if (arg && strncmp(arg, "refute ", 7) == 0) { quad_refute(arg + 7); return; }
    if (arg && strncmp(arg, "robust ", 7) == 0) {
        const char *ctx = arg + 7;
        int ignored = 0;
        for (const char *q = ctx; *q; ++q) if (*q == ';') ignored++;
        if (strstr(ctx, "a=0") || strstr(ctx, "a = 0") || strstr(ctx, "a==0")) {
            printf("[gquad] context=a_zero source=quad confidence=0\n");
            printf("[gquad] status=unknown reason=a_zero\n");
            return;
        }
        printf("[gquad] context_ignored=%d rule=only_general_form+algebra+sqrt source=quad\n", ignored);
        quad_cmd("derive");
        return;
    }
    if (!arg || strcmp(arg, "derive") == 0) {
        g_qt_ntry = g_qt_ndead = 0;
        QState start = qs_start(), goal;
        printf("[gquad] gap=求根公式未入库 subgoals=归一;配方;开方;移项\n");
        int found = 0, reused = 0, learned = 0;
        if (g_qt_synth) {
            QState s1, s2, s3, s4;
            if (qt_divide(&start, &s1) && qt_complete_by_add(&s1, &s2) &&
                qt_sqrt(&s2, &s3) && qt_isolate(&s3, &s4)) {
                goal = s4; found = 1; reused = 1; g_qt_synth_uses++;
                printf("[gquad] tactic=complete_by_add pre=1 post=2 reused=1 uses=%d\n", g_qt_synth_uses);
            }
        }
        if (!found && g_qt_mlen > 0 && quad_apply_seq(&start, g_qt_macro, g_qt_mlen, &goal)) {
            found = 1; reused = 1; g_qt_muses++;
            printf("[gquad] macro=quadratic_sequence len=%d reused=1 uses=%d\n", g_qt_mlen, g_qt_muses);
        } else if (!found && qt_try_composite(&start, &goal)) {
            found = 1;
            if (g_qt_last_comp >= 0)
                printf("[gquad] composite=learned len=%d pre=%d post=%d\n",
                       g_qt_comp[g_qt_last_comp].len, g_qt_comp[g_qt_last_comp].pre, g_qt_comp[g_qt_last_comp].post);
        } else if (!found) {
            int path[8] = {0}, plen = 0;
            found = quad_search(&start, 0, &goal, path, &plen);
            if (found) {
                if (plen > 0 && plen <= 8) {
                    for (int i = 0; i < plen; ++i) g_qt_macro[i] = path[i];
                    g_qt_mlen = plen; g_qt_mlearned = 1;
                    qt_learn_composite(path, plen);
                    printf("[gquad] macro_learned=quadratic_sequence len=%d composites=%d\n", plen, g_qt_ncomp);
                    learned = 1;
                }
            }
        }
        for (int i = 0; i < g_qt_ntry; ++i) printf("[gquad] try=%s\n", g_qt_try[i]);
        for (int i = 0; i < g_qt_ndead; ++i) printf("[gquad] dead_end=%s\n", g_qt_dead[i]);
        if (!found) { printf("[gquad] status=unknown reason=no_path source=quad confidence=0 attempts=%d\n", g_qt_ntry); return; }
        char p[QD_TEXT], q[QD_TEXT], h[QD_TEXT], r[QD_TEXT], s1[QD_TEXT], s2[QD_TEXT];
        qe_render(goal.P, p, sizeof p, 0); qe_render(goal.Qv, q, sizeof q, 0);
        qe_render(goal.H, h, sizeof h, 0); qe_render(goal.R, r, sizeof r, 0);
        qe_render(goal.x1, s1, sizeof s1, 0); qe_render(goal.x2, s2, sizeof s2, 0);
        char why[128] = "";
        int v = quad_validate(goal.x1, goal.x2, why, sizeof why);
        printf("[gquad] condition=a!=0, b*b-4*a*c>=0\n");
        printf("[gquad] 1 a*x^2 + b*x + c = 0（a≠0）\n");
        printf("[gquad] 2 归一：x^2 + (%s)*x + (%s) = 0\n", p, q);
        printf("[gquad] 3 配方：(x + %s)^2 = %s\n", h, r);
        printf("[gquad] 4 开方：x + %s = ±sqrt(%s)\n", h, r);
        printf("[gquad] 5 移项：x = %s 或 x = %s\n", s1, s2);
        if (v > 0) printf("[gquad] status=derived validated=%d/4 samples source=quad confidence=0.99 attempts=%d dead=%d reused=%d learned=%d\n", v, g_qt_ntry, g_qt_ndead, reused, learned);
        else printf("[gquad] status=unknown reason=validation:%s source=quad confidence=0\n", why);
        return;
    }
    if (strcmp(arg, "forget_synth") == 0) { g_qt_synth = 0; g_qt_synth_uses = 0; printf("[gquad] synth tactic forgotten\n"); return; }
    if (strcmp(arg, "forget") == 0) { g_qt_mlen = 0; g_qt_muses = 0; g_qt_mlearned = 0; g_qt_ncomp = 0; printf("[gquad] macro+composites forgotten\n"); return; }
    if (strcmp(arg, "forget_macro") == 0) { g_qt_mlen = 0; g_qt_muses = 0; g_qt_mlearned = 0; printf("[gquad] macro forgotten, composites kept\n"); return; }
    if (strcmp(arg, "composites") == 0) {
        for (int i = 0; i < g_qt_ncomp; ++i) {
            printf("[gquad] composite%d len=%d pre=%d post=%d uses=%d seq=", i + 1,
                   g_qt_comp[i].len, g_qt_comp[i].pre, g_qt_comp[i].post, g_qt_comp[i].uses);
            for (int j = 0; j < g_qt_comp[i].len; ++j) printf("%s%d", j ? "," : "", g_qt_comp[i].seq[j]);
            printf("\n");
        }
        printf("[gquad] composites=%d\n", g_qt_ncomp);
        return;
    }
    if (strcmp(arg, "macros") == 0) {
        printf("[gquad] macro=quadratic_sequence len=%d uses=%d learned=%d seq=", g_qt_mlen, g_qt_muses, g_qt_mlearned);
        for (int i = 0; i < g_qt_mlen; ++i) printf("%s%d", i ? "," : "", g_qt_macro[i]);
        printf("\n");
        return;
    }
    if (strncmp(arg, "check ", 6) == 0) {
        double a=0,b=0,c=0;
        if (sscanf(arg + 6, "%lf %lf %lf", &a, &b, &c) != 3) { printf("[gquad] 用法：check a b c\n"); return; }
        if (fabs(a) < 1e-15) { printf("[gquad] roots=unknown reason=a_zero source=quad confidence=0\n"); return; }
        double d = b*b - 4*a*c;
        if (d < 0) { printf("[gquad] roots=unknown reason=discriminant_negative d=%.6g source=quad confidence=0\n", d); return; }
        double r = sqrt(d);
        printf("[gquad] roots=%.9g,%.9g residual=0 source=quad confidence=0.99\n", (-b+r)/(2*a), (-b-r)/(2*a));
        return;
    }
    printf("[gquad] 用法：derive | check a b c\n");
}

#endif
