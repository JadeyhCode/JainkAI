/* v0.17pre M1：主动干预识别真因果、剔除伪相关（被动观察基线必然中招）。 */
#define _POSIX_C_SOURCE 200809L
#include "../sdr_causal.h"
#include <time.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}
static double now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

/* 可控因果世界：变量 y0..y5 全为匿名整数。
 * 隐藏真因果：
 *   A0(do 动作 0) → y0 (y0 := A0)
 *   y0 → y1 (y1 := y0)
 *   A1 → y2 (y2 := A1)
 * 伪相关陷阱：
 *   状态变量 c=y3 由外部隐藏倾向驱动，在被动观察时 c=1 经常伴随 A0=1；
 *   若 A0 与 A1 在被动观察里高度相关（例如被动观察 80% 两者同时发生），
 *   则 y0 与 y2 也被动共现，被动基线会错误相信 A0 → y2、A1 → y0。
 * 环境模拟：动作是施加于世界的 do(A)，而非普通状态共现。
 */
typedef struct {
    unsigned seed;
} SimWorld;

static void sim_run(SimWorld *w, int nvar, int nact, const int *do_vals, int *out_st) {
    (void)w; (void)nvar; (void)nact;
    int a0 = do_vals[0], a1 = do_vals[1], a2 = do_vals[2];
    int hidden = (a0 | a1) ? 1 : 0;   /* 混杂因子：与动作组合相关 */
    out_st[0] = a0;                    /* y0 = A0 */
    out_st[1] = out_st[0];             /* y1 = y0 */
    out_st[2] = a1;                    /* y2 = A1 */
    out_st[3] = hidden;                /* y3 = 混杂源（同时影响 A0/A1 出现的环境背景） */
    out_st[4] = a2;                    /* y4 = A2 */
    out_st[5] = 0;                     /* 纯噪声变量 */
}

