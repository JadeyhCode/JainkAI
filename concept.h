/* concept.h — v0.09c 脚手架：**概念层与词形层分离**（第一刀，只读派生）
 *
 * 目标（c 线后续轮次逐步落地）：
 *   · `ConceptId` 与 `LexemeId` 分开；关系/ schema 只在**边界**查名，核内不比字符串；
 *   · 证据树引用 ID，而不是 `Token*`；
 *   · 旧档按“词节点 → concept + lexeme”迁移，不重训。
 *
 * 本轮（§8.1）只做**最小、可回退**的一层：
 *   · 给每个 `Token` 一个概念 id 与词形 id（惰性、只进内存、不写存档）；
 *   · 一个概念先按**精确名字**分配（同义词合并留给后续轮次）；
 *   · `::concept` 只读查看。语义路径**完全不变**。
 *
 * 为什么先做这个：Form/concept 一旦混在核内，use–mention 与字符级都会返工；
 * 先把“概念身份”独立出来，后面 d（语言对象）、e（字符）才有落点。
 */
#ifndef CONCEPT_H
#define CONCEPT_H

#include "adapter.h"
#include "token.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint32_t ConceptId;
typedef uint32_t LexemeId;

typedef struct {
    char     *name;      /* 概念名（首轮 = 精确词形名） */
    ConceptId id;        /* 从 1 开始；0 = 未分配 */
} ConceptRow;

typedef struct ConceptTable {
    ConceptRow *rows;
    size_t      n, cap;
    ConceptId   next_id;
    /* §8.3 概念合并（union-find）：rows 仍按名字一条，parent 指向根；只进内存。
     * 合并日志/持久化留给 e 线（字符适配器 + 合并引擎）。 */
    ConceptId  *parent;
    size_t      pcap;
    /* §8.10 名字哈希：概念表在大模型（code_model 数万节点）上必须 O(1) 查；
     * 首版线性查在 hidden 的 30 分钟预算里直接超时。 */
    uint32_t   *buckets;
    uint32_t   *next;
    size_t      nbuckets;
} ConceptTable;

/* §7.154 派生表释放（pool_free 通过钩子调用；token.h 不认识本结构） */
static inline void concept_table_free(void *vp) {
    ConceptTable *ct = (ConceptTable *)vp;
    if (!ct) return;
    for (size_t i = 0; i < ct->n; ++i) free(ct->rows[i].name);
    free(ct->rows); free(ct->parent); free(ct->buckets); free(ct->next);
    free(ct);
}

static inline ConceptTable *concept_table(TokenPool *p) {
    if (!p) return NULL;
    if (!p->concepts) {
        ConceptTable *ct = (ConceptTable *)calloc(1, sizeof *ct);
        if (!ct) return NULL;
        p->concepts = ct;
        p->free_concepts = concept_table_free;
    }
    return (ConceptTable *)p->concepts;
}

static inline ConceptId concept_root(ConceptTable *ct, ConceptId id) {
    if (!ct || !id || id > ct->next_id) return id;
    if (!ct->parent || id >= ct->pcap) return id;
    ConceptId r = id;
    while (ct->parent[r] && ct->parent[r] != r) r = ct->parent[r];
    while (ct->parent[id] && ct->parent[id] != id) {
        ConceptId nxt = ct->parent[id];
        ct->parent[id] = r;
        id = nxt;
    }
    return r;
}

static inline void concept_union(ConceptTable *ct, ConceptId a, ConceptId b) {
    if (!ct || !a || !b) return;
    if (ct->next_id + 2 > ct->pcap) {
        size_t ncap = ct->pcap ? ct->pcap * 2 : 128;
        ConceptId *np = (ConceptId *)realloc(ct->parent, ncap * sizeof *np);
        if (!np) return;
        for (size_t i = ct->pcap; i < ncap; ++i) np[i] = 0;
        ct->parent = np;
        ct->pcap = ncap;
    }
    ConceptId ra = concept_root(ct, a), rb = concept_root(ct, b);
    if (!ra || !rb || ra == rb) return;
    /* 小 id 当根：确定性、存读后按名字重建也稳定 */
    if (ra < rb) ct->parent[rb] = ra;
    else ct->parent[ra] = rb;
}

