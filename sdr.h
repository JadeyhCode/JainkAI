/* sdr.h — v0.17pre：稀疏分布式表示（SDR）。
 *
 * 设计要点（见 docs/架构方案-稀疏分布式联想记忆.md）：
 *   - 固定维度、固定激活数（约 2%），全部是位运算。
 *   - 编码是「固定随机投影」：同一符号永远得到同一 SDR，相似输入得到相似 SDR；
 *     没有任何可训练权重。
 *   - 绑定用 XOR（二元关系），捆绑用多数表决（集合）。
 *   - 不依赖任何学习框架，纯 C11。
 */
#ifndef AIP_SDR_H
#define AIP_SDR_H

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef SDR_DIM
#define SDR_DIM      8192
#endif
#ifndef SDR_ACTIVE
#define SDR_ACTIVE   (SDR_DIM / 50)   /* 约 2%，可编译期覆盖 */
#endif
#define SDR_WORDS    (SDR_DIM / 64)

typedef struct { uint64_t w[SDR_WORDS]; } Sdr;

static inline void sdr_clear(Sdr *s) { memset(s, 0, sizeof *s); }

static inline void sdr_set(Sdr *s, int bit) {
    if (bit >= 0 && bit < SDR_DIM) s->w[bit >> 6] |= 1ull << (bit & 63);
}

static inline int sdr_get(const Sdr *s, int bit) {
    return bit >= 0 && bit < SDR_DIM && ((s->w[bit >> 6] >> (bit & 63)) & 1u);
}

static inline int sdr_count(const Sdr *s) {
    int n = 0;
    for (int i = 0; i < SDR_WORDS; ++i) n += __builtin_popcountll(s->w[i]);
    return n;
}

/* splitmix64：固定、无状态、跨平台一致。 */
static inline uint64_t sdr_mix(uint64_t x) {
    x += 0x9e3779b97f4a7c15ull;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}

static inline uint64_t sdr_hash(const char *s, uint64_t salt) {
    uint64_t h = 0xcbf29ce484222325ull ^ salt;
    for (; s && *s; ++s) { h ^= (unsigned char)*s; h *= 0x100000001b3ull; }
    return sdr_mix(h);
}

/* 固定随机投影编码：每个 token 取 SDR_ACTIVE 个不同位。 */
static inline void sdr_encode(const char *token, Sdr *out) {
    sdr_clear(out);
    uint64_t seed = sdr_hash(token ? token : "", 0x51d3a7f1ull);
    int placed = 0;
    for (uint64_t k = 0; placed < SDR_ACTIVE && k < SDR_ACTIVE * 8; ++k) {
        int bit = (int)(sdr_mix(seed + k * 0x9e3779b97f4a7c15ull) % SDR_DIM);
        if (!sdr_get(out, bit)) { sdr_set(out, bit); placed++; }
    }
}

/* 稀疏化：从 in 的置位中按固定伪随机顺序取 SDR_ACTIVE 位。
 * 用于把任意并集/绑定结果压回固定激活数，保持 SDR 的稀疏性。 */
static inline void sdr_thin(const Sdr *in, Sdr *out) {
    sdr_clear(out);
    uint64_t seed = 0x6a09e667f3bcc909ull;
    for (int i = 0; i < SDR_WORDS; ++i) seed ^= in->w[i] * (0x9e3779b97f4a7c15ull + (uint64_t)i);
    /* 从激活位里按固定哈希取 SDR_ACTIVE 个最小的 key。
     * 直接遍历激活位（而非随机探测整个维度），复杂度 O(激活数 log SDR_ACTIVE)；
     * 旧实现对 4 原子合取要探测上万次，是逻辑前向链慢的主因。 */
    uint64_t hk[SDR_ACTIVE];
    int hb[SDR_ACTIVE];
    int hn = 0;
    for (int i = 0; i < SDR_WORDS; ++i) {
        uint64_t x = in->w[i];
        while (x) {
            int b = __builtin_ctzll(x);
            x &= x - 1;
            uint64_t k = sdr_mix(seed ^ ((uint64_t)(i * 64 + b) * 0x9e3779b97f4a7c15ull));
            if (hn < SDR_ACTIVE) {
                int c = hn++;
                hk[c] = k; hb[c] = i * 64 + b;
                while (c > 0) {           /* 小根堆：堆顶是当前最大的 key */
                    int p = (c - 1) / 2;
                    if (hk[p] >= hk[c]) break;
                    uint64_t tk = hk[p]; hk[p] = hk[c]; hk[c] = tk;
                    int tb = hb[p]; hb[p] = hb[c]; hb[c] = tb;
                    c = p;
                }
            } else if (k < hk[0]) {
                hk[0] = k; hb[0] = i * 64 + b;
                int c = 0;
                for (;;) {
                    int l = c * 2 + 1, r = l + 1, s = c;
                    if (l < hn && hk[l] > hk[s]) s = l;
                    if (r < hn && hk[r] > hk[s]) s = r;
                    if (s == c) break;
                    uint64_t tk = hk[c]; hk[c] = hk[s]; hk[s] = tk;
                    int tb = hb[c]; hb[c] = hb[s]; hb[s] = tb;
                    c = s;
                }
            }
        }
    }
    for (int i = 0; i < hn; ++i) sdr_set(out, hb[i]);
    /* 激活位不足 SDR_ACTIVE 时按固定序列补足（保持固定激活数）。 */
    for (uint64_t k = 0; hn < SDR_ACTIVE && k < SDR_DIM * 8; ++k) {
        int bit = (int)(sdr_mix(seed ^ (k * 0xbf58476d1ce4e5b9ull)) % SDR_DIM);
        if (!sdr_get(out, bit)) { sdr_set(out, bit); hn++; }
    }
}

