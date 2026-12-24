/* sdr_dynamics.h — v0.17pre 阶段三：从状态-动作-结果观察中学习变化规律。
 *
 * 经验 E_t = (S_t, A_t, Δ⁺, Δ⁻, M_t)：
 *   S_t 为动作前可见局部状态，A_t 为事件/动作，Δ⁺/Δ⁻ 为确认新增/终止的事实，
 *   M_t 为可见范围。仅凭「后来没看到」不推断关系终止。
 * 联想记忆学习 (S_t, A_t) → Δ⁺ / Δ⁻；推理在临时副本上模拟，不改动真实事实。
 * 无神经网络、无梯度、无反向传播、无语言依赖。
 */
#ifndef AIP_SDR_DYNAMICS_H
#define AIP_SDR_DYNAMICS_H

#include "sdr_index.h"
#include "am2.h"

#define SDY_MAXE    256
#define SDY_MAXA    8

typedef struct {
    LAtom a[SDY_MAXA]; int na;      /* 动作前局部状态 */
    LAtom act;                      /* 动作/事件 */
    LAtom add[SDY_MAXA]; int nadd;  /* 确认新增 */
    LAtom del[SDY_MAXA]; int ndel;  /* 确认终止 */
    uint64_t id;
} SDyEvent;

typedef struct {
    SDyEvent e[SDY_MAXE];
    int n;
    Am2 mem;                        /* (状态+动作) SDR -> 变化 SDR（联想预测） */
    uint64_t clock;
    int predictions;
    int hits;
    int ready;
} SDyStore;

static inline int sdy_init(SDyStore *s) {
    if (!s) return 0;
    memset(s, 0, sizeof *s);
    if (!am2_init(&s->mem, 1024)) return 0;
    s->ready = 1;
    return 1;
}

static inline void sdy_free(SDyStore *s) {
    if (!s) return;
    am2_free(&s->mem);
    memset(s, 0, sizeof *s);
}

/* 把局部状态与动作编码为一个上下文 SDR（角色置换后捆绑，固定激活数）。 */
static inline void sdy_encode(const LAtom *st, int ns, const LAtom *act, Sdr *out) {
    /* 动作单独占约一半激活位（置换后并入），状态占另一半：
     * 动作决定转移类型，状态决定具体实例，互不淹没。 */
    Sdr acc, act_s, act_rot;
    sdr_clear(&acc);
    int n = 0;
    for (int i = 0; i < ns && n < SDY_MAXA; ++i) {
        LAtom a = st[i];
        char syms[LR_MAXA][LR_LEN];
        for (int j = 0; j < a.nargs; ++j) snprintf(syms[j], LR_LEN, "#%d", j);
        Sdr part, rot, u;
        lr_encode_syms(a.pred, syms, a.nargs, a.neg, &part);
        sdr_permute(&part, (n + 1) * 29, &rot);
        sdr_union(&acc, &rot, &u); acc = u;
        n++;
    }
    if (n == 0) sdr_encode("@empty", &acc);
    Sdr st_half;
    sdr_thin(&acc, &st_half);
    if (act) {
        char syms[LR_MAXA][LR_LEN];
        for (int j = 0; j < act->nargs; ++j)
            snprintf(syms[j], LR_LEN, "@%d", j);
        lr_encode_syms(act->pred, syms, act->nargs, act->neg, &act_s);
        sdr_permute(&act_s, 3101, &act_rot);
        /* 取状态的一半激活位与动作的一半激活位，保证两者都参与上下文。 */
        Sdr half;
        sdr_clear(&half);
        int cnt = 0;
        for (int b = 0; b < SDR_DIM && cnt < SDR_ACTIVE / 2; ++b)
            if (sdr_get(&st_half, b)) { sdr_set(&half, b); cnt++; }
        int cnt2 = 0;
        for (int b = 0; b < SDR_DIM && cnt2 < SDR_ACTIVE - SDR_ACTIVE / 2; ++b)
            if (sdr_get(&act_rot, b)) { sdr_set(&half, b); cnt2++; }
        sdr_thin(&half, out);
    } else {
        out[0] = st_half;
    }
}

