/* sld.h — v0.11b：反向 SLD 证明（ground 片段，复用 horn 的原子/规则结构）
 *
 * ::gsld prove <goal> | <fact> ; <head> :- <body1>,<body2>
 * 从目标反向找规则/事实；记录步骤；有深度/节点预算。
 * 当前是 ground 片段（变量在规则内可用，但作用域不做重命名）。
 * `AIP_NOSLD=1` 消融。
 */
#ifndef AIP_SLD_H
#define AIP_SLD_H

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define SLD_MAX 128
#define SLD_STEPS 24

typedef struct { HnAtom facts[SLD_MAX]; int nf; HnRule rules[32]; int nr; int nodes; int has_var; int calls; } SldStore;
static SldStore g_sld;

static inline int sld_enabled(void) {
    const char *e = getenv("AIP_NOSLD");
    return !(e && *e && strcmp(e, "0") != 0);
}


static inline void sld_rename_arg(const char *in, char *out, size_t cap, const char *pfx) {
    if (!in || !out || !cap) return;
    if (in[0] == '?') { snprintf(out, cap, "?%s_%s", pfx, in + 1); return; }
    if (strchr(in, '(')) {
        char name[HN_LEN]; char args[HN_ARGS][HN_LEN]; int n = 0;
        if (!hn_parts(in, name, args, &n)) { snprintf(out, cap, "%s", in); return; }
        size_t off = (size_t)snprintf(out, cap, "%s(", name);
        for (int i = 0; i < n && off < cap; ++i) {
            if (i) { out[off++] = ','; out[off] = 0; }
            char sub[HN_LEN]; sld_rename_arg(args[i], sub, sizeof sub, pfx);
            int w = snprintf(out + off, cap - off, "%s", sub); if (w > 0) off += (size_t)w;
        }
        if (off < cap - 1) { out[off++] = ')'; out[off] = 0; }
        return;
    }
    snprintf(out, cap, "%s", in);
}
static inline void sld_rename_atom(HnAtom *a, const char *pfx) {
    for (int i = 0; i < a->nargs; ++i) {
        char tmp[HN_LEN]; sld_rename_arg(a->arg[i], tmp, sizeof tmp, pfx);
        snprintf(a->arg[i], HN_LEN, "%s", tmp);
    }
}

static inline void sld_load(const char *text) {
    memset(&g_sld, 0, sizeof g_sld);
    const char *s = text;
    while (s && *s) {
        const char *semi = strchr(s, ';'); char item[512];
        size_t n = semi ? (size_t)(semi - s) : strlen(s);
        if (n >= sizeof item) break;
        memcpy(item, s, n); item[n] = 0;
        /* trim */
        { char *q = item; while (*q == ' ') q++; memmove(item, q, strlen(q) + 1);
          size_t z = strlen(item); while (z && item[z-1] == ' ') item[--z] = 0; }
        if (item[0]) {
            char *ar = strstr(item, ":-");
            if (!ar) {
                HnAtom f; if (hn_atom(item, &f) && g_sld.nf < SLD_MAX) g_sld.facts[g_sld.nf++] = f;
            } else {
                *ar = 0;
                HnRule r; memset(&r, 0, sizeof r);
                if (hn_atom(item, &r.head)) {
                    char *body = ar + 2;
                    while (*body && r.nb < HN_ARGS) {
                        int dep = 0; char *comma = NULL;
                        for (char *q = body; *q; ++q) {
                            if (*q == '(') dep++;
                            else if (*q == ')') dep--;
                            else if (*q == ',' && dep == 0) { comma = q; break; }
                        }
                        char part[128]; size_t pn = comma ? (size_t)(comma - body) : strlen(body);
                        if (pn >= sizeof part) break;
                        memcpy(part, body, pn); part[pn] = 0;
                        { char *q = part; while (*q == ' ') q++; memmove(part, q, strlen(q) + 1);
                          size_t z = strlen(part); while (z && part[z-1] == ' ') part[--z] = 0; }
                        if (part[0]) { HnAtom b; if (hn_atom(part, &b)) r.body[r.nb++] = b; }
                        if (!comma) break;
                        body = comma + 1;
                    }
                    for (int a = 0; a < r.head.nargs; ++a) if (strchr(r.head.arg[a], '?')) g_sld.has_var = 1;
                    for (int b = 0; b < r.nb; ++b) for (int a = 0; a < r.body[b].nargs; ++a)
                        if (strchr(r.body[b].arg[a], '?')) g_sld.has_var = 1;
                    if (r.nb && g_sld.nr < 32) {
                        char pfx[16]; snprintf(pfx, sizeof pfx, "r%d", g_sld.nr);
                        sld_rename_atom(&r.head, pfx);
                        for (int b = 0; b < r.nb; ++b) sld_rename_atom(&r.body[b], pfx);
                        g_sld.rules[g_sld.nr++] = r;
                    }
                }
            }
        }
        if (!semi) break;
        s = semi + 1;
    }
}

