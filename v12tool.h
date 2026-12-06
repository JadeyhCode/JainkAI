/* v12tool.h — v0.12a 本地结构化工具协议（A4）
 *
 * ::v12tool list
 * ::v12tool call add {"a":2,"b":3}
 * ::v12tool call upper {"s":"abc"}
 *
 * 只做参数 schema/类型校验与确定性执行；不接外部模型、不进图。
 * `AIP_NOV12TOOL=1` 消融。
 */
#ifndef AIP_V12TOOL_H
#define AIP_V12TOOL_H

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <math.h>

#define V12_MAX_ARGS 8

typedef struct {
    char key[V12_MAX_ARGS][32];
    int is_num[V12_MAX_ARGS];
    double num[V12_MAX_ARGS];
    char str[V12_MAX_ARGS][128];
    int n;
} V12Args;

static inline int v12tool_enabled(void) {
    const char *e = getenv("AIP_NOV12TOOL");
    return !(e && *e && strcmp(e, "0") != 0);
}

static inline const char *v12_skip(const char *p) {
    while (*p && isspace((unsigned char)*p)) p++;
    return p;
}

/* 只认扁平对象 {"k":number|"string",...} */
static inline int v12_parse_obj(const char *s, V12Args *a) {
    memset(a, 0, sizeof *a);
    s = v12_skip(s);
    if (*s != '{') return 0;
    s++;
    for (;;) {
        s = v12_skip(s);
        if (*s == '}') {
            s++;
            while (*s && isspace((unsigned char)*s)) s++;
            return *s == 0;
        }
        if (*s != '"') return 0;
        s++;
        int kn = 0;
        while (*s && *s != '"' && kn < 31) a->key[a->n][kn++] = *s++;
        a->key[a->n][kn] = 0;
        for (int k = 0; k < a->n; ++k) if (strcmp(a->key[k], a->key[a->n]) == 0) return 0;
        if (*s != '"') return 0;
        s++;
        s = v12_skip(s);
        if (*s != ':') return 0;
        s++;
        s = v12_skip(s);
        if (*s == '"') {
            s++;
            int sn = 0;
            while (*s && *s != '"' && sn < 127) a->str[a->n][sn++] = *s++;
            a->str[a->n][sn] = 0;
            if (*s != '"') return 0;
            s++;
            a->is_num[a->n] = 0;
        } else {
            char *end = NULL;
            a->num[a->n] = strtod(s, &end);
            if (end == s || !isfinite(a->num[a->n])) return 0;
            s = end;
            a->is_num[a->n] = 1;
        }
        a->n++;
        s = v12_skip(s);
        if (*s == ',') { s++; continue; }
        if (*s == '}') {
            s++;
            while (*s && isspace((unsigned char)*s)) s++;
            return *s == 0;
        }
        return 0;
    }
}

static inline int v12_arg(const V12Args *a, const char *k, int *idx) {
    for (int i = 0; i < a->n; ++i) if (strcmp(a->key[i], k) == 0) { *idx = i; return 1; }
    return 0;
}


static inline int v12_ascii_word(const char *s, char *out, size_t cap) {
    const char *best = NULL; size_t bestlen = 0;
    for (const char *p = s; *p; ) {
        if (isalnum((unsigned char)*p) || *p == '_') {
            const char *q = p; while (*q && (isalnum((unsigned char)*q) || *q == '_')) q++;
            if ((size_t)(q - p) > bestlen) { best = p; bestlen = (size_t)(q - p); }
            p = q;
        } else p++;
    }
    if (!best || bestlen >= cap) return 0;
    memcpy(out, best, bestlen); out[bestlen] = 0; return 1;
}

