/* am.h — v0.17pre：稀疏联想记忆（无神经网络）。
 *
 * 存 SDR→SDR 关联：每个源位记录若干目标位计数（Hebbian 式局部更新）。
 * 学习：共现的源位/目标位计数 +1；预测：对激活的源位累加目标计数，取前 K 位。
 * 衰减：每个学习周期整体按比例衰减，防止旧经验无限增长。
 * 无梯度、无反向传播、无分层可训练权重。
 */
#ifndef AIP_AM_H
#define AIP_AM_H

#include "sdr.h"

#define AM_FANOUT    64      /* 每个源位最多记录 64 个目标位 */
#define AM_MAXSRC    SDR_DIM
#define AM_TOP       64      /* 预测时取重叠最大的目标位数量 */


typedef struct { uint16_t dst[AM_FANOUT]; uint16_t cnt[AM_FANOUT]; uint8_t n; } AmRow;
typedef struct { AmRow *row; int dim; uint64_t updates; } Am;

static inline int am_init(Am *m, int dim) {
    if (!m || dim != SDR_DIM) return 0;
    memset(m, 0, sizeof *m);
    m->row = (AmRow *)calloc((size_t)SDR_DIM, sizeof(AmRow));
    if (!m->row) return 0;
    m->dim = dim; m->updates = 0;
    return 1;
}

static inline void am_free(Am *m) {
    free(m->row); m->row = NULL; m->dim = 0; m->updates = 0;
}

static inline void am_decay(Am *m) {
    for (int i = 0; i < SDR_DIM; ++i)
        for (int k = 0; k < m->row[i].n; ++k)
            m->row[i].cnt[k] = (uint16_t)(m->row[i].cnt[k] >> 1);
}

/* 在线 Hebbian 更新：对每个激活源位与激活目标位共现计数 +1。 */
static inline void am_learn(Am *m, const Sdr *src, const Sdr *dst) {
    for (int i = 0; i < SDR_DIM; ++i) {
        if (!sdr_get(src, i)) continue;
        AmRow *r = &m->row[i];
        for (int j = 0; j < SDR_DIM; ++j) {
            if (!sdr_get(dst, j)) continue;
            int f = -1;
            for (int k = 0; k < r->n; ++k) if (r->dst[k] == j) { f = k; break; }
            if (f >= 0) { if (r->cnt[f] < 60000) r->cnt[f]++; }
            else if (r->n < AM_FANOUT) {
                r->dst[r->n] = (uint16_t)j; r->cnt[r->n] = 1; r->n++;
            } else {
                int lo = 0;
                for (int k = 1; k < r->n; ++k) if (r->cnt[k] < r->cnt[lo]) lo = k;
                r->dst[lo] = (uint16_t)j; r->cnt[lo] = 1;
            }
        }
    }
    m->updates++;
}

/* 预测：累加激活源位的目标计数，取计数最大的前 K 位。 */
static inline void am_predict(const Am *m, const Sdr *src, Sdr *out) {
    static uint32_t score[SDR_DIM];
    memset(score, 0, sizeof score);
    for (int i = 0; i < SDR_DIM; ++i) {
        if (!sdr_get(src, i)) continue;
        const AmRow *r = &m->row[i];
        for (int k = 0; k < r->n; ++k) score[r->dst[k]] += r->cnt[k];
    }
    sdr_clear(out);
    for (int top = 0; top < AM_TOP; ++top) {
        int best = -1; uint32_t bv = 0;
        for (int j = 0; j < SDR_DIM; ++j)
            if (score[j] > bv) { bv = score[j]; best = j; }
        if (best < 0) break;
        sdr_set(out, best);
        score[best] = 0;
    }
    /* 补全：把每个被激活源位最常指向的目标位也保留，避免只取全局头部
     * 时把多个独立关联互相覆盖（稀疏联想记忆的检索是并行的，不是 argmax）。 */
    for (int i = 0; i < SDR_DIM; ++i) {
        if (!sdr_get(src, i)) continue;
        const AmRow *r = &m->row[i];
        int best = -1; uint32_t bv = 0;
        for (int k = 0; k < r->n; ++k)
            if (r->cnt[k] > bv) { bv = r->cnt[k]; best = r->dst[k]; }
        if (best >= 0) sdr_set(out, best);
    }
}

#endif /* AIP_AM_H */
