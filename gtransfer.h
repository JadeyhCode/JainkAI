/* gtransfer.h — v0.13c 起步：跨域归纳一致性检查
 *
 * ::gtransfer Q | + a,b ; + a,c ; - b || R | + a,b ; + a,c ; - b
 * 同一个归纳器在两个域各学一次；输出两条规则与 shape 是否一致。
 * 不是新学习器，也不是特征迁移；只验“同一机制跨域可用”。
 * `AIP_NOGTRANSFER=1` 消融。
 */
#ifndef AIP_GTRANSFER_H
#define AIP_GTRANSFER_H

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static inline int gtransfer_enabled(void) {
    const char *e = getenv("AIP_NOGTRANSFER");
    return !(e && *e && strcmp(e, "0") != 0);
}

static inline void gtransfer_cmd(const char *arg) {
    if (!gtransfer_enabled()) { printf("[gtransfer] 关（AIP_NOGTRANSFER=1）\n"); return; }
    if (!arg || !strstr(arg, "||")) { printf("[gtransfer] 用法：P1 | examples || P2 | examples\n"); return; }
    char buf[1024]; snprintf(buf, sizeof buf, "%s", arg);
    char *sep = strstr(buf, "||");
    *sep = 0;
    char *bar1 = strchr(buf, '|');
    char *bar2 = strchr(sep + 2, '|');
    if (!bar1 || !bar2) { printf("[gtransfer] 缺 |\n"); return; }
    *bar1 = 0; *bar2 = 0;
    char p1[32], p2[32]; snprintf(p1, sizeof p1, "%.31s", buf); il_trim(p1);
    snprintf(p2, sizeof p2, "%.31s", sep + 2); il_trim(p2);
    IlData d1, d2;
    if (!il_parse(bar1 + 1, &d1)) { printf("[gtransfer] domain1=no_positive\n"); return; }
    if (!il_parse(bar2 + 1, &d2)) { printf("[gtransfer] domain2=no_positive\n"); return; }
    char r1[128], r2[128]; int f1[2], f2[2], s1[2], s2[2], n1 = 0, n2 = 0;
    int h1 = il_find(&d1, r1, sizeof r1, f1, s1, &n1);
    int h2 = il_find(&d2, r2, sizeof r2, f2, s2, &n2);
    printf("[gtransfer] domain1=%s rule1=%s status1=%s\n", p1, h1 ? r1 : "unknown", h1 ? "induced" : "unknown");
    printf("[gtransfer] domain2=%s rule2=%s status2=%s\n", p2, h2 ? r2 : "unknown", h2 ? "induced" : "unknown");
    int same = h1 && h2 && strcmp(r1, r2) == 0;
    printf("[gtransfer] shape=%d transfer_ready=%d source=gtransfer confidence=0.9\n", same, same);
}

#endif