/* 窄 NL→工具：只认 add/upper 的受控句式；失败明确拒绝，不猜。 */
static inline void v12_nl_cmd(const char *s) {
    if (!s || !*s) { printf("{\"status\":\"error\",\"source\":\"v12nl\",\"reason\":\"empty\"}\n"); return; }
    int want_add = strstr(s, "相加") || strstr(s, "加") || strstr(s, "sum") || strstr(s, "add");
    int want_upper = strstr(s, "大写") || strstr(s, "upper") || strstr(s, "uppercase");
    if (want_add) {
        double nums[2]; int n = 0;
        for (const char *p = s; *p && n < 2; ) {
            if ((*p >= '0' && *p <= '9') || (*p == '-' && p[1] >= '0' && p[1] <= '9')) {
                char *end = NULL; double v = strtod(p, &end);
                if (end == p) break;
                nums[n++] = v; p = end;
            } else p++;
        }
        if (n == 2) {
            printf("{\"status\":\"ok\",\"tool\":\"add\",\"source\":\"v12nl\",\"confidence\":0.9,\"result\":%.10g}\n", nums[0] + nums[1]);
            return;
        }
        printf("{\"status\":\"error\",\"source\":\"v12nl\",\"reason\":\"need_two_numbers\"}\n"); return;
    }
    if (want_upper) {
        char w[128];
        if (v12_ascii_word(s, w, sizeof w)) {
            char up[128]; int k = 0;
            for (; w[k] && k < 127; ++k) up[k] = (char)toupper((unsigned char)w[k]);
            up[k] = 0;
            if (strcmp(w, "upper") == 0 || strcmp(w, "uppercase") == 0) {
                printf("{\"status\":\"error\",\"source\":\"v12nl\",\"reason\":\"need_string\"}\n"); return;
            }
            printf("{\"status\":\"ok\",\"tool\":\"upper\",\"source\":\"v12nl\",\"confidence\":0.9,\"result\":\"%s\"}\n", up);
            return;
        }
        printf("{\"status\":\"error\",\"source\":\"v12nl\",\"reason\":\"need_string\"}\n"); return;
    }
    printf("{\"status\":\"error\",\"source\":\"v12nl\",\"reason\":\"unsupported_intent\"}\n");
}

static inline void v12tool_cmd(const char *arg) {
    if (!v12tool_enabled()) { printf("[v12tool] 关（AIP_NOV12TOOL=1）\n"); return; }
    if (!arg || !*arg || strcmp(arg, "list") == 0) {
        printf("[v12tool] tools=add,upper\n");
        printf("[v12tool] add{schema: a:number,b:number} upper{schema: s:string}\n");
        return;
    }
    if (strncmp(arg, "ask ", 4) == 0) { v12_nl_cmd(arg + 4); return; }
    if (strncmp(arg, "call ", 5) != 0) { printf("[v12tool] 用法：list | call <tool> <json> | ask <sentence>\n"); return; }
    const char *p = arg + 5;
    char tool[32]; int tn = 0;
    while (*p && *p != ' ' && tn < 31) tool[tn++] = *p++;
    tool[tn] = 0;
    while (*p == ' ') p++;
    V12Args a;
    if (!v12_parse_obj(p, &a)) { printf("{\"status\":\"error\",\"source\":\"v12tool\",\"confidence\":0,\"reason\":\"bad_json\"}\n"); return; }
    int ia, ib, is;
    if (strcmp(tool, "add") == 0) {
        if (!v12_arg(&a, "a", &ia) || !v12_arg(&a, "b", &ib) || !a.is_num[ia] || !a.is_num[ib] || a.n != 2) {
            printf("{\"status\":\"error\",\"tool\":\"add\",\"source\":\"v12tool\",\"confidence\":0,\"reason\":\"schema\"}\n"); return;
        }
        printf("{\"status\":\"ok\",\"tool\":\"add\",\"source\":\"v12tool\",\"confidence\":0.9,\"result\":%.10g}\n", a.num[ia] + a.num[ib]);
        return;
    }
    if (strcmp(tool, "upper") == 0) {
        if (!v12_arg(&a, "s", &is) || a.is_num[is] || a.n != 1) {
            printf("{\"status\":\"error\",\"tool\":\"upper\",\"source\":\"v12tool\",\"confidence\":0,\"reason\":\"schema\"}\n"); return;
        }
        char up[128]; int k = 0;
        for (; a.str[is][k] && k < 127; ++k) up[k] = (char)toupper((unsigned char)a.str[is][k]);
        up[k] = 0;
        printf("{\"status\":\"ok\",\"tool\":\"upper\",\"source\":\"v12tool\",\"confidence\":0.9,\"result\":\"%s\"}\n", up);
        return;
    }
    printf("{\"status\":\"error\",\"source\":\"v12tool\",\"confidence\":0,\"reason\":\"unknown_tool\"}\n");
}

#endif
