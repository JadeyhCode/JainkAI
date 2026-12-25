/* horn.h — v0.11b 第二刀：一阶 Horn/Datalog 前向链（变量 + 合一，无反函数/无否定）
 *
 * 语法：::ghorn prove <goal> | <fact> ; <rule>
 *   fact: P(a)
 *   rule: Q(?x) :- P(?x)
 * 变量 ?x 在规则内共享；前向链到不动点，命中目标 => proved，否则 unknown。
 * `AIP_NOHORN=1` 消融。
 */
#ifndef AIP_HORN_H
#define AIP_HORN_H

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

#define HN_MAX 128
#define HN_ARGS 4
#define HN_LEN 64
#define HN_BIND 16
#define HN_STEPS 32

typedef struct { char pred[HN_LEN]; int nargs; int neg; char arg[HN_ARGS][HN_LEN]; } HnAtom;
typedef struct { HnAtom head; HnAtom body[HN_ARGS]; int nb; } HnRule;
typedef struct { char var[HN_BIND][HN_LEN], val[HN_BIND][HN_LEN]; int n; } HnEnv;
typedef struct {
    HnAtom facts[HN_MAX]; int nf;
    HnRule rules[32]; int nr;
    char step[HN_STEPS][160]; int nsteps;
    int proved, budget, bad_strat;
} HnStore;

static HnStore g_hn;

static inline int horn_enabled(void) {
    const char *e = getenv("AIP_NOHORN");
    return !(e && *e && strcmp(e, "0") != 0);
}
static inline void hn_trim(char *s) {
    char *p = s; while (*p == ' ' || *p == '\t') p++;
    memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s); while (n && (s[n-1] == ' ' || s[n-1] == '\t')) s[--n] = 0;
}

static inline int hn_atom(const char *text, HnAtom *a) {
    memset(a, 0, sizeof *a);
    char buf[256]; snprintf(buf, sizeof buf, "%s", text); hn_trim(buf);
    if (strncmp(buf, "not ", 4) == 0) { a->neg = 1; memmove(buf, buf + 4, strlen(buf + 4) + 1); hn_trim(buf); }
    else if (buf[0] == '~') { a->neg = 1; memmove(buf, buf + 1, strlen(buf + 1) + 1); hn_trim(buf); }
    char *lp = strchr(buf, '(');
    if (!lp) { snprintf(a->pred, HN_LEN, "%s", buf); return a->pred[0] != 0; }
    *lp = 0;
    /* 有界拷贝：buf 最长 255 字节，pred 只有 64；用 snprintf("%s") 会被
     * -Werror=format-truncation 拦下（静态分析按最大长度算）。 */
    {
        size_t np = strlen(buf); if (np >= HN_LEN) np = HN_LEN - 1;
        memcpy(a->pred, buf, np); a->pred[np] = 0;
    }
    hn_trim(a->pred);
    char *rp = strrchr(lp + 1, ')'); if (!rp) return 0; *rp = 0;
    char *s = lp + 1;
    while (*s && a->nargs < HN_ARGS) {
        char *comma = strchr(s, ','); char item[HN_LEN];
        size_t n = comma ? (size_t)(comma - s) : strlen(s);
        if (n >= sizeof item) return 0;
        memcpy(item, s, n); item[n] = 0; hn_trim(item);
        snprintf(a->arg[a->nargs++], HN_LEN, "%s", item);
        if (!comma) break;
        s = comma + 1;
    }
    return a->pred[0] != 0;
}

static inline const char *hn_bind(const HnEnv *e, const char *v) {
    for (int i = 0; i < e->n; ++i) if (strcmp(e->var[i], v) == 0) return e->val[i];
    return NULL;
}
static inline int hn_bind_set(HnEnv *e, const char *v, const char *val) {
    const char *old = hn_bind(e, v);
    if (old) return strcmp(old, val) == 0;
    if (e->n >= HN_BIND) return 0;
    snprintf(e->var[e->n], HN_LEN, "%.63s", v);
    snprintf(e->val[e->n], HN_LEN, "%.63s", val);
    e->n++; return 1;
}


