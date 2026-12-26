/* v0.17pre 联合自主闭环测试（阶段 A）：
 * 无外部目标指令连续跑 2400 步（环境运行前不给智能体任何任务目标），验证：
 *   1) 内稳态维持：完整主循环 0 非自愿停机，自主完成充电恢复；
 *   2) 探索与模仿：自主走过全部 4 个房间、学到足够的 self_model 经验、观察同伴演示并模仿开启秘宝箱；
 *   3) 自发目标与开门技能：无外部指令下自主开启多扇彩色门；
 *   4) 符号协同：用学到的符号词让同伴送来 308 钥匙、自己持有 307 钥匙共同打开协同保险柜；
 *   5) 消融对照：禁用内稳态 / 禁用好奇心 / 禁用模仿 / 禁用语言学习 各自导致对应能力显著失效。
 */
#include "../sdr.h"
#include "../sdr_autonomous.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

static void run_long(AUAgent *a, int steps) {
    for (int i = 0; i < steps; ++i) {
        au_tick(a);
        if (a->w.shutdown) break;
    }
}

int main(void) {
    /* —— 1. 完整主循环多种子 2400 步 —— */
    unsigned seeds[8] = { 0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u, 0x77u, 0x88u };
    int full_sd_zero = 0, full_chest = 0, full_coop = 0, full_rooms = 0, full_doors3 = 0;
    uint32_t sum_coop_step = 0, sum_chest_step = 0;
    for (int s = 0; s < 8; ++s) {
        AUAgent *a = (AUAgent *)calloc(1, sizeof(AUAgent));
        au_init(a, seeds[s]);
        run_long(a, 2400);
        int coop_ok = a->coop_success > 0;
        printf("  full seed=0x%x: sd=%u charge_overrides=%u rooms_mask=%x doors_opened_total=%u chest=%d(step=%u) coop=%d(step=%u) sym_req=%u ok=%u wrong=%u\n",
               seeds[s], a->shutdowns, a->homeo_overrides, a->rooms_visited_mask, a->total_door_open_events,
               a->w.chest_open, a->chest_open_step, coop_ok, a->coop_open_step, a->sym_requests, a->sym_correct, a->sym_wrong);
        full_sd_zero += (a->shutdowns == 0);
        full_chest += (a->w.chest_open && a->imitation_success > 0);
        full_coop += coop_ok;
        full_rooms += (a->rooms_visited_mask == 0xFu);
        full_doors3 += (a->total_door_open_events >= 2);
        if (coop_ok) sum_coop_step += a->coop_open_step;
        if (a->w.chest_open) sum_chest_step += a->chest_open_step;
        au_free(a); free(a);
    }
    printf("  full-loop summary over 8 seeds: 0-shutdown=%d/8 chest-by-imitation=%d/8 coop-vault=%d/8 all-rooms=%d/8 doors>=2=%d/8\n",
           full_sd_zero, full_chest, full_coop, full_rooms, full_doors3);
    check(full_sd_zero == 8, "无外部指令 2400 步内 8/8 种子内稳态零非自愿停机");
    check(full_chest >= 6, "观察同伴演示并在无指令下自主模仿开启秘宝箱（>=6/8 种子）");
    check(full_coop >= 6, "自发发起符号请求协同同伴完成双钥匙保险柜（>=6/8 种子）");
    check(full_rooms >= 6 && full_doors3 >= 6, "好奇心驱动探索全部 4 个房间并自发学会开启彩色门");

    /* —— 2. 消融 1：禁用内稳态 → 无外部指令下能量耗尽停机 —— */
    int ab_no_homeo_shutdown = 0;
    for (int s = 0; s < 4; ++s) {
        AUAgent *a = (AUAgent *)calloc(1, sizeof(AUAgent));
        au_init(a, seeds[s]); a->ablate_no_homeo = 1;
        run_long(a, 2400);
        if (a->w.shutdown || a->shutdowns > 0) ab_no_homeo_shutdown++;
        au_free(a); free(a);
    }
    printf("  ablation no-homeostasis: shutdown seeds = %d/4\n", ab_no_homeo_shutdown);
    check(ab_no_homeo_shutdown == 4, "消融内稳态后全部种子因能量耗尽停机（证明内稳态机制是维持生命的核心）");

    /* —— 3. 消融 2：禁用好奇心 → 探索房间数与知识广度显著受限 —— */
    {
        AUAgent *an = (AUAgent *)calloc(1, sizeof(AUAgent));
        AUAgent *ab = (AUAgent *)calloc(1, sizeof(AUAgent));
        au_init(an, 0x99u); au_init(ab, 0x99u);
        ab->ablate_no_curiosity = 1;
        run_long(an, 1500); run_long(ab, 1500);
        printf("  ablation no-curiosity: normal self-transitions=%d coop=%d | no-curiosity transitions=%d coop=%d\n",
               an->soc.self_model.nex, an->w.coop_open, ab->soc.self_model.nex, ab->w.coop_open);
        check(an->soc.self_model.nex > ab->soc.self_model.nex * 2, "禁用好奇心后探索到的状态转移覆盖度减少一半以上");
        check(an->w.coop_open > ab->w.coop_open, "好奇心参与下自发协同探索成效优于无好奇心组");
        au_free(an); free(an); au_free(ab); free(ab);
    }

    /* —— 4. 消融 3：禁用模仿 → 秘宝箱无法靠盲试开启 —— */
    {
        int ab_chest = 0;
        for (int s = 0; s < 4; ++s) {
            AUAgent *a = (AUAgent *)calloc(1, sizeof(AUAgent));
            au_init(a, seeds[s]); a->ablate_no_imitation = 1;
            run_long(a, 2400);
            if (a->w.chest_open) ab_chest++;
            au_free(a); free(a);
        }
        printf("  ablation no-imitation: chest opened = %d/4\n", ab_chest);
        check(ab_chest == 0, "禁用模仿后 4 个种子均无法开启 4 步隐藏顺序秘宝箱");
    }

    /* —— 5. 消融 4：禁用语言联想学习 → 协同请求无法收敛 —— */
    {
        int ab_coop = 0, ab_req = 0, ab_ok = 0;
        for (int s = 0; s < 8; ++s) {
            AUAgent *a = (AUAgent *)calloc(1, sizeof(AUAgent));
            au_init(a, seeds[s]); a->ablate_no_language = 1;
            run_long(a, 2400);
            if (a->coop_success > 0) ab_coop++;
            ab_req += (int)a->sym_requests; ab_ok += (int)a->sym_correct;
            au_free(a); free(a);
        }
        printf("  ablation no-language-learning: coop_success seeds=%d/8, correct requests rate=%d/%d\n", ab_coop, ab_ok, ab_req);
        check(ab_coop <= 1 && ab_ok < ab_req / 2, "禁用语言学习后符号无法绑定含义，协同成功率接近随机且远低于正常组");
    }

    printf("sdr_autonomous: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
