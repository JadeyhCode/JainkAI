/* uprove.h — v0.13b 统一证明入口（第一阶段：分派 + 统一来源）
 *
 * ::uprove prove <goal> | <clauses>        （含 v/~ ⇒ 归结后端）
 * ::uprove prove <goal> | <facts/rules>    （含 :- ⇒ SLD 后端）
 *
 * 仍是两个后端，但对外一个入口、统一 source=uprove；
 * 后续再把等词/因子化/否定合成单引擎。
 */
#ifndef AIP_UPROVE_H
#define AIP_UPROVE_H

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static inline int uprove_enabled(void) {
    const char *e = getenv("AIP_NOUPROVE");
    return !(e && *e && strcmp(e, "0") != 0);
}


static inline int up_atom_text(const HnAtom *a, char *out, size_t cap) {
    size_t off = (size_t)snprintf(out, cap, "%s(", a->pred);
    for (int i = 0; i < a->nargs && off < cap; ++i) {
        int w = snprintf(out + off, cap - off, "%s%s", i ? "," : "", a->arg[i]);
        if (w > 0) off += (size_t)w;
    }
    if (off < cap - 1) { out[off++] = ')'; out[off] = 0; }
    return off > 0;
}

/* 正向 Horn ⇒ 子句：Head v ~B1 v ~B2 ...；含 not/eq 时返回 0 交回 SLD。 */

/* 有限域变量 NAF：只处理单变量、无函数项的负文字；常量来自事实/规则。 */
static inline int up_subst_atom(HnAtom *a, const char *var, const char *val) {
    for (int i = 0; i < a->nargs; ++i) {
        if (strcmp(a->arg[i], var) == 0) { snprintf(a->arg[i], HN_LEN, "%.31s", val); }
        else if (strchr(a->arg[i], '?')) return 0;
    }
    return 1;
}
static inline int up_ground_naf(void) {
    char consts[16][32]; int nc = 0;
    for (int i = 0; i < g_sld.nf; ++i)
        for (int a = 0; a < g_sld.facts[i].nargs; ++a)
            if (g_sld.facts[i].arg[a][0] != '?' && nc < 16) {
                int dup = 0; for (int k = 0; k < nc; ++k) if (strcmp(consts[k], g_sld.facts[i].arg[a]) == 0) dup = 1;
                if (!dup) snprintf(consts[nc++], 32, "%s", g_sld.facts[i].arg[a]);
            }
    if (!nc) return 0;
    for (int r = 0; r < g_sld.nr; ++r) {
        HnRule *u = &g_sld.rules[r];
        int negi = -1, negn = 0;
        for (int b = 0; b < u->nb; ++b) if (u->body[b].neg) { negi = b; negn++; }
        if (negn != 1) continue;
        char var[32] = ""; int var_ok = 0;
        for (int a = 0; a < u->body[negi].nargs; ++a)
            if (u->body[negi].arg[a][0] == '?') { snprintf(var, sizeof var, "%s", u->body[negi].arg[a]); var_ok = 1; break; }
        if (!var_ok) continue;
        int all_ok = 1;
        for (int ci = 0; ci < nc && all_ok; ++ci) {
            HnRule inst = *u;
            if (!up_subst_atom(&inst.head, var, consts[ci])) { all_ok = 0; break; }
            for (int b = 0; b < inst.nb; ++b)
                if (!up_subst_atom(&inst.body[b], var, consts[ci])) { all_ok = 0; break; }
            if (!all_ok) break;
            HnEnv env; memset(&env, 0, sizeof env);
            char st[4][160]; int sn = 0;
            if (sld_prove(&inst.body[negi], &env, 8, 64, st, &sn)) continue;   /* 负文字可证 ⇒ 该实例不成立 */
            int dup = 0;
            for (int f = 0; f < g_sld.nf; ++f) if (hn_same(&g_sld.facts[f], &inst.head)) dup = 1;
            if (!dup && g_sld.nf < SLD_MAX) g_sld.facts[g_sld.nf++] = inst.head;
        }
        if (all_ok) { u->nb = 0; u->head.pred[0] = 0; }   /* 已实例化，不再作为规则编译 */
    }
    return 1;
}

static inline int up_compile_horn(const char *goal, const char *body, char *out, size_t cap) {
    sld_load(body);
    up_ground_naf();
    int off = snprintf(out, cap, "prove %s | ", goal);
    if (off <= 0 || (size_t)off >= cap) return 0;
    for (int i = 0; i < g_sld.nf; ++i) {
        char a[256]; up_atom_text(&g_sld.facts[i], a, sizeof a);
        int w = snprintf(out + off, cap - off, "%s%s", i ? " ; " : "", a);
        if (w <= 0 || (size_t)(off + w) >= cap) return 0;
        off += w;
    }
    for (int r = 0; r < g_sld.nr; ++r) {
        HnRule *u = &g_sld.rules[r];
        if (!u->head.pred[0]) continue;
        int skip_rule = 0;
        for (int b = 0; b < u->nb; ++b) {
            if (strcmp(u->body[b].pred, "eq") == 0) return 0;
            if (!u->body[b].neg) continue;
            int varmed = 0;
            for (int a = 0; a < u->body[b].nargs; ++a)
                if (strchr(u->body[b].arg[a], '?')) { varmed = 1; break; }
            if (varmed) return 0;
            HnEnv env; memset(&env, 0, sizeof env);
            char st[4][160]; int sn = 0;
            if (sld_prove(&u->body[b], &env, 8, 64, st, &sn)) { skip_rule = 1; break; }
            /* ground not R(a) 且 R(a) 不可证 ⇒ 该负文字可消掉 */
        }
        if (skip_rule) continue;
        char h[256]; up_atom_text(&u->head, h, sizeof h);
        int w = snprintf(out + off, cap - off, " ; %s", h);
        if (w <= 0 || (size_t)(off + w) >= cap) return 0;
        off += w;
        for (int b = 0; b < u->nb; ++b) {
            if (u->body[b].neg) continue;
            char btxt[256]; up_atom_text(&u->body[b], btxt, sizeof btxt);
            w = snprintf(out + off, cap - off, " v ~%s", btxt);
            if (w <= 0 || (size_t)(off + w) >= cap) return 0;
            off += w;
        }
    }
    return 1;
}

static inline void uprove_cmd(const char *arg) {
    if (!uprove_enabled()) { printf("[uprove] 关（AIP_NOUPROVE=1）\n"); return; }
    if (!arg || strncmp(arg, "prove ", 6) != 0) {
        printf("[uprove] 用法：prove <goal> | <clauses/rules>\n"); return;
    }
    const char *bar = strchr(arg, '|');
    if (!bar) { printf("[uprove] 缺 |\n"); return; }
    int sld = strstr(bar + 1, ":-") != NULL;
    if (sld) {
        char goal[256]; size_t gn = (size_t)(bar - arg - 6);
        if (gn >= sizeof goal) gn = sizeof goal - 1;
        memcpy(goal, arg + 6, gn); goal[gn] = 0;
        char clause[8192];
        if (up_compile_horn(goal, bar + 1, clause, sizeof clause)) {
            printf("[uprove] engine=resolution-unified source=uprove confidence=0.95\n");
            res_cmd(clause);
            return;
        }
    }
    printf("[uprove] engine=%s source=uprove confidence=0.95\n", sld ? "sld" : "resolution");
    if (sld) sld_cmd(arg);
    else res_cmd(arg);
}

#endif