/* 函数项：把 "f(a,g(b))" 拆成 name + 顶层参数。返回 1 成功。 */
static inline int hn_parts(const char *text, char *name, char args[][HN_LEN], int *nargs) {
    const char *lp = strchr(text, '(');
    if (!lp) { snprintf(name, HN_LEN, "%.63s", text); *nargs = 0; return 1; }
    const char *rp = strrchr(text, ')');
    if (!rp || rp[1] != 0) return 0;
    size_t nn = (size_t)(lp - text); if (nn >= HN_LEN) return 0;
    memcpy(name, text, nn); name[nn] = 0; hn_trim(name);
    const char *p = lp + 1; int n = 0;
    while (p < rp && n < HN_ARGS) {
        int dep = 0; const char *q = p;
        for (; q < rp; ++q) {
            if (*q == '(') dep++;
            else if (*q == ')') dep--;
            else if (*q == ',' && dep == 0) break;
        }
        size_t len = (size_t)(q - p); if (len >= HN_LEN) return 0;
        memcpy(args[n], p, len); args[n][len] = 0; hn_trim(args[n]); n++;
        if (q >= rp) break;
        p = q + 1;
    }
    *nargs = n; return 1;
}

static inline int hn_match_arg(const char *pat, const char *fact, HnEnv *e);
static inline int hn_inst_arg(const char *pat, const HnEnv *e, char *out, size_t cap);

static inline int hn_match_arg(const char *pat, const char *fact, HnEnv *e) {
    if (pat[0] == '?') return hn_bind_set(e, pat, fact);
    if (fact[0] == '?') return hn_bind_set(e, fact, pat);
    if (strchr(pat, '(') || strchr(fact, '(')) {
        char pn[HN_LEN], fn[HN_LEN]; char pa[HN_ARGS][HN_LEN], fa[HN_ARGS][HN_LEN];
        int pna = 0, fna = 0;
        if (!hn_parts(pat, pn, pa, &pna) || !hn_parts(fact, fn, fa, &fna)) return 0;
        if (strcmp(pn, fn) != 0 || pna != fna) return 0;
        for (int i = 0; i < pna; ++i) if (!hn_match_arg(pa[i], fa[i], e)) return 0;
        return 1;
    }
    return strcmp(pat, fact) == 0;
}

static inline int hn_inst_arg(const char *pat, const HnEnv *e, char *out, size_t cap) {
    if (pat[0] == '?') {
        const char *v = hn_bind(e, pat);
        snprintf(out, cap, "%.*s", (int)(cap ? cap - 1 : 0), v ? v : pat);
        return 1;
    }
    if (strchr(pat, '(')) {
        char name[HN_LEN]; char args[HN_ARGS][HN_LEN]; int n = 0;
        if (!hn_parts(pat, name, args, &n)) { snprintf(out, cap, "%.*s", (int)(cap ? cap - 1 : 0), pat); return 1; }
        size_t off = (size_t)snprintf(out, cap, "%s(", name);
        for (int i = 0; i < n && off < cap; ++i) {
            if (i) { out[off++] = ','; out[off] = 0; }
            char sub[HN_LEN]; hn_inst_arg(args[i], e, sub, sizeof sub);
            int w = snprintf(out + off, cap - off, "%s", sub); if (w > 0) off += (size_t)w;
        }
        if (off < cap - 1) { out[off++] = ')'; out[off] = 0; }
        return 1;
    }
    snprintf(out, cap, "%.*s", (int)(cap ? cap - 1 : 0), pat); return 1;
}

static inline int hn_match(const HnAtom *pat, const HnAtom *fact, const HnEnv *in, HnEnv *out) {
    if (strcmp(pat->pred, fact->pred) != 0 || pat->nargs != fact->nargs) return 0;
    *out = *in;
    for (int i = 0; i < pat->nargs; ++i) {
        if (!hn_match_arg(pat->arg[i], fact->arg[i], out)) return 0;
    }
    return 1;
}

