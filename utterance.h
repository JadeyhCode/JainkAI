/* utterance.h — v0.09d 第三刀：**Utterance 显式节点**（只读派生 + 普通标记节点）
 *
 * 每条用户输入/直答生成一个普通标记 Token `[话:U<id>:<hex>]` / `[话:A<id>:<hex>]`：
 * 文本用 UTF-8 字节十六进制编码，保证存读不丢内容、不引入转义歧义。
 * 表是派生的（装载时扫标记重建）；不写档、不改 MODEL_VERSION；`AIP_NOUTTER=1` 消融。
 * 注意：首版只接用户输入与 IR 直答；普通文本流水线的回复后续再挂同一节点。
 */
#ifndef UTTERANCE_H
#define UTTERANCE_H

#include "token.h"
#include "concept.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint32_t id;
    uint8_t  speaker;      /* 0 = 用户，1 = AI */
    char     text[512];
    Token   *node;
} UtteranceRow;

typedef struct UtteranceTable {
    UtteranceRow *rows;
    size_t        n, cap;
} UtteranceTable;

static inline void utter_table_free(void *vp) {
    UtteranceTable *ut = (UtteranceTable *)vp;
    if (!ut) return;
    free(ut->rows);
    free(ut);
}

static inline UtteranceTable *utter_table(TokenPool *p) {
    if (!p) return NULL;
    if (!p->utters) {
        UtteranceTable *ut = (UtteranceTable *)calloc(1, sizeof *ut);
        if (!ut) return NULL;
        p->utters = ut;
        p->free_utters = utter_table_free;
    }
    return (UtteranceTable *)p->utters;
}

static inline int utter_enabled(void) {
    const char *off = getenv("AIP_NOUTTER");
    return !(off && off[0]);
}

/* §9.6 quotes/means：引号里的形式是“提到”而不是“使用”。 */
static inline void hex_enc(const char *text, char *out, size_t cap) {
    static const char *H = "0123456789abcdef";
    size_t o = 0;
    for (const unsigned char *q = (const unsigned char *)text; *q && o + 2 < cap; ++q) {
        out[o++] = H[*q >> 4]; out[o++] = H[*q & 15];
    }
    out[o] = 0;
}

static inline void utter_quotes(AI *ai, Token *node, const char *text) {
    if (!ai || !ai->pool || !node || !text) return;
    const char *off = getenv("AIP_NOQUOTES");
    if (off && off[0]) return;
    const char *pairs[2][2] = { { "「", "」" }, { "“", "”" } };
    for (size_t k = 0; k < 2; ++k) {
        const char *q = text;
        while ((q = strstr(q, pairs[k][0])) != NULL) {
            q += strlen(pairs[k][0]);
            const char *e = strstr(q, pairs[k][1]);
            if (!e) break;
            char body[80];
            size_t bl = (size_t)(e - q);
            if (bl >= sizeof body) bl = sizeof body - 1;
            memcpy(body, q, bl); body[bl] = 0;
            char hx[200];
            hex_enc(body, hx, sizeof hx);
            char nm[220];
            snprintf(nm, sizeof nm, "[引:%s]", hx);
            Token *qn = pool_token_intern(ai->pool, nm);
            if (qn) {
                qn->birth_tick = 0; qn->last_touch_tick = 0; qn->next_seq = 0;
                int dup = 0;
                for (size_t j = 0; j < node->count; ++j)
                    if (token_assocs_ro(node)[j].main == qn) dup = 1;
                if (!dup && token_add_assoc_ex(node, qn, NULL) == 0) {
                    AssocEntry *e = &token_assocs(node)[node->count - 1];
                    e->birth_tick = 0; e->last_touch_tick = 0; e->n_tset = 0; e->hits = 1;
                }
                /* means：引用的形式对应哪个 Sense（查不到就不造） */
                char canon[128];
                if (aip_policy_int("adapter_syn", 1)) {
                    if (!aip_apply_syn(NULL, body, canon, sizeof canon))
                        snprintf(canon, sizeof canon, "%s", body);
                } else snprintf(canon, sizeof canon, "%s", body);
                Token *w = pool_find(ai->pool, canon);
                if (w) {
                    ConceptId cid = concept_of_token(w);
                    if (cid) {
                        char snm[40];
                        snprintf(snm, sizeof snm, "[义:%u]", cid);
                        Token *sm = pool_token_intern(ai->pool, snm);
                        if (sm) {
                            if (sm->birth_tick) { sm->birth_tick = 0; sm->last_touch_tick = 0; }
                            int mdup = 0;
                            for (size_t j = 0; j < qn->count; ++j)
                                if (token_assocs_ro(qn)[j].main == sm) mdup = 1;
                            if (!mdup && token_add_assoc_ex(qn, sm, NULL) == 0) {
                                AssocEntry *e = &token_assocs(qn)[qn->count - 1];
                                e->birth_tick = 0; e->last_touch_tick = 0; e->n_tset = 0; e->hits = 1;
                            }
                        }
                    }
                }
            }
            q = e + strlen(pairs[k][1]);
        }
    }
}

