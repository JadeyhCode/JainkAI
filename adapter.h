/* adapter.h — 语言适配器侧（§7.113 P4：把 [syn]/[affix] 从核里挪出来）
 *
 * 核只接 IR/规范词项；同义词/词缀这类**语言变体归一**属于适配器。
 * 本文件是**单二进制内的默认适配器实现**（数据仍来自 patterns.txt），
 * 表与替换逻辑都在这里；agent.h 只调用 aip_apply_syn()。
 * 回退：policy `adapter_syn=0` 时调用方跳过替换（逐字对照）。
 */
#ifndef ADAPTER_H
#define ADAPTER_H

#include "ai.h"

/* §7.153 P4 语言层边界：**共现统计**（token_observe_pair / 预测弱化 / 惊讶计数）
 * 从核挪到适配器。核只调 `adapter_observe_pair`；语义读边（rel_direct/rel_solve）
 * 只认关系位，共现边（无关系位）永远不进语义推理。
 * 消融：`AIP_NOCOOC=1` 时不写共现（语义答案应逐字不变）。
 * 回退：删掉 env 即恢复。 */
static inline void adapter_observe_pair(AI *ai, Token *prev, Token *actual) {
    if (!ai || !prev || !actual) return;
    const char *off = getenv("AIP_NOCOOC");
    if (off && off[0]) return;
    Token *pred = ai_predict_readonly(ai, prev);
    if (!pred || pred == actual) {
        token_observe_pair(prev, actual);
    } else {
        token_observe_pair(prev, actual);
        ai_weaken_edge(prev, pred);
        ai->n_surprises++;
    }
}

/* 感知写入账（只记“看过这对”，不写关系位）：与共现同属语言层，NOCOOC 一并关 */
static inline void adapter_observe_perception(AI *ai, Token *a, Token *b) {
    if (!ai || !a || !b || a == b) return;
    const char *off = getenv("AIP_NOCOOC");
    if (off && off[0]) return;
    (void)ai_write_assoc(ai, a, b, AI_WSRC_PERCEIVE);
}

/* 语言层的窗口观察（调用方给 token 序列；只连相邻对） */
static inline void adapter_observe_tokens(AI *ai, Token *const *toks, size_t n) {
    if (!ai || !toks || n < 2) return;
    for (size_t i = 0; i + 1 < n; ++i)
        adapter_observe_pair(ai, toks[i], toks[i + 1]);
}

#define AIP_SYN_MAX 160
#define AIP_AFFIX_MAX 16
static char g_syn_from[AIP_SYN_MAX][48], g_syn_to[AIP_SYN_MAX][48];
static size_t g_syn_n;
static char g_aff[AIP_AFFIX_MAX][16];
static char g_aff_kind[AIP_AFFIX_MAX];      /* 'p' = 前缀，'s' = 后缀 */
static size_t g_aff_n;

static inline int adapter_syn_add(const char *from, const char *to) {
    if (!from || !to || !*from || !*to || g_syn_n >= AIP_SYN_MAX) return 0;
    if (strlen(from) >= sizeof g_syn_from[0] || strlen(to) >= sizeof g_syn_to[0]) return 0;
    snprintf(g_syn_from[g_syn_n], sizeof g_syn_from[0], "%s", from);
    snprintf(g_syn_to[g_syn_n], sizeof g_syn_to[0], "%s", to);
    g_syn_n++;
    return 1;
}

static inline int adapter_affix_add(const char *text, char kind) {
    if (!text || !*text || g_aff_n >= AIP_AFFIX_MAX) return 0;
    if (strlen(text) >= sizeof g_aff[0]) return 0;
    snprintf(g_aff[g_aff_n], sizeof g_aff[0], "%s", text);
    g_aff_kind[g_aff_n] = kind;
    g_aff_n++;
    return 1;
}

