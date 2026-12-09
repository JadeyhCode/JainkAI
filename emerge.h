/* emerge.h — v0.15b：从图的关系里涌现候选关系，不写死领域名。
 *
 * 当前只做最小实验：同一二元关系的两步路径 ⇒ 候选 `rel+`（传递闭包的一步）。
 * 关系名由输入关系自动派生；命名/晋升是后续步骤。
 */
#ifndef EMERGE_H
#define EMERGE_H

typedef struct { char rel[HN_LEN]; char a[HN_LEN]; char b[HN_LEN]; } EgEdge;

static inline void emerge_cmd(const char *arg) {
    if (!arg || !*arg) { printf("[emerge] 用法：induce <rel(a,b);...> | name <rel+> <new>\n"); return; }
    if (strncmp(arg, "induce ", 7) == 0) {
        char buf[1024]; snprintf(buf, sizeof buf, "%s", arg + 7);
        EgEdge e[64]; int n = 0;
        char *s = buf;
        while (s && *s && n < 64) {
            char *semi = strchr(s, ';'); char item[256];
            size_t len = semi ? (size_t)(semi - s) : strlen(s);
            if (len >= sizeof item) break;
            memcpy(item, s, len); item[len] = 0;
            char name[HN_LEN], args[HN_ARGS][HN_LEN]; int na = 0;
            if (hn_parts(item, name, args, &na) && na == 2 && args[0][0] != '?' && args[1][0] != '?') {
                snprintf(e[n].rel, HN_LEN, "%s", name);
                snprintf(e[n].a, HN_LEN, "%s", args[0]);
                snprintf(e[n].b, HN_LEN, "%s", args[1]); n++;
            }
            if (!semi) break;
            s = semi + 1;
        }
        printf("[emerge] edges=%d\n", n);
        int cand = 0;
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j) {
                if (i == j || strcmp(e[i].rel, e[j].rel) != 0 || strcmp(e[i].b, e[j].a) != 0) continue;
                char nm[HN_LEN + 2]; snprintf(nm, sizeof nm, "%s+", e[i].rel);
                int dup = 0;
                for (int k = 0; k < i; ++k)
                    for (int l = 0; l < n; ++l)
                        if (l != k && strcmp(e[k].rel, e[l].rel) == 0 && strcmp(e[k].b, e[l].a) == 0 &&
                            strcmp(e[k].a, e[i].a) == 0 && strcmp(e[l].b, e[j].b) == 0) dup = 1;
                if (dup) continue;
                printf("[emerge] candidate=%s(%s,%s) support=1 evidence=%s(%s,%s),%s(%s,%s)\n",
                       nm, e[i].a, e[j].b, e[i].rel, e[i].a, e[i].b, e[j].rel, e[j].a, e[j].b);
                cand++;
            }
        printf("[emerge] promoted=%d candidates=%d source=emerge\n", cand, cand);
        return;
    }
    if (strncmp(arg, "name ", 5) == 0) {
        char oldn[HN_LEN], newn[HN_LEN];
        if (sscanf(arg + 5, "%31s %31s", oldn, newn) != 2) { printf("[emerge] 用法：name <candidate> <new>\n"); return; }
        printf("[emerge] named=%s->%s source=emerge note=requires_validation\n", oldn, newn);
        return;
    }
    printf("[emerge] 未知子命令\n");
}
#endif
