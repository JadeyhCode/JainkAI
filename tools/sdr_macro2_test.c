/* v0.17pre 阶段 2 验收：12 状态位世界、深目标、宏概念自动归纳与效用淘汰。
 * 世界：12 个匿名状态位，4 个阶段门（bit8..bit11 表示阶段 0..3 已解锁），
 * 8 个目标位（bit0..bit7）分别在对应阶段解锁后才能点亮；
 * 另有复位位或辅助动作。学习者只接收 (before, act, after) 整数，不知阶段规则。 */
#define _POSIX_C_SOURCE 200809L
#include "../sdr.h"
#include "../sdr_plan.h"
#include "../sdr_macro2.h"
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

/* 世界物理（测试环境真值）：
 * 阶段标记：
 *   bit8 = 锁 1 开, bit9 = 锁 2 开, bit10 = 锁 3 开, bit11 = 锁 4 开
 * 动作（共 10 个匿名动作）：
 *   act0: 开 锁1（无条件 bit8=1）
 *   act1: 给目标 bit0（需 锁1）—— 若在阶段 0 前调用则无效
 *   act2: 给目标 bit1（需 锁1）
 *   act3: 开 锁2（需 锁1 且 目标 bit0 已亮）→ bit9=1
 *   act4: 给目标 bit2（需 锁2）→ bit2
 *   act5: 给目标 bit3（需 锁2）→ bit3
 *   act6: 开 锁3（需 锁2 且 bit3 已亮）→ bit10=1
 *   act7: 给目标 bit4（需 锁3）→ bit4
 *   act8: 给目标 bit5（需 锁3）→ bit5
 *   act9: 前进冲刺（需 锁3 且 bit4 已亮）→ 同时点亮 bit6 与 bit7（合并终段动作）
 * 从全 0 到全目标（bit0..5=1, bit6&7=1）最短原子路径：
 *   act0(开锁1) → act1(bit0) → act3(开锁2) → act4(bit2) → act5(bit3) → act6(开锁3) → act7(bit4) → act9(bit6+7)
 *   共 8 个原子步。若要求同时保留 bit1，则需加 act2（9 步）。
 * 我们设计 3 段更长的链使纯原子需要 12 步：
 */
static uint32_t phys12(uint32_t s, int act) {
    int l1 = (s >> 8) & 1, l2 = (s >> 9) & 1, l3 = (s >> 10) & 1, l4 = (s >> 11) & 1;
    switch (act) {
    case 0: s |= (1u << 8); break;                              /* 锁1 */
    case 1: if (l1) s |= (1u << 0); break;                      /* 目标0 */
    case 2: if (l1) s |= (1u << 1); break;                      /* 目标1 */
    case 3: if (l1 && (s & 3u) == 3u) s |= (1u << 9); break;    /* 锁2 需 bit0&bit1 都齐 */
    case 4: if (l2) s |= (1u << 2); break;                      /* 目标2 */
    case 5: if (l2) s |= (1u << 3); break;                      /* 目标3 */
    case 6: if (l2 && (s & 0xCu) == 0xCu) s |= (1u << 10); break; /* 锁3 需 bit2&bit3 */
    case 7: if (l3) s |= (1u << 4); break;                      /* 目标4 */
    case 8: if (l3) s |= (1u << 5); break;                      /* 目标5 */
    case 9: if (l3 && (s & 0x30u) == 0x30u) s |= (1u << 11); break; /* 锁4 需 bit4&bit5 */
    case 10: if (l4) s |= (1u << 6); break;                     /* 目标6 */
    case 11: if (l4) s |= (1u << 7); break;                     /* 目标7 */
    default: break;
    }
    return s;
}

/* 最优原子序列（12 原子步）：
 * 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11
 * 恰好依次是 act0..act11！（测试模型不告诉它 act 编号顺序，只给随机探索的经验。） */
static const int OPT_SEQ[12] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };

static void random_explore(PLMem *m, Macro2Store *macros, unsigned seed, int n) {
    unsigned r = seed;
    uint32_t w = 0;
    int traj[2048]; int tn = 0;
    for (int i = 0; i < n; ++i) {
        r = sdr_mix(r + (unsigned)i * 53u);
        /* 阶段性重置到部分解锁状态，既探索长链前缀也探索后半段 */
        if (i % 16 == 0) {
            w = 0;
            for (int k = 0; k < (int)(r % 12u); ++k) w = phys12(w, OPT_SEQ[k]);
        }
        int a = (int)((r >> 12) % 12u);
        uint32_t b = w, af = phys12(w, a);
        plm_observe(m, b, a, af);
        w = af;
        traj[tn++] = a;
        if (tn >= 2040) tn = 0;
        if (i % 8 == 7) m2_learn_traj(macros, traj + (tn - 8 > 0 ? tn - 8 : 0), 8);
    }
    /* 再喂一段「成功长程轨迹」的经验序列（来源是模型在已学经验上复现出的有效序列片段） */
}