static inline uint32_t concept_hash(const char *s) {
    uint32_t h = 2166136261u;
    while (s && *s) { h ^= (uint8_t)*s++; h *= 16777619u; }
    return h;
}

static inline int concept_rehash(ConceptTable *ct, size_t nb) {
    uint32_t *b = (uint32_t *)calloc(nb, sizeof *b);
    uint32_t *nx = (uint32_t *)calloc(ct->n ? ct->n : 1, sizeof *nx);
    if (!b || !nx) { free(b); free(nx); return 0; }
    for (size_t i = 0; i < ct->n; ++i) {
        uint32_t h = concept_hash(ct->rows[i].name) & (uint32_t)(nb - 1);
        nx[i] = b[h]; b[h] = (uint32_t)i + 1;   /* 0 = 空；存 row+1 */
    }
    free(ct->buckets); free(ct->next);
    ct->buckets = b; ct->next = nx; ct->nbuckets = nb;
    return 1;
}

static inline ConceptId concept_find_name(const ConceptTable *ct, const char *name) {
    if (!ct || !name) return 0;
    if (!ct->buckets || !ct->nbuckets) {
        for (size_t i = 0; i < ct->n; ++i)
            if (ct->rows[i].name && strcmp(ct->rows[i].name, name) == 0)
                return ct->rows[i].id;
        return 0;
    }
    uint32_t h = concept_hash(name) & (uint32_t)(ct->nbuckets - 1);
    for (uint32_t e = ct->buckets[h]; e; e = ct->next[e - 1])
        if (ct->rows[e - 1].name && strcmp(ct->rows[e - 1].name, name) == 0)
            return ct->rows[e - 1].id;
    return 0;
}

static inline ConceptId concept_add_name(ConceptTable *ct, const char *name) {
    if (!ct || !name || !name[0]) return 0;
    if (ct->n == ct->cap) {
        size_t ncap = ct->cap ? ct->cap * 2 : 64;
        ConceptRow *nr = (ConceptRow *)realloc(ct->rows, ncap * sizeof *nr);
        if (!nr) return 0;
        ct->rows = nr;
        ct->cap = ncap;
    }
    char *dup = (char *)malloc(strlen(name) + 1);
    if (!dup) return 0;
    memcpy(dup, name, strlen(name) + 1);
    if (ct->next_id == 0) ct->next_id = 1;
    size_t idx = ct->n;
    ct->rows[idx].name = dup;
    ct->rows[idx].id = ct->next_id;
    ct->n++;
    if (!ct->buckets || ct->n * 2 > ct->nbuckets) {
        size_t nb = ct->nbuckets ? ct->nbuckets * 2 : 1024;
        (void)concept_rehash(ct, nb);
    } else {
        uint32_t h = concept_hash(dup) & (uint32_t)(ct->nbuckets - 1);
        uint32_t *nx = (uint32_t *)realloc(ct->next, ct->n * sizeof *nx);
        if (nx) { ct->next = nx; ct->next[idx] = ct->buckets[h]; ct->buckets[h] = (uint32_t)idx + 1; }
    }
    return ct->next_id++;
}

/* 分配（幂等）：概念按名字，词形 = token id + 1（首轮词形身份就是符号节点） */
static inline void concept_assign(Token *t) {
    if (!t || !t->owner || !t->name) return;
    ConceptTable *ct = concept_table(t->owner);
    if (!ct) return;
    if (t->concept_id && t->concept_row_id) {
        ConceptId r = concept_root(ct, t->concept_row_id);
        if (r) t->concept_id = r;
        return;
    }
    ConceptId cid = concept_find_name(ct, t->name);
    if (!cid) cid = concept_add_name(ct, t->name);
    t->concept_row_id = cid;
    t->concept_id = concept_root(ct, cid);
    t->lexeme_id = t->id + 1;
}

