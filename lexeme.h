/* lexeme.h — v0.09d 第一刀：**词形（Lexeme）/形式（Form）显式记录**（只读派生）
 *
 * c 阶段把 `Token` 的概念/词形 id 分离出来了；d 阶段先给“词形”一个可查询的显式对象：
 *   · 每个 Token 一条 Lexeme（surface form + concept id + 来源 token）；
 *   · `::lexeme stats/<词>` 只读查看；`AIP_NOLEXEME=1` 消融；
 *   · 不写存档、不改 MODEL_VERSION；Utterance/Sense 与 realizes/denotes 边留给后续轮次。
 */
#ifndef LEXEME_H
#define LEXEME_H

#include "concept.h"

typedef uint32_t LexemeRowId;

typedef struct {
    Token    *tok;
    ConceptId concept;
    uint32_t  lexeme;     /* 词形 id（首版 = token id + 1，与 Token.lexeme_id 一致） */
} LexemeRow;

typedef struct LexemeTable {
    LexemeRow *rows;
    size_t     n;         /* 当前条数 */
    size_t     cap;       /* 按 token id 扩展 */
} LexemeTable;

static inline void lexeme_table_free(void *vp) {
    LexemeTable *lt = (LexemeTable *)vp;
    if (!lt) return;
    free(lt->rows);
    free(lt);
}

static inline LexemeTable *lexeme_table(TokenPool *p) {
    if (!p) return NULL;
    if (!p->lexemes) {
        LexemeTable *lt = (LexemeTable *)calloc(1, sizeof *lt);
        if (!lt) return NULL;
        p->lexemes = lt;
        p->free_lexemes = lexeme_table_free;
    }
    return (LexemeTable *)p->lexemes;
}

static inline LexemeRow *lexeme_ensure(Token *t) {
    if (!t || !t->owner || !t->name) return NULL;
    LexemeTable *lt = lexeme_table(t->owner);
    if (!lt) return NULL;
    size_t idx = (size_t)t->id;
    if (idx >= lt->cap) {
        size_t ncap = lt->cap ? lt->cap : 64;
        while (ncap <= idx) ncap *= 2;
        LexemeRow *nr = (LexemeRow *)realloc(lt->rows, ncap * sizeof *nr);
        if (!nr) return NULL;
        memset(nr + lt->cap, 0, (ncap - lt->cap) * sizeof *nr);
        lt->rows = nr;
        lt->cap = ncap;
    }
    LexemeRow *r = &lt->rows[idx];
    if (!r->tok) {
        r->tok = t;
        r->concept = concept_of_token(t);
        r->lexeme = t->id + 1;
        lt->n++;
    } else {
        r->concept = concept_of_token(t);   /* 合并/解合后概念可能变 */
    }
    return r;
}

static inline void lexeme_sync(TokenPool *p) {
    if (!p) return;
    for (size_t i = 0; i < p->count; ++i) lexeme_ensure(p->tokens[i]);
}

static inline int lexeme_enabled(void) {
    const char *off = getenv("AIP_NOLEXEME");
    return !(off && off[0]);
}

/* 只读命令：::lexeme / ::lexeme stats / ::lexeme <词> */
static inline void lexeme_cmd(TokenPool *p, const char *arg) {
    if (!p) return;
    if (!lexeme_enabled()) {
        printf("[词形] 关（AIP_NOLEXEME=1；语义路径本来就不读词形表）\n");
        return;
    }
    lexeme_sync(p);
    LexemeTable *lt = lexeme_table(p);
    if (!lt) { printf("[词形] 表分配失败\n"); return; }
    if (!arg || !arg[0] || strcmp(arg, "stats") == 0) {
        ConceptTable *ct = p->concepts ? (ConceptTable *)p->concepts : NULL;
        size_t concepts = 0;
        if (ct) {
            for (size_t i = 0; i < ct->n; ++i)
                if (ct->rows[i].id == concept_root(ct, ct->rows[i].id)) concepts++;
        }
        printf("[词形] Lexeme %zu / Form %zu / 概念 %zu（只读派生，不写存档）\n",
               lt->n, p->count, concepts);
        return;
    }
    char canon[128];
    int changed = 0;
    Token *t = concept_boundary_word(p, arg, canon, sizeof canon, &changed);
    if (!t) { printf("[词形] 图里没有「%s」\n", arg); return; }
    LexemeRow *r = lexeme_ensure(t);
    if (!r) { printf("[词形] 表分配失败\n"); return; }
    printf("[词形] %s ⇒ 词形 #%u · 形式=%s · 概念 #%u%s\n",
           arg, r->lexeme, t->name, r->concept,
           (changed && strcmp(arg, t->name)) ? "（适配器归一）" : "");
}

#endif /* LEXEME_H */
