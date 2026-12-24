/* sdr_lang.h — v0.17pre：逻辑结论的语言输出层（外围，不参与学习）。
 *
 * 方向：逻辑是核心，语言只是逻辑推理之后的输出层。
 * 这里把逻辑原子 pred(a,b) 渲染成自然语言句子：关系谓词配一个模板，
 * 模板里的 {1} {2} 是参数占位。没有模板时退回逻辑写法，不编造句子。
 * 模板是可教的（::sdr lang teach <pred> <模板>），与核心推理完全解耦。
 */
#ifndef AIP_SDR_LANG_H
#define AIP_SDR_LANG_H

#include "sdr_logic.h"

#define SL_MAX      128
#define SL_TEMPLEN  160

typedef struct {
    char pred[LR_LEN];
    char tmpl[SL_TEMPLEN];
} SLangTpl;

typedef struct {
    SLangTpl t[SL_MAX];
    int n;
} SLang;

static inline void sl_init(SLang *l) { memset(l, 0, sizeof *l); }

static inline int sl_teach(SLang *l, const char *pred, const char *tmpl) {
    if (!l || !pred || !*pred || !tmpl || !*tmpl) return -1;
    for (int i = 0; i < l->n; ++i)
        if (!strcmp(l->t[i].pred, pred)) { lr_copy(l->t[i].tmpl, SL_TEMPLEN, tmpl); return i; }
    if (l->n >= SL_MAX) return -2;
    lr_copy(l->t[l->n].pred, LR_LEN, pred);
    lr_copy(l->t[l->n].tmpl, SL_TEMPLEN, tmpl);
    return l->n++;
}

static inline const char *sl_tmpl(const SLang *l, const char *pred) {
    for (int i = 0; i < l->n; ++i) if (!strcmp(l->t[i].pred, pred)) return l->t[i].tmpl;
    return NULL;
}

/* 渲染一个原子。返回 1=用模板，0=无模板（退回逻辑写法）。 */
static inline int sl_render(const SLang *l, const LAtom *a, char *out, size_t cap) {
    if (!out || !cap) return 0;
    out[0] = 0;
    const char *tm = a->neg ? NULL : sl_tmpl(l, a->pred);
    if (!tm) { lr_atom_text(a, out, cap); return 0; }
    size_t off = 0;
    for (const char *p = tm; *p && off + 1 < cap; ++p) {
        if (*p == '{' && p[1] >= '1' && p[1] <= '9' && p[2] == '}') {
            int idx = p[1] - '1';
            p += 2;
            if (idx >= 0 && idx < a->nargs) {
                int w = snprintf(out + off, cap - off, "%s", a->arg[idx]);
                if (w > 0) off += (size_t)w;
                if (off > cap - 1) off = cap - 1;
            }
            continue;
        }
        out[off++] = *p;
    }
    out[off] = 0;
    return 1;
}

static inline void sl_cmd(SLang *l, const char *arg) {
    if (!arg) { printf("[sdr] lang 用法：teach <谓词> <模板，{1}{2} 占位> | list | say <原子>\n"); return; }
    while (*arg == ' ' || *arg == '\t') arg++;
    char op[16] = {0};
    int n = sscanf(arg, "%15s", op);
    if (n < 1) { printf("[sdr] lang 用法：teach <谓词> <模板> | list | say <原子>\n"); return; }
    const char *rest = arg;
    while (*rest && *rest != ' ' && *rest != '\t') rest++;
    while (*rest == ' ' || *rest == '\t') rest++;
    if (!strcmp(op, "teach")) {
        char pred[LR_LEN] = {0};
        int k = sscanf(rest, "%47s", pred);
        if (k < 1) { puts("[sdr] lang teach 用法：teach <谓词> <模板>"); return; }
        const char *tm = rest;
        while (*tm && *tm != ' ' && *tm != '\t') tm++;
        while (*tm == ' ' || *tm == '\t') tm++;
        if (!*tm) { puts("[sdr] lang teach 缺模板"); return; }
        int id = sl_teach(l, pred, tm);
        printf("[sdr] lang teach=%s id=%d\n", pred, id);
        return;
    }
    if (!strcmp(op, "list")) {
        for (int i = 0; i < l->n; ++i) printf("[sdr] lang %s => %s\n", l->t[i].pred, l->t[i].tmpl);
        printf("[sdr] lang templates=%d\n", l->n);
        return;
    }
    if (!strcmp(op, "say")) {
        LAtom a; memset(&a, 0, sizeof a);
        if (!lr_parse_atom(rest, &a)) { puts("[sdr] lang say parse=error"); return; }
        char out[512]; int used = sl_render(l, &a, out, sizeof out);
        printf("[sdr] say=%s template=%d\n", out, used);
        return;
    }
    printf("[sdr] lang 未知子命令：%s\n", op);
}

#endif /* AIP_SDR_LANG_H */
