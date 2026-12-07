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

static inline void uprove_cmd(const char *arg) {
    if (!uprove_enabled()) { printf("[uprove] 关（AIP_NOUPROVE=1）\n"); return; }
    if (!arg || strncmp(arg, "prove ", 6) != 0) {
        printf("[uprove] 用法：prove <goal> | <clauses/rules>\n"); return;
    }
    const char *bar = strchr(arg, '|');
    if (!bar) { printf("[uprove] 缺 |\n"); return; }
    int sld = strstr(bar + 1, ":-") != NULL;
    printf("[uprove] engine=%s source=uprove confidence=0.95\n", sld ? "sld" : "resolution");
    if (sld) sld_cmd(arg);
    else res_cmd(arg);
}

#endif
