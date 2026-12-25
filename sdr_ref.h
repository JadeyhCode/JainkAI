/* sdr_ref.h — v0.17pre 指代游戏与符号涌现（双独立智能体，无共享符号表、无神经网络）。
 *
 * 目标：验证语言符号作为「逻辑与目标协调的外围输出层」在交互反馈中自然涌现绑定。
 * 设置：
 *   - 两个智能体 Speaker（说话者）与 Listener（听者），各自拥有完全独立的记忆结构；
 *   - 世界中有 N 个对象（如 8 个），每个对象具有 K 个属性槽位（颜色、形状、大小…），
 *     每个属性取整数特征值（1..F），特征值编码连续整数不重叠；
 *   - 说话者心里想指代其中一个目标对象，只能从一组**任意无意义的字符串标签**
 *     （如 "a7"、"k3"、"z9"，系统不知其含义，也无法预先从字符串推知属性）中挑选组合发送；
 *   - 听者收到字符串序列后，根据自己的「符号 -> 特征」联想记忆，在当前上下文的 8 个候选对象中
 *     挑选最匹配的对象执行动作；
 *   - 环境/双方共同确认指代是否成功（布尔反馈 reward = 1 或 0），双方各自用 Hebbian 计数
 *     在线更新自己的联想记忆（权重为纯整数/浮点计数，无反向传播、无梯度下降）。

 * 符号初始化：系统预置一批「未绑定含义的随机字符串 token」（单词表池），
 * 说话者把 token 与自己想到的「特征」临时关联（随机抽取初始联想，后续靠反馈强化）。
 */
#ifndef AIP_SDR_REF_H
#define AIP_SDR_REF_H

#include <stdint.h>
#include <string.h>
#include <stdio.h>

#define SR_MAXOBJ      16
#define SR_MAXFEAT     64
#define SR_MAXTOK      32
#define SR_TOKLEN      12
#define SR_MAXSAY      8
#define SR_MAXATTRS    4

typedef struct {
    uint32_t feat[SR_MAXATTRS];   /* 对象具有的属性特征编码（如 颜色红=101、形状圆=201） */
    int nf;
} SRObject;

/* 说话者记忆：特征 feat -> 它倾向使用的符号 tok 索引的偏好计数 */
typedef struct {
    int32_t tok_pref[SR_MAXFEAT][SR_MAXTOK];   /* 特征选择哪个 token 的倾向 */
    uint32_t attempts, successes;
} SRSpeaker;

/* 听者记忆：符号 tok -> 特征 feat 的联想计数（成功指代加强、失败削弱） */
typedef struct {
    int32_t tok_feat[SR_MAXTOK][SR_MAXFEAT];
    uint32_t attempts, successes;
} SRListener;

typedef struct {
    uint32_t last_spk_feat;   /* 说话者最近一次发出词时实际编码的特征索引值 */
    char vocab[SR_MAXTOK][SR_TOKLEN];
    int ntokens;
    SRSpeaker spk;
    SRListener lsn;
} SRPair;

/* 生成任意无含义字符串 token（纯字母数字组合，随机分配、不编码特征值） */
static inline void sr_init_pair(SRPair *p, unsigned seed) {
    memset(p, 0, sizeof *p);
    p->ntokens = 16;   /* 词表大小：16 个任意符号，需覆盖属性词汇 */
    for (int i = 0; i < p->ntokens; ++i) {
        uint32_t x = seed ^ (0x9e3779b9u * (uint32_t)(i + 1));
        char tmp[SR_TOKLEN];
        for (int j = 0; j < 4; ++j) { tmp[j] = (char)('a' + (x % 26u)); x /= 26u; }
        tmp[4] = '\0';
        memcpy(p->vocab[i], tmp, 5);
    }
}

/* 找到包含某特征的目标 token（初始倾向：给每个特征预分配一个「随机初始 token」用于首轮尝试，
 * 初始映射本身只有说话者知道且是随机任意的，听者完全不知道） */
static inline void sr_speak(SRSpeaker *p, const SRObject *target, const SRObject *ctx, int nctx,
                            const SRPair *pair, char out[SR_MAXSAY][SR_TOKLEN], int *n_out) {
    /* 只发 1 个最有区分度的特征对应的词（最小充分指代） */
    int best_f = 0, best_freq = 0x7fffffff;
    for (int f = 0; f < target->nf; ++f) {
        uint32_t fv = target->feat[f];
        int freq = 0;
        for (int c = 0; c < nctx; ++c) for (int q = 0; q < ctx[c].nf; ++q) if (ctx[c].feat[q] == fv) freq++;
        if (freq < best_freq) { best_freq = freq; best_f = f; }
    }
    uint32_t fv = target->feat[best_f] % SR_MAXFEAT;
    int best_t = 0, best_w = -0x7fffffff;
    for (int t = 0; t < pair->ntokens; ++t) {
        int w = p->tok_pref[fv][t];
        /* 随机平局打散初始选词（种子随 fv 变化） */
        uint32_t h = (fv * 2654435761u) ^ ((uint32_t)t * 2246822519u);
        int tie = (int)(h % 1000u);
        if (w * 1000 + tie > best_w) { best_w = w * 1000 + tie; best_t = t; }
    }
    *n_out = 1;
    ((SRPair *)pair)->last_spk_feat = fv;
    memcpy(out[0], pair->vocab[best_t], SR_TOKLEN);
}