static inline ConceptId concept_of_token(Token *t) {
    concept_assign(t);
    return t ? t->concept_id : 0;
}

static inline LexemeId lexeme_of_token(Token *t) {
    concept_assign(t);
    return t ? t->lexeme_id : 0;
}

static inline const char *concept_name(const TokenPool *p, ConceptId cid) {
    ConceptTable *ct = p ? (ConceptTable *)p->concepts : NULL;
    if (!ct || !cid) return NULL;
    ConceptId r = concept_root(ct, cid);
    for (size_t i = 0; i < ct->n; ++i)
        if (ct->rows[i].id == r) return ct->rows[i].name;
    return NULL;
}

/* §8.15 合并持久化：合并写成普通标记 Token `[概念:A=B]`（无关系位、随图存盘），
 * 装载后按标记重放并查集；不写档、不改 MODEL_VERSION。`AIP_NOCONCEPTPERSIST=1` 消融。 */
static inline void concept_restore_merges(TokenPool *p) {
    if (!p) return;
    const char *off = getenv("AIP_NOCONCEPTPERSIST");
    if (off && off[0]) return;
    ConceptTable *ct = concept_table(p);
    if (!ct) return;
    /* 先按 token 顺序收集有效合并对（`!` 前缀是解合，撤销同对） */
    char pa[128][64], pb[128][64];
    size_t np = 0;
    for (size_t i = 0; i < p->count; ++i) {
        Token *t = p->tokens[i];
        if (!t || !t->name || strncmp(t->name, "[概念:", 8) != 0) continue;
        const char *body = t->name + 8;
        int cancel = (*body == '!');
        if (cancel) body++;
        const char *eq = strchr(body, '=');
        const char *end = strrchr(body, ']');
        if (!eq || !end || eq <= body || end <= eq + 1) continue;
        char a[64], b[64];
        size_t la = (size_t)(eq - body), lb = (size_t)(end - eq - 1);
        if (la >= sizeof a || lb >= sizeof b) continue;
        memcpy(a, body, la); a[la] = 0;
        memcpy(b, eq + 1, lb); b[lb] = 0;
        if (cancel) {
            for (size_t k = 0; k < np; ++k) {
                if ((!strcmp(pa[k], a) && !strcmp(pb[k], b)) ||
                    (!strcmp(pa[k], b) && !strcmp(pb[k], a))) {
                    pa[k][0] = pb[k][0] = 0;
                }
            }
        } else if (np < 128) {
            snprintf(pa[np], sizeof pa[np], "%s", a);
            snprintf(pb[np], sizeof pb[np], "%s", b);
            np++;
        }
    }
    /* 清空并查集后重放有效合并：解合才能真的恢复两个概念 */
    if (ct->parent) memset(ct->parent, 0, ct->pcap * sizeof *ct->parent);
    for (size_t k = 0; k < np; ++k) {
        if (!pa[k][0]) continue;
        Token *ta = pool_find(p, pa[k]), *tb = pool_find(p, pb[k]);
        if (!ta || !tb) continue;
        ConceptId ra = concept_find_name(ct, ta->name);
        ConceptId rb = concept_find_name(ct, tb->name);
        if (!ra || !rb) continue;
        concept_union(ct, ra, rb);
    }
    /* 重新落根（按 token 的**原始行 id**，不能用已合并的 concept_id） */
    for (size_t i = 0; i < p->count; ++i) {
        Token *t = p->tokens[i];
        if (t && t->concept_row_id) t->concept_id = concept_root(ct, t->concept_row_id);
    }
}

/* 全表扫描：保证 id 分配按 token 顺序确定（存读后同名同 id，可复核） */
static inline void concept_scan_all(TokenPool *p) {
    if (!p) return;
    for (size_t i = 0; i < p->count; ++i)
        concept_assign(p->tokens[i]);
    concept_restore_merges(p);
}

/* §7.154 大图载入不再 eager 全表扫（5.65M 节点实测 ~4.8 s、概念表额外占数百 MB）。
 * 概念是纯派生、按 token 惰性分配；但合并持久化（`[概念:A=B]` 标记）必须先重放，
 * 所以这里先只扫标记：没有标记就跳过全表，有标记才退回完整扫描。 */
