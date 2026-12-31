/* tools/gen_scale_corpus.c — 规模训练语料生成器（v0.17a 训练扩大）
 *
 * 目的：把现有约 2.1 万行语料放大到 100 万+ 行，同时保持：
 *   - 确定性（同一参数逐字节相同，可复现）
 *   - 句法合法（只产出 [原语:对象]/[原语:连接]/[原语:请求]/[原语:好]/[原语:坏]/
 *     [原语:分割]/[对话:结束] 这些内核认识的标记，不写未知原语）
 *   - 词表受控（从 corpus/scale_vocab.txt 读；不写硬编码语义真值）
 * 做法：模板是现成语料的形状（共现、关系、问答、对话），槽位从词表里按种子选；
 *   关系词只用核心关系词（属于/有/会/怕/喜欢/爱/吃/在/是）。
 * 这不是新知识，只是规模；语义正确性仍由内核的符号逻辑检查。
 *
 * 用法：gen_scale_corpus <词表> <行数> [种子] > out.txt
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define MAXW 8192
static char *words[MAXW];
static size_t nw = 0;
static uint64_t rng_state = 0x9E3779B97F4A7C15ull;

static uint64_t rnd(void) {
    uint64_t x = rng_state;
    x ^= x << 13; x ^= x >> 7; x ^= x << 17;
    rng_state = x;
    return x;
}
static const char *W(void) { return words[rnd() % nw]; }

static const char *REL[] = { "属于", "有", "会", "怕", "喜欢", "爱", "吃", "在", "是" };
#define NREL (sizeof REL / sizeof REL[0])

static int load_vocab(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "打不开词表 %s\n", path); return 0; }
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        char *e = p + strlen(p);
        while (e > p && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) *--e = 0;
        if (!*p || *p == '#') continue;
        if (nw < MAXW) {
            words[nw] = (char *)malloc(strlen(p) + 1);
            if (!words[nw]) break;
            memcpy(words[nw], p, strlen(p) + 1);
            nw++;
        }
    }
    fclose(f);
    return nw > 0;
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "用法: %s <词表> <行数> [种子]\n", argv[0]); return 2; }
    if (!load_vocab(argv[1])) return 1;
    long total = strtol(argv[2], NULL, 10);
    if (total <= 0) total = 100000;
    if (argc > 3) rng_state = strtoull(argv[3], NULL, 10) | 1ull;

    for (long i = 0; i < total; i++) {
        int t = (int)(rnd() % 100);
        const char *a = W(), *b = W(), *c = W();
        if (t < 30) {
            /* 共现 */
            printf("[原语:对象] %s [原语:对象] %s [原语:连接]\n", a, b);
        } else if (t < 50) {
            /* 关系事实（不写否定；否定留给逻辑层） */
            printf("[原语:对象] %s [原语:对象] %s [原语:对象] %s [原语:连接]\n",
                   a, REL[rnd() % NREL], c);
        } else if (t < 62) {
            /* 属性/状态 */
            printf("[原语:对象] %s [原语:对象] %s [原语:好]\n", a, b);
        } else if (t < 70) {
            /* 问句 */
            static const char *Q[] = { "是什么", "在哪里", "是谁", "为什么", "怎么样" };
            printf("[原语:对象] %s [原语:对象] %s [原语:请求]\n", a, Q[rnd() % 5]);
        } else if (t < 78) {
            /* 对话（问-答边界） */
            static const char *R[] = { "我 在 想 事情", "我 不 太 懂", "这 个 我 知道", "我 不 知道" };
            printf("[原语:对象] %s [对话:结束] [原语:对象] %s [对话:结束]\n", a, R[rnd() % 4]);
        } else if (t < 86) {
            /* 因果 */
            printf("[原语:对象] 因为 [原语:对象] %s [原语:对象] 所以 [原语:对象] %s [原语:连接]\n", a, b);
        } else if (t < 92) {
            /* 时间先后 */
            printf("[原语:对象] %s [原语:对象] 在 [原语:对象] %s [原语:对象] 之前 [原语:连接]\n", a, b);
        } else if (t < 96) {
            /* 条件 */
            printf("[原语:对象] 如果 [原语:对象] %s [原语:对象] 那么 [原语:对象] %s [原语:连接]\n", a, b);
        } else if (t < 99) {
            /* 否定关系 */
            printf("[原语:对象] %s [原语:对象] 不 [原语:对象] %s [原语:对象] %s [原语:连接]\n",
                   a, REL[rnd() % NREL], b);
        } else {
            /* 分割/请求 */
            printf("[原语:对象] %s [原语:分割]\n", a);
        }
    }
    return 0;
}