/* §9.5 denotes：话语 → 义项（普通边到 `[义:<cid>]` 标记；与 realizes 的词形边分开） */
static inline void utter_denote(AI *ai, Token *node, Token *word) {
    if (!ai || !ai->pool || !node || !word) return;
    const char *off = getenv("AIP_NODENOTES");
    if (off && off[0]) return;
    ConceptId cid = concept_of_token(word);
    if (!cid) return;
    char nm[40];
    snprintf(nm, sizeof nm, "[义:%u]", cid);
    Token *sm = pool_token_intern(ai->pool, nm);
    if (!sm || sm == node) return;
    for (size_t j = 0; j < node->count; ++j)
        if (token_assocs_ro(node)[j].main == sm) return;
    if (token_add_assoc_ex(node, sm, NULL) == 0) {
        AssocEntry *e = &token_assocs(node)[node->count - 1];
        e->role = ASSOC_ROLE_NONE;
        e->hits = 1;
        e->birth_tick = 0; e->last_touch_tick = 0; e->n_tset = 0;
    }
}

static inline UtteranceRow *utter_add_row(TokenPool *p, uint32_t id, uint8_t speaker,
                                          const char *text, Token *node) {
    UtteranceTable *ut = utter_table(p);
    if (!ut) return NULL;
    for (size_t i = 0; i < ut->n; ++i)
        if (ut->rows[i].id == id) return &ut->rows[i];
    if (ut->n == ut->cap) {
        size_t ncap = ut->cap ? ut->cap * 2 : 64;
        UtteranceRow *nr = (UtteranceRow *)realloc(ut->rows, ncap * sizeof *nr);
        if (!nr) return NULL;
        ut->rows = nr;
        ut->cap = ncap;
    }
    UtteranceRow *r = &ut->rows[ut->n++];
    r->id = id;
    r->speaker = speaker;
    snprintf(r->text, sizeof r->text, "%s", text ? text : "");
    r->node = node;
    return r;
}