static inline long concept_scan_node_cap(void) {
    const char *e = getenv("AIP_LOAD_CONCEPT_SCAN_MAX_NODES");
    if (e && *e) {
        char *end = NULL;
        long v = strtol(e, &end, 10);
        if (end && end != e) return v;
    }
    return aip_policy_int("load_concept_scan_max_nodes", 200000);
}
static inline void concept_scan_all_if_needed(TokenPool *p) {
    if (!p) return;
    long cap = concept_scan_node_cap();
    if (cap > 0 && (long)p->count > cap) {
        int has_merges = 0;
        for (size_t i = 0; i < p->count; ++i) {
            Token *t = p->tokens[i];
            if (t && t->name && strncmp(t->name, "[概念:", 8) == 0) { has_merges = 1; break; }
        }
        if (!has_merges) return;
    }
    concept_scan_all(p);
}

/* §8.2 **名字查表的边界口**：概念层只在这里碰字符串。
 * 同义/词缀归一属于适配器（`adapter_syn=0` 可回退）；核内语义路径不调这个口子。
 * 返回归一后的 Token（不存在则 NULL），canon 缓冲写归一结果，changed 报是否改过。 */
static inline Token *concept_boundary_word(TokenPool *p, const char *name,
                                           char *canon, size_t cap, int *changed_out) {
    if (changed_out) *changed_out = 0;
    if (!p || !name || !name[0] || !canon || cap == 0) return NULL;
    int changed = 0;
    if (aip_policy_int("adapter_syn", 1))
        changed = aip_apply_syn(NULL, name, canon, cap);
    else
        snprintf(canon, cap, "%.*s", (int)(cap - 1), name);
    if (changed_out) *changed_out = changed;
    return pool_find(p, canon);
}

/* §8.17 c 线收尾：概念层不变量审计（只读、不修） */
static inline void concept_audit(TokenPool *p) {
    if (!p) return;
    concept_scan_all(p);
    ConceptTable *ct = concept_table(p);
    if (!ct) { printf("[概念审计] 表分配失败\n"); return; }
    size_t bad = 0, no_c = 0, no_l = 0, bad_root = 0, dup_lex = 0, bad_mark = 0;
    for (size_t i = 0; i < p->count; ++i) {
        Token *t = p->tokens[i];
        if (!t) continue;
        if (!t->concept_id) { no_c++; continue; }
        if (!t->lexeme_id) { no_l++; continue; }
        ConceptId r = concept_root(ct, t->concept_id);
        if (!r || r > ct->next_id) bad_root++;
        if (t->concept_row_id && concept_root(ct, t->concept_row_id) != t->concept_id) bad_root++;
        for (size_t j = 0; j < i; ++j) {
            Token *u = p->tokens[j];
            if (u && u->lexeme_id == t->lexeme_id) { dup_lex++; break; }
        }
    }
    for (size_t i = 0; i < p->count; ++i) {
        Token *t = p->tokens[i];
        if (!t || !t->name || strncmp(t->name, "[概念:", 8) != 0) continue;
        const char *body = t->name + 8;
        if (*body == '!') body++;
        const char *eq = strchr(body, '=');
        const char *end = strrchr(body, ']');
        if (!eq || !end || eq <= body || end <= eq + 1) { bad_mark++; continue; }
        char a[64], b[64];
        size_t la = (size_t)(eq - body), lb = (size_t)(end - eq - 1);
        if (la >= sizeof a || lb >= sizeof b) { bad_mark++; continue; }
        memcpy(a, body, la); a[la] = 0;
        memcpy(b, eq + 1, lb); b[lb] = 0;
        if (!pool_find(p, a) || !pool_find(p, b)) bad_mark++;
    }
    bad = no_c + no_l + bad_root + dup_lex + bad_mark;
    printf("[概念审计] token=%zu 概念=%u 行=%zu ｜ 无概念=%zu 无词形=%zu 根非法=%zu 词形重复=%zu 标记非法=%zu ⇒ **违规=%zu**\n",
           p->count, (unsigned)ct->next_id, ct->n, no_c, no_l, bad_root, dup_lex, bad_mark, bad);
}

