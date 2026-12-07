/* uterm.h — v0.13a：统一 term 门面
 *
 * ::uterm encode list a b c   => cons(a,cons(b,cons(c,nil)))
 * ::uterm decode list <term>  => a b c
 * ::uterm encode nat 5        => succ(succ(...zero))
 * ::uterm decode nat <term>   => 5
 * ::uterm kind <term>         => list/nat/other
 * ::uterm roundtrip list a b  => term + decoded
 * ::uterm roundtrip nat 3
 *
 * 只做表示层；证明/学习仍走各自引擎。`AIP_NOUTERM=1` 消融。
 */
#ifndef AIP_UTERM_H
#define AIP_UTERM_H

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static inline int uterm_enabled(void) {
    const char *e = getenv("AIP_NOUTERM");
    return !(e && *e && strcmp(e, "0") != 0);
}


/* v0.14a：递归类型检查。返回 1 合法；0 非法。 */
static inline int ut_split_args(const char *t, const char *name, char args[][128], int max, int *n) {
    size_t nl = strlen(name);
    if (strncmp(t, name, nl) != 0 || t[nl] != '(') return 0;
    const char *p = t + nl + 1;
    int dep = 0; const char *start = p; *n = 0;
    for (; *p; ++p) {
        if (*p == '(') dep++;
        else if (*p == ')') { if (dep == 0) break; dep--; }
        else if (*p == ',' && dep == 0) {
            size_t len=(size_t)(p-start); if (len>=128 || *n>=max) return 0;
            memcpy(args[*n],start,len); args[*n][len]=0; (*n)++; start=p+1;
        }
    }
    if (*p != ')') return 0;
    size_t len=(size_t)(p-start); if (len>=128 || *n>=max) return 0;
    memcpy(args[*n],start,len); args[*n][len]=0; (*n)++; start=p+1;
    while (*start==' ') start++;
    return *start==0;
}
static inline int ut_tc_list(const char *t) {
    if (strcmp(t,"nil")==0) return 1;
    char a[8][128]; int n=0;
    if (!ut_split_args(t,"cons",a,8,&n) || n!=2) return 0;
    if (!a[0][0]) return 0;
    return ut_tc_list(a[1]);
}
static inline int ut_tc_nat(const char *t) {
    if (strcmp(t,"zero")==0) return 1;
    char a[8][128]; int n=0;
    if (!ut_split_args(t,"succ",a,8,&n) || n!=1) return 0;
    return ut_tc_nat(a[0]);
}
static inline int ut_tc_rules(const char *t, const char *outer) {
    char a[16][128]; int n=0;
    if (!ut_split_args(t,outer,a,16,&n) || n==0) return 0;
    for (int i=0;i<n;i++) {
        char r[8][128]; int rn=0;
        if (!ut_split_args(a[i],"rule",r,8,&rn)) return 0;
        if (strcmp(outer, "program") == 0 ? rn != 3 : rn < 2) return 0;
    }
    return 1;
}
static inline int ut_tc_graph(const char *t) {
    char a[16][128]; int n=0;
    if (!ut_split_args(t,"graph",a,16,&n)) return 0;
    if (n==0) return 1;
    for (int i=0;i<n;i++) {
        char e[8][128]; int en=0;
        if (!ut_split_args(a[i],"edge",e,8,&en) || en!=3) return 0;
        if (!e[0][0] || !e[1][0] || !e[2][0]) return 0;
    }
    return 1;
}
static inline void ut_typecheck(const char *t) {
    if (!t || !*t) { printf("[uterm] type=unknown valid=0 reason=empty\n"); return; }
    while (*t==' ') t++;
    if (strcmp(t,"nil")==0 || strncmp(t,"cons(",5)==0) {
        printf("[uterm] type=list valid=%d\n", ut_tc_list(t)); return;
    }
    if (strcmp(t,"zero")==0 || strncmp(t,"succ(",5)==0) {
        printf("[uterm] type=nat valid=%d\n", ut_tc_nat(t)); return;
    }
    if (strncmp(t,"grammar(",8)==0) { printf("[uterm] type=grammar valid=%d\n", ut_tc_rules(t,"grammar")); return; }
    if (strncmp(t,"graph(",6)==0) { printf("[uterm] type=graph valid=%d\n", ut_tc_graph(t)); return; }
    if (strncmp(t,"program(",8)==0) { printf("[uterm] type=program valid=%d\n", ut_tc_rules(t,"program")); return; }
    printf("[uterm] type=other valid=0 reason=unknown_type\n");
}

