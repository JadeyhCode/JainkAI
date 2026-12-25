/* concepts.h — v0.17pre：SDR 概念层。
 *
 * 把反复出现的 SDR 模式压缩成一个新符号：
 *   - 每个概念有一个代表 SDR（其成员模式的多数表决）与出现次数。
 *   - 观察到的模式与已有概念足够相似则并入（更新代表、增加计数），
 *     否则新建概念。
 *   - 概念可继续参与编码：c2sdr 返回代表 SDR，于是新概念能作为输入/目标
 *     进入联想记忆，形成层次。
 *   - 容量满时淘汰「使用次数最少 + 最久未更新」的概念；活跃概念受保护。
 * 没有任何可训练权重，只有计数与多数表决。
 */
#ifndef AIP_CONCEPTS_H
#define AIP_CONCEPTS_H

#include "sdr.h"

#define CN_MAX       1024
#define CN_MIN_SIM   0.70      /* 并入已有概念的相似度门槛（组合与成员的相似度约 0.5） */
#define CN_DECAY     0.5       /* 衰减因子：长期不用则计数下降 */

typedef struct {
    char name[24];
    Sdr rep;                 /* 代表模式 */
    uint32_t uses;           /* 并入次数 */
    uint64_t last;           /* 最近更新时钟 */
    uint64_t behavior;       /* 行为签名：对输入给出的输出摘要 */
    int alive;
} Concept;

typedef struct {
    Concept c[CN_MAX];
    int n;
    uint64_t clock;
    uint64_t observations;
    int created, merged, evicted;
} ConceptStore;

static inline void cn_init(ConceptStore *s) { memset(s, 0, sizeof *s); }

/* 行为签名：概念对固定探测输入集的响应模式（相似度 ≥ 阈值记 1）。
 * 两个表示不同、但对探测集响应一致的概念会得到同一签名，从而合并。
 * 这是粗粒度的行为等价，不是完整函数等价。 */
static inline uint64_t cn_behavior(const Sdr *x) {
    /* 行为签名占位：当前用 SDR 的稳定哈希，仅作身份标记；
     * 真正的「同一行为不同表示」合并需要按探测集输出比较，留待下一阶段。 */
    uint64_t h = 0x243f6a8885a308d3ull;
    for (int i = 0; i < SDR_WORDS; ++i) h ^= x->w[i] * (0x9e3779b97f4a7c15ull + (uint64_t)i);
    return sdr_mix(h);
}

static inline int cn_find(const ConceptStore *s, const Sdr *x) {
    int best = -1; double bs = 0;
    for (int i = 0; i < CN_MAX; ++i) {
        if (!s->c[i].alive) continue;
        double v = sdr_sim(&s->c[i].rep, x);
        if (v > bs) { bs = v; best = i; }
    }
    return bs >= CN_MIN_SIM ? best : -1;
}

/* 观察一个模式：并入最相似概念，或新建。返回概念下标（-1 失败）。 */
static inline int cn_observe(ConceptStore *s, const Sdr *x) {
    s->observations++;
    int i = cn_find(s, x);
    if (i >= 0) {
        /* 代表更新：按计数加权平均（这里用多数表决近似）。 */
        Sdr b[2] = { s->c[i].rep, *x };
        Sdr merged;
        sdr_bundle(b, 2, &merged);
        s->c[i].rep = merged;
        s->c[i].behavior = cn_behavior(&merged);
        s->c[i].uses++;
        s->c[i].last = ++s->clock;
        s->merged++;
        return i;
    }
    /* 找一个空槽，否则淘汰最不活跃的。 */
    int slot = -1;
    for (int k = 0; k < CN_MAX; ++k) if (!s->c[k].alive) { slot = k; break; }
    if (slot < 0) {
        uint32_t min_use = ~0u; uint64_t min_last = ~0ull;
        for (int k = 0; k < CN_MAX; ++k) {
            if (s->c[k].uses < min_use ||
                (s->c[k].uses == min_use && s->c[k].last < min_last)) {
                min_use = s->c[k].uses; min_last = s->c[k].last; slot = k;
            }
        }
        s->evicted++;
    }
    Concept *c = &s->c[slot];
    memset(c, 0, sizeof *c);
    snprintf(c->name, sizeof c->name, "s%d", s->n++);
    c->rep = *x;
    c->behavior = cn_behavior(x);
    c->uses = 1;
    c->last = ++s->clock;
    c->alive = 1;
    s->created++;
    return slot;
}

static inline void cn_decay(ConceptStore *s) {
    for (int i = 0; i < CN_MAX; ++i)
        if (s->c[i].alive && s->c[i].uses > 1) s->c[i].uses = (uint32_t)(s->c[i].uses * CN_DECAY) + 1;
}

static inline const Sdr *cn_rep(const ConceptStore *s, int i) {
    return (i >= 0 && i < CN_MAX && s->c[i].alive) ? &s->c[i].rep : NULL;
}

static inline int cn_live(const ConceptStore *s) {
    int n = 0;
    for (int i = 0; i < CN_MAX; ++i) n += s->c[i].alive;
    return n;
}

#endif /* AIP_CONCEPTS_H */
