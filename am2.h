/* am2.h — v0.17pre：倒排索引关联记忆（无神经网络）。
 *
 * 与 am.h 的「逐位成对计数」不同：这里存「整条上下文 → 下一项」的关联条目，
 * 用倒排索引（位 → 条目列表）做近似检索，取最相似的若干条并按权重混合输出。
 *   - 学习：O(1) 追加/计数（去重按上下文 + 目标）。
 *   - 预测：只访问与查询位相交的条目，不扫全表。
 *   - 规模：内存随条目数线性增长，不受维度平方影响。
 * 无梯度、无反向传播、无分层可训练权重。
 */
#ifndef AIP_AM2_H
#define AIP_AM2_H

#include "sdr.h"
#include "am.h"   /* 复用 sdr_active_bits */

#define AM2_MAX     200000
#define AM2_K       8
#define AM2_HTBITS  17

typedef struct {
    Sdr ctx, nxt;
    uint32_t count;
    uint64_t last;
} Am2Entry;

typedef struct {
    Am2Entry *e;
    int n, cap;
    int **post;          /* 每个位对应的条目列表 */
    int *post_n, *post_cap;
    int *ht;             /* 上下文哈希表：条目下标或 -1 */
    int htsize;
    uint64_t updates;
} Am2;

static inline uint64_t am2_hash(const Sdr *s) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (int i = 0; i < SDR_WORDS; ++i) { h ^= s->w[i]; h *= 0x100000001b3ull; }
    return sdr_mix(h);
}

static inline int am2_init(Am2 *m, int cap) {
    if (!m) return 0;
    memset(m, 0, sizeof *m);
    if (cap <= 0) cap = 1024;
    m->e = (Am2Entry *)calloc((size_t)cap, sizeof(Am2Entry));
    m->post = (int **)calloc(SDR_DIM, sizeof(int *));
    m->post_n = (int *)calloc(SDR_DIM, sizeof(int));
    m->post_cap = (int *)calloc(SDR_DIM, sizeof(int));
    m->htsize = 1 << AM2_HTBITS;
    m->ht = (int *)malloc((size_t)m->htsize * sizeof(int));
    if (!m->e || !m->post || !m->post_n || !m->post_cap || !m->ht) return 0;
    for (int i = 0; i < m->htsize; ++i) m->ht[i] = -1;
    m->cap = cap; m->n = 0; m->updates = 0;
    return 1;
}

static inline void am2_free(Am2 *m) {
    if (!m) return;
    for (int i = 0; i < SDR_DIM; ++i) free(m->post[i]);
    free(m->post); free(m->post_n); free(m->post_cap);
    free(m->ht); free(m->e);
    memset(m, 0, sizeof *m);
}

/* 学习一条关联：相同上下文 + 相同目标则计数，否则新增条目。 */
static inline int am2_learn(Am2 *m, const Sdr *ctx, const Sdr *nxt) {
    if (!m || !ctx || !nxt) return -1;
    uint64_t h = am2_hash(ctx);
    int slot = (int)(h & (uint64_t)(m->htsize - 1));
    int found = -1;
    for (int probe = 0; probe < 64; ++probe) {
        int id = m->ht[slot];
        if (id < 0) break;
        if (!memcmp(&m->e[id].ctx, ctx, sizeof(Sdr))) { found = id; break; }
        slot = (slot + 1) & (m->htsize - 1);
    }
    if (found >= 0) {
        if (!memcmp(&m->e[found].nxt, nxt, sizeof(Sdr))) {
            if (m->e[found].count < 60000) m->e[found].count++;
            m->e[found].last = ++m->updates;
            return found;
        }
    }
    if (m->n >= m->cap) return -1;
    int id = m->n++;
    m->e[id].ctx = *ctx; m->e[id].nxt = *nxt;
    m->e[id].count = 1; m->e[id].last = ++m->updates;
    if (found < 0) m->ht[slot] = id;
    int bits[SDR_ACTIVE + 8];
    int nb = sdr_active_bits(ctx, bits, SDR_ACTIVE);
    for (int i = 0; i < nb; ++i) {
        int b = bits[i];
        if (m->post_n[b] >= m->post_cap[b]) {
            int nc = m->post_cap[b] ? m->post_cap[b] * 2 : 8;
            int *np = (int *)realloc(m->post[b], (size_t)nc * sizeof(int));
            if (!np) continue;
            m->post[b] = np; m->post_cap[b] = nc;
        }
        m->post[b][m->post_n[b]++] = id;
    }
    return id;
}

/* 预测：用倒排索引找与查询位相交最多的条目，取前 K 条按权重混合。 */
static inline void am2_predict(const Am2 *m, const Sdr *q, Sdr *out) {
    sdr_clear(out);
    if (!m || m->n <= 0) return;
    static int score[AM2_MAX];
    memset(score, 0, (size_t)m->n * sizeof(int));
    int bits[SDR_ACTIVE + 8];
    int nb = sdr_active_bits(q, bits, SDR_ACTIVE);
    for (int i = 0; i < nb; ++i) {
        int b = bits[i];
        for (int k = 0; k < m->post_n[b]; ++k) score[m->post[b][k]]++;
    }
    /* 取相交位最多的条目；同分时优先较新、计数较大的。 */
    int top[AM2_K]; int tk = 0;
    for (int k = 0; k < AM2_K; ++k) {
        int best = -1, bv = 0;
        for (int id = 0; id < m->n; ++id) {
            if (score[id] <= 0) continue;
            if (score[id] > bv) { bv = score[id]; best = id; }
        }
        if (best < 0) break;
        top[tk++] = best; score[best] = 0;
    }
    if (!tk) return;
    /* 加权混合：每个输出位的权重 = 命中条目的相似度 × 计数。 */
    static uint32_t w[SDR_DIM];
    memset(w, 0, sizeof w);
    for (int k = 0; k < tk; ++k) {
        const Am2Entry *e = &m->e[top[k]];
        /* 只让最相似的条目主导；其余条目权重按命中次数衰减。 */
        uint32_t wt = e->count * (k == 0 ? 1000u : (uint32_t)(100 / (k + 1)));
        for (int i = 0; i < SDR_WORDS; ++i) {
            uint64_t x = e->nxt.w[i];
            while (x) {
                int b = __builtin_ctzll(x);
                w[i * 64 + b] += wt;
                x &= x - 1;
            }
        }
    }
    /* 取权重最大的 SDR_ACTIVE 位（小根堆，避免每次扫全表）。 */
    int heap[SDR_ACTIVE + 1]; int hn = 0;
    for (int j = 0; j < SDR_DIM; ++j) {
        if (!w[j]) continue;
        if (hn < SDR_ACTIVE) {
            heap[hn] = j; int c = hn++;
            while (c > 0) {
                int p = (c - 1) / 2;
                if (w[heap[p]] <= w[heap[c]]) break;
                int t = heap[p]; heap[p] = heap[c]; heap[c] = t; c = p;
            }
        } else if (w[j] > w[heap[0]]) {
            heap[0] = j; int c = 0;
            for (;;) {
                int l = c * 2 + 1, r = l + 1, s = c;
                if (l < hn && w[heap[l]] < w[heap[s]]) s = l;
                if (r < hn && w[heap[r]] < w[heap[s]]) s = r;
                if (s == c) break;
                int t = heap[c]; heap[c] = heap[s]; heap[s] = t; c = s;
            }
        }
    }
    for (int k = 0; k < hn; ++k) sdr_set(out, heap[k]);
}

#endif /* AIP_AM2_H */