static inline void uterm_cmd(const char *arg) {
    if (!uterm_enabled()) { printf("[uterm] 关（AIP_NOUTERM=1）\n"); return; }
    if (!arg || !*arg) {
        printf("[uterm] 用法：encode|decode|kind|typecheck|roundtrip list|nat ...\n"); return;
    }
    if (strncmp(arg, "typecheck ", 10) == 0) { ut_typecheck(arg + 10); return; }
    char op[16], kind[16]; const char *rest = ""; int off = 0;
    if (sscanf(arg, "%15s %15s%n", op, kind, &off) != 2) { printf("[uterm] 缺 op/kind\n"); return; }
    rest = arg + off;
    while (*rest == ' ') rest++;
    if (strcmp(kind, "program") == 0) {
        if (strcmp(op, "encode") == 0 || strcmp(op, "roundtrip") == 0) {
            char out[512]; size_t off = (size_t)snprintf(out, sizeof out, "program(");
            const char *p = rest; int first = 1;
            while (p && *p) {
                char *semi = strchr(p, ';'); char item[128];
                size_t n = semi ? (size_t)(semi - p) : strlen(p);
                if (n >= sizeof item) break;
                memcpy(item, p, n); item[n] = 0;
                char *c1 = strchr(item, ','); if (!c1) { printf("[uterm] encode=0 reason=bad_program\n"); return; }
                *c1 = 0; char *c2 = strchr(c1 + 1, ','); if (!c2) { printf("[uterm] encode=0 reason=bad_program\n"); return; }
                *c2 = 0;
                int w = snprintf(out + off, sizeof out - off, "%srule(%s,%s,%s)", first ? "" : ",", item, c1 + 1, c2 + 1);
                if (w > 0) off += (size_t)w;
                first = 0;
                if (!semi) break;
                p = semi + 1;
            }
            snprintf(out + off, sizeof out - off, ")");
            printf("[uterm] kind=program term=%s source=uterm confidence=0.99\n", out);
            if (strcmp(op, "roundtrip") == 0) { char sub[600]; snprintf(sub, sizeof sub, "decode program %s", out); uterm_cmd(sub); }
            return;
        }
        if (strcmp(op, "decode") == 0) {
            const char *p = strstr(rest, "program(");
            if (!p) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
            p += 8; int first = 1;
            printf("[uterm] kind=program rules=");
            while (p && *p && *p != ')') {
                const char *r = strstr(p, "rule(");
                if (!r) break;
                r += 5; const char *close = strchr(r, ')');
                if (!close) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
                char buf[128]; size_t n = (size_t)(close - r); if (n >= sizeof buf) n = sizeof buf - 1;
                memcpy(buf, r, n); buf[n] = 0;
                char *c1 = strchr(buf, ','); if (!c1) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
                *c1 = 0; char *c2 = strchr(c1 + 1, ','); if (!c2) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
                *c2 = 0;
                printf("%s%s,%s,%s", first ? "" : ";", buf, c1 + 1, c2 + 1);
                first = 0;
                p = close + 1;
                if (*p == ',') p++;
            }
            printf(" source=uterm\n"); return;
        }
    }
    if (strcmp(kind, "graph") == 0) {
        if (strcmp(op, "encode") == 0 || strcmp(op, "roundtrip") == 0) {
            char out[512]; size_t off = (size_t)snprintf(out, sizeof out, "graph(");
            const char *p = rest; int first = 1;
            while (p && *p) {
                char *semi = strchr(p, ';'); char item[256];
                size_t n = semi ? (size_t)(semi - p) : strlen(p);
                if (n >= sizeof item) break;
                memcpy(item, p, n); item[n] = 0;
                char a[64], r[64], b[64];
                if (sscanf(item, "%63s %63s %63s", a, r, b) == 3) {
                    int w = snprintf(out + off, sizeof out - off, "%sedge(%s,%s,%s)", first ? "" : ",", a, r, b);
                    if (w > 0) off += (size_t)w;
                    first = 0;
                }
                if (!semi) break;
                p = semi + 1;
            }
            snprintf(out + off, sizeof out - off, ")");
            printf("[uterm] kind=graph term=%s source=uterm confidence=0.99\n", out);
            if (strcmp(op, "roundtrip") == 0) { char sub[600]; snprintf(sub, sizeof sub, "decode graph %s", out); uterm_cmd(sub); }
            return;
        }
        if (strcmp(op, "decode") == 0) {
            const char *p = strstr(rest, "graph(");
            if (!p) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
            p += 6; int first = 1;
            printf("[uterm] kind=graph edges=");
            while (p && *p && *p != ')') {
                const char *e = strstr(p, "edge(");
                if (!e) break;
                e += 5; const char *close = strchr(e, ')');
                if (!close) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
                char buf[256]; size_t n = (size_t)(close - e); if (n >= sizeof buf) n = sizeof buf - 1;
                memcpy(buf, e, n); buf[n] = 0;
                char *c1 = strchr(buf, ','); if (!c1) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
                *c1 = 0; char *c2 = strchr(c1 + 1, ','); if (!c2) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
                *c2 = 0;
                printf("%s%s %s %s", first ? "" : " ;", buf, c1 + 1, c2 + 1);
                first = 0;
                p = close + 1;
                if (*p == ',') p++;
            }
            printf(" source=uterm\n"); return;
        }
    }
    if (strcmp(kind, "grammar") == 0) {
        if (strcmp(op, "encode") == 0 || strcmp(op, "roundtrip") == 0) {
            char out[512]; size_t off = (size_t)snprintf(out, sizeof out, "grammar(");
            const char *p = rest; int first = 1;
            while (p && *p) {
                char *semi = strchr(p, ';'); char item[256];
                size_t n = semi ? (size_t)(semi - p) : strlen(p);
                if (n >= sizeof item) break;
                memcpy(item, p, n); item[n] = 0;
                char *ar = strstr(item, "->");
                if (ar) {
                    *ar = 0;
                    char *lhs = item; while (*lhs == ' ') lhs++;
                    size_t ln = strlen(lhs); while (ln && lhs[ln-1] == ' ') lhs[--ln] = 0;
                    char *rhs = ar + 2; while (*rhs == ' ') rhs++;
                    int w = snprintf(out + off, sizeof out - off, "%srule(%.31s", first ? "" : ",", lhs); if (w > 0) off += (size_t)w;
                    char *q = rhs;
                    while (*q) { while (*q == ' ') q++; if (!*q) break; char tok[32]; int k = 0; while (*q && *q != ' ' && k < 31) tok[k++] = *q++; tok[k] = 0; w = snprintf(out + off, sizeof out - off, ",%s", tok); if (w > 0) off += (size_t)w; }
                    w = snprintf(out + off, sizeof out - off, ")"); if (w > 0) off += (size_t)w;
                    first = 0;
                }
                if (!semi) break;
                p = semi + 1;
            }
            snprintf(out + off, sizeof out - off, ")");
            printf("[uterm] kind=grammar term=%s source=uterm confidence=0.99\n", out);
            if (strcmp(op, "roundtrip") == 0) { char sub[600]; snprintf(sub, sizeof sub, "decode grammar %s", out); uterm_cmd(sub); }
            return;
        }
        if (strcmp(op, "decode") == 0) {
            const char *p = strstr(rest, "grammar(");
            if (!p) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
            p += 8; int first = 1;
            printf("[uterm] kind=grammar rules=");
            while (p && *p && *p != ')') {
                const char *r = strstr(p, "rule(");
                if (!r) break;
                r += 5; const char *close = strchr(r, ')');
                if (!close) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
                char buf[256]; size_t n = (size_t)(close - r); if (n >= sizeof buf) n = sizeof buf - 1;
                memcpy(buf, r, n); buf[n] = 0;
                char *comma = strchr(buf, ',');
                if (!comma) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
                *comma = 0;
                printf("%s%s ->", first ? "" : " ;", buf);
                for (char *q = comma + 1; *q; ) { char *c = strchr(q, ','); if (c) *c = 0; printf(" %s", q); if (!c) break; q = c + 1; }
                first = 0; p = close + 1;
                if (*p == ',') p++;
            }
            printf(" source=uterm\n"); return;
        }
    }
    if (strcmp(op, "kind") == 0) {
        const char *t = arg + 4; while (*t == ' ') t++;
        if (strncmp(t, "program(", 8) == 0 || strncmp(t, "rule(", 5) == 0) printf("[uterm] kind=program\n");
        else if (strncmp(t, "graph(", 6) == 0 || strncmp(t, "edge(", 5) == 0) printf("[uterm] kind=graph\n");
        else if (strncmp(t, "grammar(", 8) == 0) printf("[uterm] kind=grammar\n");
        else if (strncmp(t, "cons(", 5) == 0 || strcmp(t, "nil") == 0) printf("[uterm] kind=list\n");
        else if (strncmp(t, "succ(", 5) == 0 || strcmp(t, "zero") == 0) printf("[uterm] kind=nat\n");
        else printf("[uterm] kind=other\n");
        return;
    }
    if (strcmp(kind, "list") == 0) {
        if (strcmp(op, "encode") == 0 || strcmp(op, "roundtrip") == 0) {
            char toks[LS_MAX][LS_LEN]; int n = 0; const char *p = rest;
            while (*p && n < LS_MAX) {
                while (*p == ' ') p++;
                if (!*p) break;
                int k = 0; while (*p && *p != ' ' && k < LS_LEN - 1) toks[n][k++] = *p++;
                toks[n][k] = 0; n++;
            }
            char out[LS_OUT]; list_encode(toks, n, out, sizeof out);
            printf("[uterm] kind=list encode=%d term=%s source=uterm confidence=0.99\n", n, out);
            if (strcmp(op, "roundtrip") == 0) {
                char back[LS_MAX][LS_LEN]; int m = 0;
                if (list_decode(out, back, LS_MAX, &m)) {
                    printf("[uterm] roundtrip=%d", m);
                    for (int i = 0; i < m; ++i) printf(" %s", back[i]);
                    printf("\n");
                } else printf("[uterm] roundtrip=0 reason=decode\n");
            }
            return;
        }
        if (strcmp(op, "decode") == 0) {
            char toks[LS_MAX][LS_LEN]; int n = 0;
            if (!list_decode(rest, toks, LS_MAX, &n)) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
            printf("[uterm] kind=list decode=%d", n);
            for (int i = 0; i < n; ++i) printf(" %s", toks[i]);
            printf(" source=uterm confidence=0.99\n"); return;
        }
    }
    if (strcmp(kind, "nat") == 0) {
        if (strcmp(op, "encode") == 0 || strcmp(op, "roundtrip") == 0) {
            int n = atoi(rest); char out[NT_LEN]; nat_str(n, out, sizeof out);
            printf("[uterm] kind=nat n=%d term=%s source=uterm confidence=0.99\n", n, out);
            if (strcmp(op, "roundtrip") == 0) {
                int d = -1;
                if (nat_parse(out, &d) == 0) printf("[uterm] roundtrip=%d\n", d);
                else printf("[uterm] roundtrip=unknown reason=decode\n");
            }
            return;
        }
        if (strcmp(op, "decode") == 0) {
            int d = -1;
            if (nat_parse(rest, &d) != 0) { printf("[uterm] decode=unknown reason=bad_term\n"); return; }
            printf("[uterm] kind=nat decode=%d source=uterm confidence=0.99\n", d); return;
        }
    }
    if (strcmp(kind, "program") == 0) {
        if (strcmp(op, "encode") == 0 || strcmp(op, "roundtrip") == 0) {
            char out[512]; size_t off = (size_t)snprintf(out, sizeof out, "program(");
            const char *p = rest; int first = 1;
            while (p && *p) {
                char *semi = strchr(p, ';'); char item[128];
                size_t n = semi ? (size_t)(semi - p) : strlen(p);
                if (n >= sizeof item) break;
                memcpy(item, p, n); item[n] = 0;
                char *c1 = strchr(item, ','); if (!c1) { printf("[uterm] encode=0 reason=bad_program\n"); return; }
                *c1 = 0; char *c2 = strchr(c1 + 1, ','); if (!c2) { printf("[uterm] encode=0 reason=bad_program\n"); return; }
                *c2 = 0;
                int w = snprintf(out + off, sizeof out - off, "%srule(%s,%s,%s)", first ? "" : ",", item, c1 + 1, c2 + 1);
                if (w > 0) off += (size_t)w;
                first = 0;
                if (!semi) break;
                p = semi + 1;
            }
            snprintf(out + off, sizeof out - off, ")");
            printf("[uterm] kind=program term=%s source=uterm confidence=0.99\n", out);
            if (strcmp(op, "roundtrip") == 0) { char sub[600]; snprintf(sub, sizeof sub, "decode program %s", out); uterm_cmd(sub); }
            return;
        }
        if (strcmp(op, "decode") == 0) {
            const char *p = strstr(rest, "program(");
            if (!p) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
            p += 8; int first = 1;
            printf("[uterm] kind=program rules=");
            while (p && *p && *p != ')') {
                const char *r = strstr(p, "rule(");
                if (!r) break;
                r += 5; const char *close = strchr(r, ')');
                if (!close) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
                char buf[128]; size_t n = (size_t)(close - r); if (n >= sizeof buf) n = sizeof buf - 1;
                memcpy(buf, r, n); buf[n] = 0;
                char *c1 = strchr(buf, ','); if (!c1) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
                *c1 = 0; char *c2 = strchr(c1 + 1, ','); if (!c2) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
                *c2 = 0;
                printf("%s%s,%s,%s", first ? "" : ";", buf, c1 + 1, c2 + 1);
                first = 0;
                p = close + 1;
                if (*p == ',') p++;
            }
            printf(" source=uterm\n"); return;
        }
    }
    if (strcmp(kind, "graph") == 0) {
        if (strcmp(op, "encode") == 0 || strcmp(op, "roundtrip") == 0) {
            char out[512]; size_t off = (size_t)snprintf(out, sizeof out, "graph(");
            const char *p = rest; int first = 1;
            while (p && *p) {
                char *semi = strchr(p, ';'); char item[256];
                size_t n = semi ? (size_t)(semi - p) : strlen(p);
                if (n >= sizeof item) break;
                memcpy(item, p, n); item[n] = 0;
                char a[64], r[64], b[64];
                if (sscanf(item, "%63s %63s %63s", a, r, b) == 3) {
                    int w = snprintf(out + off, sizeof out - off, "%sedge(%s,%s,%s)", first ? "" : ",", a, r, b);
                    if (w > 0) off += (size_t)w;
                    first = 0;
                }
                if (!semi) break;
                p = semi + 1;
            }
            snprintf(out + off, sizeof out - off, ")");
            printf("[uterm] kind=graph term=%s source=uterm confidence=0.99\n", out);
            if (strcmp(op, "roundtrip") == 0) { char sub[600]; snprintf(sub, sizeof sub, "decode graph %s", out); uterm_cmd(sub); }
            return;
        }
        if (strcmp(op, "decode") == 0) {
            const char *p = strstr(rest, "graph(");
            if (!p) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
            p += 6; int first = 1;
            printf("[uterm] kind=graph edges=");
            while (p && *p && *p != ')') {
                const char *e = strstr(p, "edge(");
                if (!e) break;
                e += 5; const char *close = strchr(e, ')');
                if (!close) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
                char buf[256]; size_t n = (size_t)(close - e); if (n >= sizeof buf) n = sizeof buf - 1;
                memcpy(buf, e, n); buf[n] = 0;
                char *c1 = strchr(buf, ','); if (!c1) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
                *c1 = 0; char *c2 = strchr(c1 + 1, ','); if (!c2) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
                *c2 = 0;
                printf("%s%s %s %s", first ? "" : " ;", buf, c1 + 1, c2 + 1);
                first = 0;
                p = close + 1;
                if (*p == ',') p++;
            }
            printf(" source=uterm\n"); return;
        }
    }
    if (strcmp(kind, "grammar") == 0) {
        if (strcmp(op, "encode") == 0 || strcmp(op, "roundtrip") == 0) {
            char out[512]; size_t off = (size_t)snprintf(out, sizeof out, "grammar(");
            const char *p = rest; int first = 1;
            while (p && *p) {
                char *semi = strchr(p, ';'); char item[256];
                size_t n = semi ? (size_t)(semi - p) : strlen(p);
                if (n >= sizeof item) break;
                memcpy(item, p, n); item[n] = 0;
                char *ar = strstr(item, "->");
                if (ar) {
                    *ar = 0;
                    char *lhs = item; while (*lhs == ' ') lhs++;
                    size_t ln = strlen(lhs); while (ln && lhs[ln-1] == ' ') lhs[--ln] = 0;
                    char *rhs = ar + 2; while (*rhs == ' ') rhs++;
                    int w = snprintf(out + off, sizeof out - off, "%srule(%.31s", first ? "" : ",", lhs); if (w > 0) off += (size_t)w;
                    char *q = rhs;
                    while (*q) { while (*q == ' ') q++; if (!*q) break; char tok[32]; int k = 0; while (*q && *q != ' ' && k < 31) tok[k++] = *q++; tok[k] = 0; w = snprintf(out + off, sizeof out - off, ",%s", tok); if (w > 0) off += (size_t)w; }
                    w = snprintf(out + off, sizeof out - off, ")"); if (w > 0) off += (size_t)w;
                    first = 0;
                }
                if (!semi) break;
                p = semi + 1;
            }
            snprintf(out + off, sizeof out - off, ")");
            printf("[uterm] kind=grammar term=%s source=uterm confidence=0.99\n", out);
            if (strcmp(op, "roundtrip") == 0) { char sub[600]; snprintf(sub, sizeof sub, "decode grammar %s", out); uterm_cmd(sub); }
            return;
        }
        if (strcmp(op, "decode") == 0) {
            const char *p = strstr(rest, "grammar(");
            if (!p) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
            p += 8; int first = 1;
            printf("[uterm] kind=grammar rules=");
            while (p && *p && *p != ')') {
                const char *r = strstr(p, "rule(");
                if (!r) break;
                r += 5; const char *close = strchr(r, ')');
                if (!close) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
                char buf[256]; size_t n = (size_t)(close - r); if (n >= sizeof buf) n = sizeof buf - 1;
                memcpy(buf, r, n); buf[n] = 0;
                char *comma = strchr(buf, ',');
                if (!comma) { printf("[uterm] decode=0 reason=bad_term\n"); return; }
                *comma = 0;
                printf("%s%s ->", first ? "" : " ;", buf);
                for (char *q = comma + 1; *q; ) { char *c = strchr(q, ','); if (c) *c = 0; printf(" %s", q); if (!c) break; q = c + 1; }
                first = 0; p = close + 1;
                if (*p == ',') p++;
            }
            printf(" source=uterm\n"); return;
        }
    }
    if (strcmp(op, "kind") == 0) {
        const char *t = kind;  /* `kind <term>`: second token 是 term 开头，可能被截断 */
        if (strncmp(t, "program(", 8) == 0 || strncmp(t, "rule(", 5) == 0) printf("[uterm] kind=program\n");
        else if (strncmp(t, "graph(", 6) == 0 || strncmp(t, "edge(", 5) == 0) printf("[uterm] kind=graph\n");
        else if (strncmp(t, "grammar(", 8) == 0) printf("[uterm] kind=grammar\n");
        else if (strncmp(t, "cons(", 5) == 0 || strcmp(t, "nil") == 0) printf("[uterm] kind=list\n");
        else if (strncmp(t, "succ(", 5) == 0 || strcmp(t, "zero") == 0) printf("[uterm] kind=nat\n");
        else printf("[uterm] kind=other\n");
        return;
    }
    printf("[uterm] 用法：encode|decode|kind|roundtrip list|nat ...\n");
}

#endif