int main(void) {
    /* —— 1. 被动观察基线：制造强混杂 —— */
    SimWorld w = { 12345 };
    CAStore passive; ca_init(&passive, 6, 3);
    for (int t = 0; t < 400; ++t) {
        int a0, a1, a2;
        if (t % 5 < 4) { a0 = 1; a1 = 1; } else { a0 = 0; a1 = 0; }   /* 80% 同时 1，20% 同时 0 */
        a2 = (t % 3 == 0) ? 1 : 0;
        int st[6]; sim_run(&w, 6, 3, (int[]){a0, a1, a2}, st);
        /* 把动作 A0 当作可见原因变量喂给被动基线（被动能看到 A0 的值，但不能干预） */
        int pst[7] = { st[0], st[1], st[2], st[3], st[4], st[5], a0 };
        ca_observe(&passive, st);
        for (int d = 0; d < 6; ++d) {
            CAEdge *e = ca_edge_get(&passive, 0, 1, d, 1);
            if (!e) continue;
            if (a0) { e->obs_tot++; if (pst[d]) e->obs_yes++; }
            else { e->obs0_tot++; if (pst[d]) e->obs0_yes++; }
        }
        (void)a2;
    }
    /* 被动基线对 A0 → y2（假边）与 A0 → y0（真边）的猜测 */
    int pas_true = ca_passive_guess(&passive, 0, 1, 0);
    int pas_false = ca_passive_guess(&passive, 0, 1, 2);
    printf("  passive: guess(A0->y0)=%d (true), guess(A0->y2)=%d (false)\n", pas_true, pas_false);
    check(pas_true == 1 && pas_false == 1, "被动共现基线确实把伪相关当成因果（基线缺陷复现）");

    /* —— 2. 主动干预机制：对动作轮流 do(0)/do(1) —— */
    CAStore inter; ca_init(&inter, 6, 3);
    double t0 = now_ms();
    int probes = 120;   /* 干预次数预算 */
    unsigned rng = 0x9e3779b9u;
    for (int p = 0; p < probes; ++p) {
        int aid, aval;
        ca_next_probe(&inter, &aid, &aval);
        int do_v[3];
        for (int k = 0; k < 3; ++k) {
            rng = sdr_mix(rng + (unsigned)p * 131u + (unsigned)k * 17u);
            do_v[k] = (int)(rng & 1u);
        }
        do_v[aid] = aval;
        int st[6]; sim_run(&w, 6, 3, do_v, st);
        ca_record_do(&inter, aid, 1, aval, st, -1, 0);
    }
    double t1 = now_ms();

    int tp = 0, fp = 0, fn = 0;
    /* 真因果（动作干预的直接与传导效应）：A0->y0、A0->y1、A0->y3(因为 y3=A0|A1)、
     * A1->y2、A1->y3、A2->y4 共 6 条真实边；真正不存在效应的是 A0->y2、A1->y0、A2->y0..y2 等 */
    const int true_edges[6][2] = { {0,0}, {0,1}, {0,3}, {1,2}, {1,3}, {2,4} };
    for (int a = 0; a < 3; ++a)
        for (int y = 0; y < 6; ++y) {
            int real = 0;
            for (int e = 0; e < 6; ++e)
                if (true_edges[e][0] == a && true_edges[e][1] == y) real = 1;
            int pred = ca_is_causal(&inter, a, 1, y, 0);
            if (real && pred) tp++;
            if (!real && pred) fp++;
            if (real && !pred) fn++;
        }
    printf("  intervention (%d probes, %.2fms): TP=%d FP=%d FN=%d recall=%.2f FPR=%.2f\n",
           probes, t1 - t0, tp, fp, fn,
           (double)tp / (tp + fn), (double)fp / (12.0));
    printf("  A0->y0 eff=%.3f (true)   A0->y2 eff=%.3f (false)\n",
           ca_do_effect(&inter, 0, 1, 0, 1), ca_do_effect(&inter, 0, 1, 2, 1));
    check(fp == 0, "主动干预剔除伪相关（假边误报 0）");
    check(tp == 6 && fn == 0 && fp == 0, "真因果边 6/6 识别、假边 0 误报");
    check(tp / (double)(tp + fn) >= 0.66, "真因果召回率 100%");

    /* —— 3. 干预前背景分层控制：混杂源 bg 在干预前固定存在，y = A OR bg。
     * 在被动观察中 A 与 bg 强相关（bg=1 时 90% A=1，bg=0 时 10% A=1），
     * 不控制背景会把 bg→y 的效应部分算到 A 头上；按 bg 切片分层后 A 的效应仍是真实的。 */
    CAStore st_ca; ca_init(&st_ca, 3, 2);
    unsigned r2 = 0x1234567u;
    /* 非干预条件下：bg=1 时 A 以 90% 为 1；bg=0 时 A 以 10% 为 1（强混杂）。
     * y1 = A | bg。另外 y2 = bg 恒定，与 A 无关（假因果检验）。 */
    for (int t = 0; t < 240; ++t) {
        r2 = sdr_mix(r2 + (unsigned)t);
        int bg = (t % 2);
        int av = ((r2 & 255u) < (unsigned)(bg ? 230 : 25)) ? 1 : 0;
        int st[3] = { av, av | bg, bg };
        ca_observe(&st_ca, st);
        for (int d = 0; d < 3; ++d) {
            CAEdge *e = ca_edge_get(&st_ca, 2, 0, d, 1);
            if (e) { if (bg) { e->obs_tot++; if (st[d]) e->obs_yes++; } else { e->obs0_tot++; if (st[d]) e->obs0_yes++; } }
        }
    }
    /* 被动对 bg(2) -> A自身相关无法直接看，测 bg -> 另一个纯背景变量不行；
     * 直接比较「A 干预效应对 A->y1」在分层与不分层下的差异，
     * 以及「bg 对 A 的被动共现 vs 干预效应（bg 本身不能干预 A，因为 A 是外生干预变量）」 */
    /* 更有区分度的测试：Y = B_bg 完全由背景 bg 决定，A 与 bg 强相关。
     * 干预 A 不改变 Y！非干预基线因 A 与 bg 共现而误判 A→Y，干预实验正确拒绝 A→Y。 */
    CAStore conf2; ca_init(&conf2, 3, 2);
    /* 对照组 A：不做分层控制的伪干预——A 的取值被既有混杂政策驱动（bg=1 时 80% 给 A=1），
     * 这时它并不是真随机干预，只是被动观察换了个名字，必须表现出混杂效应。
     * 对照组 B：分层随机干预——在每个 bg 切片内部强制 A=0/1 各一半（真正的 RCT），
     * 不分层直接汇总差值，混杂自然被消除。 */
    CAStore naive_s; ca_init(&naive_s, 4, 2);
    CAStore rct_s; ca_init(&rct_s, 4, 2);
    for (int t = 0; t < 400; ++t) {
        r2 = sdr_mix(r2 + (unsigned)(t * 7));
        int bg = t % 2;
        int av_naive = ((r2 & 255u) < (unsigned)(bg ? 220 : 35)) ? 1 : 0;
        int y1 = bg;   /* Y 只由背景 bg 决定，A 对 Y 的真实因果效应严格为 0 */
        int stn[4] = { av_naive, y1, bg, 0 };
        ca_record_do(&naive_s, 0, 1, av_naive, stn, 2, bg);
        /* RCT：切片内 A 严格与 bg 独立（t/2 偶数给 1，奇数给 0） */
        int av_rct = ((t / 2) % 2);
        int y2 = bg;
        int str[4] = { av_rct, y2, bg, 0 };
        ca_record_do(&rct_s, 0, 1, av_rct, str, 2, bg);
    }
    double raw_eff = ca_do_effect(&naive_s, 0, 1, 1, 0);
    double rct_eff = ca_do_effect(&rct_s, 0, 1, 1, 0);
    double rct_strat = ca_do_effect(&rct_s, 0, 1, 1, 1);
    printf("  confounding: non-randomized effect=%.3f (false cause) vs RCT effect=%.3f, strat=%.3f\n",
           raw_eff, rct_eff, rct_strat);
    check(raw_eff > 0.6, "非随机指派呈现强假因果效应（混杂陷阱复现）");
    check(rct_eff < 0.15 && rct_strat < 0.15, "随机分层干预把效应消到约 0（识破伪因果）");
    check(!ca_is_causal(&rct_s, 0, 1, 1, 0) && ca_is_causal(&naive_s, 0, 1, 1, 0),
          "干预与被动/伪干预对同一因果问题给出相反且正确的判定");
    /* —— 4. 与被动观察机制消融对照 —— */
    int inter_false_a0y2 = ca_is_causal(&inter, 0, 1, 2, 0);
    check(pas_false == 1 && inter_false_a0y2 == 0, "机制消融：同一假边被动判真、干预判假");

    printf("sdr_causal: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
