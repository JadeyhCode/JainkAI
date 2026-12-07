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
static inline int up_compile_horn(const char *goal, const char *body, char *out, size_t cap) {
    sld_load(body);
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