static inline uint32_t utter_record(AI *ai, uint8_t speaker, const char *text) {
    if (!ai || !ai->pool || !text || !text[0] || !utter_enabled()) return 0;
    /* 首版只给中文建话语节点：纯 ASCII 输入（英语套件/代码）先不落标记，
     * 否则分词会把英文词灌进中文图池，改变英文适配器套件的读数。 */
    {
        int ascii = 1;
        for (const unsigned char *q = (const unsigned char *)text; *q; ++q)
            if (*q >= 128) { ascii = 0; break; }
        if (ascii) return 0;
    }
    TokenPool *p = ai->pool;
    /* §9.5 先固定概念 id 顺序：训练态/装载态 denotes 才一致。
     * §7.154 大图（超过 load_concept_scan_max_nodes）跳过 eager 全扫，改按词惰性分配；
     * 这样大模型对话不会为每句话付一次全表扫描。 */
    concept_scan_all_if_needed(p);
    UtteranceTable *ut = utter_table(p);
    if (!ut) return 0;
    uint32_t id = 1;
    for (size_t i = 0; i < ut->n; ++i) if (ut->rows[i].id >= id) id = ut->rows[i].id + 1;
    /* UTF-8 字节转 hex；限长，避免标记名无限长 */
    char hex[384];
    size_t h = 0;
    for (const unsigned char *q = (const unsigned char *)text; *q && h + 2 < sizeof hex; ++q) {
        static const char *H = "0123456789abcdef";
        hex[h++] = H[*q >> 4];
        hex[h++] = H[*q & 15];
    }
    hex[h] = 0;
    char nm[420];
    snprintf(nm, sizeof nm, "[话:%c%u:%s]", speaker ? 'A' : 'U', id, hex);
    Token *node = pool_token_intern(p, nm);
    if (node) {
        /* §9.5 确定性：标记 token 的 tick/seq 归零，避免“训练态 vs 装载态”
         * 因挂载时刻不同而存出不同字节（model_roundtrip 抓过） */
        node->birth_tick = 0; node->last_touch_tick = 0; node->next_seq = 0;
    }
    utter_quotes(ai, node, text);
    utter_add_row(p, id, speaker, text, node);
    /* §9.4 realizes：话语 → 词形（普通边，无关系位；语义推理不会读） */
    const char *no = getenv("AIP_NOREALIZES");
    if (!no || !no[0]) {
        size_t nw = 0;
        char **ws = ai_tokenize(ai, text, &nw);
        if (ws) {
            for (size_t i = 0; i < nw; ++i) {
                if (!ws[i] || !ws[i][0]) continue;
                Token *w = pool_token_intern(p, ws[i]);
                if (!w || w == node) continue;
                int dup = 0;
                for (size_t j = 0; j < node->count; ++j) {
                    const AssocEntry *e = &token_assocs_ro(node)[j];
                    if (e->main == w && e->rel == 0 && !e->nrel) { dup = 1; break; }
                }
                if (dup) continue;
                if (token_add_assoc_ex(node, w, NULL) == 0) {
                    AssocEntry *e = &token_assocs(node)[node->count - 1];
                    e->role = speaker ? ASSOC_ROLE_REPLY : ASSOC_ROLE_INPUT;
                    e->hits = 1;
                    e->birth_tick = 0; e->last_touch_tick = 0; e->n_tset = 0;
                    utter_denote(ai, node, w);
                }
            }
            ai_free_words(ws, nw);
        }
    }
    return id;
}

static inline void utter_restore(TokenPool *p) {
    if (!p) return;
    for (size_t i = 0; i < p->count; ++i) {
        Token *t = p->tokens[i];
        if (!t || !t->name || strncmp(t->name, "[话:", 5) != 0) continue;
        const char *q = t->name + 5;
        uint8_t sp = (*q == 'A') ? 1 : 0;
        if (*q != 'U' && *q != 'A') continue;
        q++;
        char *end = NULL;
        unsigned long id = strtoul(q, &end, 10);
        if (!end || *end != ':' || !id) continue;
        q = end + 1;
        char txt[512];
        size_t o = 0;
        while (q[0] && q[1] && q[0] != ']' && o + 1 < sizeof txt) {
            int hi = (q[0] >= '0' && q[0] <= '9') ? q[0] - '0'
                   : (q[0] >= 'a' && q[0] <= 'f') ? q[0] - 'a' + 10 : -1;
            int lo = (q[1] >= '0' && q[1] <= '9') ? q[1] - '0'
                   : (q[1] >= 'a' && q[1] <= 'f') ? q[1] - 'a' + 10 : -1;
            if (hi < 0 || lo < 0) break;
            txt[o++] = (char)((hi << 4) | lo);
            q += 2;
        }
        txt[o] = 0;
        utter_add_row(p, (uint32_t)id, sp, txt, t);
    }
}

