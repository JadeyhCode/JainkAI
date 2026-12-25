/* v0.17pre：层次概念预测——把高频二元组压成概念，在概念层预测下一项。
 * 检验「自主发明中间概念」是否带来泛化/规模收益。同一 SDR+联想机制。 */
#include "../sdr.h"
#include "../am.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

/* 概念 = 高频二元组；返回概念名 "wA_wB"。 */
static char bigrams[4096][48];
static int nb = 0;
static int bcount[4096];
static int bid(const char *a, const char *b) {
    char key[48]; snprintf(key, sizeof key, "%s_%s", a, b);
    for (int i = 0; i < nb; ++i) if (!strcmp(bigrams[i], key)) return i;
    if (nb >= 4096) return -1;
    snprintf(bigrams[nb], 48, "%s", key);
    return nb++;
}

int main(void) {
    FILE *f = fopen("corpus/seed_full.txt", "rb");
    if (!f) { printf("  skip: no corpus\n"); return 0; }
    /* 第一遍：统计高频二元组（阈值 3）。 */
    char line[4096], prev[24] = "";
    while (fgets(line, sizeof line, f)) {
        for (char *t = strtok(line, " \t\r\n"); t; t = strtok(NULL, " \t\r\n")) {
            if (t[0] == '[') continue;
            if (prev[0]) {
                int id = bid(prev, t);
                if (id >= 0) bcount[id]++;
            }
            snprintf(prev, sizeof prev, "%s", t);
        }
    }
    int high = 0;
    for (int i = 0; i < nb; ++i) if (bcount[i] >= 3) high++;
    printf("  bigrams=%d high_freq=%d\n", nb, high);
    check(nb > 100 && high > 20, "统计到高频二元组");

    /* 第二遍：词级与概念级（用高频二元组替换）分别在线预测。 */
    rewind(f);
    Am mw, mc; check(am_init(&mw, SDR_DIM) && am_init(&mc, SDR_DIM), "初始化两个记忆");
    Sdr hw[4], hc[4], cur, ctx, pred;
    int have = 0, tot = 0, hit = 0, tot_c = 0, hit_c = 0;
    prev[0] = 0;
    while (fgets(line, sizeof line, f)) {
        for (char *t = strtok(line, " \t\r\n"); t; t = strtok(NULL, " \t\r\n")) {
            if (t[0] == '[') continue;
            /* 词级 */
            sdr_encode_comp(t, &cur);
            if (have >= 4) {
                sdr_context(hw, 4, &ctx);
                am_predict(&mw, &ctx, &pred);
                hit += sdr_sim(&pred, &cur) > 0.5; tot++;
                am_learn(&mw, &ctx, &cur);
            }
            for (int i = 0; i < 3; ++i) hw[i] = hw[i+1];
            hw[3] = cur; have++;
            /* 概念级：若 prev+t 是高频二元组，则用概念名代替当前词 */
            if (prev[0]) {
                int id = bid(prev, t);
                if (id >= 0 && bcount[id] >= 3) {
                    sdr_encode_comp(bigrams[id], &cur);
                    if (tot_c + 4 >= 4) {
                        sdr_context(hc, 4, &ctx);
                        am_predict(&mc, &ctx, &pred);
                        hit_c += sdr_sim(&pred, &cur) > 0.5; tot_c++;
                        am_learn(&mc, &ctx, &cur);
                    }
                    for (int i = 0; i < 3; ++i) hc[i] = hc[i+1];
                    hc[3] = cur;
                }
            }
            snprintf(prev, sizeof prev, "%s", t);
        }
    }
    fclose(f);
    printf("  word-level acc=%.3f (%d/%d)\n", tot ? (double)hit/tot : 0, hit, tot);
    printf("  concept events=%d concept-level acc=%.3f (%d/%d)\n", tot_c + 4, tot_c ? (double)hit_c/tot_c : 0, hit_c, tot_c);
    check(tot > 1000, "词级样本足够");
    check(tot_c > 1000 && (double)hit_c/tot_c > 0.02, "概念级预测高于随机基线");
    am_free(&mw); am_free(&mc);
    printf("sdr_hier: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