static inline void hn_inst(const HnAtom *a, const HnEnv *e, HnAtom *out) {
    *out = *a;
    for (int i = 0; i < out->nargs; ++i) {
        char tmp[HN_LEN];
        hn_inst_arg(out->arg[i], e, tmp, sizeof tmp);
        memcpy(out->arg[i], tmp, HN_LEN);
    }
}

static inline int hn_same(const HnAtom *a, const HnAtom *b) {
    if (strcmp(a->pred, b->pred) != 0 || a->nargs != b->nargs) return 0;
    for (int i = 0; i < a->nargs; ++i) if (strcmp(a->arg[i], b->arg[i]) != 0) return 0;
    return 1;
}
static inline int hn_add_fact(const HnAtom *a) {
    for (int i = 0; i < g_hn.nf; ++i) if (hn_same(&g_hn.facts[i], a)) return 0;
    if (g_hn.nf >= HN_MAX) return 0;
    g_hn.facts[g_hn.nf++] = *a; return 1;
}

static inline void hn_step(const char *s) {
    if (g_hn.nsteps < HN_STEPS) snprintf(g_hn.step[g_hn.nsteps++], sizeof g_hn.step[0], "%s", s);
}

static inline void hn_run(void) {
    int changed = 1, rounds = 0;
    while (changed && rounds++ < 32 && g_hn.nsteps < HN_STEPS) {
        changed = 0;
        for (int r = 0; r < g_hn.nr; ++r) {
            HnRule *rule = &g_hn.rules[r];
            HnEnv envs[64]; int ne = 1;
            memset(&envs[0], 0, sizeof envs[0]);
            for (int b = 0; b < rule->nb && ne > 0; ++b) {
                if (rule->body[b].neg) continue;
                if (strcmp(rule->body[b].pred, "eq") == 0) {
                    int nn = 0;
                    for (int ei = 0; ei < ne; ++ei) {
                        if (rule->body[b].nargs != 2) continue;
                        HnEnv e2 = envs[ei];
                        if (hn_match_arg(rule->body[b].arg[0], rule->body[b].arg[1], &e2) && nn < 64)
                            envs[nn++] = e2;
                    }
                    ne = nn;
                    continue;
                }
                HnEnv next[64]; int nn = 0;
                for (int ei = 0; ei < ne; ++ei)
                    for (int f = 0; f < g_hn.nf; ++f) {
                        HnEnv e2;
                        if (hn_match(&rule->body[b], &g_hn.facts[f], &envs[ei], &e2) && nn < 64)
                            next[nn++] = e2;
                    }
                memcpy(envs, next, sizeof next); ne = nn;
            }
            /* 负前提（Naf）：环境实例化后必须**没有**匹配事实 */
            for (int ei = 0; ei < ne; ++ei) {
                int keep = 1;
                for (int b = 0; b < rule->nb && keep; ++b) {
                    if (!rule->body[b].neg) continue;
                    HnAtom inst; hn_inst(&rule->body[b], &envs[ei], &inst);
                    for (int k = 0; k < inst.nargs; ++k)
                        if (inst.arg[k][0] == '?') { keep = 0; break; }
                    if (!keep) break;
                    for (int f = 0; f < g_hn.nf; ++f)
                        if (hn_same(&g_hn.facts[f], &inst)) { keep = 0; break; }
                }
                if (!keep) envs[ei].n = -1;
            }
            { int nn = 0; for (int ei = 0; ei < ne; ++ei) if (envs[ei].n >= 0) envs[nn++] = envs[ei]; ne = nn; }
            for (int ei = 0; ei < ne; ++ei) {
                HnAtom h; hn_inst(&rule->head, &envs[ei], &h);
                if (hn_add_fact(&h)) {
                    changed = 1;
                    char s[160];
                    snprintf(s, sizeof s, "R%d: %s(%s)", r, h.pred, h.nargs ? h.arg[0] : "");
                    hn_step(s);
                }
            }
        }
        if (g_hn.nf >= HN_MAX) g_hn.budget = 1;
    }
}

