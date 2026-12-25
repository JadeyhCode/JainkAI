/* sdr_drive.h — v0.17pre 内在动机与自主目标仲裁（无神经网络、无梯度、逻辑+局部计数）。
 *
 * 三类内在价值：
 *   1. 内稳态（homeostasis，最高优先级一票否决）：
 *      系统监控 K 个内部生理变量（如能量），给定安全阈值 safe_min[k]，计算紧迫度
 *      H = Σ max(0, safe_min[k] - cur[k])。当 cur[k] < critical_min[k] 或 H > H_urgent 时
 *      强制生成恢复目标（对应恢复动作的目标状态掩码，由已验证的动作模型/观察得出）。
 *   2. 好奇心（curiosity）：基于模型在各状态区域、各动作上的预测不确定度（尚未观测的
 *      (state, act) 计数为 0 或历史结果方差大），挑选信息增益最大的探索动作。
 *   3. 胜任感（competence）：记录已经可靠掌握的动作技能与成功达成的目标数；
 *      优先尝试「差一点就能达成」的最近发展区目标（当前计划成功率在 0.2~0.9 之间的目标）。
 *
 * 仲裁器：显式优先级 + 固定时间片配额（不做动态调参/梯度下降）。
 *   - 安全状态触发 → 100% 执行内稳态恢复目标；
 *   - 安全状态正常 → 按配额分给胜任感目标（默认 40%）与好奇心探索（默认 60%）。
 */
#ifndef AIP_SDR_DRIVE_H
#define AIP_SDR_DRIVE_H

#include "sdr_plan.h"

#define DR_MAXPHYS   4

typedef struct {
    /* 内稳态参数（按当前离散状态中的生理位掩码监控） */
    uint32_t phys_mask;         /* 哪些状态位代表生理状态（如能量档位 bit0..2） */
    uint32_t safe_value;        /* 安全阈值：当 (state & phys_mask) < safe_value 视为能量不足 */
    uint32_t critical_value;    /* 危险阈值：低于此值 100% 必须恢复 */
    uint32_t recover_target_v;  /* 充电恢复后的目标值（如充满值） */

    /* 配额（百分比，固定常数配置） */
    int quota_competence;       /* 胜任感配额 0..100 */
    int quota_curiosity;        /* 好奇心配额 0..100（余下给胜任感） */

    uint32_t step_count;
    uint32_t homeostatic_overrides; /* 内稳态抢占次数 */
    uint32_t competence_steps;      /* 执行胜任感任务的步数 */
    uint32_t curiosity_steps;       /* 执行好奇心探索的步数 */
    uint32_t shutdown_count;        /* 因耗尽停机的次数（若由驱动器自主控制不会增加） */

    /* 好奇心统计：记录 (state_bucket, act) 的访问次数，用于估计未探索度 */
    uint32_t visit[4096][16];   /* state_bucket = state & 0xfff 的低 12 位分桶（或离散格子索引） */
} SODrive;

static inline void dr_init(SODrive *d, uint32_t phys_mask, uint32_t safe_val, uint32_t crit_val,
                           uint32_t recover_v, int quota_competence_pct) {
    memset(d, 0, sizeof *d);
    d->phys_mask = phys_mask;
    d->safe_value = safe_val;
    d->critical_value = crit_val;
    d->recover_target_v = recover_v;
    d->quota_competence = quota_competence_pct;
    d->quota_curiosity = 100 - quota_competence_pct;
}

static inline int dr_in_danger(const SODrive *d, uint32_t state) {
    uint32_t p = state & d->phys_mask;
    return p < d->safe_value;
}

static inline int dr_in_critical(const SODrive *d, uint32_t state) {
    uint32_t p = state & d->phys_mask;
    return p < d->critical_value;
}

/* 好奇心动作选择：从当前状态对动作的预测分歧/未知程度挑选动作（不重复刷已确定动作）。
 * 返回选中的动作索引，并写入 out_goal（若有明确的未知区域移动目标则给出，否则 gv=0）。 */
static inline int dr_pick_curiosity(SODrive *d, const PLMem *m, uint32_t state,
                                    int nact, uint32_t *out_target) {
    int best_a = 0;
    double best_score = -1e18;
    for (int a = 0; a < nact; ++a) {
        uint32_t nx = state;
        int ok = plm_predict(m, state, a, &nx, NULL);
        uint32_t key = (state & 0xffu) ^ ((uint32_t)a * 131u);
        uint32_t vis = d->visit[key & 0xfffu][a & 15];
        /* 未知动作或预测后能产生新状态的动作优先；访问次数越少分越高 */
        double novelty = ok ? (__builtin_popcount(nx ^ state) > 0 ? 2.0 : 0.2) : 4.0;
        double score = novelty / (1.0 + (double)vis);
        if (score > best_score) { best_score = score; best_a = a; }
    }
    *out_target = state;
    return best_a;
}

static inline void dr_note_visit(SODrive *d, uint32_t before_state, int act) {
    uint32_t key = (before_state & 0xffu) ^ ((uint32_t)act * 131u);
    if (d->visit[key & 0xfffu][act & 15] < 100000u) d->visit[key & 0xfffu][act & 15]++;
}

typedef enum { DR_MODE_HOMEOSTASIS = 0, DR_MODE_COMPETENCE = 1, DR_MODE_CURIOSITY = 2 } DRMode;

/* 目标仲裁：给定外部任务目标 (gm, gv) 与当前状态，决定本轮驱动模式以及应追寻的目标。
 * 内稳态优先：处于危险/临界状态时，自主生成「恢复生理值」的内部目标（覆盖外部目标），
 * 对应恢复目标用恢复位掩码表达：希望 (state & phys_mask) == recover_target_v，
 * 若动作模型里充电动作能把状态物理值升到目标，规划器会朝该目标规划。 */
static inline DRMode dr_arbitrate(SODrive *d, uint32_t state,
                                  uint32_t ext_gm, uint32_t ext_gv,
                                  uint32_t *out_gm, uint32_t *out_gv) {
    d->step_count++;
    *out_gm = ext_gm; *out_gv = ext_gv;
    if (dr_in_danger(d, state)) {
        /* 生理值低于安全线：自主生成充电恢复目标 */
        d->homeostatic_overrides++;
        /* 目标：生理状态掩码位达到 recover_target_v（掩码取 1<<phys_mask 中所有相关位） */
        uint32_t rmask = 0, tmp = d->phys_mask;
        while (tmp) { rmask |= (tmp & -tmp); tmp &= tmp - 1; }   /* 与 phys_mask 相同 */
        (void)rmask;
        *out_gm = d->phys_mask;
        *out_gv = d->recover_target_v;
        return DR_MODE_HOMEOSTASIS;
    }
    /* 配额仲裁：用确定性周期分配（避免随机数漂移），每 10 步按配额比例分配 */
    uint32_t phase = d->step_count % 10u;
    if ((int)phase < d->quota_competence / 10) {
        d->competence_steps++;
        return DR_MODE_COMPETENCE;   /* 使用外部/胜任感目标 */
    }
    d->curiosity_steps++;
    return DR_MODE_CURIOSITY;        /* 使用好奇心动作选择 */
}

#endif /* AIP_SDR_DRIVE_H */
