/* sdr_closed.h — v0.17pre 统一闭环控制器：模型预测 → 台账登记 → 真实执行 → 对账 → 偏差重规划。
 *
 * 把 M1/M2/M3 串成一个单对象 AgentLoop：
 *   - 内部持有在线动作模型 PLMem、因果库 CAStore、宏概念库 MacroStore、预测台账 MTMeta；
 *   - 面对目标 `(gm, gv, km, kv)`，先在临时模拟中规划；
 *   - 逐个执行计划动作前，先用当前模型预测该动作后的状态，写入预测台账；
 *   - 真实环境执行后拿到 next_state，按台账 ID 对账：
 *       · 完全一致 → 通过 plm_observe 确认经验计数；
 *       · 不一致 → 把真实 (prev, act, next) 作为在线观察写回模型（plm_observe 更新条件规则），
 *         记录偏差事件，触发**基于当前真实状态的重规划**（不盲目继续执行旧计划）。
 *   全过程纯局部计数与确定性合一，无神经网络、无梯度、无语言。
 */
#ifndef AIP_SDR_CLOSED_H
#define AIP_SDR_CLOSED_H

#include "sdr_causal.h"
#include "sdr_plan.h"
#include "sdr_macro.h"
#include "sdr_meta.h"

typedef struct {
    PLMem model;
    CAStore causal;
    MacroStore macro;
    MTMeta meta;
    int interventions;
    int replans;                /* 因偏差触发的重规划次数 */
    int plan_exec_steps;        /* 实际执行的动作步数 */
    int surprises;              /* 预测偏差次数 */
    int ledgers_ok, ledgers_bad;
} ClosedLoop;

static inline void cl_init(ClosedLoop *c, int nbits, int nact, int nvar) {
    memset(c, 0, sizeof *c);
    plm_init(&c->model, nbits, nact);
    ca_init(&c->causal, nvar > CA_MAXVAR ? CA_MAXVAR : nvar, nact > CA_MAXACT ? CA_MAXACT : nact);
    mc_init(&c->macro);
    mt_init(&c->meta);
}

/* 在线观察一次交互：同时更新动作模型与因果共现统计 */
static inline void cl_observe(ClosedLoop *c, uint32_t before, int act, uint32_t after) {
    plm_observe(&c->model, before, act, after);
    int st[CA_MAXVAR];
    int nvar = c->causal.nvar > 16 ? 16 : c->causal.nvar;
    for (int i = 0; i < nvar; ++i) st[i] = (int)((after >> i) & 1);
    ca_observe(&c->causal, st);
    (void)before;
}

/* 执行一次主动干预并记录因果 do 证据 */
static inline void cl_intervene(ClosedLoop *c, int act_id, int val, uint32_t before, uint32_t after) {
    int st[CA_MAXVAR];
    int nvar = c->causal.nvar > 16 ? 16 : c->causal.nvar;
    for (int i = 0; i < nvar; ++i) st[i] = (int)((after >> i) & 1);
    ca_record_do(&c->causal, act_id, 1, val, st, -1, 0);
    cl_observe(c, before, act_id, after);
    c->interventions++;
}

/* 闭环执行目标：exec_cb 是真实环境回调（返回执行动作后的真实状态）。
 * 最多尝试 max_attempts 次重规划（防止无限重试）。返回最终是否在真实世界达成目标。 */
static inline int cl_pursue_goal(ClosedLoop *c, void *env, pl_exec_fn exec_cb,
                                 uint32_t start, uint32_t gm, uint32_t gv,
                                 uint32_t km, uint32_t kv,
                                 int maxdepth, int budget, int max_attempts) {
    if (!c || !exec_cb) return 0;
    uint32_t cur = start;
    for (int attempt = 0; attempt < max_attempts; ++attempt) {
        if (pl_goal_met(cur, gm, gv, km, kv)) return 1;
        PLResult r = pl_run_model(&c->model, cur, gm, gv, km, kv, maxdepth, budget);
        if (!r.found) {
            /* 当前模型无法规划到目标：执行一次最小代价的环境探索（尝试一个能让状态变化的动作）
             * 以补齐当前状态下的模型经验，再进入下一轮重规划。 */
            int picked = -1;
            uint32_t best_nx = cur;
            /* 优先挑「预测会产生状态变化」的动作；其次挑当前状态没见过的动作 */
            for (int pass = 0; pass < 2 && picked < 0; ++pass) {
                for (int a = 0; a < c->model.nact; ++a) {
                    uint32_t nx;
                    int known = plm_predict(&c->model, cur, a, &nx, NULL);
                    if (pass == 0 && (!known || nx == cur)) continue;
                    if (pass == 1 && nx == cur) continue;
                    picked = a; best_nx = nx; break;
                }
            }
            if (picked < 0) {
                /* 全部已知动作在当前状态都无变化：选一个很久未在该状态执行的动作盲探 */
                picked = (int)(cur % (uint32_t)(c->model.nact > 0 ? c->model.nact : 1));
                plm_predict(&c->model, cur, picked, &best_nx, NULL);
            }
            uint32_t lid = mt_log_predict_full(&c->meta, cur, best_nx);
            uint32_t real_next = exec_cb(env, picked);
            mt_feedback_full(&c->meta, lid, real_next);
            plm_observe(&c->model, cur, picked, real_next);
            c->plan_exec_steps++;
            if (real_next != cur) c->surprises++;
            cur = real_next;
            c->replans++;
            continue;
        }
        if (attempt > 0) c->replans++;
        /* 逐动作执行 + 台账登记/对账 */
        int deviated = 0;
        for (int i = 0; i < r.nact; ++i) {
            int act = r.plan[i];
            uint32_t pred_next = cur;
            int known_pred = plm_predict(&c->model, cur, act, &pred_next, NULL);
            /* 先写台账、后执行 */
            uint32_t lid = mt_log_predict_full(&c->meta, cur, pred_next);
            uint32_t real_next = exec_cb(env, act);
            c->plan_exec_steps++;
            int fb = mt_feedback_full(&c->meta, lid, real_next);
            /* 模型在线学习真实转移 */
            plm_observe(&c->model, cur, act, real_next);
            if (!known_pred || fb == 0) {
                c->surprises++;
                deviated = 1;
                cur = real_next;
                break;   /* 出现偏差立即停止旧计划，进入下一轮重规划 */
            }
            cur = real_next;
            if (pl_goal_met(cur, gm, gv, km, kv)) { c->ledgers_ok++; return 1; }
        }
        c->ledgers_bad++;
        if (!deviated) {
            /* 计划完整执行完但未达目标（说明模型有未知区域），再迭代时已有新观测 */
        }
    }
    return pl_goal_met(cur, gm, gv, km, kv);
}

#endif /* AIP_SDR_CLOSED_H */
