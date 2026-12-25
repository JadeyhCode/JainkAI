/* emerge.h — v0.15b：从图的关系里涌现候选关系，不写死领域名。
 *
 * 当前只做最小实验：同一二元关系的两步路径 ⇒ 候选 `rel+`（传递闭包的一步）。
 * 关系名由输入关系自动派生；命名/晋升是后续步骤。
 */
#ifndef EMERGE_H
#define EMERGE_H

typedef struct { char rel[HN_LEN]; char a[HN_LEN]; char b[HN_LEN]; } EgEdge;
typedef struct { char name[HN_LEN + 2]; char a[HN_LEN]; char b[HN_LEN]; int support; int promoted; int validated; int score; int queries; int hits; } EgCand;
static EgCand g_eg[64]; static int g_egn = 0;
static EgEdge g_egedges[64]; static int g_egedges_n = 0;
static EgEdge g_egneg[64]; static int g_egnegn = 0;
typedef struct { char op[16]; char name[HN_LEN]; } EgHist;
static EgHist g_egh[16]; static int g_eghn = 0; static int g_eghp = 0;
static inline void eg_hist(const char *op, const char *name) {
    g_egh[g_eghp].op[0]=0; snprintf(g_egh[g_eghp].op, 16, "%s", op);
    snprintf(g_egh[g_eghp].name, HN_LEN, "%s", name);
    g_eghp = (g_eghp + 1) % 16; if (g_eghn < 16) g_eghn++;
}

static inline int eg_path_len(const char *name, const char *src, const char *dst) {
    size_t nl = strlen(name); if (!nl || name[nl-1] != '+') return 0;
    int promoted_exists = 0;
    for (int k = 0; k < g_egn; ++k) if (strcmp(g_eg[k].name, name) == 0 && g_eg[k].promoted) promoted_exists = 1;
    if (!promoted_exists) return 0;
    char base[HN_LEN]; snprintf(base, sizeof base, "%.*s", (int)(nl-1), name);
    char frontier[64][HN_LEN]; int fn = 0; snprintf(frontier[fn++], HN_LEN, "%s", src);
    for (int depth = 0; depth < 8 && fn; ++depth) {
        char next[64][HN_LEN]; int nn = 0;
        for (int f = 0; f < fn; ++f)
            for (int e = 0; e < g_egedges_n; ++e)
                if (strcmp(g_egedges[e].rel, base) == 0 && strcmp(g_egedges[e].a, frontier[f]) == 0) {
                    if (strcmp(g_egedges[e].b, dst) == 0) return depth + 1;
                    int dup = 0; for (int k = 0; k < nn; ++k) if (strcmp(next[k], g_egedges[e].b) == 0) dup = 1;
                    if (!dup && nn < 64) snprintf(next[nn++], HN_LEN, "%s", g_egedges[e].b);
                }
        for (int k = 0; k < nn; ++k) snprintf(frontier[k], HN_LEN, "%s", next[k]);
        fn = nn;
    }
    return 0;
}

typedef struct { char alias[HN_LEN]; char target[HN_LEN]; } EgAlias;
static EgAlias g_egalias[16]; static int g_egaliasn = 0;

static inline EgCand *eg_find(const char *name) {
    for (int i = 0; i < g_egn; ++i) if (strcmp(g_eg[i].name, name) == 0) return &g_eg[i];
    for (int i = 0; i < g_egaliasn; ++i)
        if (strcmp(g_egalias[i].alias, name) == 0)
            for (int j = 0; j < g_egn; ++j) if (strcmp(g_eg[j].name, g_egalias[i].target) == 0) return &g_eg[j];
    return NULL;
}

