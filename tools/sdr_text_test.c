/* v0.17pre：真实文本在线预测（词级，上下文窗口）。
 * 同一 SDR+联想机制，无任务专用规则。指标：逐 token 预测准确率。 */
#include "../sdr.h"
#include "../am.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}
#define CTX 4
#define MAXW 20000
static char words[MAXW][24];
static int nw = 0;

int main(void) {
    FILE *f = fopen("corpus/seed_full.txt", "rb");
    if (!f) { printf("  skip: no corpus\n"); return 0; }
    Am m; check(am_init(&m, SDR_DIM), "初始化");
    char line[4096];
    Sdr hist[CTX], cur, ctx, pred;
    int have = 0, total = 0, hit = 0;
    while (fgets(line, sizeof line, f)) {
        for (char *tok = strtok(line, " \t\r\n"); tok; tok = strtok(NULL, " \t\r\n")) {
            if (tok[0] == '[') continue;
            if (nw < MAXW) snprintf(words[nw], 24, "%s", tok);
            nw++;
            sdr_encode_comp(tok, &cur);
            if (have >= CTX) {
                for (int i = 0; i < CTX; ++i) { /* hist[0] 最早 */ }
                sdr_context(hist, CTX, &ctx);
                am_predict(&m, &ctx, &pred);
                int ok = sdr_sim(&pred, &cur) > 0.5;
                hit += ok; total++;
                am_learn(&m, &ctx, &cur);
            }
            for (int i = 0; i < CTX - 1; ++i) hist[i] = hist[i + 1];
            hist[CTX - 1] = cur;
            have++;
            if (total && total % 5000 == 0) printf("  after %d: acc=%.3f\n", total, (double)hit / total);
        }
    }
    fclose(f);
    printf("  words=%d tokens=%d accuracy=%.3f\n", nw, total, total ? (double)hit / total : 0);
    check(total > 1000, "读到足够 token");
    check(total > 0 && (double)hit / total > 0.15, "上下文窗口下真实文本预测高于基线");
    am_free(&m);
    printf("sdr_text: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
