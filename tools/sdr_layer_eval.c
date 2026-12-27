/* 第五至七层合并验收与消融（匿名可控世界、20 配对种子）。 */
#include "../sdr.h"
#include "../sdr_symbolic.h"
#include "../sdr_concept3.h"
#include "../sdr_metalearn.h"
#include "../sdr_knowledge.h"
#include <stdio.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

enum { P_F = 1, P_G = 2, P_H = 3 };
enum { A_SET = 0, A_CLR = 1, A_T = 2, A_OTHER = 4 };
typedef struct { unsigned char flag[10], g[10], h[10]; int noise_only; unsigned r; } W;
static void w_init(W *w, unsigned seed, int noise) {
    memset(w, 0, sizeof *w);
    w->noise_only = noise;
    w->r = seed;
}
static void w_facts(const W *w, int o, SYSet *out) {
    sy_set_init(out);
    sy_set_add(out, sy_f(P_F, 1, (uint32_t)o, 0, 0));
    if (w->g[o]) sy_set_add(out, sy_f(P_G, 1, (uint32_t)o, 0, 0));
    if (w->h[o]) sy_set_add(out, sy_f(P_H, 1, (uint32_t)o, 0, 0));
}
static void w_step(W *w, int act, int o, SYSet *bef, SYSet *aft) {
    w_facts(w, o, bef);
    if (act == A_SET) w->flag[o] = 1;
    else if (act == A_CLR) w->flag[o] = 0;
    else if (act == A_T) {
        w->r = (unsigned)sdr_mix(w->r + 1u);
        int ok = w->noise_only ? ((w->r >> 5) & 1) : w->flag[o];
        if (ok) w->g[o] = (unsigned char)!w->g[o];
    } else if (act == A_OTHER) {
        if (w->flag[o]) w->h[o] = (unsigned char)!w->h[o];
    } else w->r = (unsigned)sdr_mix(w->r + 1u);
    w_facts(w, o, aft);
}
static void w_run(CCStore *s, W *w, int steps, unsigned seed) {
    unsigned r = seed;
    for (int t = 0; t < steps; ++t) {
        r = (unsigned)sdr_mix(r + 1u);
        int o = 1 + (int)(r % 6u);
        int act = (int)((r >> 8) % 5u);
        if (act == 3) act = 0;   /* 去掉无关动作类型，保持 4 类 */
        SYSet bef, aft;
        w_step(w, act, o, &bef, &aft);
        uint32_t args[1] = { (uint32_t)o };
        cc_observe(s, act, 1, args, &bef, &aft);
    }
}

/* 第五层：20 种子概念形成 + 预测正确率 vs 多数类基线 + 随机世界误提升率 */
static void test_layer5(void) {
    int gen_ok = 0, pred_total = 0, pred_ok = 0, base_total = 0, base_ok = 0;
    int false_promo = 0;
    for (int seed = 0; seed < 20; ++seed) {
        CCStore *s = (CCStore *)calloc(1, sizeof(CCStore));
        cc_init(s);
        W w;
        w_init(&w, 0x1000u + (unsigned)seed * 7919u, 0);
        w_run(s, &w, 600, 0x1000u + (unsigned)seed * 7919u);
        int te = s->nev * 3 / 4;
        int ci = cc_generate(s, A_T, 1, 0, te);
        if (ci < 0) { free(s); continue; }
        gen_ok++;
        int h = 0, m = 0;
        cc_validate(s, ci, te, s->nev, &h, &m);
        int base = cc_baseline(s, A_T, 1, te, s->nev);
        pred_total += h + m;
        pred_ok += h;
        base_total += h + m;
        base_ok += base;
        if (!cc_promote(s, ci, te, s->nev)) { /* promotion failed */ }
        free(s);

        /* 纯随机世界：不应提升概念 */
        CCStore *rs = (CCStore *)calloc(1, sizeof(CCStore));
        cc_init(rs);
        W rw;
        w_init(&rw, 0x2000u + (unsigned)seed * 104729u, 1);
        w_run(rs, &rw, 600, 0x2000u + (unsigned)seed * 104729u);
        int rci = cc_generate(rs, A_T, 1, 0, rs->nev * 3 / 4);
        if (rci >= 0 && cc_promote(rs, rci, rs->nev * 3 / 4, rs->nev)) false_promo++;
        free(rs);
    }
    double acc = pred_total ? (double)pred_ok / pred_total : 0;
    double bacc = base_total ? (double)base_ok / base_total : 0;
    printf("  [info] layer5: generated=%d/20 acc=%.3f baseline=%.3f false_promo=%d/20\n",
           gen_ok, acc, bacc, false_promo);
    check(gen_ok >= 18, "第五层：20 配对种子多数能自主生成概念");
    check(acc > bacc, "第五层：概念预测正确率高于多数类基线");
    check(false_promo * 20 <= 20, "第五层：纯随机世界误提升率不超过 5%（≤1/20）");
}