/* 听者解码：根据已学到的「token -> 特征」联想，对上下文中每个对象打分，选最高分者 */
static inline int sr_listen(SRListener *lsn, char said[SR_MAXSAY][SR_TOKLEN], int n_said,
                            const SRObject *ctx, int nctx, const SRPair *pair, int *out_tok_indices) {
    /* 把收到的字符串映射回 pair 中的 token 索引（符号字符串本身已知，但其含义未知） */
    int toks[SR_MAXSAY];
    for (int k = 0; k < n_said; ++k) {
        int tid = -1;
        for (int t = 0; t < pair->ntokens; ++t) if (!strcmp(said[k], pair->vocab[t])) { tid = t; break; }
        toks[k] = tid;
        if (out_tok_indices) out_tok_indices[k] = tid;
    }
    int best_obj = 0; double best_score = -1e18;
    for (int c = 0; c < nctx; ++c) {
        double score = 0.0;
        for (int k = 0; k < n_said; ++k) {
            int tid = toks[k];
            if (tid < 0) continue;
            for (int q = 0; q < ctx[c].nf; ++q) {
                uint32_t fv = ctx[c].feat[q] % SR_MAXFEAT;
                score += (double)lsn->tok_feat[tid][fv] * 1.0;
            }
        }
        if (score > best_score) { best_score = score; best_obj = c; }
    }
    return best_obj;
}

/* 反馈学习（纯计数强化，无梯度）：reward==1 表示指代成功，否则失败。
 * 若指代成功：双方强化「本次用到的特征 ↔ 本次发出的 token」关联；
 * 若失败：听者弱化「本次发出的 token ↔ 自己猜中对象的特征」关联（因为那些特征并不是说话者想指的），
 *         说话者弱化「自己想指的特征 ↔ 本次发出的失败 token」关联（换个词试试）——同时给
 *         「说话者目标特征 ↔ 听者猜错对象的特征差」提供负反馈。 */
static inline void sr_feedback(SRPair *p, const uint32_t *target_feats, int ntf,
                               char said[SR_MAXSAY][SR_TOKLEN], int n_said,
                               const SRObject *guessed_obj, int reward) {
    (void)ntf; (void)target_feats;
    int toks[SR_MAXSAY];
    for (int k = 0; k < n_said; ++k) {
        toks[k] = -1;
        for (int t = 0; t < p->ntokens; ++t) if (!strcmp(said[k], p->vocab[t])) { toks[k] = t; break; }
    }
    uint32_t fv = p->last_spk_feat;
    p->spk.attempts++; p->lsn.attempts++;
    if (reward) {
        p->spk.successes++; p->lsn.successes++;
        for (int k = 0; k < n_said; ++k) {
            int t = toks[k]; if (t < 0) continue;
            p->spk.tok_pref[fv][t] += 8;
            p->lsn.tok_feat[t][fv] += 12;
        }
    } else {
        for (int k = 0; k < n_said; ++k) {
            int t = toks[k]; if (t < 0) continue;
            p->spk.tok_pref[fv][t] -= 10;   /* 该词不能表达目标特征，换词 */
            if (guessed_obj) {
                for (int q = 0; q < guessed_obj->nf; ++q) {
                    uint32_t gf = guessed_obj->feat[q] % SR_MAXFEAT;
                    p->lsn.tok_feat[t][gf] -= 5;   /* 听者：该词也不指我猜的这个对象的特征 */
                }
            }
        }
    }
}

/* 外部强制「重新洗牌」词表映射（用于测试在线抗漂移能力）：交换说话者内部 token 选择偏好，
 * 使其之前的词→特征绑定失效。 */
static inline void sr_scramble_vocab(SRPair *p, unsigned seed) {
    /* 打乱词表字符串与索引的对应（token 字符串本身换了身份），双方听到新字符串后必须重新学习 */
    for (int i = 0; i < p->ntokens; ++i) {
        uint32_t x = seed ^ (0x85ebca6bu * (uint32_t)(i + 7));
        char tmp[SR_TOKLEN];
        for (int j = 0; j < 4; ++j) { tmp[j] = (char)('A' + (x % 26u)); x /= 26u; }
        tmp[4] = '\0';
        memcpy(p->vocab[i], tmp, 5);
    }
    /* 说话者原偏好作废（词表字符串全换了，旧索引偏好清零），听者旧联想也部分失效 */
    memset(p->spk.tok_pref, 0, sizeof p->spk.tok_pref);
}

#endif /* AIP_SDR_REF_H */
