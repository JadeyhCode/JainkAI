/* v0.17pre 多跳中介因果分解验证：完全中介 / 部分中介 / fork 混杂 三类对照。 */
#define _POSIX_C_SOURCE 200809L
#include "../sdr_mediate.h"
#include <stdio.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

/* 嵌套干预数据生成器：给定 do(X=x) 和可选的固定中介 m_fix，模拟中介自然传导与终点输出 */
typedef void (*md_sim_fn)(int do_x, int m_fixed, int m_val, int *m_out, int *y_out, void *ctx);

static void run_samples(MDStore *s, int m_idx, md_sim_fn sim, void *ctx) {
    /* 1) 非嵌套 do(X) */
    for (int x = 0; x <= 1; ++x)
        for (int r = 0; r < 40; ++r) {
            int m[MD_MAXM] = {0}, y[MD_MAXY] = {0};
            sim(x, -1, 0, m, y, ctx);
            md_record(s, x, m, y);
        }
    /* 2) 嵌套 do(X, M=m_val)：测 m_idx 固定时的传导 */
    for (int x = 0; x <= 1; ++x)
        for (int mv = 0; mv <= 1; ++mv)
            for (int r = 0; r < 30; ++r) {
                int m[MD_MAXM] = {0}, y[MD_MAXY] = {0};
                sim(x, m_idx, mv, m, y, ctx);
                md_record_nested(s, m_idx, x, mv, y);
            }
    /* 同时补全对其它中介（若有多个候选中介）的 X→M 效应已有 m_stat */
}

/* 场景 A：链式完全中介 X → M0 → Y0，X 对 Y0 没有直接效应。 */
static void sim_chain(int do_x, int m_fixed, int m_val, int *m_out, int *y_out, void *ctx) {
    (void)ctx;
    int m0 = (m_fixed == 0) ? m_val : do_x;   /* X→M0 无噪声（确定性） */
    m_out[0] = m0;
    y_out[0] = m0;                             /* M0→Y0 确定性 */
}

/* 场景 B：部分中介：X 直接 → Y0（直接贡献）+ 经 M0 间接 → Y0（间接贡献） */
static void sim_partial(int do_x, int m_fixed, int m_val, int *m_out, int *y_out, void *ctx) {
    (void)ctx;
    int m0 = (m_fixed == 0) ? m_val : do_x;
    m_out[0] = m0;
    y_out[0] = (do_x || m0) ? 1 : 0;           /* Y0 = X OR M0：既有直接也有中介 */
}

int main(void) {
    /* —— 1. 完全中介链 —— */
    MDStore s1; md_init(&s1, 1, 1);
    run_samples(&s1, 0, sim_chain, NULL);
    MDDecomp d1 = md_decompose(&s1, 0);
    printf("  chain: TE=%.3f DE=%.3f IE=%.3f type=%d best_m=%d\n",
           d1.te, d1.de, d1.ie, d1.type, d1.best_m);
    check(d1.type == MD_FULL_MEDIATION && d1.best_m == 0, "链式 X→M→Y 识别为完全中介");
    check(d1.te > 0.9 && d1.de == 0.0 && d1.ie > 0.8, "总效应≈1、残余直接效应=0、间接效应≈1");

    /* —— 2. 部分中介（直接与中介并存） —— */
    MDStore s2; md_init(&s2, 1, 1);
    run_samples(&s2, 0, sim_partial, NULL);
    MDDecomp d2 = md_decompose(&s2, 0);
    printf("  partial: TE=%.3f DE=%.3f IE=%.3f type=%d\n", d2.te, d2.de, d2.ie, d2.type);
    check(d2.type == MD_PARTIAL_MEDIATION && d2.best_m == 0, "直接+中介并存识别为部分中介");
    check(d2.ie > 0.3 && d2.de > 0.1, "部分中介的间接效应与残余直接效应均非零");

    /* —— 3. fork 混杂：被动共现强但 do(X) 下 Y 不变 —— */
    MDStore s3; md_init(&s3, 1, 1);
    for (int r = 0; r < 40; ++r) {
        /* 模拟两次独立的 do(X=1) 与 do(X=0)：Y 的分布都各半，与 X 无关 */
        int y1[1] = { r % 2 };
        int m1[1] = { r % 2 };
        md_record(&s3, 1, m1, y1);
        md_record(&s3, 0, m1, y1);
    }
    double te3 = md_total_effect(&s3, 0);
    MDDecomp d3 = md_decompose(&s3, 0);
    printf("  fork confounder: do TE=%.3f type=%d\n", te3, d3.type);
    check(d3.type == MD_NONE && te3 < 0.1, "fork 混杂下 do(X) 不改变 Y，不误判为中介或因果");


    /* —— 4. 多中介竞争：有两个候选中介 M0（无关）与 M1（真中介） —— */
    MDStore s4; md_init(&s4, 2, 1);
    for (int x = 0; x <= 1; ++x)
        for (int r = 0; r < 40; ++r) {
            int m[2] = { r % 2, x };        /* M0 随机无关，M1 = X */
            int y[1] = { m[1] };             /* Y = M1 */
            md_record(&s4, x, m, y);
        }
    /* 对 M0 做嵌套干预（验证它不是传导通道） */
    for (int x = 0; x <= 1; ++x) for (int mv = 0; mv <= 1; ++mv)
        for (int r = 0; r < 30; ++r) {
            int m1 = x; (void)m1;
            int y[1] = { x };                /* 固定 M0 不改变 Y（Y 由 M1=X 决定） */
            md_record_nested(&s4, 0, x, mv, y);
        }
    MDDecomp d4 = md_decompose(&s4, 0);
    printf("  two-mediator (no nested on M1 yet): type=%d best_m=%d de=%.3f\n", d4.type, d4.best_m, d4.de);
    /* 再对 M1 做嵌套干预（此时两中介都有 nested 数据，竞争选择） */
    for (int x = 0; x <= 1; ++x) for (int mv = 0; mv <= 1; ++mv)
        for (int r = 0; r < 30; ++r) {
            int y[1] = { mv };               /* 固定 M1 后 Y=M1，不受 X 或 M0 影响 */
            md_record_nested(&s4, 1, x, mv, y);
        }
    MDDecomp d4b = md_decompose(&s4, 0);
    printf("  two-mediator (both nested): TE=%.3f DE=%.3f IE=%.3f best_m=%d type=%d\n",
           d4b.te, d4b.de, d4b.ie, d4b.best_m, d4b.type);
    check(d4b.best_m == 1 && d4b.type == MD_FULL_MEDIATION, "多中介竞争正确选中真中介 M1（剔除无关 M0）");

    printf("sdr_mediate: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
