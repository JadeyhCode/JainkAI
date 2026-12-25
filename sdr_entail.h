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

#ifndef LE_K
#define LE_K        8         /* 单次联想召回的候选预算（前 K 项） */
#endif
#ifndef LE_MAX
#define LE_MAX      256
#endif

typedef struct {
    Am2 mem;                  /* 前提结构 SDR -> 结论结构 SDR */
    LrStore st;               /* 确定性规则（联想命中后做合一校验） */
    int entry_rule[LE_MAX];   /* 联想条目 -> 规则下标（同一规则只索引一次） */
    int recall_calls;         /* 诊断：触发联想召回的次数 */
    int recalled;             /* 诊断：联想实际返回的候选条目数 */
    int verified;             /* 诊断：联想候选经合一校验的次数 */
    int ready;
} LEntail;

static inline int le_init(LEntail *e) {
    if (!e) return 0;
    memset(e, 0, sizeof *e);
    if (!am2_init(&e->mem, 1024)) return 0;
    for (int i = 0; i < LE_MAX; ++i) e->entry_rule[i] = -1;
    e->ready = 1;
    return 1;
}

static inline void le_free(LEntail *e) {
    if (!e) return;
    am2_free(&e->mem);
    memset(e, 0, sizeof *e);
}

/* 倒排召回：返回交集位最多的前 K 个条目 ID 与重叠分（不混合位图）。
 * 同一前提结构的多个候选各自独立保留，避免关系/角色被平均掉。 */
static inline int le_recall(const LEntail *e, const Sdr *q, int *ids, int *scores, int max) {
    if (!e || !e->ready || max <= 0 || e->mem.n <= 0 || !ids || !scores) return 0;
    int n = e->mem.n;
    static int *score;
    if (!score || n > 200000) score = (int *)malloc((size_t)AM2_MAX * sizeof(int));
    if (!score) return 0;
    memset(score, 0, (size_t)n * sizeof(int));
    int bits[SDR_ACTIVE + 8];
    int nb = sdr_active_bits(q, bits, SDR_ACTIVE);
    for (int i = 0; i < nb; ++i) {
        int b = bits[i];
        for (int k = 0; k < e->mem.post_n[b]; ++k) score[e->mem.post[b][k]]++;
    }
    /* 结构阈值：过滤只有少量随机位碰撞的条目（8192 维、163 激活下
     * 两个无关结构期望重叠约 3.2 位）。threshold 以重叠位计。 */
#ifndef LE_MIN_OVERLAP
#define LE_MIN_OVERLAP  ((SDR_ACTIVE * 3) / 10)   /* 约 0.30 相似度 */
#endif
    int min_ov = LE_MIN_OVERLAP;
    int tk = 0;
    for (int k = 0; k < max && k < LE_K; ++k) {
        int best = -1, bv = 0;
        for (int id = 0; id < n; ++id) {
            if (score[id] <= 0) continue;
            if (score[id] > bv) { bv = score[id]; best = id; }
        }
        if (best < 0 || bv < min_ov) break;
        ids[tk] = best;
        scores[tk] = bv;
        tk++;
        score[best] = 0;
    }
    return tk;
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
    int eid = am2_learn(&e->mem, &pre_s, &con_s);
    if (eid >= 0 && eid < LE_MAX) e->entry_rule[eid] = rid;
    return rid;
}

/* 联想驱动推理：候选只来自倒排召回的前 K 项；不在召回失败时全表扫描。
 * 每个候选经精确结构校验与确定性合一，全部合法输出写入 out（最多 maxout）。
 * 返回合法输出数；0 表示没有可验证的候选。 */
static inline int le_derive(LEntail *e, const LAtom *pre, int np, LAtom *out, int *rid,
                            double *assoc, int maxout) {
    if (!e || !e->ready || np <= 0 || np > LR_MAXP || !out || maxout <= 0) return 0;
    e->recall_calls++;
    Sdr q0;
    lr_schema(pre, np, 1, &q0);
    int ids[LE_K], scores[LE_K];
    int tk = le_recall(e, &q0, ids, scores, LE_K);
    e->recalled += tk;
    if (tk <= 0) return 0;
    /* 按候选规则下标去重：同一结构有多个后继时不重复验证。 */
    int seen[LE_MAX];
    memset(seen, 0, (size_t)e->st.n * sizeof(int));
    int nout = 0;
    for (int k = 0; k < tk; ++k) {
        int rule = ids[k] < LE_MAX ? e->entry_rule[ids[k]] : -1;
        if (rule < 0 || rule >= e->st.n || seen[rule]) continue;
        seen[rule] = 1;
        e->verified++;
        const LRule *r = &e->st.r[rule];
        if (r->np != np) continue;
        LBind b; memset(&b, 0, sizeof b);
        if (!lr_unify_rec(r, pre, np, 0, 0, &b)) continue;
        LAtom con;
        if (!lr_inst_con(r, &b, &con)) continue;
        if (nout < maxout) {
            out[nout] = con;
            if (rid) rid[nout] = rule;
            if (assoc && nout == 0) *assoc = (double)scores[k] / (double)SDR_ACTIVE;
            nout++;
        }
    }
    return nout;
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
        printf("[sdr] entail rules=%d entries=%d updates=%llu calls=%d recalled=%d verified=%d\n",
               e->st.n, e->mem.n, (unsigned long long)e->mem.updates,
               e->recall_calls, e->recalled, e->verified);
        return;
    }
    if (!strcmp(op, "derive")) {
        LAtom pre[LR_MAXP]; int np = 0;
        if (!lr_parse_conj(rest, pre, LR_MAXP, &np)) { puts("[sdr] entail derive parse=error"); return; }
        LAtom out[8]; int rid[8]; double assoc = 0;
        int n = le_derive(e, pre, np, out, rid, &assoc, 8);
        if (n <= 0) { puts("[sdr] entail derive=none"); return; }
        for (int i = 0; i < n; ++i) {
            char t[160]; lr_atom_text(&out[i], t, sizeof t);
            printf("[sdr] entail derive=%s rule=%d assoc=%.3f\n", t, rid[i], assoc);
        }
        return;
    }
    printf("[sdr] entail 未知子命令：%s\n", op);
}

#endif /* AIP_SDR_ENTAIL_H */
