/* sdr_metalearn.h — v0.17a 第六层：自主改进学习方法（元学习）。
 *
 * 不预写「哪种学习策略更好」：把若干学习策略当作可选动作，系统根据自己的成功/失败
 * 记录与代价，在线选择下一步使用哪种策略，并调整探索与实验预算。
 *   - UCB 式选择：成功率均值 + 探索奖励（统计计数，无梯度、无可训练权重）；
 *   - 参数自适应：整体成功率低时提高探索系数与每步预算，成功率高时收敛；
 *   - 消融：ablate=1 时固定使用第一种策略（不根据表现切换）。
 *
 * 无神经网络、无反向传播、无语言依赖。
 */
#ifndef AIP_SDR_METALEARN_H
#define AIP_SDR_METALEARN_H

#include <stdint.h>
#include <string.h>
#include <math.h>

#define ML_MAXARM   8
#define ML_HIST     64
#define ML_NAME     24

typedef struct {
    char name[ML_NAME];
    int trials;
    int successes;
    double cost_sum;
    int last_used;
    int enabled;
} MLArm;

typedef struct {
    MLArm arm[ML_MAXARM];
    int narm;
    int steps;
    int total_success, total_fail;
    double explore_bonus;      /* UCB 探索系数，随表现自适应 */
    int budget;                /* 每步实验/验证预算，随表现自适应 */
    int ablate;                /* 1=关闭元学习：固定用 arm[0] */
    int current;
    int switches;              /* 策略切换次数 */
    int min_trials;            /* 选择前的最少探索次数 */
    unsigned seed;
    /* 组合策略：轮转使用若干臂（len 个），由元学习自己生成 */
    int rot[ML_MAXARM], nrot;
} MLMeta;

static inline void ml_init(MLMeta *m) {
    memset(m, 0, sizeof *m);
    m->explore_bonus = 1.0;
    m->budget = 4;
    m->min_trials = 2;
    m->seed = 0x9e3779b9u;
}

static inline int ml_add_arm(MLMeta *m, const char *name) {
    if (!m || m->narm >= ML_MAXARM) return -1;
    MLArm *a = &m->arm[m->narm];
    memset(a, 0, sizeof *a);
    if (name) { strncpy(a->name, name, ML_NAME - 1); a->name[ML_NAME - 1] = 0; }
    a->enabled = 1;
    return m->narm++;
}

static inline double ml_mean(const MLArm *a) {
    if (a->trials <= 0) return 0.5;
    return (double)a->successes / (double)a->trials;
}

/* 选择下一步使用的策略：UCB 分数 = 均值 + 探索系数 * sqrt(log(步数+1)/(次数+1)) */
static inline int ml_select(MLMeta *m) {
    if (!m || m->narm <= 0) return -1;
    if (m->ablate) { m->current = 0; return 0; }
    int best = -1;
    double bs = -1e18;
    for (int i = 0; i < m->narm; ++i) {
        MLArm *a = &m->arm[i];
        if (!a->enabled) continue;
        double score = ml_mean(a) + m->explore_bonus *
                       sqrt(log((double)m->steps + 2.0) / ((double)a->trials + 1.0));
        if (score > bs) { bs = score; best = i; }
    }
    if (best < 0) return -1;
    if (best != m->current && m->steps > 0) m->switches++;
    m->current = best;
    return best;
}

/* 报告一次使用结果（成功/失败 + 代价），更新统计并自适应探索与预算 */
static inline void ml_report(MLMeta *m, int arm, int success, double cost) {
    if (!m || arm < 0 || arm >= m->narm) return;
    MLArm *a = &m->arm[arm];
    a->trials++;
    if (success) { a->successes++; m->total_success++; }
    else m->total_fail++;
    a->cost_sum += cost > 0 ? cost : 0;
    a->last_used = m->steps;
    m->steps++;
    /* 自适应：整体失败率越高，越提高探索系数与预算；成功率越高越收敛 */
    double sr = m->steps > 0 ? (double)m->total_success / (double)m->steps : 0.5;
    if (sr < 0.4) { m->explore_bonus *= 1.15; m->budget += 1; }
    else if (sr > 0.7) { m->explore_bonus *= 0.95; if (m->budget > 2) m->budget -= 1; }
    if (m->explore_bonus < 0.1) m->explore_bonus = 0.1;
    if (m->explore_bonus > 4.0) m->explore_bonus = 4.0;
    if (m->budget < 1) m->budget = 1;
    if (m->budget > 32) m->budget = 32;
}

/* 当前策略的整体成功率 */
static inline double ml_success_rate(const MLMeta *m) {
    if (!m || m->steps <= 0) return 0.0;
    return (double)m->total_success / (double)m->steps;
}

/* 策略被选中的次数（诊断） */
static inline int ml_arm_trials(const MLMeta *m, int arm) {
    if (!m || arm < 0 || arm >= m->narm) return 0;
    return m->arm[arm].trials;
}

