/* charform.h — v0.09e 第一刀：**字符 Form 只读地基**
 *
 * 每个词形记录它的 UTF-8 字符序列（不是字节切片，也不是新词表）：
 *   · 字符序列必须能从 Lexeme/form 逐字还原；
 *   · 只读派生，不写存档、不改 MODEL_VERSION；`AIP_NOFORM=1` 消融；
 *   · 字节图 / MDL 合并 / merge 日志回放留给 e 后续轮次。
 */
#ifndef CHARFORM_H
#define CHARFORM_H

#include "lexeme.h"
#include <time.h>

typedef struct {
    Token   *tok;
    uint16_t n_ch;
    uint32_t ch[64];     /* 每个字符的码点（首版直接解 UTF-8） */
    uint32_t n_byte;
} CharFormRow;

typedef struct CharFormTable {
    CharFormRow *rows;
    size_t       cap;    /* 按 token id 扩展 */
    size_t       n;
} CharFormTable;

static inline void form_table_free(void *vp) {
    CharFormTable *ft = (CharFormTable *)vp;
    if (!ft) return;
    free(ft->rows);
    free(ft);
}

static inline CharFormTable *form_table(TokenPool *p) {
    if (!p) return NULL;
    if (!p->forms) {
        CharFormTable *ft = (CharFormTable *)calloc(1, sizeof *ft);
        if (!ft) return NULL;
        p->forms = ft;
        p->free_forms = form_table_free;
    }
    return (CharFormTable *)p->forms;
}

static inline CharFormRow *form_ensure(Token *t) {
    if (!t || !t->owner || !t->name) return NULL;
    CharFormTable *ft = form_table(t->owner);
    if (!ft) return NULL;
    size_t idx = (size_t)t->id;
    if (idx >= ft->cap) {
        size_t ncap = ft->cap ? ft->cap : 64;
        while (ncap <= idx) ncap *= 2;
        CharFormRow *nr = (CharFormRow *)realloc(ft->rows, ncap * sizeof *nr);
        if (!nr) return NULL;
        memset(nr + ft->cap, 0, (ncap - ft->cap) * sizeof *nr);
        ft->rows = nr;
        ft->cap = ncap;
    }
    CharFormRow *r = &ft->rows[idx];
    if (r->tok) return r;
    r->tok = t;
    const unsigned char *s = (const unsigned char *)t->name;
    size_t slen = strlen(t->name);
    size_t si = 0;
    size_t bi = 0;
    while (si < slen && r->n_ch < 64) {
        uint32_t cp = 0; int len = 1;
        if (*s < 0x80) { cp = *s; len = 1; }
        else if ((*s & 0xE0) == 0xC0) { cp = *s & 0x1F; len = 2; }
        else if ((*s & 0xF0) == 0xE0) { cp = *s & 0x0F; len = 3; }
        else if ((*s & 0xF8) == 0xF0) { cp = *s & 0x07; len = 4; }
        else { cp = *s; len = 1; }
        /* 截断的 UTF-8 不能越过字符串结尾（ASan 在非法字节输入上抓到过越界读） */
        if (si + (size_t)len > slen) len = (int)(slen - si);
        for (int k = 1; k < len; ++k) cp = (cp << 6) | (s[k] & 0x3F);
        r->ch[r->n_ch++] = cp;
        s += len; bi += (size_t)len;
        si += (size_t)len;
    }
    r->n_byte = (uint32_t)bi;
    ft->n++;
    return r;
}

static inline void form_sync(TokenPool *p) {
    if (!p) return;
    for (size_t i = 0; i < p->count; ++i) form_ensure(p->tokens[i]);
}

static inline int form_enabled(void) {
    const char *off = getenv("AIP_NOFORM");
    return !(off && off[0]);
}

/* §10.4 折叠视图：把已 `[合:hh]` 的相邻字节对折成一个单元打印；不改 Token/存档。
 * `AIP_NOMERGE=1` 时退回原字节序列。 */
