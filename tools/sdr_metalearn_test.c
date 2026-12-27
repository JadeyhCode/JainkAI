/* 第六层：自主改进学习方法（元学习）——匿名多臂世界，不预写策略优劣。 */
#include "../sdr.h"
#include "../sdr_metalearn.h"
#include <stdio.h>
#include <math.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

typedef struct {
    double prob[3];
    unsigned r;
} Bandit;

static int bandit_play(Bandit *b, int arm) {
    b->r = b->r * 1664525u + 1013904223u;
    return ((double)(b->r % 1000u) / 1000.0) < b->prob[arm];
}

/* 1. 元学习：学会偏向高成功率策略 */
static void test_meta_learns_best(void) {
    MLMeta *m = (MLMeta *)calloc(1, sizeof(MLMeta));
    ml_init(m);
    ml_add_arm(m, "active");
    ml_add_arm(m, "random");
    ml_add_arm(m, "history");
    Bandit b = { { 0.2, 0.8, 0.5 }, 0x1234u };
    for (int t = 0; t < 600; ++t) {
        int arm = ml_select(m);
        ml_report(m, arm, bandit_play(&b, arm), 1.0);
    }
    printf("  [info] meta: arm0=%d arm1=%d arm2=%d rate=%.3f switches=%d\n",
           ml_arm_trials(m, 0), ml_arm_trials(m, 1), ml_arm_trials(m, 2),
           ml_success_rate(m), m->switches);
    check(ml_arm_trials(m, 1) > ml_arm_trials(m, 0), "元学习更多选择高成功率策略");
    check(ml_success_rate(m) > 0.6, "元学习整体成功率高于固定策略的 0.2");
    check(m->switches >= 1, "根据表现发生过策略切换");
    free(m);
}

/* 2. 消融：关闭元学习（固定 arm0）成功率明显更低 */
static void test_meta_ablation(void) {
    MLMeta *m = (MLMeta *)calloc(1, sizeof(MLMeta));
    ml_init(m);
    ml_add_arm(m, "active");
    ml_add_arm(m, "random");
    ml_add_arm(m, "history");
    m->ablate = 1;
    Bandit b = { { 0.2, 0.8, 0.5 }, 0x1234u };
    for (int t = 0; t < 600; ++t) {
        int arm = ml_select(m);
        ml_report(m, arm, bandit_play(&b, arm), 1.0);
    }
    printf("  [info] ablate: arm0=%d arm1=%d rate=%.3f\n",
           ml_arm_trials(m, 0), ml_arm_trials(m, 1), ml_success_rate(m));
    check(ml_arm_trials(m, 0) == 600, "关闭元学习后固定使用第一种策略");
    check(ml_success_rate(m) < 0.35, "固定策略成功率明显低于元学习");
    free(m);
}

/* 3. 参数自适应：失败多时提高探索系数与预算，成功多时收敛 */
static void test_meta_adapts_params(void) {
    MLMeta *m = (MLMeta *)calloc(1, sizeof(MLMeta));
    ml_init(m);
    ml_add_arm(m, "a");
    ml_add_arm(m, "b");
    double eb0 = m->explore_bonus;
    int b0 = m->budget;
    for (int t = 0; t < 20; ++t) ml_report(m, 0, 0, 1.0);   /* 连续失败 */
    check(m->explore_bonus > eb0 && m->budget > b0, "失败后提高探索系数与预算");
    double eb1 = m->explore_bonus;
    int b1 = m->budget;
    for (int t = 0; t < 200; ++t) ml_report(m, 0, 1, 1.0);  /* 连续成功 */
    check(m->explore_bonus < eb1 && m->budget < b1, "成功后收敛探索系数与预算");
    check(m->budget >= 1 && m->explore_bonus >= 0.1, "参数保持在下界之上");
    free(m);
}

int main(void) {
    printf("== 第六层：自主改进学习方法 ==\n");
    test_meta_learns_best();
    test_meta_ablation();
    test_meta_adapts_params();
    if (fails) { printf("FAIL sdr_metalearn (%d)\n", fails); return 1; }
    printf("PASS sdr_metalearn\n");
    return 0;
}