/* 把 Δ⁺/Δ⁻ 编码为变化 SDR。 */
static inline void sdy_delta_sdr(const LAtom *add, int nadd, const LAtom *del, int ndel,
                                 Sdr *out) {
    Sdr parts[SDY_MAXA * 2];
    Sdr acc; sdr_clear(&acc);
    int n = 0;
    /* 变化只编码「关系 + 极性 + 角色」，不绑定具体常量：
     * 学到的规律应适用于任意对象与位置，而非记住某个具体坐标。 */
    for (int i = 0; i < nadd && n < SDY_MAXA * 2; ++i, ++n) {
        LAtom a = add[i];
        char syms[LR_MAXA][LR_LEN];
        for (int j = 0; j < a.nargs; ++j) snprintf(syms[j], LR_LEN, "#%d", j);
        lr_encode_syms(a.pred, syms, a.nargs, a.neg, &parts[n]);
        Sdr u; sdr_union(&acc, &parts[n], &u); acc = u;
    }
    for (int i = 0; i < ndel && n < SDY_MAXA * 2; ++i, ++n) {
        LAtom a = del[i]; a.neg = 1;
        char syms[LR_MAXA][LR_LEN];
        for (int j = 0; j < a.nargs; ++j) snprintf(syms[j], LR_LEN, "#%d", j);
        lr_encode_syms(a.pred, syms, a.nargs, a.neg, &parts[n]);
        Sdr u; sdr_union(&acc, &parts[n], &u); acc = u;
    }
    sdr_thin(&acc, out);
}

/* 学习一条状态转移经验。 */
static inline int sdy_learn(SDyStore *s, const LAtom *st, int ns, const LAtom *act,
                            const LAtom *add, int nadd, const LAtom *del, int ndel) {
    if (!s || !s->ready || s->n >= SDY_MAXE || !act || ns <= 0) return -1;
    SDyEvent *e = &s->e[s->n];
    memset(e, 0, sizeof *e);
    for (int i = 0; i < ns && e->na < SDY_MAXA; ++i) e->a[e->na++] = st[i];
    e->act = *act;
    for (int i = 0; i < nadd && e->nadd < SDY_MAXA; ++i) e->add[e->nadd++] = add[i];
    for (int i = 0; i < ndel && e->ndel < SDY_MAXA; ++i) e->del[e->ndel++] = del[i];
    e->id = ++s->clock;
    Sdr ctx, dlt;
    sdy_encode(e->a, e->na, &e->act, &ctx);
    sdy_delta_sdr(e->add, e->nadd, e->del, e->ndel, &dlt);
    am2_learn(&s->mem, &ctx, &dlt);
    return s->n++;
}

/* 解析经验文本："状态 ; 动作 ; +新增 ; -终止"（& 或空白分隔原子）。 */
static inline int sdy_parse(const char *text, LAtom *st, int *ns, LAtom *act,
                            LAtom *add, int *nadd, LAtom *del, int *ndel) {
    char buf[512]; lr_copy(buf, sizeof buf, text);
    char *parts[4] = {0}; int np = 0;
    char *p = buf;
    while (p && *p && np < 4) {
        char *sep = strchr(p, ';');
        if (sep) *sep = 0;
        parts[np++] = p;
        p = sep ? sep + 1 : NULL;
    }
    if (np < 3) return 0;
    /* 每段按空白/&切分 */
    int maxs[] = { SDY_MAXA, 1, SDY_MAXA, SDY_MAXA };
    LAtom *dst[] = { st, act, add, del };
    int *cnt[] = { ns, NULL, nadd, ndel };
    for (int seg = 0; seg < np; ++seg) {
        char *q = parts[seg];
        int n = 0;
        while (*q && n < maxs[seg]) {
            while (*q == ' ' || *q == '\t' || *q == '&') q++;
            if (!*q) break;
            char *r = q;
            while (*r && *r != ' ' && *r != '\t' && *r != '&') r++;
            char save = *r; *r = 0;
            if (!lr_parse_atom(q, &dst[seg][seg == 2 ? n : (seg == 0 ? n : 0)])) return 0;
            if (seg == 2) dst[seg][n].neg = 0;
            if (seg == 3) dst[seg][n].neg = 1;
            n++;
            q = save ? r + 1 : r;
        }
        if (cnt[seg]) *cnt[seg] = n;
    }
    if (np < 4) { *nadd = 0; *ndel = 0; }
    return *ns > 0;
}