static inline size_t adapter_u8len(const char *s) {
    unsigned char c = (unsigned char)s[0];
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

/* 同义词/词缀替换（逐位置最长匹配）：返回 1=改过，0=没改。 */
static inline int aip_apply_syn(AI *ai, const char *in, char *out, size_t cap) {
    if (!in || !out || !cap || (!g_syn_n && !g_aff_n)) return 0;
    size_t o = 0;
    int changed = 0;
    const char *p = in;
    size_t in_len = strlen(in);
    while (*p) {
        size_t p_off = (size_t)(p - in);
        /* §6.307 词缀：先试前缀（剥掉后基词要在池里），再试后缀 */
        if (ai) {
            int hit_affix = 0;
            for (size_t i = 0; i < g_aff_n && !hit_affix; ++i) {
                size_t al = strlen(g_aff[i]);
                if (g_aff_kind[i] == 'p') {
                    if (p_off + al > in_len) continue;
                    if (strncmp(p, g_aff[i], al) != 0) continue;
                    const char *base = p + al;
                    size_t rem = in_len - p_off - al;
                    size_t bl = 0;
                    for (int k = 0; k < 3 && bl < rem; ++k) {   /* 基词 1~4 个汉字 */
                        bl += adapter_u8len(base + bl);
                        if (bl > rem) bl = rem;
                        /* §6.307 **前缀不给单字基词**：否则 `小明`/`小红`/`小刚`
                         * 会被剥成 明/红/刚（interact/belief 当场红）。
                         * §6.310 **后缀可以**：`猫们` ⇒ `猫`，而 `我们/他们` 是词池里的词、
                         * 会被下面的"整词在池就不动"挡住。 */
                        if (g_aff_kind[i] == 'p' && bl < 6) continue;
                        char tmp[32], whole[40];
                        if (bl >= sizeof tmp) break;
                        memcpy(tmp, base, bl); tmp[bl] = 0;
                        if (al + bl < sizeof whole) {          /* 整个变体本身就是词 ⇒ 不动 */
                            memcpy(whole, p, al); memcpy(whole + al, base, bl);
                            whole[al + bl] = 0;
                            if (pool_find(ai->pool, whole)) continue;
                        }
                        if (pool_find(ai->pool, tmp)) {
                            size_t tl = bl;
                            if (o + tl + 1 >= cap) return changed;
                            memcpy(out + o, base, tl); o += tl; p = base + tl;
                            changed = 1; hit_affix = 1; break;
                        }
                    }
                } else if (g_aff_kind[i] == 's') {
                    size_t bl = 0;
                    for (int k = 0; k < 3 && p_off + bl < in_len; ++k) {
                        bl += adapter_u8len(p + bl);
                        if (p_off + bl > in_len) bl = in_len - p_off;
                        char tmp[32];
                        if (bl >= sizeof tmp) break;
                        memcpy(tmp, p, bl); tmp[bl] = 0;
                        if (p_off + bl + al > in_len) continue;
                        if (strncmp(p + bl, g_aff[i], al) != 0) continue;
                        if (!pool_find(ai->pool, tmp)) continue;
                        /* §6.310 **人称代词 + 们 不剥**：`他们` 剥成 `他` 会把"复数立场"
                         * 数错（interact 53/54 当场红）。`猫们` 照剥。 */
                        if (g_aff_kind[i] == 's' && !strcmp(g_aff[i], "们")) {
                            static const char *pron1[] = {"他", "她", "它", "我", "你", "咱", NULL};
                            int is_pron = 0;
                            for (size_t z = 0; pron1[z]; ++z) if (!strcmp(tmp, pron1[z])) is_pron = 1;
                            if (is_pron) continue;
                        }
                        size_t tl = bl;
                        if (o + tl + 1 >= cap) return changed;
                        memcpy(out + o, p, tl); o += tl; p += bl + al;
                        changed = 1; hit_affix = 1; break;
                    }
                }
            }
            if (hit_affix) continue;
        }
        size_t best = 0, bi = 0;
        for (size_t i = 0; i < g_syn_n; ++i) {
            size_t l = strlen(g_syn_from[i]);
            if (p_off + l > in_len) continue;
            if (l > best && strncmp(p, g_syn_from[i], l) == 0) { best = l; bi = i; }
        }
        if (best) {
            size_t tl = strlen(g_syn_to[bi]);
            if (o + tl + 1 >= cap) return changed;
            memcpy(out + o, g_syn_to[bi], tl);
            o += tl;
            p += best;
            changed = 1;
        } else {
            if (o + 2 >= cap) return changed;
            out[o++] = *p++;
        }
    }
    out[o] = 0;
    return changed;
}

/* §8.4 关系名的适配器归一（rel.h 的钩子）：只改边界查名，不改核内 RelId 推理 */
static inline int adapter_rel_name_normalize(AI *ai, const char *in, char *out, size_t cap) {
    if (!aip_policy_int("adapter_syn", 1)) return 0;
    return aip_apply_syn(ai, in, out, cap);
}

/* §7.114 英语适配器钩子：核只在输出口调 `adapter_answer_en`；
 * 具体实现（english.h 的 english_confirm）在 main 启动时注册；`adapter_en=0` 可回退。 */
typedef int (*AdapterAnswerEnFn)(AI *ai, const char *q, char *out, size_t cap);
static AdapterAnswerEnFn g_adapter_answer_en;
static inline void adapter_set_english(AdapterAnswerEnFn fn) { g_adapter_answer_en = fn; }
static inline int adapter_answer_en(AI *ai, const char *q, char *out, size_t cap) {
    if (!aip_policy_int("adapter_en", 1) || !g_adapter_answer_en) return 0;
    return g_adapter_answer_en(ai, q, out, cap);
}

/* §7.115 英语算术应用题适配器钩子：模板只在 english.h，核只调这个钩子。
 * 返回约定同 english_wordmath：0=不是这类题，1=已答，2=明确拒绝（超出模板）。 */
typedef int (*AdapterWordMathFn)(AI *ai, const char *q, char *out, size_t cap);
static AdapterWordMathFn g_adapter_wordmath;
static inline void adapter_set_wordmath(AdapterWordMathFn fn) { g_adapter_wordmath = fn; }
static inline int adapter_answer_en_math(AI *ai, const char *q, char *out, size_t cap) {
    if (!aip_policy_int("adapter_en_math", 1) || !g_adapter_wordmath) return 0;
    return g_adapter_wordmath(ai, q, out, cap);
}


/* v0.10 迁移：语言→关系的唯一入口（实现暂借 rel.h，下一步搬实现）。
 * 核只应调用这个包装，不直接碰 rel_parse。 */
static inline int adapter_rel_parse(AI *ai, char *const *words, size_t n,
                                    char *jbuf, size_t jcap,
                                    const char **aw, RelId *rid, int *neg,
                                    const char **bw, int *is_q,
                                    const char **rw, int allow_new) {
    return rel_parse(ai, words, n, jbuf, jcap, aw, rid, neg, bw, is_q, rw, allow_new);
}


/* v0.10 迁移：从 relations.schema 加载关系名/否定形式/边规则。
 * 旧 AI_RELS 保留为 fallback；本函数只写 rel.h 的运行时表。 */
static inline int adapter_load_rel_schema(const char *path) {
    const char *off = getenv("AIP_NORELSCHEMA");
    if (off && *off) return 0;
    FILE *f = fopen(path ? path : "relations.schema", "r");
    if (!f) return 0;
    char line[512]; int n = 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line; while (*p == ' ' || *p == '\t') p++;
        if (!*p || *p == '#' || *p == '\n') continue;
        char name[32], neg[32]; unsigned id, trans, inherit, sym, inv, excl, prereq;
        int got = sscanf(p, "%31[^|]|%31[^|]|%u|%u|%u|%u|%u|%u|%u",
                         name, neg, &id, &trans, &inherit, &sym, &inv, &excl, &prereq);
        if (got < 9) continue;
        if (rel_schema_add(name, neg, (RelId)id, (int)trans, (int)inherit,
                           (int)sym, (RelId)inv, (int)excl, (int)prereq)) n++;
    }
    fclose(f);
    return n;
}