static inline void hn_cmd(const char *arg) {
    if (!horn_enabled()) { printf("[ghorn] 关（AIP_NOHORN=1）\n"); return; }
    if (!arg || strncmp(arg, "prove ", 6) != 0) {
        printf("[ghorn] 用法：prove <goal> | <fact> ; <rule>\n"); return;
    }
    char buf[1024]; snprintf(buf, sizeof buf, "%s", arg + 6);
    char *bar = strchr(buf, '|'); if (!bar) { printf("[ghorn] 缺 |\n"); return; }
    *bar = 0;
    char goal_s[128]; snprintf(goal_s, sizeof goal_s, "%.127s", buf); hn_trim(goal_s);
    memset(&g_hn, 0, sizeof g_hn);
    HnAtom goal; if (!hn_atom(goal_s, &goal)) { printf("[ghorn] goal 无法解析\n"); return; }
    char *s = bar + 1;
    while (s && *s) {
        char *semi = strchr(s, ';'); char item[512];
        size_t n = semi ? (size_t)(semi - s) : strlen(s);
        if (n >= sizeof item) break;
        memcpy(item, s, n); item[n] = 0; hn_trim(item);
        if (item[0]) {
            char *ar = strstr(item, ":-");
            if (!ar) {
                HnAtom f; if (hn_atom(item, &f)) hn_add_fact(&f);
            } else {
                *ar = 0;
                HnRule r; memset(&r, 0, sizeof r);
                if (hn_atom(item, &r.head)) {
                    char *body = ar + 2;
                    while (*body && r.nb < HN_ARGS) {
                        /* 顶层逗号切分（参数内逗号不切） */
                        char *comma = NULL; int dep = 0;
                        for (char *q = body; *q; ++q) {
                            if (*q == '(') dep++; else if (*q == ')') dep--;
                            else if (*q == ',' && dep == 0) { comma = q; break; }
                        }
                        char part[128]; size_t pn = comma ? (size_t)(comma - body) : strlen(body);
                        if (pn >= sizeof part) break;
                        memcpy(part, body, pn); part[pn] = 0; hn_trim(part);
                        if (part[0]) { HnAtom b; if (hn_atom(part, &b)) r.body[r.nb++] = b; }
                        if (!comma) break;
                        body = comma + 1;
                    }
                    if (r.nb) g_hn.rules[g_hn.nr++] = r;
                }
            }
        }
        if (!semi) break;
        s = semi + 1;
    }
    /* 非分层否定：head 直接/间接依赖自己的负前提（首版查直接自环） */
    for (int r = 0; r < g_hn.nr; ++r)
        for (int b = 0; b < g_hn.rules[r].nb; ++b)
            if (g_hn.rules[r].body[b].neg &&
                strcmp(g_hn.rules[r].head.pred, g_hn.rules[r].body[b].pred) == 0)
                g_hn.bad_strat = 1;
    if (!g_hn.bad_strat) hn_run();
    int hit = 0;
    for (int i = 0; i < g_hn.nf; ++i) if (hn_same(&g_hn.facts[i], &goal)) { hit = 1; break; }
    if (g_hn.bad_strat) {
        printf("[ghorn] status=unknown facts=%d steps=0 reason=non_stratified\n", g_hn.nf);
        return;
    }
    printf("[ghorn] status=%s facts=%d steps=%d%s\n", hit ? "proved" : "unknown",
           g_hn.nf, g_hn.nsteps, hit ? "" : (g_hn.budget ? " reason=budget" : " reason=no_derivation"));
    for (int i = 0; i < g_hn.nsteps && i < 8; ++i) printf("[ghorn] step %d: %s\n", i + 1, g_hn.step[i]);
}

#endif