static inline int sld_prove(const HnAtom *goal, HnEnv *env, int depth, int budget,
                            char steps[][160], int *ns) {
    if (depth <= 0 || g_sld.nodes >= budget) return 0;
    g_sld.nodes++;
    HnAtom ginst; hn_inst(goal, env, &ginst);
    goal = &ginst;
    for (int i = 0; i < g_sld.nf; ++i) {
        HnEnv e2;
        if (hn_match(goal, &g_sld.facts[i], env, &e2)) {
            if (*ns < SLD_STEPS) snprintf(steps[*ns], 160, "事实 %.63s", goal->pred);
            (*ns)++; return 1;
        }
    }
    for (int r = 0; r < g_sld.nr; ++r) {
        HnRule local = g_sld.rules[r];
        char pfx[24]; snprintf(pfx, sizeof pfx, "c%d", ++g_sld.calls);
        sld_rename_atom(&local.head, pfx);
        for (int b = 0; b < local.nb; ++b) sld_rename_atom(&local.body[b], pfx);
        HnRule *u = &local;
        HnEnv e2;
        if (!hn_match(&u->head, goal, env, &e2)) continue;
        int ok = 1, startn = *ns;
        for (int b = 0; b < u->nb && ok; ++b) {
            if (strcmp(u->body[b].pred, "eq") == 0) {
                if (u->body[b].nargs != 2 ||
                    !hn_match_arg(u->body[b].arg[0], u->body[b].arg[1], &e2)) ok = 0;
                continue;
            }
            if (u->body[b].neg) {
                HnEnv tmp = e2; char saved[SLD_STEPS][160]; int sn = *ns;
                memcpy(saved, steps, sizeof saved);
                if (sld_prove(&u->body[b], &tmp, depth - 1, budget, steps, &sn)) ok = 0;
                else { memcpy(steps, saved, sizeof saved); *ns = sn; }
                continue;
            }
            HnAtom ib; hn_inst(&u->body[b], &e2, &ib);
            if (!sld_prove(&ib, &e2, depth - 1, budget, steps, ns)) ok = 0;
        }
        if (ok) {
            if (*ns < SLD_STEPS) snprintf(steps[*ns], 160, "规则 %.63s <- %.63s", u->head.pred, u->body[0].pred);
            (*ns)++; return 1;
        }
        *ns = startn;
    }
    return 0;
}

static inline void sld_cmd(const char *arg) {
    if (!sld_enabled()) { printf("[gsld] 关（AIP_NOSLD=1）\n"); return; }
    if (!arg || strncmp(arg, "prove ", 6) != 0) {
        printf("[gsld] 用法：prove <goal> | <fact> ; <head> :- <body1>,<body2> [depth=N]\n"); return;
    }
    char buf[1024]; snprintf(buf, sizeof buf, "%s", arg + 6);
    char *bar = strchr(buf, '|'); if (!bar) { printf("[gsld] 缺 |\n"); return; }
    *bar = 0;
    int depth = 8, budget = 64;
    char *dp = strstr(bar + 1, " depth="); if (dp) { depth = atoi(dp + 7); *dp = 0; }
    char *bp = strstr(bar + 1, " budget="); if (bp) { budget = atoi(bp + 8); *bp = 0; }
    HnAtom goal; if (!hn_atom(buf, &goal)) { printf("[gsld] goal 无法解析\n"); return; }
    sld_load(bar + 1);
    char steps[SLD_STEPS][160]; int ns = 0;
    HnEnv env; memset(&env, 0, sizeof env);
    int ok = sld_prove(&goal, &env, depth, budget, steps, &ns);
    printf("[gsld] status=%s steps=%d nodes=%d source=sld confidence=%s\n", ok ? "proved" : "unknown", ns, g_sld.nodes, ok ? "0.99" : "0");
    for (int i = 0; i < ns && i < 8; ++i) printf("[gsld] step %d: %s\n", i + 1, steps[i]);
    if (ok) {
        GProof p; memset(&p, 0, sizeof p);
        snprintf(p.goal, sizeof p.goal, "%s/%d", goal.pred, goal.nargs);
        for (int i = 0; i < ns && i < PROOF_MAX_STEPS; ++i) proof_add_step(&p, steps[i]);
        p.status = GPROOF_PROVED;
        printf("[gsld] hash=%016llx\n", (unsigned long long)proof_hash(&p));
    }
}

#endif