static inline void emerge_cmd(const char *arg) {
    if (!arg || !*arg) { printf("[emerge] 用法：induce <rel(a,b);...> | name <rel+> <new>\n"); return; }
    if (strncmp(arg, "induce ", 7) == 0) {
        char buf[1024]; snprintf(buf, sizeof buf, "%s", arg + 7);
        EgEdge e[64]; int n = 0; g_egnegn = 0;
        char *s = buf;
        while (s && *s && n < 64) {
            char *semi = strchr(s, ';'); char item[256];
            size_t len = semi ? (size_t)(semi - s) : strlen(s);
            if (len >= sizeof item) break;
            memcpy(item, s, len); item[len] = 0;
            char *it = item; while (*it == ' ') it++;
            int neg = 0;
            if (*it == '!') { neg = 1; it++; while (*it == ' ') it++; }
            char name[HN_LEN], args[HN_ARGS][HN_LEN]; int na = 0;
            if (hn_parts(it, name, args, &na) && na == 2 && args[0][0] != '?' && args[1][0] != '?') {
                EgEdge *dst = neg ? &g_egneg[g_egnegn] : &e[n];
                snprintf(dst->rel, HN_LEN, "%s", name); snprintf(dst->a, HN_LEN, "%s", args[0]);
                snprintf(dst->b, HN_LEN, "%s", args[1]);
                if (neg) g_egnegn++; else n++;
            }
            if (!semi) break;
            s = semi + 1;
        }
        memcpy(g_egedges, e, (size_t)n * sizeof(EgEdge)); g_egedges_n = n;
        printf("[emerge] edges=%d negative=%d\n", n, g_egnegn);
        int cand = 0;
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j) {
                if (i == j || strcmp(e[i].b, e[j].a) != 0) continue;
                char nm[HN_LEN + 2];
                if (strcmp(e[i].rel, e[j].rel) == 0) snprintf(nm, sizeof nm, "%s+", e[i].rel);
                else snprintf(nm, sizeof nm, "%s*%s", e[i].rel, e[j].rel);

                EgCand *c = eg_find(nm); int support = 1;
                if (c) { c->support++; support = c->support; }
                else if (g_egn < 64) {
                    c = &g_eg[g_egn++]; snprintf(c->name, sizeof c->name, "%s", nm);
                    snprintf(c->a, sizeof c->a, "%s", e[i].a); snprintf(c->b, sizeof c->b, "%s", e[j].b);
                    c->support = 1; c->promoted = 0; c->validated = 0; c->score = 0; c->queries = 0; c->hits = 0;
                }
                printf("[emerge] candidate=%s(%s,%s) support=%d status=candidate evidence=%s(%s,%s),%s(%s,%s)\n",
                       nm, e[i].a, e[j].b, support, e[i].rel, e[i].a, e[i].b, e[j].rel, e[j].a, e[j].b);
                cand++;
            }
        printf("[emerge] promoted=%d candidates=%d stored=%d source=emerge\n", cand, cand, g_egn);
        return;
    }
    if (strncmp(arg, "name ", 5) == 0) {
        char oldn[HN_LEN], newn[HN_LEN];
        if (sscanf(arg + 5, "%31s %31s", oldn, newn) != 2) { printf("[emerge] 用法：name <candidate> <new>\n"); return; }
        EgCand *c = eg_find(oldn);
        if (c) {
            int dup = 0; for (int i = 0; i < g_egaliasn; ++i) if (strcmp(g_egalias[i].alias, newn) == 0) dup = 1;
            if (!dup && g_egaliasn < 16) { snprintf(g_egalias[g_egaliasn].alias, HN_LEN, "%s", newn); snprintf(g_egalias[g_egaliasn].target, HN_LEN, "%.63s", c->name); g_egaliasn++; }
            printf("[emerge] named=%s->%s status=alias\n", oldn, newn);
        }
        else printf("[emerge] named=%s->%s source=emerge note=not_stored\n", oldn, newn);
        return;
    }
    if (strncmp(arg, "query ", 6) == 0) {
        char name[HN_LEN], args[HN_ARGS][HN_LEN]; int na = 0;
        if (!hn_parts(arg + 6, name, args, &na) || na != 2) { printf("[emerge] query=bad_atom\n"); return; }
        EgCand *c = eg_find(name);
        if (!c) { printf("[emerge] query=%s(%s,%s) answer=unknown reason=not_stored\n", name, args[0], args[1]); return; }
        if (strcmp(c->a, args[0]) != 0 || strcmp(c->b, args[1]) != 0) {
            int plen = eg_path_len(name, args[0], args[1]);
            if (plen) { c->hits++; printf("[emerge] query=%s(%s,%s) answer=proved_path length=%d\n", name, args[0], args[1], plen); }
            else printf("[emerge] query=%s(%s,%s) answer=unknown reason=not_candidate\n", name, args[0], args[1]);
            return;
        }
        c->queries++;
        if (c->promoted) {
            c->hits++;
            printf("[emerge] query=%s(%s,%s) answer=proved promoted=1 valid=1\n", name, args[0], args[1]); return;
        }
        if (c->validated) {
            c->hits++;
            printf("[emerge] query=%s(%s,%s) answer=proved_unpromoted promoted=0 valid=1\n", name, args[0], args[1]); return;
        }
        size_t nl = strlen(name);
        if (nl && name[nl-1] == '+') {
            char base[HN_LEN]; snprintf(base, sizeof base, "%.*s", (int)(nl-1), name);
            int promoted_exists = 0;
            for (int k = 0; k < g_egn; ++k) if (strcmp(g_eg[k].name, name) == 0 && g_eg[k].promoted) promoted_exists = 1;
            if (!promoted_exists) {
                printf("[emerge] query=%s(%s,%s) answer=unknown reason=not_promoted\n", name, args[0], args[1]); return;
            }
            char frontier[64][HN_LEN]; int fn = 0; snprintf(frontier[fn++], HN_LEN, "%s", args[0]);
            int seen = 0, found = 0;
            for (int depth = 0; depth < 8 && !found && fn; ++depth) {
                char next[64][HN_LEN]; int nn = 0;
                for (int f = 0; f < fn; ++f)
                    for (int e = 0; e < g_egedges_n; ++e)
                        if (strcmp(g_egedges[e].rel, base) == 0 && strcmp(g_egedges[e].a, frontier[f]) == 0) {
                            if (strcmp(g_egedges[e].b, args[1]) == 0) { found = depth + 1; break; }
                            int dup = 0; for (int k = 0; k < nn; ++k) if (strcmp(next[k], g_egedges[e].b) == 0) dup = 1;
                            if (!dup && nn < 64) snprintf(next[nn++], HN_LEN, "%s", g_egedges[e].b);
                        }
                for (int k = 0; k < nn; ++k) snprintf(frontier[k], HN_LEN, "%s", next[k]);
                fn = nn; seen++;
                if (seen >= 8) break;
            }
            if (found) { printf("[emerge] query=%s(%s,%s) answer=proved_path length=%d\n", name, args[0], args[1], found); return; }
        }
        printf("[emerge] query=%s(%s,%s) answer=unknown promoted=0 valid=0\n", name, args[0], args[1]);
        return;
    }
    if (strncmp(arg, "add ", 4) == 0) {
        char name[HN_LEN], args[HN_ARGS][HN_LEN]; int na = 0;
        if (!hn_parts(arg + 4, name, args, &na) || na != 2 || args[0][0] == '?' || args[1][0] == '?') {
            printf("[emerge] add=bad_atom\n"); return;
        }
        if (g_egedges_n >= 64) { printf("[emerge] add=%s error=full\n", name); return; }
        snprintf(g_egedges[g_egedges_n].rel, HN_LEN, "%s", name);
        snprintf(g_egedges[g_egedges_n].a, HN_LEN, "%s", args[0]);
        snprintf(g_egedges[g_egedges_n].b, HN_LEN, "%s", args[1]); g_egedges_n++;
        printf("[emerge] add=%s(%s,%s) edges=%d\n", name, args[0], args[1], g_egedges_n);
        return;
    }
    if (strncmp(arg, "apply ", 6) == 0) {
        const char *n = arg + 6; while (*n == ' ') n++; EgCand *c = eg_find(n);
        if (!c) { printf("[emerge] apply=%s status=missing\n", n); return; }
        if (!c->promoted || !c->validated) { printf("[emerge] apply=%s status=not_promoted\n", n); return; }
        size_t nl = strlen(c->name); if (!nl || c->name[nl-1] != '+') { printf("[emerge] apply=%s status=not_derived\n", n); return; }
        char base[HN_LEN]; snprintf(base, sizeof base, "%.*s", (int)(nl-1), c->name);
        int added = 0;
        for (int s = 0; s < g_egedges_n; ++s) {
            char frontier[64][HN_LEN]; int fn = 0; snprintf(frontier[fn++], HN_LEN, "%s", g_egedges[s].a);
            for (int depth = 0; depth < 8 && fn; ++depth) {
                char next[64][HN_LEN]; int nn = 0;
                for (int f = 0; f < fn; ++f)
                    for (int e = 0; e < g_egedges_n; ++e)
                        if (strcmp(g_egedges[e].rel, base) == 0 && strcmp(g_egedges[e].a, frontier[f]) == 0) {
                            int dup = 0;
                            for (int k = 0; k < g_egedges_n; ++k)
                                if (strcmp(g_egedges[k].rel, c->name) == 0 && strcmp(g_egedges[k].a, g_egedges[s].a) == 0 &&
                                    strcmp(g_egedges[k].b, g_egedges[e].b) == 0) dup = 1;
                            if (!dup && depth >= 1 && g_egedges_n < 64) {
                                snprintf(g_egedges[g_egedges_n].rel, HN_LEN, "%s", c->name);
                                snprintf(g_egedges[g_egedges_n].a, HN_LEN, "%s", g_egedges[s].a);
                                snprintf(g_egedges[g_egedges_n].b, HN_LEN, "%s", g_egedges[e].b);
                                g_egedges_n++; added++;
                            }
                            int seen = 0; for (int k = 0; k < nn; ++k) if (strcmp(next[k], g_egedges[e].b) == 0) seen = 1;
                            if (!seen && nn < 64) snprintf(next[nn++], HN_LEN, "%s", g_egedges[e].b);
                        }
                for (int k = 0; k < nn; ++k) snprintf(frontier[k], HN_LEN, "%s", next[k]);
                fn = nn;
            }
        }
        eg_hist("apply", n);
        printf("[emerge] apply=%s added=%d edges=%d\n", n, added, g_egedges_n);
        return;
    }
    if (strcmp(arg, "compose") == 0) {
        char sub[1024]; snprintf(sub, sizeof sub, "induce ");
        size_t off = strlen(sub);
        for (int i = 0; i < g_egedges_n && off + 80 < sizeof sub; ++i)
            off += (size_t)snprintf(sub + off, sizeof sub - off, "%s%s(%s,%s)", i ? "; " : "",
                                    g_egedges[i].rel, g_egedges[i].a, g_egedges[i].b);
        if (g_egedges_n == 0) { printf("[emerge] compose candidates=0 reason=empty\n"); return; }
        emerge_cmd(sub);
        return;
    }
    if (strncmp(arg, "save ", 5) == 0) {
        const char *path = arg + 5; while (*path == ' ') path++;
        FILE *f = fopen(path, "w"); if (!f) { printf("[emerge] save=%s error=open\n", path); return; }
        for (int i = 0; i < g_egn; ++i)
            fprintf(f, "C %s %s %s %d %d %d %d %d %d\n", g_eg[i].name, g_eg[i].a, g_eg[i].b,
                    g_eg[i].support, g_eg[i].promoted, g_eg[i].validated, g_eg[i].score, g_eg[i].queries, g_eg[i].hits);
        for (int i = 0; i < g_egedges_n; ++i) fprintf(f, "E %s %s %s\n", g_egedges[i].rel, g_egedges[i].a, g_egedges[i].b);
        for (int i = 0; i < g_egnegn; ++i) fprintf(f, "N %s %s %s\n", g_egneg[i].rel, g_egneg[i].a, g_egneg[i].b);
        for (int i = 0; i < g_egaliasn; ++i) fprintf(f, "A %s %s\n", g_egalias[i].alias, g_egalias[i].target);
        fclose(f); printf("[emerge] save=%s candidates=%d edges=%d negative=%d\n", path, g_egn, g_egedges_n, g_egnegn);
        return;
    }
    if (strncmp(arg, "load ", 5) == 0) {
        const char *path = arg + 5; while (*path == ' ') path++;
        FILE *f = fopen(path, "r"); if (!f) { printf("[emerge] load=%s error=missing\n", path); return; }
        g_egn = 0; g_egedges_n = 0; g_egnegn = 0; g_egaliasn = 0;
        char line[512];
        while (fgets(line, sizeof line, f)) {
            char kind, n[HN_LEN], a[HN_LEN], b[HN_LEN];
            if (sscanf(line, "C %31s %31s %31s %d %d %d %d %d %d", n, a, b, &g_eg[g_egn].support,
                       &g_eg[g_egn].promoted, &g_eg[g_egn].validated, &g_eg[g_egn].score,
                       &g_eg[g_egn].queries, &g_eg[g_egn].hits) == 9 && g_egn < 64) {
                snprintf(g_eg[g_egn].name, sizeof g_eg[g_egn].name, "%s", n);
                snprintf(g_eg[g_egn].a, sizeof g_eg[g_egn].a, "%s", a);
                snprintf(g_eg[g_egn].b, sizeof g_eg[g_egn].b, "%s", b); g_egn++;
            } else if (sscanf(line, "E %31s %31s %31s", n, a, b) == 3 && g_egedges_n < 64) {
                snprintf(g_egedges[g_egedges_n].rel, HN_LEN, "%s", n);
                snprintf(g_egedges[g_egedges_n].a, HN_LEN, "%s", a);
                snprintf(g_egedges[g_egedges_n].b, HN_LEN, "%s", b); g_egedges_n++;
            } else if (sscanf(line, "A %31s %31s", n, a) == 2 && g_egaliasn < 16) {
                snprintf(g_egalias[g_egaliasn].alias, HN_LEN, "%s", n);
                snprintf(g_egalias[g_egaliasn].target, HN_LEN, "%s", a); g_egaliasn++;
            } else if (sscanf(line, "N %31s %31s %31s", n, a, b) == 3 && g_egnegn < 64) {
                snprintf(g_egneg[g_egnegn].rel, HN_LEN, "%s", n);
                snprintf(g_egneg[g_egnegn].a, HN_LEN, "%s", a);
                snprintf(g_egneg[g_egnegn].b, HN_LEN, "%s", b); g_egnegn++;
            }
            (void)kind;
        }
        fclose(f); printf("[emerge] load=%s candidates=%d edges=%d negative=%d\n", path, g_egn, g_egedges_n, g_egnegn);
        return;
    }
    if (strcmp(arg, "history") == 0) {
        printf("[emerge] history=%d\n", g_eghn);
        int start = (g_eghp - g_eghn + 16) % 16;
        for (int i = 0; i < g_eghn; ++i) { int k = (start + i) % 16; printf("[emerge] hist op=%s name=%s\n", g_egh[k].op, g_egh[k].name); }
        return;
    }
    if (strcmp(arg, "audit") == 0) {
        int checks = 0, bad = 0;
        for (int i = 0; i < g_egn; ++i) {
            checks++;
            if (g_eg[i].promoted && !g_eg[i].validated) bad++;
            if (g_eg[i].validated && g_eg[i].score != g_eg[i].support) bad++;
            if (!g_eg[i].name[0] || !g_eg[i].a[0] || !g_eg[i].b[0]) bad++;
        }
        for (int i = 0; i < g_egaliasn; ++i) {
            checks++;
            int found = 0;
            for (int j = 0; j < g_egn; ++j) if (strcmp(g_eg[j].name, g_egalias[i].target) == 0) found = 1;
            if (!found) bad++;
        }
        printf("[emerge] audit=%s checks=%d bad=%d\n", bad ? "fail" : "pass", checks, bad);
        return;
    }
    if (strcmp(arg, "rank") == 0) {
        int idx[64]; for (int i = 0; i < g_egn; ++i) idx[i]=i;
        for (int i = 0; i < g_egn; ++i)
            for (int j = i + 1; j < g_egn; ++j) {
                int si = (g_eg[idx[i]].validated ? g_eg[idx[i]].support : 0) + g_eg[idx[i]].hits;
                int sj = (g_eg[idx[j]].validated ? g_eg[idx[j]].support : 0) + g_eg[idx[j]].hits;
                if (sj > si) { int t=idx[i]; idx[i]=idx[j]; idx[j]=t; }
            }
        printf("[emerge] rank=%d\n", g_egn);
        for (int k = 0; k < g_egn; ++k) {
            EgCand *c=&g_eg[idx[k]];
            int score=(c->validated ? c->support : 0) + c->hits;
            printf("[emerge] rank=%d name=%s score=%d support=%d hits=%d promoted=%d\n", k+1, c->name, score, c->support, c->hits, c->promoted);
        }
        return;
    }
    if (strcmp(arg, "stats") == 0) {
        int q = 0, h = 0, p = 0;
        for (int i = 0; i < g_egn; ++i) { q += g_eg[i].queries; h += g_eg[i].hits; p += g_eg[i].promoted; }
        printf("[emerge] stats queries=%d hits=%d promoted=%d candidates=%d\n", q, h, p, g_egn);
        return;
    }
    if (strcmp(arg, "policy") == 0) {
        int exact = 0, path = 0, q = 0, h = 0;
        for (int i = 0; i < g_egn; ++i) {
            q += g_eg[i].queries; h += g_eg[i].hits;
            if (!g_eg[i].promoted || !g_eg[i].validated) continue;
            if (strchr(g_eg[i].name, '*')) exact = 1;
            else if (g_eg[i].name[strlen(g_eg[i].name) - 1] == '+') path = 1;
        }
        const char *st = exact ? "exact" : path ? "path" : "none";
        printf("[emerge] policy strategy=%s queries=%d hits=%d confidence=%.2f\n", st, q, h, q ? (double)h / q : 0.0);
        return;
    }
    if (strcmp(arg, "score") == 0) {
        printf("[emerge] score candidates=%d\n", g_egn);
        for (int i = 0; i < g_egn; ++i)
            printf("[emerge] score=%s value=%d support=%d valid=%d promoted=%d\n", g_eg[i].name,
                   g_eg[i].validated ? g_eg[i].support : 0, g_eg[i].support, g_eg[i].validated, g_eg[i].promoted);
        return;
    }
    if (strncmp(arg, "explain ", 8) == 0) {
        const char *n = arg + 8; while (*n == ' ') n++; EgCand *c = eg_find(n);
        if (!c) { printf("[emerge] explain=%s status=missing\n", n); return; }
        char *star = strchr(c->name, '*');
        if (star) printf("[emerge] explain=%s rule=%.*s(x,z):-%.*s(x,y),%s(y,z) valid=%d promoted=%d score=%d\n",
                         c->name, (int)(star - c->name), c->name, (int)(star - c->name), c->name, star + 1,
                         c->validated, c->promoted, c->score);
        else {
            size_t l = strlen(c->name);
            if (l && c->name[l-1] == '+') printf("[emerge] explain=%s rule=%.*s(x,z):-%.*s(x,y),%.*s(y,z) valid=%d promoted=%d score=%d\n",
                         c->name, (int)(l-1), c->name, (int)(l-1), c->name, (int)(l-1), c->name,
                         c->validated, c->promoted, c->score);
            else printf("[emerge] explain=%s status=not_derived\n", c->name);
        }
        return;
    }
    if (strcmp(arg, "rules") == 0) {
        for (int i = 0; i < g_egn; ++i) {
            char *star = strchr(g_eg[i].name, '*');
            if (star) printf("[emerge] rule=%s(x,z) :- %.*s(x,y),%s(y,z) promoted=%d\n", g_eg[i].name,
                             (int)(star - g_eg[i].name), g_eg[i].name, star + 1, g_eg[i].promoted);
            else {
                size_t l = strlen(g_eg[i].name); if (l && g_eg[i].name[l-1] == '+')
                    printf("[emerge] rule=%s(x,z) :- %.*s(x,y),%.*s(y,z) promoted=%d\n", g_eg[i].name,
                           (int)(l-1), g_eg[i].name, (int)(l-1), g_eg[i].name, g_eg[i].promoted);
            }
        }
        return;
    }
    if (strncmp(arg, "validate ", 9) == 0) {
        const char *n = arg + 9; while (*n == ' ') n++; EgCand *c = eg_find(n);
        if (!c) { printf("[emerge] validate=%s status=missing\n", n); return; }
        size_t nl = strlen(c->name); char base[HN_LEN];
        int ok = 0; char *star = strchr(c->name, '*');
        if (star) {
            char b1[HN_LEN], b2[HN_LEN];
            snprintf(b1, sizeof b1, "%.*s", (int)(star - c->name), c->name);
            snprintf(b2, sizeof b2, "%s", star + 1);
            for (int i = 0; i < g_egedges_n && !ok; ++i) {
                if (strcmp(g_egedges[i].rel, b1) != 0 || strcmp(g_egedges[i].a, c->a) != 0) continue;
                for (int j = 0; j < g_egedges_n; ++j)
                    if (strcmp(g_egedges[j].rel, b2) == 0 && strcmp(g_egedges[j].a, g_egedges[i].b) == 0 &&
                        strcmp(g_egedges[j].b, c->b) == 0) { ok = 1; break; }
            }
            if (ok) snprintf(base, sizeof base, "%.31s*%.31s", b1, b2);
        } else if (nl && c->name[nl-1] == '+') {
            snprintf(base, sizeof base, "%.*s", (int)(nl-1), c->name);
            for (int i = 0; i < g_egedges_n && !ok; ++i) {
                if (strcmp(g_egedges[i].rel, base) != 0 || strcmp(g_egedges[i].a, c->a) != 0) continue;
                for (int j = 0; j < g_egedges_n; ++j)
                    if (strcmp(g_egedges[j].rel, base) == 0 && strcmp(g_egedges[j].a, g_egedges[i].b) == 0 &&
                        strcmp(g_egedges[j].b, c->b) == 0) { ok = 1; break; }
            }
        } else { printf("[emerge] validate=%s status=not_derived\n", n); return; }
        for (int i = 0; i < g_egnegn && ok; ++i)
            if (strcmp(g_egneg[i].rel, base) == 0 && strcmp(g_egneg[i].a, c->a) == 0 && strcmp(g_egneg[i].b, c->b) == 0) {
                ok = 0; printf("[emerge] validate=%s valid=0 reason=negative\n", n);
            }
        c->validated = ok; c->score = ok ? c->support : 0;
        if (ok) printf("[emerge] validate=%s valid=1 score=%d\n", n, c->score);
        return;
    }
    if (strcmp(arg, "show") == 0) {
        printf("[emerge] stored=%d\n", g_egn);
        for (int i = 0; i < g_egn; ++i)
            printf("[emerge] cand=%s(%s,%s) support=%d score=%d queries=%d hits=%d status=%s\n", g_eg[i].name, g_eg[i].a, g_eg[i].b,
                   g_eg[i].support, g_eg[i].score, g_eg[i].queries, g_eg[i].hits, g_eg[i].promoted ? "promoted" : g_eg[i].validated ? "validated" : "candidate");
        return;
    }
    if (strncmp(arg, "promote ", 8) == 0) {
        const char *n = arg + 8; while (*n == ' ') n++; EgCand *c = eg_find(n);
        if (!c) { printf("[emerge] promote=%s status=missing\n", n); return; }
        if (!c->validated) { printf("[emerge] promote=%s status=unvalidated\n", n); return; }
        c->promoted = 1; eg_hist("promote", n); printf("[emerge] promote=%s status=promoted\n", n); return;
    }
    if (strncmp(arg, "rollback ", 9) == 0) {
        const char *n = arg + 9; while (*n == ' ') n++; EgCand *c = eg_find(n);
        if (!c) { printf("[emerge] rollback=%s status=missing\n", n); return; }
        *c = g_eg[--g_egn]; eg_hist("rollback", n); printf("[emerge] rollback=%s status=removed\n", n); return;
    }
    printf("[emerge] 未知子命令\n");
}
#endif