/* 只读命令：::concept / ::concept stats / ::concept <词> */
static inline void concept_cmd(TokenPool *p, const char *arg) {
    if (!p) return;
    if (getenv("AIP_NOCONCEPT") && getenv("AIP_NOCONCEPT")[0]) {
        printf("[概念] 关（AIP_NOCONCEPT=1；语义路径本来就不读概念 id，答案不受影响）\n");
        return;
    }
    concept_scan_all(p);
    ConceptTable *ct = concept_table(p);
    if (!ct) { printf("[概念] 表分配失败\n"); return; }
    if (arg && strcmp(arg, "audit") == 0) { concept_audit(p); return; }
    if (!arg || !arg[0] || strcmp(arg, "stats") == 0) {
        size_t roots = 0;
        for (size_t i = 0; i < ct->n; ++i)
            if (ct->rows[i].id == concept_root(ct, ct->rows[i].id)) roots++;
        printf("[概念] 概念 %zu / 词形 %zu（union-find 合并；合并只进内存）\n", roots, p->count);
        printf("        id 只进内存、不写存档；语义/关系路径完全不变\n");
        return;
    }
    if (strncmp(arg, "merge ", 6) == 0) {
        char a[64] = {0}, b[64] = {0};
        if (sscanf(arg + 6, "%63s %63s", a, b) != 2) {
            printf("[概念] 用法：::concept merge <词> <词>\n");
            return;
        }
        Token *ta = pool_find(p, a), *tb = pool_find(p, b);
        if (!ta || !tb) { printf("[概念] merge 的两个词都要在图里\n"); return; }
        concept_assign(ta); concept_assign(tb);
        ConceptId ra = concept_root(ct, ta->concept_id);
        ConceptId rb = concept_root(ct, tb->concept_id);
        concept_union(ct, ra, rb);
        ConceptId root = concept_root(ct, ra);
        ta->concept_id = root; tb->concept_id = root;
        const char *off = getenv("AIP_NOCONCEPTPERSIST");
        if (!off || !off[0]) {
            char mk[160];
            snprintf(mk, sizeof mk, "[概念:%s=%s]", a, b);
            (void)pool_token_intern(p, mk);   /* 普通标记节点：随图存盘 */
        }
        printf("[概念] 合并 %s + %s ⇒ 概念 #%u（标记随图存盘；AIP_NOCONCEPTPERSIST=1 可关）\n",
               a, b, root);
        return;
    }
    if (strncmp(arg, "unmerge ", 8) == 0) {
        char a[64] = {0}, b[64] = {0};
        if (sscanf(arg + 8, "%63s %63s", a, b) != 2) {
            printf("[概念] 用法：::concept unmerge <词> <词>\n");
            return;
        }
        const char *off = getenv("AIP_NOCONCEPTPERSIST");
        if (!off || !off[0]) {
            char mk[160];
            snprintf(mk, sizeof mk, "[概念:!%s=%s]", a, b);
            (void)pool_token_intern(p, mk);
        }
        concept_scan_all(p);
        printf("[概念] 解合 %s + %s（写撤销标记；概念身份恢复）\n", a, b);
        return;
    }

    char canon[128];
    int changed = 0;
    Token *t = concept_boundary_word(p, arg, canon, sizeof canon, &changed);
    if (!t) { printf("[概念] 图里没有「%s」\n", arg); return; }
    concept_assign(t);
    if (changed && strcmp(arg, t->name) != 0)
        printf("[概念] %s ⇒ 概念 #%u · 词形 #%u（适配器归一到 %s）\n",
               arg, t->concept_id, t->lexeme_id, t->name);
    else
        printf("[概念] %s ⇒ 概念 #%u · 词形 #%u\n", t->name, t->concept_id, t->lexeme_id);
}

#endif /* CONCEPT_H */