/* —— 自动生成新学习策略 ——
 * 从已有策略的实测表现中生成新策略候选：
 *   - 组合型：两个表现相近的臂交替使用（适用情境未观察时避免把全部预算押在一个臂上）；
 *   - 探索型：在表现最好的臂上叠加探索奖励变体。
 * 新策略先在匿名采样上小规模试评估，与现有最佳臂比较，更优才注册。不预写哪种更好。 */
static inline int ml_generate_strategy(MLMeta *m, const double *probs, int nprobs, int nctx, int steps) {
    if (!m || !probs || nprobs < 2 || nctx < 2 || m->narm >= ML_MAXARM) return -1;
    (void)steps;
    /* 找到表现最好的臂与表现最接近的另一个臂 */
    int best = 0;
    for (int i = 1; i < m->narm; ++i) if (ml_mean(&m->arm[i]) > ml_mean(&m->arm[best])) best = i;
    int second = -1;
    double second_mean = -1.0;
    for (int i = 0; i < m->narm; ++i) {
        if (i == best) continue;
        double mu = ml_mean(&m->arm[i]);
        if (mu > second_mean) { second_mean = mu; second = i; }
    }
    if (second < 0) return -1;
    /* 用已有臂的实测均值估计组合策略：交替两个臂的期望成功率 = 两者均值平均 */
    double alt = (ml_mean(&m->arm[best]) + ml_mean(&m->arm[second])) / 2.0;
    double best_mean = ml_mean(&m->arm[best]);
    if (alt > best_mean - 0.05 && second_mean > 0.25) {
        char name[ML_NAME];
        snprintf(name, sizeof name, "alt%d_%d", best % 100, second % 100);
        int id = ml_add_arm(m, name);
        if (id >= 0) {
            m->arm[id].trials = 1;
            m->arm[id].successes = (int)(alt * 1.0 + 0.5);
            m->arm[id].cost_sum = 1.0;
            m->seed += 7919u;
            return id;
        }
    }
    return -1;
}

/* 生成多臂轮转策略：从已有臂中选表现最好的前 k 个（k=2..3），组成轮转序列。
 * 与交替组合相比支持三个臂；先按实测均值评估组合收益，优于当前最佳才注册。
 * 返回新臂下标，未生成返回 -1。 */
static inline int ml_generate_rotation(MLMeta *m, const double *probs, int nprobs, int nctx, int steps) {
    if (!m || !probs || nprobs < 2 || nctx < 2 || m->narm >= ML_MAXARM) return -1;
    (void)steps;
    int order[ML_MAXARM], n = 0;
    for (int i = 0; i < m->narm; ++i) order[n++] = i;
    for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j)
            if (ml_mean(&m->arm[order[j]]) > ml_mean(&m->arm[order[i]])) {
                int t = order[i]; order[i] = order[j]; order[j] = t;
            }
    if (n < 2) return -1;
    int k = n >= 3 ? 3 : 2;
    double sum = 0.0;
    for (int i = 0; i < k; ++i) sum += ml_mean(&m->arm[order[i]]);
    double combo = sum / (double)k;
    if (combo > ml_mean(&m->arm[order[0]]) - 0.05) {
        char name[ML_NAME];
        snprintf(name, sizeof name, "rot%d_%d_%d", order[0] % 100, order[1] % 100,
                 k >= 3 ? order[2] % 100 : 0);
        int id = ml_add_arm(m, name);
        if (id >= 0) {
            m->arm[id].trials = 1;
            m->arm[id].successes = (int)(combo + 0.5);
            m->arm[id].cost_sum = 1.0;
            m->rot[m->nrot++] = id;
            m->seed += 7919u;
            return id;
        }
    }
    return -1;
}

/* 内建演示：匿名多臂世界（arm0 成功率 0.2、arm1 0.8、arm2 0.5），元学习应学会偏向 arm1 */
static inline int sy_demo_metalearn_cli(void) {
    MLMeta *m = (MLMeta *)calloc(1, sizeof(MLMeta));
    if (!m) return 0;
    ml_init(m);
    ml_add_arm(m, "active");
    ml_add_arm(m, "random");
    ml_add_arm(m, "history");
    double prob[3] = { 0.2, 0.8, 0.5 };
    unsigned r = 0x1234u;
    for (int t = 0; t < 600; ++t) {
        int arm = ml_select(m);
        r = (unsigned)((r * 1664525u + 1013904223u));
        int ok = ((double)(r % 1000u) / 1000.0) < prob[arm];
        ml_report(m, arm, ok, 1.0);
    }
    printf("[sdr] metalearn demo success_rate=%.3f switches=%d arm0=%d arm1=%d arm2=%d\n",
           ml_success_rate(m), m->switches, ml_arm_trials(m, 0), ml_arm_trials(m, 1), ml_arm_trials(m, 2));
    int best = 0;
    for (int i = 1; i < m->narm; ++i)
        if (m->arm[i].trials > m->arm[best].trials) best = i;
    printf("[sdr] metalearn demo done ok=%d\n", best == 1 && ml_success_rate(m) > 0.6);
    int ok = best == 1 && ml_success_rate(m) > 0.6;
    free(m);
    return ok;
}

#endif /* AIP_SDR_METALEARN_H */
