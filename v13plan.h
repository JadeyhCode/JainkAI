/* v13plan.h — v0.13d 起步：多步工具链
 *
 * ::gplan run add 2 3 | mul $ 4 | upper $
 * `$` = 上一步结果；只做受控工具链，不做 NL 规划。
 * `AIP_NOGPLAN=1` 消融。
 */
#ifndef AIP_V13PLAN_H
#define AIP_V13PLAN_H

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

static inline int gplan_enabled(void) {
    const char *e = getenv("AIP_NOGPLAN");
    return !(e && *e && strcmp(e, "0") != 0);
}
static inline double gp_num(const char *s) { return strtod(s, NULL); }

static inline void gplan_cmd(const char *arg) {
    if (!gplan_enabled()) { printf("[gplan] 关（AIP_NOGPLAN=1）\n"); return; }
    if (!arg || strncmp(arg, "run ", 4) != 0) { printf("[gplan] 用法：run <tool> <args> | ...\n"); return; }
    char buf[1024]; snprintf(buf, sizeof buf, "%s", arg + 4);
    char prev[128] = ""; int has = 0, step = 0;
    char *s = buf;
    while (s && *s && step < 8) {
        char *bar = strchr(s, '|'); char item[256];
        size_t n = bar ? (size_t)(bar - s) : strlen(s);
        if (n >= sizeof item) break;
        memcpy(item, s, n); item[n] = 0;
        char *q = item; while (*q == ' ') q++; memmove(item, q, strlen(q) + 1);
        if (!item[0]) break;
        char tool[32], a[64] = "", b[64] = "";
        int k = sscanf(item, "%31s %63s %63s", tool, a, b);
        if (k < 2) { printf("[gplan] error=bad_step step=%d\n", step + 1); return; }
        const char *av = strcmp(a, "$") == 0 ? prev : a;
        const char *bv = strcmp(b, "$") == 0 ? prev : b;
        char out[128]; out[0] = 0;
        if (strcmp(tool, "add") == 0 || strcmp(tool, "sub") == 0 || strcmp(tool, "mul") == 0 || strcmp(tool, "div") == 0) {
            double x = gp_num(av), y = gp_num(bv), r = 0;
            if (strcmp(tool, "div") == 0 && (y < 1e-15 && y > -1e-15)) { printf("[gplan] error=div_zero step=%d\n", step + 1); return; }
            if (strcmp(tool, "add") == 0) r = x + y;
            else if (strcmp(tool, "sub") == 0) r = x - y;
            else if (strcmp(tool, "mul") == 0) r = x * y;
            else r = x / y;
            snprintf(out, sizeof out, "%.10g", r);
        } else if (strcmp(tool, "upper") == 0 || strcmp(tool, "lower") == 0) {
            int j = 0; for (; av[j] && j < 127; ++j) out[j] = (char)(strcmp(tool, "upper") == 0 ? toupper((unsigned char)av[j]) : tolower((unsigned char)av[j]));
            out[j] = 0;
        } else if (strcmp(tool, "reverse") == 0) {
            int ln = (int)strlen(av); if (ln >= 127) { printf("[gplan] error=too_long\n"); return; }
            for (int i = 0; i < ln; ++i) out[i] = av[ln - 1 - i];
            out[ln] = 0;
        } else { printf("[gplan] error=unknown_tool step=%d\n", step + 1); return; }
        snprintf(prev, sizeof prev, "%s", out); has = 1; step++;
        printf("[gplan] step%d tool=%s result=%s source=gplan confidence=0.9\n", step, tool, out);
        if (!bar) break;
        s = bar + 1;
    }
    if (!has) printf("[gplan] error=empty\n");
    else printf("[gplan] steps=%d result=%s source=gplan\n", step, prev);
}

#endif