/* 联想预测变化：返回与记忆中变化 SDR 的相似度（0=无相关经验）。 */
static inline double sdy_predict_sim(SDyStore *s, const LAtom *st, int ns,
                                     const LAtom *act, const LAtom *add, int nadd,
                                     const LAtom *del, int ndel) {
    if (!s || !s->ready || s->mem.n <= 0) return 0.0;
    Sdr ctx, guess, want;
    sdy_encode(st, ns, act, &ctx);
    am2_predict(&s->mem, &ctx, &guess);
    /* 联想输出与「已学变化」相似，并不等于与当前查询相关：
     * 必须同时要求上下文与取回条目的结构相似度达阈值，否则视为无相关经验。 */
    int ids[AM2_K], scores[AM2_K];
    int tk = 0;
    int bits[SDR_ACTIVE + 8];
    int nb = sdr_active_bits(&ctx, bits, SDR_ACTIVE);
    static int sc[AM2_MAX];
    memset(sc, 0, (size_t)s->mem.n * sizeof(int));
    for (int i = 0; i < nb; ++i)
        for (int k = 0; k < s->mem.post_n[bits[i]]; ++k)
            sc[s->mem.post[bits[i]][k]]++;
    for (int k = 0; k < AM2_K; ++k) {
        int best = -1, bv = 0;
        for (int id = 0; id < s->mem.n; ++id)
            if (sc[id] > bv) { bv = sc[id]; best = id; }
        if (best < 0) break;
        ids[tk] = best; scores[tk] = bv; tk++;
        sc[best] = 0;
    }
    /* 动作类型必须匹配（move != jump），否则不是同一转移规律。 */
    Sdr act_q, act_e, act_qr, act_er;
    lr_encode_syms(act->pred, (char[LR_MAXA][LR_LEN]){{0}}, 0, act->neg, &act_q);
    sdr_permute(&act_q, 3101, &act_qr);
    int act_match = 0;
    for (int k = 0; k < tk; ++k) {
        const SDyEvent *e = &s->e[ids[k]];
        lr_encode_syms(e->act.pred, (char[LR_MAXA][LR_LEN]){{0}}, 0, e->act.neg, &act_e);
        sdr_permute(&act_e, 3101, &act_er);
        if (sdr_sim(&act_qr, &act_er) >= 0.99) { act_match = 1; break; }
    }
    double best_ctx = 0.0;
    for (int k = 0; k < tk; ++k) {
        double v = (double)scores[k] / (double)SDR_ACTIVE;
        if (v > best_ctx) best_ctx = v;
    }
    sdy_delta_sdr(add, nadd, del, ndel, &want);
    s->predictions++;
    if (!act_match || best_ctx < 0.30) return 0.0;   /* 无相关经验，不猜测 */
    double sim = sdr_sim(&guess, &want);
    if (sim > 0.5) s->hits++;
    return sim;
}

/* 在临时状态副本上模拟一条经验（不改真实事实）。成功返回 1。 */
static inline int sdy_simulate(const SDyStore *s, int eid, const SIStore *world,
                               SIStore *tmp, LAtom *out, int maxout) {
    if (!s || !world || !tmp || eid < 0 || eid >= s->n) return 0;
    si_init(tmp, world->rules);
    for (int i = 0; i < world->n; ++i)
        si_add(tmp, &world->f[i].a, world->f[i].derived, world->f[i].source);
    const SDyEvent *e = &s->e[eid];
    int nout = 0;
    for (int i = 0; i < e->nadd && nout < maxout; ++i) out[nout++] = e->add[i];
    for (int i = 0; i < e->ndel && nout < maxout; ++i) out[nout++] = e->del[i];
    return nout;
}

#endif /* AIP_SDR_DYNAMICS_H */
