/* sense.h — v0.09d 第二刀：**Sense 显式记录**（只读派生）
 *
 * 首版：一个概念一个默认 Sense（label = 概念名，id = 概念根 id）。
 * 多义/歧义拆分留给后续轮次；Utterance 与 realizes/denotes 边还没做。
 * 不写存档、不改 MODEL_VERSION；`AIP_NOSENSE=1` 消融。
 */
#ifndef SENSE_H
#define SENSE_H

#include "concept.h"

typedef struct {
    ConceptId concept;
    uint32_t  sense_id;
    char      label[64];
} SenseRow;

typedef struct SenseTable {
    SenseRow *rows;
    size_t    n, cap;
} SenseTable;

static inline void sense_table_free(void *vp) {
    SenseTable *st = (SenseTable *)vp;
    if (!st) return;
    free(st->rows);
    free(st);
}

static inline SenseTable *sense_table(TokenPool *p) {
    if (!p) return NULL;
    if (!p->senses) {
        SenseTable *st = (SenseTable *)calloc(1, sizeof *st);
        if (!st) return NULL;
        p->senses = st;
        p->free_senses = sense_table_free;
    }
    return (SenseTable *)p->senses;
}

static inline SenseRow *sense_ensure(TokenPool *p, ConceptId cid) {
    if (!p || !cid) return NULL;
    SenseTable *st = sense_table(p);
    if (!st) return NULL;
    ConceptTable *ct = p->concepts ? (ConceptTable *)p->concepts : NULL;
    ConceptId root = ct ? concept_root(ct, cid) : cid;
    for (size_t i = 0; i < st->n; ++i)
        if (st->rows[i].sense_id == root) return &st->rows[i];
    if (st->n == st->cap) {
        size_t ncap = st->cap ? st->cap * 2 : 64;
        SenseRow *nr = (SenseRow *)realloc(st->rows, ncap * sizeof *nr);
        if (!nr) return NULL;
        st->rows = nr;
        st->cap = ncap;
    }
    SenseRow *r = &st->rows[st->n++];
    r->concept = root;
    r->sense_id = root;
    const char *nm = ct ? concept_name(p, root) : NULL;
    snprintf(r->label, sizeof r->label, "%s", nm ? nm : "?");
    return r;
}

static inline void sense_sync(TokenPool *p) {
    if (!p) return;
    concept_scan_all(p);
    for (size_t i = 0; i < p->count; ++i) {
        Token *t = p->tokens[i];
        if (t && t->concept_id) sense_ensure(p, t->concept_id);
    }
}

/* §9.7 多义：`[义:alt:<wordhex>:<labelhex>]` 备选 Sense，用普通双向边与默认 Sense 相连。
 * `AIP_NOAMBIG=1` 消融。 */
static inline void sense_hex(const char *s, char *out, size_t cap) {
    static const char *H = "0123456789abcdef";
    size_t o = 0;
    for (const unsigned char *q = (const unsigned char *)s; *q && o + 2 < cap; ++q) {
        out[o++] = H[*q >> 4]; out[o++] = H[*q & 15];
    }
    out[o] = 0;
}

static inline int sense_no_ambig(void) {
    const char *off = getenv("AIP_NOAMBIG");
    return off && off[0];
}

static inline int sense_ambig_add(TokenPool *p, const char *word, const char *label) {
    if (!p || !word || !*word || !label || !*label || sense_no_ambig()) return 0;
    concept_scan_all(p);
    char canon[128];
    int ch = 0;
    Token *w = concept_boundary_word(p, word, canon, sizeof canon, &ch);
    if (!w) return 0;
    char wh[200], lh[200], nm[420];
    sense_hex(canon, wh, sizeof wh);
    sense_hex(label, lh, sizeof lh);
    snprintf(nm, sizeof nm, "[义:alt:%s:%s]", wh, lh);
    Token *alt = pool_token_intern(p, nm);
    if (!alt) return 0;
    alt->birth_tick = 0; alt->last_touch_tick = 0; alt->next_seq = 0;
    ConceptId cid = concept_of_token(w);
    char dn[40];
    snprintf(dn, sizeof dn, "[义:%u]", cid);
    Token *def = pool_token_intern(p, dn);
    if (!def) return 0;
    for (int dir = 0; dir < 2; ++dir) {
        Token *a = dir ? alt : def, *b = dir ? def : alt;
        int dup = 0;
        for (size_t i = 0; i < a->count; ++i) if (token_assocs_ro(a)[i].main == b) dup = 1;
        if (!dup && token_add_assoc_ex(a, b, NULL) == 0) {
            AssocEntry *e = &token_assocs(a)[a->count - 1];
            e->birth_tick = 0; e->last_touch_tick = 0; e->n_tset = 0; e->hits = 1;
        }
    }
    return 1;
}

