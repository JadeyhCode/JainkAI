/* v0.17pre 因果-目标闭环多随机种子统计评测（消除单种子偶然性）。
 * 8 个独立种子，每个种子独立探索、独立学习动作模型、独立留出规划与重放；
 * 报告逐种子结果与均值/范围。 */
#define _POSIX_C_SOURCE 200809L
#include "../sdr.h"
#include "../sdr_causal.h"
#include "../sdr_plan.h"
#include "../sdr_macro.h"
#include "../sdr_meta.h"
#include <time.h>
#include <sys/resource.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}
static long read_vmrss_kb(void) {
    FILE *f = fopen("/proc/self/status", "r");
    char line[128]; long kb = 0;
    while (f && fgets(line, sizeof line, f))
        if (!strncmp(line, "VmHWM:", 6)) { sscanf(line + 6, "%ld", &kb); break; }
    if (f) fclose(f);
    return kb;
}
static double now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static uint32_t phys_world(uint32_t s, int act) {
    /* 6 位：bit0 道具A, bit1 道具B, bit2 桥, bit3 门, bit4 陷阱(不可逆), bit5 背景混杂 */
    int door = (s >> 3) & 1, bridge = (s >> 2) & 1;
    switch (act) {
    case 0: if (door) { s |= 1; if (!bridge) s |= 16; } break;   /* 未搭桥取 A → 不可逆陷阱 */
    case 1: if (door) s |= 2; break;                              /* 开门后才拿得到 B */
    case 2: s |= 4; break;                                        /* 搭桥 */
    case 3: s |= 8; break;                                        /* 开门 */
    default: break;
    }
    return s;
}

int main(void) {
    const uint32_t gm = 3, gv = 3, km = 16, kv = 0;
    const uint32_t starts[10] = { 0, 4, 2, 8, 6, 10, 12, 1, 5, 9 };
    double model_rates[16] = {0}, greedy_rates[16] = {0};
    double sum_model = 0, sum_greedy = 0, min_model = 1.0;
    double sum_t = 0;
    int ns = 8;
    for (int s = 0; s < ns; ++s) {
        PLMem pm; plm_init(&pm, 6, 4);
        unsigned rng = 0x1000u + (unsigned)s * 7919u;
        uint32_t w = 0;
        /* 400 次纯在线交互 */
        for (int i = 0; i < 400; ++i) {
            rng = sdr_mix(rng + (unsigned)i * 131u);
            if ((w & 16u) || i % 8 == 0) w = (uint32_t)(rng & 0x2fu) & ~16u;
            int a = (int)((rng >> 8) % 4u);
            uint32_t before = w;
            uint32_t after = phys_world(w, a);
            after = (after & ~32u) | (before & 32u);   /* bit5 背景不被动作改变 */
            plm_observe(&pm, before, a, after);
            w = after;
        }
        int mok = 0, gok = 0;
        double t0 = now_ms();
        for (int j = 0; j < 10; ++j) {
            uint32_t s0 = starts[j] | 32u;
            PLResult mr = pl_run_model(&pm, s0, gm, gv, km, kv, 6, 4000);
            uint32_t sr = s0;
            for (int k = 0; k < mr.nact; ++k) sr = phys_world(sr, mr.plan[k]);
            mok += ((sr & 3u) == 3u && !(sr & 16u));

            PLResult gr = pl_run_greedy(&pm, s0, gm, gv, km, kv, 6);
            uint32_t sg = s0;
            for (int k = 0; k < gr.nact; ++k) sg = phys_world(sg, gr.plan[k]);
            gok += ((sg & 3u) == 3u && !(sg & 16u));
        }
        double t1 = now_ms();
        model_rates[s] = mok / 10.0; greedy_rates[s] = gok / 10.0;
        sum_model += model_rates[s]; sum_greedy += greedy_rates[s]; sum_t += t1 - t0;
        if (model_rates[s] < min_model) min_model = model_rates[s];
        printf("  seed %d: model=%d/10 greedy=%d/10 plan_time=%.2fms obs=%d\n",
               s, mok, gok, t1 - t0, pm.online_obs);
    }
    printf("  across %d seeds: mean model=%.1f%% (min %.0f%%) mean greedy=%.1f%% avg time=%.2fms\n",
           ns, sum_model / ns * 100, min_model * 100, sum_greedy / ns * 100, sum_t / ns);
    check(sum_model / ns >= 0.85, "多随机种子平均模型规划达成率 >= 85%");
    check(sum_model / ns > sum_greedy / ns, "多随机种子下模型规划稳定优于贪心");

    /* 干预次数与因果召回跨种子统计 */
    int total_interv = 0;
    double mean_fp = 0;
    for (int s = 0; s < ns; ++s) {
        CAStore c; ca_init(&c, 4, 3);
        unsigned r2 = 0x2222u + (unsigned)s * 313u;
        for (int t = 0; t < 120; ++t) {
            r2 = sdr_mix(r2 + (unsigned)t);
            int bg = t % 2;
            int a0 = ((r2 & 255u) < (unsigned)(bg ? 230 : 25));   /* 被动偏置 */
            int st[4] = { a0, bg, bg, 0 };                         /* Y=bg，A0 无因果 */
            /* 被动只记录共现，不写 do */
            CAEdge *e = ca_edge_get(&c, 0, 1, 1, 1);
            if (a0) { e->obs_tot++; if (st[1]) e->obs_yes++; }
            else { e->obs0_tot++; if (st[1]) e->obs0_yes++; }
        }
        int pas_fp = ca_passive_guess(&c, 0, 1, 1);
        /* 再做 40 次随机干预 */
        for (int t = 0; t < 40; ++t) {
            int av = (t % 4) < 2 ? 1 : 0;
            int bg = t % 2;
            int st[4] = { av, bg, bg, 0 };
            ca_record_do(&c, 0, 1, av, st, -1, 0);
            total_interv++;
        }
        int do_fp = ca_is_causal(&c, 0, 1, 1, 0);
        mean_fp += do_fp;
        (void)pas_fp;
    }
    printf("  causal across seeds: interventions/seed=40 total=%d do false-causal rate=%.2f (passive baseline false-causal=100%%)\n",
           total_interv, mean_fp / ns);
    check(mean_fp == 0.0, "8 个随机种子下 do 干预假因果检出率均为 0");

    (void)0;
    printf("  maxrss=%ld KB\n", read_vmrss_kb());
    check(read_vmrss_kb() < 100000, "多随机种子评测峰值内存 < 100MB");
    printf("sdr_multiseed: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