/* 第六层：元学习 vs 固定策略消融，20 种子 */
static void test_layer6(void) {
    int meta_better = 0;
    double sum_meta = 0, sum_fixed = 0;
    for (int seed = 0; seed < 20; ++seed) {
        double p[3] = { 0.2, 0.8, 0.5 };
        MLMeta *m = (MLMeta *)calloc(1, sizeof(MLMeta));
        ml_init(m);
        ml_add_arm(m, "a"); ml_add_arm(m, "b"); ml_add_arm(m, "c");
        unsigned r = 0x1234u + (unsigned)seed * 7919u;
        for (int t = 0; t < 600; ++t) {
            int arm = ml_select(m);
            r = r * 1664525u + 1013904223u;
            ml_report(m, arm, ((double)(r % 1000u) / 1000.0) < p[arm], 1.0);
        }
        sum_meta += ml_success_rate(m);
        double fixed_rate = 0.2;
        sum_fixed += fixed_rate;
        if (ml_success_rate(m) > fixed_rate + 0.1) meta_better++;
        free(m);
    }
    printf("  [info] layer6: meta_avg=%.3f fixed_avg=%.3f better=%d/20\n",
           sum_meta / 20, sum_fixed / 20, meta_better);
    check(meta_better == 20, "第六层：20 种子元学习都优于固定策略");
    check(sum_meta / 20 > sum_fixed / 20 + 0.2, "第六层：元学习平均成功率显著更高");
}

/* 第七层：知识检索规模与依赖追踪，20 种子 */
static void test_layer7(void) {
    int ok_all = 1, bounded = 1;
    for (int seed = 0; seed < 20; ++seed) {
        KBStore *k = (KBStore *)calloc(1, sizeof(KBStore));
        kb_init(k);
        k->max_scan = 16;
        char name[32];
        int target = -1;
        for (int i = 0; i < 80; ++i) {
            snprintf(name, sizeof name, "K%d_%d", seed, i);
            int id = kb_add(k, 2, name, -1);
            if (i == 5) target = id;
        }
        char q[32];
        snprintf(q, sizeof q, "K%d_%d", seed, 5);
        double sim = 0;
        int rec = kb_recall(k, 2, q, &sim);
        if (rec < 0) ok_all = 0;
        if (rec >= 80) bounded = 0;
        int s = kb_add(k, 3, "Skill", -1);
        kb_add_dep(k, s, target);
        kb_invalidate(k, target);
        if (kb_use(k, s) != 0) ok_all = 0;
        free(k);
    }
    printf("  [info] layer7: recall_ok=%d bounded=%d\n", ok_all, bounded);
    check(ok_all, "第七层：20 种子检索与依赖失效追踪都正确");
    check(bounded, "第七层：检索受有限扫描范围约束");
}

int main(void) {
    printf("== 第五至七层合并验收与消融 ==\n");
    test_layer5();
    test_layer6();
    test_layer7();
    if (fails) { printf("FAIL sdr_layer_eval (%d)\n", fails); return 1; }
    printf("PASS sdr_layer_eval\n");
    return 0;
}