static inline void sense_hex_decode(const char *hx, char *out, size_t cap) {
    size_t o = 0;
    while (hx && hx[0] && hx[1] && o + 1 < cap) {
        int hi = (hx[0] >= '0' && hx[0] <= '9') ? hx[0] - '0'
               : (hx[0] >= 'a' && hx[0] <= 'f') ? hx[0] - 'a' + 10 : -1;
        int lo = (hx[1] >= '0' && hx[1] <= '9') ? hx[1] - '0'
               : (hx[1] >= 'a' && hx[1] <= 'f') ? hx[1] - 'a' + 10 : -1;
        if (hi < 0 || lo < 0) break;
        out[o++] = (char)((hi << 4) | lo);
        hx += 2;
    }
    out[o] = 0;
}

static inline void sense_ambig_show(TokenPool *p, const char *canon) {
    if (!p || !canon || sense_no_ambig()) return;
    char wh[200];
    sense_hex(canon, wh, sizeof wh);
    char want[240];
    snprintf(want, sizeof want, "[义:alt:%s:", wh);
    size_t n = 0;
    printf("        ");
    for (size_t i = 0; i < p->count; ++i) {
        Token *t = p->tokens[i];
        if (!t || !t->name || strncmp(t->name, want, strlen(want)) != 0) continue;
        const char *lh = t->name + strlen(want);
        char label[80];
        sense_hex_decode(lh, label, sizeof label);
        printf("%s备选=%s", n ? " · " : "", label);
        n++;
    }
    if (n) printf("（歧义度=%zu）\n", n + 1);
    else printf("（歧义度=1）\n");
}

static inline int sense_enabled(void) {
    const char *off = getenv("AIP_NOSENSE");
    return !(off && off[0]);
}

static inline void sense_cmd(TokenPool *p, const char *arg) {
    if (!p) return;
    if (!sense_enabled()) {
        printf("[义项] 关（AIP_NOSENSE=1；语义路径本来就不读 sense）\n");
        return;
    }
    sense_sync(p);
    SenseTable *st = sense_table(p);
    if (!st) { printf("[义项] 表分配失败\n"); return; }
    if (strncmp(arg, "alt ", 4) == 0) {
        char a[64] = {0}, b[64] = {0};
        if (sscanf(arg + 4, "%63s %63s", a, b) != 2) {
            printf("[义项] 用法：::sense alt <词> <备选标签>\n");
            return;
        }
        if (!sense_ambig_add(p, a, b)) {
            printf("[义项] 备选没加上（词不在图里，或 AIP_NOAMBIG=1）\n");
            return;
        }
        printf("[义项] %s 添备选 Sense「%s」\n", a, b);
        return;
    }
    if (!arg || !arg[0] || strcmp(arg, "stats") == 0) {
        printf("[义项] Sense %zu（首版一概念一 sense；多义拆分留给后续）\n", st->n);
        return;
    }
    char canon[128];
    int changed = 0;
    Token *t = concept_boundary_word(p, arg, canon, sizeof canon, &changed);
    if (!t) { printf("[义项] 图里没有「%s」\n", arg); return; }
    ConceptId cid = concept_of_token(t);
    SenseRow *r = sense_ensure(p, cid);
    if (!r) { printf("[义项] 表分配失败\n"); return; }
    printf("[义项] %s ⇒ Sense #%u · 概念 #%u · 标签=%s\n",
           arg, r->sense_id, r->concept, r->label);
    sense_ambig_show(p, t->name);
}

#endif /* SENSE_H */
