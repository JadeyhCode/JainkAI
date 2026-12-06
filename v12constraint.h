/* v12constraint.h — v0.12a A5：结构化约束变换
 *
 * ::v12constraint apply {"text":"猫 属于 动物","prefix":"答：","max_chars":20,"must_include":"猫"}
 * ::v12constraint check {"text":"...","must_include":"猫"}
 *
 * 只做确定性格式化/校验；不是 NL 指令生成（0.12c 再做）。
 */
#ifndef AIP_V12CONSTRAINT_H
#define AIP_V12CONSTRAINT_H

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static inline int v12con_enabled(void) {
    const char *e = getenv("AIP_NOV12CON");
    return !(e && *e && strcmp(e, "0") != 0);
}

static inline int v12_utf8_len(const char *s) {
    int n = 0;
    for (; *s; ++s) if (((unsigned char)*s & 0xC0) != 0x80) n++;
    return n;
}

static inline void v12con_cmd(const char *arg) {
    if (!v12con_enabled()) { printf("[v12con] 关（AIP_NOV12CON=1）\n"); return; }
    if (!arg || !*arg) { printf("[v12con] 用法：apply|check <json>\n"); return; }
    int check = strncmp(arg, "check ", 6) == 0;
    const char *p = arg + (check ? 6 : 6);
    if (!check && strncmp(arg, "apply ", 6) != 0) { printf("[v12con] 用法：apply|check <json>\n"); return; }
    V12Args a;
    if (!v12_parse_obj(p, &a)) { printf("{\"status\":\"error\",\"source\":\"v12con\",\"confidence\":0,\"reason\":\"bad_json\"}\n"); return; }
    int it, im, ip, is, ic;
    if (!v12_arg(&a, "text", &it) || a.is_num[it]) {
        printf("{\"status\":\"error\",\"source\":\"v12con\",\"confidence\":0,\"reason\":\"missing_text\"}\n"); return;
    }
    if (check) {
        int ok = 1;
        if (v12_arg(&a, "must_include", &im) && !a.is_num[im] && !strstr(a.str[it], a.str[im])) ok = 0;
        if (v12_arg(&a, "max_chars", &ic) && a.is_num[ic] && (double)v12_utf8_len(a.str[it]) > a.num[ic]) ok = 0;
        printf("{\"status\":\"%s\",\"source\":\"v12con\",\"confidence\":0.99,\"check\":\"%s\"}\n", ok ? "ok" : "fail", ok ? "pass" : "constraint");
        return;
    }
    char out[512]; out[0] = 0;
    if (v12_arg(&a, "prefix", &ip) && !a.is_num[ip]) snprintf(out, sizeof out, "%s", a.str[ip]);
    size_t off = strlen(out);
    snprintf(out + off, sizeof out - off, "%s", a.str[it]);
    off = strlen(out);
    if (v12_arg(&a, "suffix", &is) && !a.is_num[is]) snprintf(out + off, sizeof out - off, "%s", a.str[is]);
    if (v12_arg(&a, "must_include", &im) && !a.is_num[im] && !strstr(out, a.str[im])) {
        printf("{\"status\":\"error\",\"source\":\"v12con\",\"confidence\":0,\"reason\":\"must_include\"}\n"); return;
    }
    if (v12_arg(&a, "max_chars", &ic) && a.is_num[ic] && (double)v12_utf8_len(out) > a.num[ic]) {
        printf("{\"status\":\"error\",\"source\":\"v12con\",\"confidence\":0,\"reason\":\"max_chars\"}\n"); return;
    }
    printf("{\"status\":\"ok\",\"source\":\"v12con\",\"confidence\":0.99,\"text\":\"%s\"}\n", out);
}

#endif
