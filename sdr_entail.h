/* sdr_entail.h — v0.17pre：逻辑蕴含的 SDR 学习（联想记忆学「前提 → 结论」）。
 *
 * 与 lr_learn（显式规则 + 确定性合一）并存：这里把「前提结构 SDR → 结论结构 SDR」
 * 作为联想条目存进 am2，推理时用前提结构检索候选结论，再做确定性合一校验。
 * 联想只负责「找候选」（可近似、可泛化），结论是否成立仍由合一与事实校验。
 * 无神经网络、无可训练权重。
 */
#ifndef AIP_SDR_ENTAIL_H
#define AIP_SDR_ENTAIL_H

#include "sdr_logic.h"
#include "am2.h"

#define LE_MAX      256

typedef struct {
    Am2 mem;                  /* 前提结构 SDR -> 结论结构 SDR */
    LrStore st;               /* 确定性规则（联想命中后做合一校验） */
    int ready;
} LEntail;

static inline int le_init(LEntail *e) {
    if (!e) return 0;
    memset(e, 0, sizeof *e);
    if (!am2_init(&e->mem, 1024)) return 0;
    e->ready = 1;
    return 1;
}

static inline void le_free(LEntail *e) {
    if (!e) return;
    am2_free(&e->mem);
    memset(e, 0, sizeof *e);
}

/* 学一条蕴含：解析 → 存确定性规则（供合一）→ 同时把「前提结构 → 结论结构」
 * 写进联想记忆（供近似检索）。 */
static inline int le_learn(LEntail *e, const char *text) {
    if (!e || !e->ready) return -1;
    if (e->st.n >= LE_MAX) return -3;
    int rid = lr_learn(&e->st, text);
    if (rid < 0) return -2;
    /* 联想条目：前提结构 SDR -> 结论结构 SDR（供近似检索）。 */
    const LRule *r = &e->st.r[rid];
    Sdr pre_s, con_s;
    LVars v; memset(&v, 0, sizeof v);
    Sdr acc; sdr_clear(&acc);
    for (int k = 0; k < r->np; ++k) {
        Sdr a, u;
        lr_encode_schema_atom(&r->pre[k], &v, 1, &a);
        sdr_union(&acc, &a, &u);
        acc = u;
    }
    sdr_thin(&acc, &pre_s);
    LAtom ca; lr_con_atom(&r->con, &ca);
    LVars vc; memset(&vc, 0, sizeof vc);   /* 结论单独规范化：与查询时同一口径 */
    lr_encode_schema_atom(&ca, &vc, 1, &con_s);
    am2_learn(&e->mem, &pre_s, &con_s);
    return rid;
}

/* 联想检索：用前提结构 SDR 查最相似的规则前提，再做确定性合一。
 * 返回 1=推出，0=无匹配。 */
static inline int le_derive(LEntail *e, const LAtom *pre, int np, LAtom *out, int *rid,
                            double *assoc) {
    if (!e || !e->ready || np <= 0 || np > LR_MAXP) return 0;
    Sdr q0;
    lr_schema(pre, np, 1, &q0);
    /* 1) 联想记忆给出「前提 → 结论」的近似预测（学到的结构关联）。 */
    Sdr guess;
    am2_predict(&e->mem, &q0, &guess);
    /* 2) 规则库按结构检索 + 确定性合一；不匹配就返回 0，不猜测。 */
    if (!lr_derive(&e->st, pre, np, out, rid, NULL)) return 0;
    /* 3) 联想预测与确定性结论的结构相似度（学到的关联是否指向同一结论）。 */
    if (assoc) {
        Sdr cs; lr_schema(out, 1, 1, &cs);
        *assoc = sdr_sim(&guess, &cs);
    }
    return 1;
}

static inline void le_cmd(LEntail *e, const char *arg) {
    if (!arg) { printf("[sdr] entail 用法：learn <前提 => 结论> | derive <目标前提...> | list | stats\n"); return; }
    while (*arg == ' ' || *arg == '\t') arg++;
    char op[16] = {0};
    if (sscanf(arg, "%15s", op) < 1) return;
    const char *rest = arg;
    while (*rest && *rest != ' ' && *rest != '\t') rest++;
    while (*rest == ' ' || *rest == '\t') rest++;
    if (!strcmp(op, "learn")) {
        int id = le_learn(e, rest);
        printf("[sdr] entail learn=%s id=%d rules=%d\n", id >= 0 ? "ok" : "error", id, e->st.n);
        return;
    }
    if (!strcmp(op, "list")) {
        for (int i = 0; i < e->st.n; ++i) printf("[sdr] entail rule %d %s\n", i, e->st.r[i].text);
        printf("[sdr] entail rules=%d\n", e->st.n);
        return;
    }
    if (!strcmp(op, "stats")) {
        printf("[sdr] entail rules=%d entries=%d updates=%llu\n", e->st.n, e->mem.n,
               (unsigned long long)e->mem.updates);
        return;
    }
    if (!strcmp(op, "derive")) {
        LAtom pre[LR_MAXP]; int np = 0;
        if (!lr_parse_conj(rest, pre, LR_MAXP, &np)) { puts("[sdr] entail derive parse=error"); return; }
        LAtom out; int rid = -1; double assoc = 0;
        if (!le_derive(e, pre, np, &out, &rid, &assoc)) { puts("[sdr] entail derive=none"); return; }
        char t[160]; lr_atom_text(&out, t, sizeof t);
        printf("[sdr] entail derive=%s rule=%d assoc=%.3f\n", t, rid, assoc);
        return;
    }
    printf("[sdr] entail 未知子命令：%s\n", op);
}

#endif /* AIP_SDR_ENTAIL_H */