static inline void utter_cmd(TokenPool *p, const char *arg) {
    if (!p) return;
    if (!utter_enabled()) { printf("[话] 关（AIP_NOUTTER=1）\n"); return; }
    utter_restore(p);
    UtteranceTable *ut = utter_table(p);
    if (!ut) { printf("[话] 表分配失败\n"); return; }
    if (!arg || !arg[0] || strcmp(arg, "stats") == 0) {
        size_t u = 0, a = 0;
        for (size_t i = 0; i < ut->n; ++i) { if (ut->rows[i].speaker) a++; else u++; }
        printf("[话] Utterance %zu（用户 %zu / AI %zu；标记随图存盘）\n", ut->n, u, a);
        return;
    }
    unsigned long id = strtoul(arg, NULL, 10);
    for (size_t i = 0; i < ut->n; ++i) {
        if (ut->rows[i].id != id) continue;
        printf("[话] #%u %s：%s\n", ut->rows[i].id, ut->rows[i].speaker ? "AI" : "用户",
               ut->rows[i].text);
        if (ut->rows[i].node) {
            printf("        realizes：");
            int any = 0;
            for (size_t j = 0; j < ut->rows[i].node->count; ++j) {
                const AssocEntry *e = &token_assocs_ro(ut->rows[i].node)[j];
                if (!e->main || e->rel || e->nrel) continue;
                if (e->role != ASSOC_ROLE_INPUT && e->role != ASSOC_ROLE_REPLY) continue;
                printf("%s%s", any ? " " : "", e->main->name ? e->main->name : "?");
                any = 1;
            }
            if (!any) printf("-");
            printf("\n");
            printf("        denotes：");
            int dany = 0;
            for (size_t j = 0; j < ut->rows[i].node->count; ++j) {
                const AssocEntry *e = &token_assocs_ro(ut->rows[i].node)[j];
                if (!e->main || !e->main->name || strncmp(e->main->name, "[义:", 5) != 0) continue;
                printf("%s%s", dany ? " " : "", e->main->name);
                dany = 1;
            }
            if (!dany) printf("-");
            printf("\n");
            printf("        quotes：");
            int qany = 0;
            for (size_t j = 0; j < ut->rows[i].node->count; ++j) {
                const AssocEntry *e = &token_assocs_ro(ut->rows[i].node)[j];
                if (!e->main || !e->main->name || strncmp(e->main->name, "[引:", 5) != 0) continue;
                const char *hx = e->main->name + 5;
                char body[80]; size_t bo = 0;
                while (hx[0] && hx[1] && hx[0] != ']' && bo + 1 < sizeof body) {
                    int hi = (hx[0] >= '0' && hx[0] <= '9') ? hx[0] - '0'
                           : (hx[0] >= 'a' && hx[0] <= 'f') ? hx[0] - 'a' + 10 : -1;
                    int lo = (hx[1] >= '0' && hx[1] <= '9') ? hx[1] - '0'
                           : (hx[1] >= 'a' && hx[1] <= 'f') ? hx[1] - 'a' + 10 : -1;
                    if (hi < 0 || lo < 0) break;
                    body[bo++] = (char)((hi << 4) | lo); hx += 2;
                }
                body[bo] = 0;
                printf("%s%s", qany ? " " : "", body);
                qany = 1;
            }
            if (!qany) printf("-");
            printf("\n");
            printf("        means：");
            int many = 0;
            for (size_t j = 0; j < ut->rows[i].node->count; ++j) {
                const AssocEntry *e = &token_assocs_ro(ut->rows[i].node)[j];
                if (!e->main || !e->main->name || strncmp(e->main->name, "[引:", 5) != 0) continue;
                for (size_t k = 0; k < e->main->count; ++k) {
                    const AssocEntry *m = &token_assocs_ro(e->main)[k];
                    if (!m->main || !m->main->name || strncmp(m->main->name, "[义:", 5) != 0) continue;
                    printf("%s%s", many ? " " : "", m->main->name);
                    many = 1;
                }
            }
            if (!many) printf("-");
            printf("\n");
        }
        return;
    }
    printf("[话] 没有 #%lu\n", id);
}

#endif /* UTTERANCE_H */