/* 并集（位 OR），随后通常接 sdr_thin 回到固定激活数。 */
static inline void sdr_union(const Sdr *a, const Sdr *b, Sdr *out) {
    for (int i = 0; i < SDR_WORDS; ++i) out->w[i] = a->w[i] | b->w[i];
}

/* 绑定：逐位 XOR 后再按固定随机顺序稀疏化回 SDR_ACTIVE 位。
 * 稀疏化是必要的：直接 XOR 会让激活数翻倍，且结果包含操作数全部位，
 * 使「组合」与「成员」过于相似，无法形成独立概念。 */
static inline void sdr_bind(const Sdr *a, const Sdr *b, Sdr *out) {
    Sdr raw;
    for (int i = 0; i < SDR_WORDS; ++i) raw.w[i] = a->w[i] ^ b->w[i];
    sdr_thin(&raw, out);
}

/* 循环移位：把 a 的位图整体旋转 shift 位，作为位置/角色标记。 */
static inline void sdr_permute(const Sdr *a, int shift, Sdr *out) {
    sdr_clear(out);
    shift = ((shift % SDR_DIM) + SDR_DIM) % SDR_DIM;
    for (int i = 0; i < SDR_DIM; ++i)
        if (sdr_get(a, i)) sdr_set(out, (i + shift) % SDR_DIM);
}

/* 组合编码：把词按字符/位置拆开，绑定位置后再并集稀疏化。
 * 与 sdr_encode 的「原子随机投影」不同，共享字符的词会得到相似 SDR，
 * 这是通用性的来源（未见词也能与已见词产生重叠）。 */
static inline void sdr_encode_comp(const char *token, Sdr *out) {
    sdr_clear(out);
    if (!token || !*token) return;
    Sdr acc; sdr_clear(&acc);
    int pos = 0;
    for (const unsigned char *p = (const unsigned char *)token; *p && pos < 64; ++p, ++pos) {
        char ch[2] = { (char)*p, 0 };
        Sdr c; sdr_encode(ch, &c);
        Sdr shifted; sdr_permute(&c, pos * 7, &shifted);
        Sdr u; sdr_union(&acc, &shifted, &u); acc = u;
    }
    sdr_thin(&acc, out);
}

/* 捆绑：多数表决。n 个 SDR 中至少一半为 1 的位保留。
 * 逐位计数；SDR_DIM 固定 8192，n 通常很小，代价可接受。 */
static inline void sdr_bundle(const Sdr *v, int n, Sdr *out) {
    sdr_clear(out);
    if (n <= 0) return;
    int need = (n + 1) / 2;
    for (int bit = 0; bit < SDR_DIM; ++bit) {
        int c = 0;
        for (int k = 0; k < n; ++k) c += sdr_get(&v[k], bit);
        if (c >= need) sdr_set(out, bit);
    }
}

static inline int sdr_overlap(const Sdr *a, const Sdr *b) {
    int n = 0;
    for (int i = 0; i < SDR_WORDS; ++i) n += __builtin_popcountll(a->w[i] & b->w[i]);
    return n;
}

/* 相似度：重叠 / 较小激活数（0..1）。 */
static inline double sdr_sim(const Sdr *a, const Sdr *b) {
    int ca = sdr_count(a), cb = sdr_count(b);
    int m = ca < cb ? ca : cb;
    return m ? (double)sdr_overlap(a, b) / (double)m : 0.0;
}

/* 上下文窗口：把最近 k 个 SDR 按位置绑定后捆绑，得到一个「上文」表示。
 * 这是序列预测的关键：只看一个词无法预测下一词。 */
static inline void sdr_context(const Sdr *hist, int k, Sdr *out) {
    if (k <= 0) { sdr_clear(out); return; }
    Sdr parts[8];
    if (k > 8) k = 8;
    for (int i = 0; i < k; ++i) {
        /* 位置标记：对词 SDR 做固定置换，得到「第 i 个位置上的词」。 */
        sdr_permute(&hist[i], i * 37 + 11, &parts[i]);
    }
    sdr_bundle(parts, k, out);
}

/* 最近邻：在候选中找与 query 重叠最大的下标，返回重叠数。 */
static inline int sdr_nearest(const Sdr *query, const Sdr *cand, int n) {
    int best = -1, bestv = -1;
    for (int i = 0; i < n; ++i) {
        int v = sdr_overlap(query, &cand[i]);
        if (v > bestv) { bestv = v; best = i; }
    }
    return best;
}

#endif /* AIP_SDR_H */
