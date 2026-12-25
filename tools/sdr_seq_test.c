/* v0.17pre：在线序列预测——每步只看上一项预测下一项，边预测边更新。
 * 指标：首次见到某转移时是否已预测正确（不看答案），以及训练后的稳定准确率。
 * 两条互不干扰的序列，用来检验持续学习与抗干扰。 */
#include "../sdr.h"
#include "../am.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

/* 流式跑一个序列：返回 (正确数, 首次见到即正确的数, 总数) */
static void stream(Am *m, const char **seq, int n, int *hit, int *total) {
    Sdr prev, cur, pred;
    sdr_encode(seq[0], &prev);
    for (int i = 1; i < n; ++i) {
        sdr_encode(seq[i], &cur);
        am_predict(m, &prev, &pred);
        int ok = sdr_sim(&pred, &cur) > 0.5;
        (*hit) += ok;
        (*total)++;
        am_learn(m, &prev, &cur);
        prev = cur;
    }
}

int main(void) {
    const char *s1[] = {"a", "b", "c", "d", "a", "b", "c", "d", "a", "b"};
    const char *s2[] = {"x", "y", "z", "x", "y", "z", "x", "y"};
    Am m; check(am_init(&m, SDR_DIM), "初始化");

    /* 第一遍：只有 a->b 在更早的序列里出现过？不，全是新转移。
     * 预测必然错；但学完一遍后，第二遍应全对。 */
    int hit1 = 0, total1 = 0;
    stream(&m, s1, 10, &hit1, &total1);
    stream(&m, s2, 8, &hit1, &total1);
    double first_pass = (double)hit1 / total1;
    printf("  first pass accuracy=%.2f (%d/%d)\n", first_pass, hit1, total1);
    check(first_pass < 0.8, "首遍并非全对（存在需要学的转移）");

    int hit2 = 0, total2 = 0;
    stream(&m, s1, 10, &hit2, &total2);
    stream(&m, s2, 8, &hit2, &total2);
    double second = (double)hit2 / total2;
    printf("  second pass accuracy=%.2f (%d/%d)\n", second, hit2, total2);
    check(second > 0.8, "学一遍后准确率显著提升");

    /* 抗干扰：插入新序列 t->u，旧序列仍应正确。 */
    const char *s3[] = {"t", "u", "t", "u"};
    int h3 = 0, t3 = 0;
    stream(&m, s3, 4, &h3, &t3);
    int h4 = 0, t4 = 0;
    stream(&m, s1, 10, &h4, &t4);
    stream(&m, s2, 8, &h4, &t4);
    double after = (double)h4 / t4;
    printf("  after interference accuracy=%.2f (%d/%d)\n", after, h4, t4);
    check(after > 0.8, "新序列干扰后旧序列仍正确");

    am_free(&m);
    printf("sdr_seq: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
