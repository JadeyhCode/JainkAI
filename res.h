/* res.h — v0.11b：一阶二元归结（变量 + 函数项，无等词公理）
 *
 * ::gres prove <goal> | <clause> ; <clause>
 *   clause = 文字用 v 连接，~ 表否定，例：P(?x) v ~Q(?x)
 * 目标取反加入子句集；二元归结；空子句 => proved，否则 unknown。
 * `AIP_NORES=1` 消融。
 */
#ifndef AIP_RES_H
#define AIP_RES_H

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define RS_MAX 64
#define RS_LIT 4
#define RS_STEPS 24

typedef struct { HnAtom a; int neg; } RsLit;
typedef struct { RsLit l[RS_LIT]; int n; int id, p1, p2; } RsClause;
typedef struct { RsClause c[RS_MAX]; int n; int steps; int next_id; int paramods; int paramod_vars; int empty_p1, empty_p2; char step[RS_STEPS][160]; } RsStore;
static RsStore g_res;

static inline int res_enabled(void) {
    const char *e = getenv("AIP_NORES");
    return !(e && *e && strcmp(e, "0") != 0);
}
static inline void rs_trim(char *s) {
    char *p = s; while (*p == ' ' || *p == '\t') p++;
    memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s); while (n && (s[n-1] == ' ' || s[n-1] == '\t')) s[--n] = 0;
}
static inline int rs_parse_clause(const char *text, RsClause *c) {
    memset(c, 0, sizeof *c);
    char buf[512]; snprintf(buf, sizeof buf, "%s", text);
    char *s = buf;
    while (s && *s && c->n < RS_LIT) {
        char *v = strchr(s, 'v');
        char item[256]; size_t n = v ? (size_t)(v - s) : strlen(s);
        if (n >= sizeof item) return 0;
        memcpy(item, s, n); item[n] = 0; rs_trim(item);
        if (item[0]) {
            int neg = 0;
            if (item[0] == '~') { neg = 1; memmove(item, item + 1, strlen(item)); rs_trim(item); }
            if (!hn_atom(item, &c->l[c->n].a)) return 0;
            c->l[c->n].neg = neg; c->n++;
        }
        if (!v) break;
        s = v + 1;
    }
    return c->n > 0;
}
static inline int rs_same_atom(const HnAtom *a, const HnAtom *b) { return hn_same(a, b); }
static inline int rs_clause_same(const RsClause *a, const RsClause *b) {
    if (a->n != b->n) return 0;
    for (int i = 0; i < a->n; ++i) {
        int hit = 0;
        for (int j = 0; j < b->n; ++j)
            if (a->l[i].neg == b->l[j].neg && rs_same_atom(&a->l[i].a, &b->l[j].a)) { hit = 1; break; }
        if (!hit) return 0;
    }
    return 1;
}
static inline int rs_has_lit(const RsClause *c, const RsLit *x) {
    for (int i = 0; i < c->n; ++i)
        if (c->l[i].neg == x->neg && rs_same_atom(&c->l[i].a, &x->a)) return 1;
    return 0;
}
static inline int rs_add(const RsClause *c) {
    if (c->n == 0) return 1;
    for (int i = 0; i < g_res.n; ++i) if (rs_clause_same(&g_res.c[i], c)) return 0;
    if (g_res.n >= RS_MAX) return 0;
    RsClause cp = *c;
    cp.id = g_res.next_id++;
    g_res.c[g_res.n++] = cp; return 1;
}


static inline void rs_rewrite_arg(char *arg, const char *from, const char *to) {
    if (strcmp(arg, from) == 0) snprintf(arg, HN_LEN, "%s", to);
}
static inline void rs_rewrite_clause(RsClause *c, const char *from, const char *to) {
    for (int i = 0; i < c->n; ++i)
        for (int a = 0; a < c->l[i].a.nargs; ++a)
            rs_rewrite_arg(c->l[i].a.arg[a], from, to);
}

