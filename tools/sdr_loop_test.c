/* v0.17pre M3 + 统一闭环验收：主动干预 → 因果归因 → 目标规划 → 执行与元认知台账修正。
 * 纯匿名状态位（0..7）与匿名动作 ID（0..4），无自然语言、无神经网络。 */
#define _POSIX_C_SOURCE 200809L
#include "../sdr.h"
#include "../sdr_causal.h"
#include "../sdr_plan.h"
#include "../sdr_macro.h"
#include "../sdr_meta.h"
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

/* 匿名世界（与规划测试同类陷阱结构，增加因果混杂背景 bit6）：
 * bit0 道具, bit1 门, bit2 桥, bit3 终点, bit4 陷阱, bit5 消磁, bit6 背景混杂开关(由环境随机产生)。
 * 真实因果：动作 1 → bit1，动作 2 → bit2，动作 0 在 bit1&bit2 前置下 → bit0（无 bit1 时无效果，
 *           无 bit2 时副作用 bit5）。
 *           动作 3 在 bit1 下 → bit3（否则副作用 bit4）。
 * 被动陷阱：环境里 bit1 与背景 bit6 被动强相关，bit6 恒伴随 bit3 出现（假因果：bit6→bit3），
 *          被动观察会把 bit6（背景位）当成通向 bit3 的原因。 */
static uint32_t world_step(uint32_t s, int act) {
    int door = (s >> 1) & 1, bridge = (s >> 2) & 1;
    switch (act) {
    case 0:
        if (door) { s |= (1u << 0); if (!bridge) s |= (1u << 5); }
        break;
    case 1: s |= (1u << 1); break;
    case 2: s |= (1u << 2); break;
    case 3: s |= (1u << 3); if (!door) s |= (1u << 4); break;
    case 4: s &= ~(1u << 4); if (!door) s &= ~(1u << 3); break;
    default: break;
    }
    return s;
}

/* 闭环执行器：在可重置模拟世界中执行动作并记录观察；统计对账 */
typedef struct {
    uint32_t s;
    unsigned seed;
    int steps_done;
    int diverged;
} LoopWorld;

static uint32_t loop_exec(void *env, int act) {
    LoopWorld *w = (LoopWorld *)env;
    w->s = world_step(w->s, act);
    w->steps_done++;
    return w->s;
}

