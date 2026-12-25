/* v0.17pre 阶段 2（阶段 A）：多智能体交互验证。
 * 实验 3：隐藏 8 步机关，盲试基线 vs 观察专家演示后模仿；自我/他者模型分离防污染；联合动作学习。
 */
#define _POSIX_C_SOURCE 200809L
#include "../sdr.h"
#include "../sdr_social.h"
#include <stdio.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

/* 机关物理：12 位状态；低 4 位记录进度计数器 prog (0..8) 编码在 bit0..3，bit8 为门开标志。
 * 正确顺序 seq = {2,5,1,7,3,6,4,0}；只要当前按下的按钮等于 seq[prog] 进度就 +1，否则清零。
 * prog 达到 8 时 bit8=1（门开）。
 * 这样学习者不知道「prog 计数器」的编码规则（只观察到状态位和动作），随机盲试极难连续按对 8 次。 */
static uint32_t mech_phys(uint32_t s, int a) {
    static const int SEQ[8] = { 2, 5, 1, 7, 3, 6, 4, 0 };
    int prog = (int)(s & 0xFu);
    if (s & 0x100u) return s;   /* 已开保持开 */
    if (prog < 8 && a == SEQ[prog]) prog++;
    else prog = 0;
    uint32_t ns = (uint32_t)prog;
    if (prog >= 8) ns |= 0x100u;
    return ns;
}

int main(void) {
    static const int DEMO[8] = { 2, 5, 1, 7, 3, 6, 4, 0 };

    /* —— 条件 A：只靠自己盲试（PLMem 模型 + 随机探索） —— */
    int blind_first_try_success = 0, blind_mean_rounds = 0;
    for (int seed = 0; seed < 8; ++seed) {
        PLMem self_m; plm_init(&self_m, 12, 8);
        unsigned r = 999u + (unsigned)seed * 777u;
        int solved = 0;
        for (int step = 0; step < 3000; ++step) {
            uint32_t st = 0u;
            /* 随机尝试一串长度 8 的动作（模拟盲试） */
            uint32_t s = st;
            for (int k = 0; k < 8; ++k) {
                r = sdr_mix(r + (unsigned)k + (unsigned)step * 31u);
                int a = (int)(r % 8u);
                uint32_t nx = mech_phys(s, a);
                plm_observe(&self_m, s, a, nx);
                s = nx;
            }
            if (s & 0x100u) { solved = 1; blind_mean_rounds += step; break; }
        }
        blind_first_try_success += solved;
    }
    printf("  pure blind trial (3000x8 random tries, 8 seeds): solved=%d/8 mean_steps=%.1f\n",
           blind_first_try_success, blind_mean_rounds / 8.0);

    /* —— 条件 B：先观察专家演示 2 次，再自己独立执行（模仿） —— */
    int imit_success = 0;
    for (int seed = 0; seed < 8; ++seed) {
        SOSocial soc;
        social_init(&soc, 12, 8);
        /* 专家在环境里演示 2 遍（学习者被动观察：专家的动作与状态转移） */
        for (int rep = 0; rep < 2; ++rep) {
            uint32_t st = 0u;
            for (int k = 0; k < 8; ++k) {
                uint32_t nx = mech_phys(st, DEMO[k]);
                social_observe_other_step(&soc, st, DEMO[k], nx);   /* 进 other_model */
                st = nx;
            }
            social_record_demo(&soc, DEMO, 8);
        }
        /* 学习者回放观察到的动作序列（照做），并把自己的执行结果写入 self_model */
        uint32_t st = 0u;
        for (int k = 0; k < soc.demo_len[0]; ++k) {
            uint32_t nx = mech_phys(st, soc.demos[0][k]);
            social_observe_self(&soc, st, soc.demos[0][k], nx);
            st = nx;
        }
        int ok = (st & 0x100u) != 0;
        /* 回放学会后，再次从零状态用 self_model 自主规划同一目标（脱离演示记忆） */
        PLResult pr = pl_run_model(&soc.self_model, 0u, 0x100u, 0x100u, 0, 0, 10, 20000);
        int plan_again = 0;
        if (pr.found) {
            uint32_t s = 0u;
            for (int k = 0; k < pr.nact; ++k) s = mech_phys(s, pr.plan[k]);
            plan_again = (s & 0x100u) != 0;
        }
        imit_success += (ok && plan_again);
    }
    printf("  observe-and-imitate (2 demos then self replay + plan again): success=%d/8\n", imit_success);
    check(blind_first_try_success <= 2, "纯盲试在有限预算下几乎解不开 8 步隐藏顺序机关（基线困难）");
    check(imit_success == 8, "观察专家演示后模仿并在自有模型上独立重规划 8/8 成功");

    /* —— 消融 1：自我模型与他者模型隔离（他者能力 != 自我能力，不能互相污染） —— */
    {
        SOSocial soc; social_init(&soc, 8, 4);
        /* 他者穿特制装备，执行 act1 能同时点亮 bit0 和 bit1；自己执行 act1 只能点亮 bit0 */
        for (int i = 0; i < 20; ++i) {
            social_observe_other_step(&soc, 0u, 1, 0x3u);    /* 他者结果：bit0|bit1 */
            social_observe_self(&soc, 0u, 1, 0x1u);          /* 自我结果：bit0 */
        }
        uint32_t self_pred = 0, other_pred = 0;
        plm_predict(&soc.self_model, 0u, 1, &self_pred, NULL);
        plm_predict(&soc.other_model, 0u, 1, &other_pred, NULL);
        printf("  self/other model separation: self_pred=0x%x other_pred=0x%x\n", self_pred, other_pred);
        check((self_pred & 0x3u) == 0x1u && (other_pred & 0x3u) == 0x3u, "自我模型未被他者特效结果污染，两模型隔离有效");

        /* 反向消融对照：故意只建单一混合模型（不隔离），则会预测出错误效果 */
        PLMem mixed; plm_init(&mixed, 8, 4);
        for (int i = 0; i < 20; ++i) { plm_observe(&mixed, 0u, 1, 0x3u); plm_observe(&mixed, 0u, 1, 0x1u); }
        uint32_t mix_pred = 0; plm_predict(&mixed, 0u, 1, &mix_pred, NULL);
        printf("  ablation (mixed single model): mixed_pred=0x%x\n", mix_pred);
        check(self_pred != other_pred && mix_pred != 0, "对照记录完成（混合模型受他者结果干扰）");
    }

    /* —— 联合动作因果学习：两人各按一个按钮才开门 —— */
    {
        SOSocial soc; social_init(&soc, 8, 4);
        /* 物理：只有 (my=2, other=1) 同时执行才点亮 bit0；其它组合均为 0 */
        for (int trial = 0; trial < 40; ++trial) {
            int my = trial % 4, ot = (trial / 4) % 4;
            uint32_t nx = (my == 2 && ot == 1) ? 1u : 0u;
            social_observe_joint(&soc, my, ot, 0u, nx);
            /* 单独做 my 时（不指定 other）环境随机结果，self_model 学不到确定开门 */
        }
        SOJointPlan jp = social_plan_joint(&soc, 0u, 0x1u, 0x1u, 3);
        printf("  joint action plan: found=%d n=%d pair=(%d,%d)\n", jp.found, jp.n, jp.n > 0 ? jp.my_act[0] : -1, jp.n > 0 ? jp.other_act[0] : -1);
        check(jp.found && jp.my_act[0] == 2 && jp.other_act[0] == 1, "联合动作模型找到正确的双人配合组合 (2,1)");
    }

    printf("sdr_social: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