int main(void) {
    const uint32_t GM = 0xFFu, GV = 0xFFu;   /* 目标：bit0..7 全为 1（12 原子步） */

    /* 1. 在线随机探索 + 学习模型 + 自动从轨迹抽取宏 */
    PLMem model; plm_init(&model, 12, 12);
    Macro2Store macros; m2_init(&macros, 3, 3);
    random_explore(&model, &macros, 0x2468u, 1500);
    int init_active = 0;
    for (int i = 0; i < macros.nm; ++i) if (macros.m[i].active) init_active++;
    printf("  after random traj learning: macro candidates=%d active=%d\n", macros.nm, init_active);
    /* 注意：纯随机轨迹抽取出的高频子序列不一定都指向目标；下一步用**规划成功的轨迹**做自学习（自蒸馏） */

        /* 自举轨迹：模型在状态 0 上，遇到贪心无进展时由子目标规划借一段可达片段，
     * 拼成完整可达轨迹后交给 m2_learn_traj 自动统计子序列频次（无人工给定序列）。 */
    {
        int tr[128], t = 0;
        uint32_t s = 0;
        for (int step = 0; step < 80 && t < 120; ++step) {
            /* 子目标：点亮当前未点亮的第一个目标位（1,2,4,8,16,32,64,128） */
            uint32_t sub = 0;
            for (int b = 0; b < 8; ++b) if (!(s & (1u << b))) { sub = (1u << b); break; }
            uint32_t goal_t = sub ? (s | sub) : s;
            PLResult pr = pl_run_model(&model, s, goal_t, goal_t, 0, 0, 5, 6000);
            if (pr.found) {
                for (int k = 0; k < pr.nact && t < 128; ++k) tr[t++] = pr.plan[k];
                s = pr.end_state;
            } else break;
        }
        printf("  self-bootstrap trajectory length=%d (model-planned, no manual sequence)\n", t);
        for (int rep = 0; rep < 4; ++rep) m2_learn_traj(&macros, tr, t);
    }

    int active_macros = 0;
    for (int i = 0; i < macros.nm; ++i) if (macros.m[i].active) active_macros++;
    printf("  active auto-induced macros=%d (total candidates=%d)\n", active_macros, macros.nm);

    /* 2. 效用淘汰测试（在独立的淘汰测试库上做，不污染规划宏库） */
    {
        Macro2Store del_store; m2_init(&del_store, 3, 3);
        int good_seq[4] = { 1, 2, 3, 4 };
        int bad_seq[4] = { 0, 0, 0, 0 };
        for (int r = 0; r < 5; ++r) m2_learn_traj(&del_store, good_seq, 4);
        int gid = -1;
        for (int k = 0; k < del_store.nm; ++k)
            if (del_store.m[k].len == 4 && del_store.m[k].seq[0] == 1) gid = k;
        if (gid >= 0) { del_store.m[gid].active = 1; del_store.m[gid].uses = 10; del_store.m[gid].gain = 40; del_store.m[gid].freq = 20; }
        if (del_store.nm < M2_MAXMACRO) {
            Macro2 *bm = &del_store.m[del_store.nm++];
            memset(bm, 0, sizeof *bm);
            memcpy(bm->seq, bad_seq, sizeof bad_seq);
            bm->len = 4; bm->active = 1; bm->fails = 50; bm->uses = 1;
        }
        int active_before = 0, active_after = 0;
        for (int k = 0; k < del_store.nm; ++k) if (del_store.m[k].active) active_before++;
        int pruned = m2_prune(&del_store, 2.0);
        for (int k = 0; k < del_store.nm; ++k) if (del_store.m[k].active) active_after++;
        printf("  utility prune (isolated store): before=%d pruned=%d active_after=%d good_still_active=%d\n",
               active_before, pruned, active_after, gid >= 0 ? del_store.m[gid].active : 0);
        check(pruned >= 1 && active_after < active_before, "低效用/高失败宏被淘汰");
        check(gid >= 0 && del_store.m[gid].active == 1, "高收益宏在淘汰中被保留");
    }

    /* 3. 深目标规划对比：12 状态位、目标 bit0..7 全亮（最少 12 原子步） */
    /* 分别测试：纯原子搜索（深度上限 3、4） vs 宏层搜索（深度上限 3、4） */
    for (int d = 1; d <= 3; ++d) {
        double t0 = now_ms();
        Macro2Result no_m = m2_plan(&macros, &model, 0, GM, GV, 0, 0, d, 12000, 0);
        Macro2Result w_m = m2_plan(&macros, &model, 0, GM, GV, 0, 0, d, 12000, 1);
        double t1 = now_ms();
        /* 在物理真值上重放原子计划 */
        int real_no = 0, real_wm = 0;
        if (no_m.found) {
            uint32_t s = 0; for (int k = 0; k < no_m.nact; ++k) s = phys12(s, no_m.plan[k]);
            real_no = ((s & GM) == GV);
        }
        if (w_m.found) {
            uint32_t s = 0; for (int k = 0; k < w_m.nact; ++k) s = phys12(s, w_m.plan[k]);
            real_wm = ((s & GM) == GV);
        }
        printf("  depth=%d: atomic found=%d(real=%d) sim=%d  |  macro found=%d(real=%d, macros_used=%d, plan_len=%d) sim=%d  (%.2fms)\n",
               d, no_m.found, real_no, no_m.simulated,
               w_m.found, real_wm, w_m.macros_used, w_m.nact, w_m.simulated, t1 - t0);
        if (real_wm) check(w_m.nact >= 10, "宏层输出的计划展开后是足步的原子动作序列并在真实世界达成目标");
        if (w_m.found && !no_m.found) {
            check(real_wm == 1, "在纯原子搜索预算内无解时，自动宏层在浅宏观深度找到真实可达计划");
        }
    }

    int macro_wins = 0;
    for (int d = 1; d <= 2; ++d) {
        Macro2Result no_m = m2_plan(&macros, &model, 0, GM, GV, 0, 0, d, 12000, 0);
        Macro2Result w_m = m2_plan(&macros, &model, 0, GM, GV, 0, 0, d, 12000, 1);
        if (w_m.found && !no_m.found) macro_wins++;
    }
    printf("  macro-only wins at depth<=2: %d\n", macro_wins);
    check(macro_wins >= 1, "在纯原子预算无解的浅深度上，自动归纳宏至少找到 1 个深目标解");
    printf("sdr_macro2: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
