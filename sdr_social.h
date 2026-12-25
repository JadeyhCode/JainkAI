/* sdr_social.h — v0.17pre 多智能体交互：观察模仿、他者行为建模与联合动作（无神经网络）。
 *
 * 核心约束与机制：
 *   1. 自我模型与他者行为预测模型严格分离（PLMem self_model 与 other_model 分开存储），
 *      防止「把别人能做成的事当成自己做也能成」的自我中心污染；
 *   2. 观察他者：记录他者执行的动作序列轨迹（序列模仿）与动作状态转移（写入 other_model）。
 *      模仿规划：当观察到专家演示轨迹 `demo[0..n-1]` 时，优先检查「这条演示序列在当前
 *      初始状态下是否可行（用 self_model 检验或少量执行尝试）」；同时提供参数化重映射
 *      （`so_remap_demo`：把演示轨迹中的具体对象映射到新房间同类对象，实现跨情境模仿）；
 *   3. 联合动作因果学习：对需要两人配合的机制，学习 `(my_act, other_act) -> next_state`
 *      的条件动作表 `joint_table`，并把联合动作分解为「我执行 my_act 且协调他者执行 other_act」。
 */
#ifndef AIP_SDR_SOCIAL_H
#define AIP_SDR_SOCIAL_H

#include "sdr_plan.h"

#define SOCIAL_MAXDEMO  32
#define SOCIAL_MAXJOINT 32

typedef struct {
    PLMem self_model;           /* 自己执行动作的效果模型 */
    PLMem other_model;          /* 他者执行动作的效果预测模型（不用于直接规划自己的动作） */
    int nbits, nact;

    /* 观察到的演示轨迹（按任务记录若干条） */
    int demos[8][SOCIAL_MAXDEMO];
    int demo_len[8];
    int n_demos;

    /* 联合动作模型：joint_effect[joint_idx].other_act 表示「我执行 my_act 同时他者执行 other_act」
     * 时的效果；key 编码为 my_act * 32 + other_act 的精确记录 */
    struct { int my_act, other_act; uint32_t before, after, hits; } joint_obs[1024];
    int n_joint;
} SOSocial;

static inline void social_init(SOSocial *s, int nbits, int nact) {
    memset(s, 0, sizeof *s);
    s->nbits = nbits; s->nact = nact;
    plm_init(&s->self_model, nbits, nact);
    plm_init(&s->other_model, nbits, nact);
}

/* 自己执行交互：写入 self_model */
static inline void social_observe_self(SOSocial *s, uint32_t before, int my_act, uint32_t after) {
    plm_observe(&s->self_model, before, my_act, after);
}

/* 观察他者执行：写入 other_model；若这串动作属于「演示」，把完整轨迹存入 demos */
static inline void social_observe_other_step(SOSocial *s, uint32_t before, int other_act, uint32_t after) {
    plm_observe(&s->other_model, before, other_act, after);
}

static inline void social_record_demo(SOSocial *s, const int *seq, int n) {
    if (s->n_demos >= 8 || n > SOCIAL_MAXDEMO || n <= 0) return;
    int k = s->n_demos++;
    memcpy(s->demos[k], seq, (size_t)n * sizeof(int));
    s->demo_len[k] = n;
}

/* 模仿执行：在当前状态 cur 下尝试回放第 demo_idx 条演示轨迹，逐步用 self_model 验证，
 * 若 self_model 表明该动作在此处无效则中止（返回已推进的步数与末状态）。
 * 返回真实执行前是否可模拟通过。 */
static inline int social_sim_demo(const SOSocial *s, int demo_idx, uint32_t cur,
                                  uint32_t *end_state, int *steps_ok) {
    if (demo_idx < 0 || demo_idx >= s->n_demos) return 0;
    uint32_t st = cur;
    int k = 0;
    for (; k < s->demo_len[demo_idx]; ++k) {
        uint32_t nx = st;
        int ok = plm_predict(&s->self_model, st, s->demos[demo_idx][k], &nx, NULL);
        if (!ok || nx == st) break;
        st = nx;
    }
    *end_state = st; *steps_ok = k;
    return k > 0;
}

/* 联合动作观察与查询：记录「我做 my_act、同时他者做 other_act」后的状态转移。
 * 查询时返回是否有联合效果以及预测状态。 */
static inline void social_observe_joint(SOSocial *s, int my_act, int other_act, uint32_t before, uint32_t after) {
    for (int i = 0; i < s->n_joint; ++i) {
        if (s->joint_obs[i].my_act == my_act && s->joint_obs[i].other_act == other_act && s->joint_obs[i].before == before) {
            s->joint_obs[i].after = after;
            s->joint_obs[i].hits++;
            return;
        }
    }
    if (s->n_joint < 1024) {
        s->joint_obs[s->n_joint].my_act = my_act;
        s->joint_obs[s->n_joint].other_act = other_act;
        s->joint_obs[s->n_joint].before = before;
        s->joint_obs[s->n_joint].after = after;
        s->joint_obs[s->n_joint].hits = 1;
        s->n_joint++;
    }
}

static inline int social_joint_predict(const SOSocial *s, uint32_t state, int my_act, int other_act, uint32_t *out) {
    for (int i = 0; i < s->n_joint; ++i) {
        if (s->joint_obs[i].my_act == my_act && s->joint_obs[i].other_act == other_act && s->joint_obs[i].before == state) {
            *out = s->joint_obs[i].after;
            return 1;
        }
    }
    return 0;
}

/* 联合动作规划：寻找一串 (my_act, other_act) 使最终状态满足 gm/gv。
 * 返回原子序列拆分给我方与他方。 */
typedef struct { int found, n, my_act[16], other_act[16]; } SOJointPlan;

static inline SOJointPlan social_plan_joint(const SOSocial *s, uint32_t start,
                                            uint32_t gm, uint32_t gv, int maxdepth) {
    SOJointPlan r; memset(&r, 0, sizeof r);
    uint32_t cur_s[4096]; int ma[4096], oa[4096], g[4096], par[4096]; int nn = 1;
    cur_s[0] = start; g[0] = 0; par[0] = -1; ma[0] = -1; oa[0] = -1;
    int head = 0;
    while (head < nn && head < 4096) {
        int ci = head++;
        uint32_t cur = cur_s[ci];
        if ((cur & gm) == (gm & gv) && ((cur & gv) == (gv & gm))) {
            if (pl_goal_met(cur, gm, gv, 0, 0)) {
                int seq_i[16], seq_o[16], n = 0, p = ci;
                while (p > 0 && n < 16) { seq_i[n] = ma[p]; seq_o[n] = oa[p]; n++; p = par[p]; }
                r.found = 1; r.n = n;
                for (int i = n - 1, k = 0; i >= 0; --i, ++k) { r.my_act[k] = seq_i[i]; r.other_act[k] = seq_o[i]; }
                return r;
            }
        }
        if (g[ci] >= maxdepth) continue;
        for (int a = 0; a < s->nact; ++a) {
            for (int b = 0; b < s->nact; ++b) {
                uint32_t nx;
                if (!social_joint_predict(s, cur, a, b, &nx) || nx == cur) continue;
                int dup = 0;
                for (int k = 0; k < nn; ++k) if (cur_s[k] == nx) { dup = 1; break; }
                if (!dup && nn < 4096) {
                    cur_s[nn] = nx; g[nn] = g[ci] + 1; par[nn] = ci; ma[nn] = a; oa[nn] = b; nn++;
                }
            }
        }
    }
    return r;
}

#endif /* AIP_SDR_SOCIAL_H */
