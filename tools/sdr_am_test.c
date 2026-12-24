/* v0.17pre：SDR + 稀疏联想记忆最小验证（无神经网络）。
 * 编译：gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o sdram tools/sdr_am_test.c -lm */
#include "../sdr.h"
#include "../am.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

static double recall(const Am *m, const Sdr *q, const Sdr *want) {
    Sdr out; am_predict(m, q, &out);
    return sdr_sim(&out, want);
}

int main(void) {
    Sdr a, b, c;
    sdr_encode("cat", &a); sdr_encode("cat", &b); sdr_encode("dog", &c);
    check(sdr_count(&a) == SDR_ACTIVE && sdr_overlap(&a, &b) == SDR_ACTIVE, "编码确定且固定激活数");
    check(sdr_sim(&a, &c) < 0.15, "不同符号低相似");

    Am m; check(am_init(&m, SDR_DIM), "联想记忆初始化");
    char k[32], v[32];
    for (int i = 0; i < 20; ++i) {
        Sdr x, y;
        snprintf(k, sizeof k, "key%d", i); snprintf(v, sizeof v, "val%d", i);
        sdr_encode(k, &x); sdr_encode(v, &y);
        am_learn(&m, &x, &y);
    }
    int hit = 0;
    for (int i = 0; i < 20; ++i) {
        Sdr x, y;
        snprintf(k, sizeof k, "key%d", i); snprintf(v, sizeof v, "val%d", i);
        sdr_encode(k, &x); sdr_encode(v, &y);
        if (recall(&m, &x, &y) > 0.5) hit++;
    }
    printf("  assoc recall=%d/20\n", hit);
    check(hit == 20, "20 对关联全部召回");

    Sdr A, B, C, pred;
    sdr_encode("A", &A); sdr_encode("B", &B); sdr_encode("C", &C);
    Am seq; check(am_init(&seq, SDR_DIM), "序列记忆初始化");
    double first = 0, last = 0;
    for (int round = 0; round < 10; ++round) {
        am_learn(&seq, &A, &B);
        am_learn(&seq, &B, &C);
        am_predict(&seq, &A, &pred);
        double s = sdr_sim(&pred, &B);
        if (round == 0) first = s;
        last = s;
    }
    printf("  sequence sim first=%.3f last=%.3f\n", first, last);
    check(last >= first && last > 0.5, "在线预测随经验稳定");

    Sdr q; sdr_encode("key7", &q);
    for (int i = 0; i < SDR_DIM; i += 2) if (sdr_get(&q, i)) q.w[i >> 6] &= ~(1ull << (i & 63));
    Sdr want; sdr_encode("val7", &want);
    double ps = recall(&m, &q, &want);
    printf("  partial cue sim=%.3f\n", ps);
    check(ps > 0.3, "部分线索仍能召回");

    am_decay(&m);
    double after = recall(&m, &want, &want);
    printf("  after decay self sim=%.3f updates=%llu\n", after, (unsigned long long)m.updates);
    am_free(&m); am_free(&seq);
    printf("sdr_am: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
