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
    if (arg && strncmp(arg, "auto-rel ", 9) == 0) {
        char a[128], b[128]; const char *p = arg + 9; const char *sep = strstr(p, "||");
        if (!sep) { printf("[gtransfer] auto-rel 用法：<rel1> || <rel2>\n"); return; }
        size_t n = (size_t)(sep - p); if (n >= sizeof a) n = sizeof a - 1;
        while (n > 0 && (p[n-1] == ' ' || p[n-1] == '\t')) n--;
        memcpy(a, p, n); a[n] = 0;
        const char *bq = sep + 2; while (*bq == ' ' || *bq == '\t') bq++;
        snprintf(b, sizeof b, "%s", bq);
        char n1[HN_LEN], n2[HN_LEN]; char x1[HN_ARGS][HN_LEN], x2[HN_ARGS][HN_LEN]; int c1 = 0, c2 = 0;
        if (!hn_parts(a, n1, x1, &c1) || !hn_parts(b, n2, x2, &c2) || c1 != c2) {
            printf("[gtransfer] auto_map=none reason=arity_or_shape\n"); return;
        }
        int ok = 1;
        for (int i = 0; i < c1; ++i) if ((x1[i][0] == '?') != (x2[i][0] == '?')) ok = 0;
        if (!ok) { printf("[gtransfer] auto_map=none reason=var_positions\n"); return; }
        printf("[gtransfer] auto_map=%s->%s relation=1 transferred=1 source=gtransfer confidence=0.8\n", n1, n2);
        return;
    }
    if (!arg || !strstr(arg, "||")) { printf("[gtransfer] 用法：P1 | examples || P2 | examples\n"); return; }
    char buf[1024]; snprintf(buf, sizeof buf, "%s", arg);
    char mapf[8][24], mapt[8][24]; int nmap = 0; int auto_mode = 0;
    char *seg = buf;
    char *sep = strstr(seg, "||");
    if (!sep) { printf("[gtransfer] 缺 ||\n"); return; }
    *sep = 0;
    if (strcmp(seg, "auto") == 0 || strncmp(seg, "auto ", 5) == 0) {
        auto_mode = 1;
        seg = sep + 2;
        sep = strstr(seg, "||");
        if (!sep) { printf("[gtransfer] 缺第二个 ||\n"); return; }
        *sep = 0;
    }
    if (strncmp(seg, "map ", 4) == 0) {
        char *m = seg + 4;
        while (*m && nmap < 8) {
            while (*m == ' ') m++;
            char *comma = strchr(m, ','); char item[48];
            size_t n = comma ? (size_t)(comma - m) : strlen(m);
            if (n >= sizeof item) break;
            memcpy(item, m, n); item[n] = 0;
            char *eq = strchr(item, '=');
            if (eq) {
                *eq = 0; snprintf(mapf[nmap], 24, "%.23s", item);
                snprintf(mapt[nmap], 24, "%.23s", eq + 1);
                il_trim(mapf[nmap]); il_trim(mapt[nmap]);
                nmap++;
            }
            if (!comma) break;
            m = comma + 1;
        }
        seg = sep + 2;
        sep = strstr(seg, "||");
        if (!sep) { printf("[gtransfer] 缺第二个 ||\n"); return; }
        *sep = 0;
    }
    char *bar1 = strchr(seg, '|');
    char *bar2 = strchr(sep + 2, '|');
    if (!bar1 || !bar2) { printf("[gtransfer] 缺 |\n"); return; }
    *bar1 = 0; *bar2 = 0;
    char p1[32], p2[32]; snprintf(p1, sizeof p1, "%.31s", seg); il_trim(p1);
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
    int transferred = 0;
    if (auto_mode && h1 && nmap == 0) {
        char f1[IL_LEN]; int sign = 1; const char *rf = r1;
        if (strncmp(rf, "not ", 4) == 0) { sign = -1; rf += 4; }
        size_t fn = 0; while (rf[fn] && rf[fn] != '(' && fn < IL_LEN - 1) { f1[fn] = rf[fn]; fn++; } f1[fn] = 0;
        char cand[8][24]; int nc = 0;
        for (int k = 0; k < d2.nf && nc < 8; ++k)
            if (il_consistent(&d2, d2.feat[k], sign)) snprintf(cand[nc++], 24, "%s", d2.feat[k]);
        if (nc == 1) {
            snprintf(mapf[0], 24, "%s", f1); snprintf(mapt[0], 24, "%s", cand[0]); nmap = 1;
            printf("[gtransfer] auto_map=%s->%s\n", f1, cand[0]);
        } else if (nc > 1) {
            printf("[gtransfer] auto_map=ambiguous candidates=%d\n", nc);
        } else {
            printf("[gtransfer] auto_map=none\n");
        }
    }

    if (h1 && nmap > 0) {
        char f1[IL_LEN]; int sign = 1;
        const char *rf = r1;
        if (strncmp(rf, "not ", 4) == 0) { sign = -1; rf += 4; }
        size_t fn = 0; while (rf[fn] && rf[fn] != '(' && fn < IL_LEN - 1) { f1[fn] = rf[fn]; fn++; } f1[fn] = 0;
        char mapped[IL_LEN] = ""; 
        for (int k = 0; k < nmap; ++k) if (strcmp(mapf[k], f1) == 0) { snprintf(mapped, IL_LEN, "%s", mapt[k]); break; }
        if (mapped[0]) {
            int pok = 1, nok = 1;
            for (int z = 0; z < d2.np; ++z) if (sign > 0 ? !il_has(&d2.pos[z], mapped) : il_has(&d2.pos[z], mapped)) pok = 0;
            for (int z = 0; z < d2.nn; ++z) if (sign > 0 ? il_has(&d2.neg[z], mapped) : !il_has(&d2.neg[z], mapped)) nok = 0;
            transferred = pok && nok;
        }
        printf("[gtransfer] map=%s->%s translated_rule=%s%s(x)\n",
               f1, mapped[0] ? mapped : "?", sign < 0 ? "not " : "", mapped[0] ? mapped : "?");
    }
    printf("[gtransfer] shape=%d transfer_ready=%d transferred=%d source=gtransfer confidence=0.9\n",
           same, same, transferred);
}

#endif