static inline void res_cmd(const char *arg) {
    if (!res_enabled()) { printf("[gres] 关（AIP_NORES=1）\n"); return; }
    if (!arg || strncmp(arg, "prove ", 6) != 0) {
        printf("[gres] 用法：prove <goal> | <clause> ; ...\n"); return;
    }
    char buf[1024]; snprintf(buf, sizeof buf, "%s", arg + 6);
    char *bar = strchr(buf, '|'); if (!bar) { printf("[gres] 缺 |\n"); return; }
    *bar = 0;
    memset(&g_res, 0, sizeof g_res);
    HnAtom goal; if (!hn_atom(buf, &goal)) { printf("[gres] goal 无法解析\n"); return; }
    RsClause ng; memset(&ng, 0, sizeof ng); ng.n = 1; ng.l[0].a = goal; ng.l[0].neg = 1; ng.p1 = ng.p2 = -1;
    rs_add(&ng);
    char *s = bar + 1;
    while (s && *s) {
        char *semi = strchr(s, ';'); char item[512];
        size_t n = semi ? (size_t)(semi - s) : strlen(s);
        if (n >= sizeof item) break;
        memcpy(item, s, n); item[n] = 0; rs_trim(item);
        if (item[0]) { RsClause c; if (rs_parse_clause(item, &c)) { c.p1 = c.p2 = -1; rs_add(&c); } }
        if (!semi) break;
        s = semi + 1;
    }
    /* ground 等词：把 eq(a,b) 事实当替换，重写其余子句 */
    for (int i = 0; i < g_res.n; ++i) {
        RsClause *e = &g_res.c[i];
        if (e->n != 1 || e->l[0].neg || strcmp(e->l[0].a.pred, "eq") != 0 ||
            e->l[0].a.nargs != 2) continue;
        const char *a = e->l[0].a.arg[0], *b = e->l[0].a.arg[1];
        if (a[0] == '?' || b[0] == '?') continue;
        for (int j = 0; j < g_res.n; ++j) {
            if (j == i) continue;
            rs_rewrite_clause(&g_res.c[j], a, b);
        }
    }
    int proved = 0;
    for (int round = 0; round < 32 && !proved; ++round) {
        int added = 0;
        int base = g_res.n;
        /* 因子化：同一子句里两个同号文字可合一 ⇒ 去掉一个 */
        for (int i = 0; i < base && !proved; ++i) {
            RsClause A = g_res.c[i];
            if (A.n < 2) continue;
            for (int x = 0; x < A.n && !proved; ++x)
                for (int y = x + 1; y < A.n; ++y) {
                    if (A.l[x].neg != A.l[y].neg) continue;
                    if (A.l[x].a.nargs != A.l[y].a.nargs) continue;
                    HnEnv env; memset(&env, 0, sizeof env);
                    int ok = 1;
                    for (int k = 0; k < A.l[x].a.nargs && ok; ++k)
                        if (!hn_match_arg(A.l[x].a.arg[k], A.l[y].a.arg[k], &env)) ok = 0;
                    if (!ok) continue;
                    RsClause F; memset(&F, 0, sizeof F); F.p1 = A.id; F.p2 = -1;
                    for (int k = 0; k < A.n; ++k) {
                        if (k == y) continue;
                        RsLit l = A.l[k]; hn_inst(&l.a, &env, &l.a);
                        if (!rs_has_lit(&F, &l)) F.l[F.n++] = l;
                    }
                    if (F.n && rs_add(&F)) {
                        added = 1;
                        if (g_res.steps < RS_STEPS) snprintf(g_res.step[g_res.steps], 160, "factor C%d", i);
                        g_res.steps++;
                    }
                }
        }
        /* 变量 paramodulation：eq(?x,t) 与 B 的参数合一后把 t 写回 */
        for (int i = 0; i < base && !proved; ++i) {
            RsClause A = g_res.c[i];
            for (int x = 0; x < A.n; ++x) {
                if (A.l[x].neg || strcmp(A.l[x].a.pred, "eq") != 0 || A.l[x].a.nargs != 2) continue;
                for (int dir = 0; dir < 2; ++dir) {
                    const char *from = A.l[x].a.arg[dir ? 1 : 0];
                    const char *to = A.l[x].a.arg[dir ? 0 : 1];
                    if (!strchr(from, '?') && !strchr(to, '?')) continue;
                    for (int j = 0; j < base; ++j) {
                        RsClause B = g_res.c[j];
                        for (int q = 0; q < B.n; ++q) {
                            if (strcmp(B.l[q].a.pred, "eq") == 0) continue;
                            for (int a = 0; a < B.l[q].a.nargs; ++a) {
                                HnEnv env; memset(&env, 0, sizeof env);
                                if (!hn_match_arg(from, B.l[q].a.arg[a], &env)) continue;
                                char nv[HN_LEN]; hn_inst_arg(to, &env, nv, sizeof nv);
                                RsClause R = B; R.p1 = A.id; R.p2 = B.id;
                                snprintf(R.l[q].a.arg[a], HN_LEN, "%.63s", nv);
                                for (int z = 0; z < R.n; ++z) hn_inst(&R.l[z].a, &env, &R.l[z].a);
                                for (int k = 0; k < A.n && R.n < RS_LIT; ++k) {
                                    if (k == x) continue;
                                    RsLit l = A.l[k]; hn_inst(&l.a, &env, &l.a);
                                    if (!rs_has_lit(&R, &l)) R.l[R.n++] = l;
                                }
                                if (rs_add(&R)) {
                                    added = 1; g_res.paramods++; g_res.paramod_vars++;
                                    if (g_res.steps < RS_STEPS) snprintf(g_res.step[g_res.steps], 160, "paramod* C%d,C%d", i, j);
                                    g_res.steps++;
                                }
                            }
                        }
                    }
                }
            }
        }
        /* ground paramodulation：A 里正等式 eq(a,b) 改写 B 的参数 a->b */
        for (int i = 0; i < base && !proved; ++i) {
            RsClause A = g_res.c[i];
            for (int x = 0; x < A.n; ++x) {
                if (A.l[x].neg || strcmp(A.l[x].a.pred, "eq") != 0 || A.l[x].a.nargs != 2) continue;
                const char *from = A.l[x].a.arg[0], *to = A.l[x].a.arg[1];
                if (from[0] == '?' || to[0] == '?') continue;
                for (int j = 0; j < base; ++j) {
                    RsClause R = g_res.c[j]; int changed = 0;
                    for (int q = 0; q < R.n; ++q) {
                        if (strcmp(R.l[q].a.pred, "eq") == 0) continue;
                        for (int a = 0; a < R.l[q].a.nargs; ++a)
                            if (strcmp(R.l[q].a.arg[a], from) == 0) {
                                snprintf(R.l[q].a.arg[a], HN_LEN, "%.63s", to); changed = 1;
                            }
                    }
                    if (changed) {
                        for (int k = 0; k < A.n && R.n < RS_LIT; ++k) {
                            if (k == x) continue;
                            RsLit l = A.l[k];
                            if (!rs_has_lit(&R, &l)) R.l[R.n++] = l;
                        }
                        R.p1 = A.id; R.p2 = g_res.c[j].id;
                        if (rs_add(&R)) {
                            added = 1; g_res.paramods++;
                            if (g_res.steps < RS_STEPS) snprintf(g_res.step[g_res.steps], 160, "paramod C%d,C%d", i, j);
                            g_res.steps++;
                        }
                    }
                }
            }
        }
        for (int i = 0; i < base && !proved; ++i)
            for (int j = 0; j < base && !proved; ++j) {
                RsClause A = g_res.c[i], B = g_res.c[j];
                char pa[16], pb[16]; snprintf(pa, sizeof pa, "a%d", round * 64 + i);
                snprintf(pb, sizeof pb, "b%d", round * 64 + j);
                for (int x = 0; x < A.n; ++x) sld_rename_atom(&A.l[x].a, pa);
                for (int y = 0; y < B.n; ++y) sld_rename_atom(&B.l[y].a, pb);
                for (int x = 0; x < A.n && !proved; ++x)
                    for (int y = 0; y < B.n; ++y) {
                        if (A.l[x].neg == B.l[y].neg) continue;
                        if (strcmp(A.l[x].a.pred, B.l[y].a.pred) != 0) continue;
                        HnEnv env; memset(&env, 0, sizeof env);
                        int ok = 1;
                        for (int k = 0; k < A.l[x].a.nargs && ok; ++k)
                            if (!hn_match_arg(A.l[x].a.arg[k], B.l[y].a.arg[k], &env)) ok = 0;
                        if (!ok || A.l[x].a.nargs != B.l[y].a.nargs) continue;
                        RsClause R; memset(&R, 0, sizeof R); R.p1 = A.id; R.p2 = B.id;
                        for (int k = 0; k < A.n; ++k) {
                            if (k == x) continue;
                            RsLit l = A.l[k]; hn_inst(&l.a, &env, &l.a);
                            if (!rs_has_lit(&R, &l)) R.l[R.n++] = l;
                        }
                        for (int k = 0; k < B.n; ++k) {
                            if (k == y) continue;
                            RsLit l = B.l[k]; hn_inst(&l.a, &env, &l.a);
                            if (!rs_has_lit(&R, &l)) R.l[R.n++] = l;
                        }
                        int taut = 0;
                        for (int p = 0; p < R.n && !taut; ++p)
                            for (int q = p + 1; q < R.n; ++q)
                                if (R.l[p].neg != R.l[q].neg && rs_same_atom(&R.l[p].a, &R.l[q].a)) taut = 1;
                        if (taut) continue;
                        if (R.n == 0) {
                            if (g_res.steps < RS_STEPS) snprintf(g_res.step[g_res.steps], 160, "C%d + C%d -> []", i, j);
                            g_res.empty_p1 = A.id; g_res.empty_p2 = B.id;
                            g_res.steps++; proved = 1; break;
                        }
                        if (rs_add(&R)) { added = 1; g_res.steps++; }
                    }
            }
        if (!proved && !added) break;
        if (!proved && g_res.n >= RS_MAX) { printf("[gres] status=unknown clauses=%d steps=%d reason=budget source=resolution confidence=0\n", g_res.n, g_res.steps); return; }
    }
    printf("[gres] status=%s clauses=%d steps=%d paramod=%d paramod_var=%d source=resolution confidence=%s\n", proved ? "proved" : "unknown", g_res.n, g_res.steps, g_res.paramods, g_res.paramod_vars, proved ? "0.95" : "0");
    if (proved) {
        printf("[gres] dag nodes=%d\n", g_res.n);
        for (int i = 0; i < g_res.n; ++i)
            if (g_res.c[i].p1 >= 0)
                printf("[gres] dag %d <- %d,%d\n", g_res.c[i].id, g_res.c[i].p1, g_res.c[i].p2);
        if (g_res.empty_p1 >= 0)
            printf("[gres] dag empty <- %d,%d\n", g_res.empty_p1, g_res.empty_p2);
        GProof p; memset(&p, 0, sizeof p);
        snprintf(p.goal, sizeof p.goal, "%s", goal.pred);
        for (int i = 0; i < g_res.steps && i < PROOF_MAX_STEPS; ++i)
            proof_add_step(&p, g_res.step[i][0] ? g_res.step[i] : "resolvent");
        p.status = GPROOF_PROVED;
        printf("[gres] hash=%016llx\n", (unsigned long long)proof_hash(&p));
    }
}

#endif
