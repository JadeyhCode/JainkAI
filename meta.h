/* meta.h — v0.10g 第一刀：元控制（策略/预算/自测/失败复用）
 *
 * choose(difficulty, confidence) -> strategy + budget：
 *   低难/高置信 => bfs + 小预算；高难 => dfs + 大预算；低置信 => ask；极低 => giveup。
 * selftest：用固定小用例检查 choose 的单调性；gap：记录失败复用。
 * 同输入同预算可复现（无随机）。`AIP_NOMETA=1` 消融。
 */
#ifndef AIP_META_H
#define AIP_META_H

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

typedef enum { GM_BFS = 0, GM_DFS, GM_ASK, GM_GIVEUP } GMetaStrategy;
static inline const char *gm_name(GMetaStrategy s) {
    switch (s) { case GM_BFS: return "bfs"; case GM_DFS: return "dfs";
                 case GM_ASK: return "ask"; case GM_GIVEUP: return "giveup"; default: return "?"; }
}

typedef struct { GMetaStrategy s; int budget; } GMetaChoice;

static inline int meta_enabled(void) {
    const char *e = getenv("AIP_NOMETA");
    return !(e && *e && strcmp(e, "0") != 0);
}

static inline GMetaChoice gm_choose(int difficulty, int confidence) {
    GMetaChoice c;
    if (difficulty < 0) difficulty = 0;
    if (difficulty > 10) difficulty = 10;
    if (confidence < 0) confidence = 0;
    if (confidence > 10) confidence = 10;
    if (confidence <= 2) { c.s = GM_GIVEUP; c.budget = 0; return c; }
    if (confidence <= 4) { c.s = GM_ASK; c.budget = 10; return c; }
    if (difficulty <= 3 && confidence >= 7) { c.s = GM_BFS; c.budget = 16; return c; }
    if (difficulty >= 7) { c.s = GM_DFS; c.budget = 128; return c; }
    c.s = GM_BFS; c.budget = 64; return c;
}

static int g_gm_gaps = 0;

static inline int gm_selftest(void) {
    int ok = 1;
    GMetaChoice a = gm_choose(1, 9), b = gm_choose(9, 9), c = gm_choose(5, 3), d = gm_choose(5, 1);
    if (a.s != GM_BFS || a.budget != 16) ok = 0;
    if (b.s != GM_DFS || b.budget < 100) ok = 0;
    if (c.s != GM_ASK) ok = 0;
    if (d.s != GM_GIVEUP || d.budget != 0) ok = 0;
    return ok;
}

static inline const char *meta_route_name(const char *t, const char **why, double *conf) {
    if (strstr(t, "ax^2") || strstr(t, "求根") || strstr(t, "discriminant")) { *why="quadratic_signature"; *conf=0.95; return "algebra"; }
    if (strstr(t, "||")) { *why="two_domain_separator"; *conf=0.90; return "transfer"; }
    if (strstr(t, ":-") || strstr(t, "~") || strstr(t, " v ")) { *why="clause_or_rule"; *conf=0.95; return "proof"; }
    if (strstr(t, "cons(") || strstr(t, "nil") || strstr(t, "succ(") || strstr(t, "grammar(") || strstr(t, "program(") || strstr(t, "graph(")) { *why="term_constructor"; *conf=0.90; return "term"; }
    if (strstr(t, " | ")) { *why="pipe_chain"; *conf=0.85; return "toolchain"; }
    *why="no_signature"; *conf=0.30; return "unknown";
}

static inline void meta_cmd(const char *arg) {
    if (!meta_enabled()) { printf("[gmeta] 关（AIP_NOMETA=1）\n"); return; }
    if (!arg || !*arg) {
        printf("[gmeta] 用法：choose <difficulty 0-10> <confidence 0-10> | selftest | gap <原因> | gaps | stats\n");
        return;
    }
    if (strncmp(arg, "choose ", 7) == 0) {
        int d = 0, c = 0;
        if (sscanf(arg + 7, "%d %d", &d, &c) != 2) { printf("[gmeta] 用法：choose d c\n"); return; }
        GMetaChoice ch = gm_choose(d, c);
        printf("[gmeta] strategy=%s budget=%d difficulty=%d confidence=%d\n", gm_name(ch.s), ch.budget, d, c);
        return;
    }
    if (strncmp(arg, "route ", 6) == 0) {
        const char *why = NULL; double conf = 0;
        const char *strategy = meta_route_name(arg + 6, &why, &conf);
        printf("[gmeta] route strategy=%s why=%s confidence=%.2f source=gmeta\n", strategy, why, conf);
        return;
    }
    if (strcmp(arg, "selftest") == 0) {
        printf("[gmeta] selftest=%d\n", gm_selftest()); return;
    }
    if (strncmp(arg, "gap ", 4) == 0) {
        g_gm_gaps++;
        printf("[gmeta] gap=%s gaps=%d\n", arg + 4, g_gm_gaps); return;
    }
    if (strcmp(arg, "gaps") == 0) { printf("[gmeta] gaps=%d\n", g_gm_gaps); return; }
    if (strcmp(arg, "stats") == 0) { printf("[gmeta] gaps=%d\n", g_gm_gaps); return; }
    printf("[gmeta] 未知子命令\n");
}

#endif