/* v0.10 迁移：分词也收口到适配器（实现暂借 ai_tokenize，下一步搬实现）。 */
static inline char **adapter_tokenize(AI *ai, const char *text, size_t *n) {
    return ai_tokenize(ai, text, n);
}


/* v0.10：语言解析的完整实现（分词 + 关系解析）在适配器侧；
 * 核只收 AdapterRelParse 字段。 */
typedef struct {
    char a[64], rel[40], b[64];
    unsigned rid;
    int neg, is_q;
} AdapterRelParse;

static inline int adapter_parse_relation(AI *ai, const char *text, AdapterRelParse *out) {
    if (!ai || !text || !out) return 0;
    memset(out, 0, sizeof *out);
    size_t n = 0;
    char **words = adapter_tokenize(ai, text, &n);
    if (!words || n < 3) { if (words) ai_free_words(words, n); return 0; }
    char jbuf[512];
    const char *aw = NULL, *bw = NULL, *rw = NULL;
    RelId rid = 0;
    int neg = 0, isq = 0;
    int ok = adapter_rel_parse(ai, words, n, jbuf, sizeof jbuf,
                               &aw, &rid, &neg, &bw, &isq, &rw, 0);
    if (ok && aw && bw && rid) {
        snprintf(out->a, sizeof out->a, "%s", aw);
        snprintf(out->b, sizeof out->b, "%s", bw);
    }
    ai_free_words(words, n);
    if (!ok || !aw || !bw || !rid) return 0;
    const char *rn = rel_name_of(ai, rid);
    snprintf(out->rel, sizeof out->rel, "%s", rn ? rn : "?");
    out->rid = (unsigned)rid;
    out->neg = neg; out->is_q = isq;
    return 1;
}


/* v0.10：把 adapter 的关系解析实现注册给 gadapt（核的唯一下游接口）。 */
static inline int adapter_parse_relation_gadapt(void *ai, const char *text, void *out) {
    return adapter_parse_relation((AI *)ai, text, (AdapterRelParse *)out);
}
static inline void adapter_install_gadapt(void) {
    gadapt_set_rel_parser(adapter_parse_relation_gadapt);
}

#endif /* ADAPTER_H */
