#include <stdlib.h>
/* v0.17pre 统一闭环动态测试：模型先验 + 预测台账对账 + 偏差触发重规划 + 在线再学习。
 * 场景：环境规则中途改变（开门动作从开 bit1 变为开 bit3），系统必须依靠台账偏差重规划。 */
#define _POSIX_C_SOURCE 200809L
#include "../sdr.h"
#include "../sdr_closed.h"
#include <time.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

/* 可变环境：phase=0 时 act1 开 bit1；phase=1 时 act1 改开 bit3（环境漂移！） */
typedef struct {
    uint32_t s;
    int phase;
} DynEnv;

static uint32_t dyn_exec(void *env, int act) {
    DynEnv *e = (DynEnv *)env;
    int door = (e->s >> 1) & 1;
    switch (act) {
    case 0: e->s |= 1; break;                         /* 取道具 bit0 总有效 */
    case 1: e->s |= (e->phase ? (1u << 3) : (1u << 1)); break;   /* 漂移动作 */
    case 2: e->s |= (1u << 1); break;                 /* act2 始终开门 bit1 */
    case 3: if (door) e->s |= (1u << 2); break;       /* 前进到目标 bit2 需门开 */
    default: break;
    }
    return e->s;
}

int main(void) {
    const uint32_t GM = (1u << 0) | (1u << 2), GV = GM, KM = 0, KV = 0;

    /* 阶段 1：在旧规则（phase 0）下探索学习动作模型 */
    ClosedLoop c; cl_init(&c, 4, 4, 4);
    DynEnv env = { 0, 0 };
    unsigned rr = 0x9876u;
    for (int i = 0; i < 300; ++i) {
        rr = sdr_mix(rr + (unsigned)i * 17u);
        if (i % 6 == 0) env.s = (rr & 0x3u);   /* 周期重置覆盖多样门开/关组合 */
        uint32_t b = env.s;
        int a = (int)((rr >> 8) % 4u);
        uint32_t af = dyn_exec(&env, a);
        cl_observe(&c, b, a, af);
    }
    check(c.model.online_obs == 300, "旧规则在线学习 300 次观察");
    env.s = 0;
    int old_ok = cl_pursue_goal(&c, &env, dyn_exec, 0, GM, GV, KM, KV, 6, 3000, 2);
    check(old_ok == 1, "旧规则下闭环一次达成目标");

    /* 阶段 2：环境规则改变（act1 从开 bit1 变为开 bit3），先不重新探索，直接下达新任务 */
    env.phase = 1;
    env.s = 0;
    int st_before = 0;
    (void)st_before;
    uint32_t s_start = env.s;
    int ok = cl_pursue_goal(&c, &env, dyn_exec, s_start, GM, GV, KM, KV, 6, 4000, 6);
    printf("  drift recovery: goal_met=%d surprises=%d replans=%d exec_steps=%d ledger_ok=%d ledger_bad=%d total_correct=%d total_wrong=%d\n",
           ok, c.surprises, c.replans, c.plan_exec_steps, c.ledgers_ok, c.ledgers_bad,
           c.meta.total_correct, c.meta.total_wrong);
    check(ok == 1, "环境规则漂移后最终仍达成目标（靠台账偏差重规划）");
    check(c.surprises >= 1 && c.replans >= 1, "预测台账捕获到规则漂移偏差并触发重规划");
    check(abs(c.plan_exec_steps - (int)(c.meta.total_correct + c.meta.total_wrong)) <= 2, "台账对账计数与执行步数一致");

    /* 验证新规则已被在线吸收：再次从新起点执行同一目标，重规划次数应减少 */
    int before_surp = c.surprises;
    int replans0 = c.replans;
    int ok2 = cl_pursue_goal(&c, &env, dyn_exec, 0, GM, GV, KM, KV, 6, 4000, 6);
    printf("  after adaptation: goal_met=%d new_surprises=%d new_replans=%d\n",
           ok2, c.surprises - before_surp, c.replans - replans0);
    check(ok2 == 1 && c.surprises - before_surp <= 1, "在线吸收新规则后第二次执行偏差不再增加");

    printf("sdr_closed: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