static inline void form_fold_show(TokenPool *p, Token *t) {
    if (!p || !t || !t->name) return;
    const char *off = getenv("AIP_NOMERGE");
    if (off && off[0]) { printf("        折叠：关（AIP_NOMERGE=1，显示原字节）\n"); return; }
    const unsigned char *s = (const unsigned char *)t->name;
    printf("        折叠：");
    int any = 0;
    for (size_t i = 0; s[i]; ) {
        if (s[i + 1]) {
            char mk[40];
            snprintf(mk, sizeof mk, "[合:%02x%02x]", s[i], s[i + 1]);
            char cmk[40];
            snprintf(cmk, sizeof cmk, "[合:!%02x%02x]", s[i], s[i + 1]);
            if (pool_find(p, mk) && !pool_find(p, cmk)) {
                printf("%s{合:%02x%02x}", any ? " " : "", s[i], s[i + 1]);
                i += 2; any = 1; continue;
            }
        }
        printf("%s%02x", any ? " " : "", s[i]);
        i++; any = 1;
    }
    printf("\n");
}

static int form_u64_cmp(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}
/* §14.4 字符级 p95 基准入口：固定 100 次 form_ensure 采样，只读。 */
static inline void form_p95_cmd(TokenPool *p) {
    const char *off = getenv("AIP_NOCHARP95");
    if (off && off[0]) { printf("[字符基准] 关（AIP_NOCHARP95=1）\n"); return; }
    if (!p || p->count == 0) { printf("[字符基准] 空池\n"); return; }
    uint64_t s[100];
    for (int i = 0; i < 100; ++i) {
        Token *t = p->tokens[(size_t)i % p->count];
        struct timespec a, b;
        clock_gettime(CLOCK_MONOTONIC, &a);
        form_ensure(t);
        clock_gettime(CLOCK_MONOTONIC, &b);
        s[i] = (uint64_t)(b.tv_sec - a.tv_sec) * 1000000000ull + (uint64_t)(b.tv_nsec - a.tv_nsec);
    }
    qsort(s, 100, sizeof s[0], form_u64_cmp);
    printf("[字符基准] sample=100 p50=%lluus p95=%lluus（只读探针）\n",
           (unsigned long long)(s[50] / 1000), (unsigned long long)(s[95] / 1000));
}

static inline void form_cmd(TokenPool *p, const char *arg) {
    if (!p) return;
    if (!form_enabled()) { printf("[字符] 关（AIP_NOFORM=1；语义路径本来就不读 Form）\n"); return; }
    form_sync(p);
    CharFormTable *ft = form_table(p);
    if (!ft) { printf("[字符] 表分配失败\n"); return; }
    if (!arg || !arg[0] || strcmp(arg, "stats") == 0) {
        size_t total_b = 0, total_c = 0;
        for (size_t i = 0; i < ft->cap; ++i) if (ft->rows[i].tok) {
            total_b += ft->rows[i].n_byte; total_c += ft->rows[i].n_ch;
        }
        printf("[字符] Form %zu / 字节 %zu / 字符 %zu（UTF-8 只读派生，不写存档）\n",
               ft->n, total_b, total_c);
        return;
    }
    char canon[128];
    int changed = 0;
    Token *t = concept_boundary_word(p, arg, canon, sizeof canon, &changed);
    if (!t) { printf("[字符] 图里没有「%s」\n", arg); return; }
    CharFormRow *r = form_ensure(t);
    if (!r) { printf("[字符] 表分配失败\n"); return; }
    printf("[字符] %s ⇒ 字节=%u 字符=%u：", t->name, r->n_byte, r->n_ch);
    for (uint32_t i = 0; i < r->n_ch; ++i) {
        if (r->ch[i] < 128) printf("%s%c", i ? " " : "", (char)r->ch[i]);
        else printf("%sU+%04X", i ? " " : "", r->ch[i]);
    }
    printf("\n");
    form_fold_show(p, t);
}

#endif /* CHARFORM_H */
