/* v0.17pre：真实文本在线预测，am2 后端（倒排索引，规模化）。 */
#include "../sdr.h"
#include "../am.h"
#include "../am2.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

int main(void) {
    FILE *f = fopen("corpus/seed_full.txt", "rb");
    if (!f) { printf("  skip: no corpus\n"); return 0; }
    Am2 m; check(am2_init(&m, 200000), "初始化 am2");
    char line[4096]; Sdr h[4], cur, ctx, pred;
    int have = 0, total = 0, hit = 0;
    while (fgets(line, sizeof line, f)) {
        for (char *t = strtok(line, " \t\r\n"); t; t = strtok(NULL, " \t\r\n")) {
            if (t[0] == '[') continue;
            sdr_encode_comp(t, &cur);
            if (have >= 4) {
                sdr_context(h, 4, &ctx);
                am2_predict(&m, &ctx, &pred);
                hit += sdr_sim(&pred, &cur) > 0.5; total++;
                am2_learn(&m, &ctx, &cur);
            }
            for (int i = 0; i < 3; ++i) h[i] = h[i + 1];
            h[3] = cur; have++;
        }
    }
    fclose(f);
    printf("  am2 text entries=%d tokens=%d acc=%.3f\n", m.n, total, total ? (double)hit / total : 0);
    check(total > 1000, "读到足够 token");
    check(total && (double)hit / total > 0.20, "am2 文本预测高于 20%");
    am2_free(&m);
    printf("sdr_text_am2: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
