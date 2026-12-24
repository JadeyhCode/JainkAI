/* v0.17pre：规模化实测——联想记忆的内存与学习/检索耗时随条目增长。
 * 记录：行数、内存字节、每 1k 次 learn 的耗时、预测耗时。 */
#define _POSIX_C_SOURCE 200809L
#include "../sdr.h"
#include "../am.h"
#include <time.h>

static double now_s(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

int main(void) {
    Am m; if (!am_init(&m, SDR_DIM)) return 1;
    size_t mem = (size_t)SDR_DIM * sizeof(AmRow);
    printf("dim=%d words=%d active=%d\n", SDR_DIM, SDR_WORDS, SDR_ACTIVE);
    printf("memory bytes=%zu (%.2f MB)\n", mem, mem / 1048576.0);
    const int N = 5000;
    char k[32], v[32];
    double t0 = now_s();
    for (int i = 0; i < N; ++i) {
        Sdr x, y;
        snprintf(k, sizeof k, "key%d", i); snprintf(v, sizeof v, "val%d", i);
        sdr_encode(k, &x); sdr_encode(v, &y);
        am_learn(&m, &x, &y);
    }
    double t1 = now_s();
    printf("learn %d pairs: %.3f s (%.1f us/pair)\n", N, t1 - t0, (t1 - t0) * 1e6 / N);
    Sdr q, out; sdr_encode("key1234", &q);
    double t2 = now_s();
    am_predict(&m, &q, &out);
    double t3 = now_s();
    printf("predict: %.3f ms active=%d\n", (t3 - t2) * 1e3, sdr_count(&out));
    /* 内存估算：每行 64*(2+2)+1 字节 ≈ 257 B，8192 行 ≈ 2.1 MB；目标行数线性。 */
    size_t used = 0;
    for (int i = 0; i < SDR_DIM; ++i) if (m.row[i].n) used++;
    printf("rows_used=%zu/%d\n", used, SDR_DIM);
    am_free(&m);
    return 0;
}