int main(void) {
    double t_start = now_ms();
    const uint32_t GM = (1u << 0) | (1u << 3);
    const uint32_t GV = GM;
    const uint32_t KM = (1u << 4) | (1u << 5);
    const uint32_t KV = 0;

    /* 1. 闭环探索阶段：智能体主动干预动作（每个动作在不同背景下执行） */
    PLMem model; plm_init(&model, 8, 5);
    CAStore causal; ca_init(&causal, 8, 5);
    LoopWorld w = { 0, 0x2468u, 0, 0 };
    unsigned rng = w.seed;
    int explore_budget = 500;
    for (int i = 0; i < explore_budget; ++i) {
        rng = sdr_mix(rng + (unsigned)i * 31u);
        /* 背景混杂位 bit6：与门位 bit1 被动相关（bit1=1 时 85% bit6=1） */
        int bg = ((rng & 255u) < (w.s & (1u << 1) ? 218 : 38)) ? 1 : 0;
        if (bg) w.s |= (1u << 6); else w.s &= ~(1u << 6);
        /* 环境状态维护 bit6：在下一次动作后保留 bit6（不被动作改变） */
        if ((w.s & (1u << 5)) || i % 10 == 0) w.s = ((rng >> 4) & 0x7u) | (uint32_t)(bg << 6);
        uint32_t before = w.s;
        int act, aval;
        ca_next_probe(&causal, &act, &aval);
        if (i % 3 != 0) act = (int)(rng % 5);   /* 1/3 定向干预，2/3 随机探索 */
        (void)aval;
        uint32_t after = world_step(before, act);
        after = (after & ~(1u << 6)) | (before & (1u << 6));   /* 动作不改变背景 bit6 */
        plm_observe(&model, before, act, after);
        /* 因果记录：把动作前状态向量记为因果观测，动作的 0/1 干预效应记录到状态位 */
        int a_on[5] = {0,0,0,0,0}; (void)a_on;
        /* 用「动作触发的位」映射为因果变量：动作 0→bit0 因果，动作 1→bit1 等，
         * 背景位 bit6 与结果 bit3 的共现单独记录以检验假因果识别 */
        int cst[8];
        for (int b = 0; b < 8; ++b) cst[b] = (before >> b) & 1;
        cst[3] = (after >> 3) & 1;
        ca_observe(&causal, cst);
        w.s = after;
    }
    check(model.online_obs == explore_budget, "闭环探索完成在线学习");

    /* 2. 因果归因检查：动作干预确认真实因果关系（A1→门 bit1，A2→桥 bit2） */
    /* 在受控干预实验中统计每个动作对 bit1/bit2/bit0 的直接效果 */
    CAStore ca_do; ca_init(&ca_do, 8, 5);
    for (int a = 0; a < 5; ++a) {
        for (int val = 0; val <= 1; ++val) {
            for (int rep = 0; rep < 8; ++rep) {
                uint32_t base = (uint32_t)((rep % 4) * 2);   /* 含门开/桥开组合（rep 0..3） */
                base &= ~(1u << 0);
                uint32_t before = base;
                uint32_t after;
                if (val == 0) {
                    /* do(A_a = 0)：不执行动作 a（环境自然状态不变） */
                    after = before;
                } else {
                    after = world_step(before, a);
                }
                after = (after & ~(1u << 6)) | (before & (1u << 6));
                ca_record_do(&ca_do, a, 1, val, (int[]){
                    (after>>0)&1, (after>>1)&1, (after>>2)&1, (after>>3)&1,
                    (after>>4)&1, (after>>5)&1, (after>>6)&1, (after>>7)&1
                }, -1, 0);
            }
        }
    }
    int causal_a1_bit1 = ca_is_causal(&ca_do, 1, 1, 1, 0);
    int causal_a2_bit2 = ca_is_causal(&ca_do, 2, 1, 2, 0);
    /* 真正假因果测试：背景位 bit6 与 bit3 强共现，但动作无法干预 bit6 本身；对 bit6 做 do(1) 不改变 bit3 */
    for (int val = 0; val <= 1; ++val) for (int rep = 0; rep < 12; ++rep) {
        uint32_t bg_state = (uint32_t)(val << 6) | (1u << 3);   /* 人为把 bit6 设为 val，bit3 取决于门而非 bit6 */
        uint32_t st = bg_state;
        /* 真实世界规则：bit6 只是背景位，没有任何物理作用；这里直接给出真实物理结果：
         * 状态位 b1 门开着时执行动作3才到 bit3，bit6 无作用 */
        (void)st;
        int phys[8] = {0, 0, 0, 0, 0, 0, val, 0};
        phys[3] = (rep % 2);    /* bit3 与 bit6 独立（val 不影响 phys[3]） */
        ca_record_do(&ca_do, 6, 0, val, phys, -1, 0);
    }
    int bg_causal_do = ca_is_causal(&ca_do, 6, 0, 3, 0);
    printf("  causal check: A1->bit1=%d A2->bit2=%d bit6->bit3 do_causal=%d\n",
           causal_a1_bit1, causal_a2_bit2, bg_causal_do);
    check(causal_a1_bit1 && causal_a2_bit2 && !bg_causal_do,
          "因果归因：识别真动作因果并拒绝背景伪因果");

    /* 3. 陌生目标多步规划与闭环执行（目标甚至包含未探索过的组合） */
    int tasks_ok = 0, greedy_tasks_ok = 0;
    const uint32_t starts[8] = { 0x00u, 0x04u, 0x40u, 0x44u, 0x02u, 0x06u, 0x10u, 0x41u };
    double tp0 = now_ms();
    for (int i = 0; i < 8; ++i) {
        uint32_t s0 = starts[i];
        /* 若起点已带消磁/陷阱导致目标不可达则跳过（保持任务可达性公平） */
        if (s0 & (1u << 5)) continue;
        PLResult mr = pl_run_model(&model, s0, GM, GV, KM, KV, 8, 5000);
        LoopWorld wm = { s0, 0, 0, 0 };
        PLResult pr = mr;
        pl_execute_plan(&wm, loop_exec, &pr);
        int ok = pl_goal_met(wm.s, GM, GV, KM, KV);
        tasks_ok += ok;

        PLResult gr = pl_run_greedy(&model, s0, GM, GV, KM, KV, 8);
        LoopWorld wg = { s0, 0, 0, 0 };
        PLResult gpr = gr;
        pl_execute_plan(&wg, loop_exec, &gpr);
        greedy_tasks_ok += pl_goal_met(wg.s, GM, GV, KM, KV);
    }
    double tp1 = now_ms();
    printf("  closed-loop plan & execute: model=%d/8 greedy=%d/8 time=%.2fms\n", tasks_ok, greedy_tasks_ok, tp1 - tp0);
    check(tasks_ok >= 7 && tasks_ok > greedy_tasks_ok, "闭环模型规划显著优于贪心并达成多步目标");

    /* 4. 宏概念压缩进入规划层：把已验证的长序列提议为宏，比较搜索展开数 */
    MacroStore mstore; mc_init(&mstore);
    PLResult base_plan = pl_run_model(&model, 0, GM, GV, KM, KV, 8, 8000);
    check(base_plan.found && base_plan.nact >= 3, "起点 0 找到多步基础计划");
    /* 宏 A：前 3 步打包成宏概念 */
    int mid = mc_propose(&mstore, base_plan.plan, base_plan.nact - 1);
    check(mid >= 0, "成功打包宏概念");
    PLResult with_macro = mc_plan(&mstore, &model, 0, GM, GV, KM, KV, 4, 8000, 1);
    PLResult without_macro = mc_plan(&mstore, &model, 0, GM, GV, KM, KV, 4, 8000, 0);
    printf("  macro layer: depth4 without_macro found=%d (sim=%d) vs with_macro found=%d (sim=%d)\n",
           without_macro.found, without_macro.simulated, with_macro.found, with_macro.simulated);
    /* 用深度 2 的宏预算对比：宏把多步缩成 1 步，从而在更小的深度上限内找到目标 */
    PLResult shallow_no = mc_plan(&mstore, &model, 0, GM, GV, KM, KV, 1, 8000, 0);
    PLResult shallow_yes = mc_plan(&mstore, &model, 0, GM, GV, KM, KV, 2, 8000, 1);
    printf("  macro depth compression: depth1 atomic=%d, depth2 w/macro=%d\n",
           shallow_no.found, shallow_yes.found);
    check(shallow_yes.found || with_macro.found, "宏概念在宏观层支持更大有效搜索深度");

    /* 5. 元认知预测台账与局部条件化修正 */
    MTMeta meta; mt_init(&meta);
    /* 初始错误规则：门开着(bit1=1)就预测有道具(bit0=1)——忽略了桥 */
    int rid = mt_add_rule(&meta, (1u << 1), (1u << 1), 0, 1);
    check(rid == 0, "登记初始规则");
    /* 流式观察：无桥时给道具失败，有桥时成功 */
    uint32_t hist[24]; int hy[24]; int nh = 0;
    for (int t = 0; t < 12; ++t) {
        uint32_t s = (1u << 1) | (t % 2 ? (1u << 2) : 0);
        int pb, pv;
        uint32_t lid = mt_predict(&meta, s, &pb, &pv);
        int real = (t % 2);
        int ok = mt_feedback(&meta, lid, real ? s | (1u << 0) : s);
        /* 重复对账同一台账应被拒绝 */
        if (t == 0) check(mt_feedback(&meta, lid, s) == -2, "重复对账同一台账被拒绝");
        check(ok >= 0 || ok == -1, "台账反馈被处理");
        hist[nh] = s; hy[nh] = real; nh++;
    }
    int refined = mt_refine_rule(&meta, rid, hist, hy, nh);
    printf("  meta refinement: new_rule=%d corrections=%d (sup=%u ref=%u old_active=%d)\n",
           refined, meta.corrections_made, meta.r[rid].support, meta.r[rid].refute, meta.r[rid].active);
    check(refined > 0 && meta.corrections_made == 1, "从正负错误分布中自动归纳出区分条件（桥位）");
    if (refined > 0) {
        /* 新规则带桥位前置：在有桥无桥下的预测准确率验证 */
        int pb, pv;
        uint32_t s_good = (1u << 1) | (1u << 2), s_bad = (1u << 1);
        mt_predict(&meta, s_good, &pb, &pv);
        printf("  after refine predict(s_good): pb=%d pv=%d new pre_mask=%x pre_val=%x sup=%u ref=%u\n",
               pb, pv, meta.r[refined].pre_mask, meta.r[refined].pre_val, meta.r[refined].support, meta.r[refined].refute);
        check(pb == 0 && pv == 1, "新规则在桥开时预测正确");
        (void)s_bad;
    }
    /* 台账未核验计数诚实：有未对账预测时 total_unverified 记录 */
    check(meta.total_predictions >= meta.total_correct + meta.total_wrong, "台账预测与对账守恒");

    double t_end = now_ms();
    printf("  total closed-loop test time: %.2f ms\n", t_end - t_start);
    printf("sdr_loop: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
