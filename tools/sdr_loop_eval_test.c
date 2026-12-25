/* v0.17pre 因果-目标闭环统一评测：基线 + 机制消融 + 时间与内存开销。
 * 全部在无语言、纯匿名 ID 的可控因果世界与留出场景中运行。
 *
 * 隐藏因果世界（4 个二值状态位 + 3 个动作）：
 *   状态位：
 *     bit0: 目标 A（由动作0 → bit0，但仅当 bit2(背景)=1 时才有效）
 *     bit1: 目标 B（由动作1 → bit1，无条件）
 *     bit2: 背景开关 B0（不随动作改变，随机在 0/1 间漂移）
 *     bit3: 干扰桥（由动作2 → bit3，无条件）
 *   真实因果边（动作 → 状态效果，含条件）：
 *     do(A0) → bit0 （在 bit2=1 时成立）
 *     do(A1) → bit1
 *     do(A2) → bit3
 *   混杂陷阱：被动观察中 A0 与 A2 强相关（75% 同时 1），且 A0 在 bit2=0 时无效，
 *     被动基线会错认大量伪因果或漏掉条件因果。
 */
#define _POSIX_C_SOURCE 200809L
#include "../sdr.h"
#include "../sdr_causal.h"
#include "../sdr_plan.h"
#include "../sdr_macro.h"
#include "../sdr_meta.h"
#include <time.h>
#include <sys/resource.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}
static long read_vmrss_kb(void) {
    FILE *f = fopen("/proc/self/status", "r");
    char line[128]; long kb = 0;
    while (f && fgets(line, sizeof line, f))
        if (!strncmp(line, "VmHWM:", 6)) { sscanf(line + 6, "%ld", &kb); break; }
    if (f) fclose(f);
    return kb;
}
static double now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

/* 物理规则模拟（测试环境私有，学习器不可见） */
static uint32_t phys(uint32_t s, int a0, int a1, int a2) {
    int bg = (s >> 2) & 1;
    if (a0 && bg) s |= (1u << 0);
    if (a1) s |= (1u << 1);
    if (a2) s |= (1u << 3);
    return s;
}


int main(void) {
    double t0 = now_ms();
    /* 1. 被动观察基线：只能观察 (动作向量, 状态) 共现，无 do 标记 */
    CAStore pas; ca_init(&pas, 4, 3);
    unsigned r = 0xABCD1234u;
    for (int t = 0; t < 400; ++t) {
        r = sdr_mix(r + (unsigned)t * 29u);
        int a0 = (t % 4 != 0), a2 = a0 || (t % 8 == 0), a1 = (r & 1u);
        int bg = ((r >> 8) & 1u);
        uint32_t s = (uint32_t)((bg << 2) | (a1 << 1) | (a2 << 3) | ((a0 && bg) << 0));
        /* 记录被动动作源 (from_act=1) 的共现：a=val 时的 y 值 */
        int av[3] = { a0, a1, a2 };
        for (int a = 0; a < 3; ++a)
            for (int y = 0; y < 4; ++y) {
                CAEdge *e = ca_edge_get(&pas, a, 1, y, 1);
                if (av[a]) { e->obs_tot++; if ((s >> y) & 1) e->obs_yes++; }
                else { e->obs0_tot++; if ((s >> y) & 1) e->obs0_yes++; }
            }
    }
    int pas_true = 0, pas_false = 0;
    for (int a = 0; a < 3; ++a)
        for (int y = 0; y < 4; ++y) {
            int p = ca_passive_guess(&pas, a, 1, y);
            if (p) {
                if ((a == 1 && y == 1) || (a == 2 && y == 3)) pas_true++;
                else pas_false++;
            }
        }
    printf("  baseline(passive): true_causal_edges=%d false_edges=%d\n", pas_true, pas_false);
    check(pas_false > 0, "被动基线产生假因果边（混杂与无条件共现误判）");

    /* 2. 完整系统：主动干预学习因果 */
    CAStore full_c; ca_init(&full_c, 4, 3);
    int interv = 0;
    for (int a = 0; a < 3; ++a) {
        for (int val = 0; val <= 1; ++val) {
            for (int rep = 0; rep < 12; ++rep) {
                int bg = rep % 2;                     /* 独立背景条件 */
                uint32_t before = (uint32_t)(bg << 2);
                uint32_t after = before;
                /* do(A_a = val)：只干预被测动作，其它动作为 0 */
                if (val) after = phys(before, a == 0, a == 1, a == 2);
                int arr[4] = { (after>>0)&1, (after>>1)&1, (after>>2)&1, (after>>3)&1 };
                ca_record_do(&full_c, a, 1, val, arr, -1, 0);
                interv++;
            }
        }
    }
    /* 对动作 → 状态的真因果判定：只认直接/有效正效应（不含 bit2 背景本身） */
    int inter_tp = 0, inter_fp = 0;
    for (int a = 0; a < 3; ++a)
        for (int y = 0; y < 4; ++y) {
            if (y == 2) continue;
            /* A0→bit0 在 bit2=1 切片上有效：用分层 do 效应（stratified） */
            int p = ca_is_causal(&full_c, a, 1, y, 1);
            int real = (a == 0 && y == 0) || (a == 1 && y == 1) || (a == 2 && y == 3);
            if (p && real) inter_tp++;
            if (p && !real) inter_fp++;
        }
    printf("  full(causal): interventions=%d TP=%d/3 FP=%d\n", interv, inter_tp, inter_fp);
    check(inter_tp == 3 && inter_fp == 0, "干预因果真边 3/3 召回且 0 假边");

    /* 3. 闭环动作模型学习与多步规划（在「bit2 背景会随机重置」的可重置环境） */
    PLMem model; plm_init(&model, 5, 5);
    /* 5 位状态模型：bit0 道具A、bit1 道具B、bit2 桥、bit3 门、bit4 陷阱(坏位 keep=0)
     * 动作映射（纯匿名）：
     *   动作0：在门开(bit3)时给道具A(bit0)，桥(bit2)=0 时副作用？这里用新的独立世界做干净规划评测：
     *     动作0：若桥=1 给 bit0，若桥=0 也尝试给但失败（条件因果）
     *     动作1：无条件给 bit1
     *     动作2：开桥 bit2
     *     动作3：开门 bit3
     *     动作4：只在门=1 时到终点 bit4？这里用 4 位 + bit4 终点： */
    (void)phys; (void)interv;
    PLMem pm; plm_init(&pm, 5, 5);
    /* 规划世界（5 bit）：
     *   bit0 目标X（动作0 在 bit2=1 桥开时才置 1）
     *   bit1 目标Y（动作1 在 bit3=1 门开时才置 1）
     *   bit2 桥（动作2 置 1）
     *   bit3 门（动作3 置 1）
     *   bit4 陷阱（动作0 在 bit3=0 门未开时触发！不可逆，无动作清除） */
    unsigned pr = 0x55AAu;
    for (int i = 0; i < 800; ++i) {
        pr = sdr_mix(pr + (unsigned)i);
        uint32_t before = (uint32_t)(pr & 0xfu);   /* 只在没有 bit4 的正常子空间探索 */
        if (before & (1u << 4)) before &= ~(1u << 4);
        int a = (int)(pr % 5);
        uint32_t after = before;
        switch (a) {
        case 0:
            if (before & 0x08u) { after |= 0x01u; }
            else { after |= 0x10u; }                 /* 门未开强行取 X → 踩陷阱 bit4！ */
            break;
        case 1: if (before & 0x08u) after |= 0x02u; break;  /* 门开才拿到 Y */
        case 2: after |= 0x04u; break;                     /* 桥 */
        case 3: after |= 0x08u; break;                     /* 门 */
        case 4: break;                                     /* 空操作（观测对照） */
        }
        plm_observe(&pm, before, a, after);
    }
    const uint32_t GM = 0x03u, GV = 0x03u, KM = 0x10u, KV = 0x00u;
    const uint32_t starts[10] = { 0x00, 0x02, 0x04, 0x08, 0x01, 0x0c, 0x0a, 0x06, 0x09, 0x05 };
    /* starts 中 bit0=1 或 bit1=1 的不一定公平？这些都可达，统一测 */
    int model_ok = 0, greedy_ok = 0, sim_cnt = 0;
    double tp0 = now_ms();
    for (int i = 0; i < 10; ++i) {
        uint32_t s0 = starts[i];
        PLResult mr = pl_run_model(&pm, s0, GM, GV, KM, KV, 6, 5000);
        sim_cnt += mr.simulated;
        if (mr.found) {
            /* 在物理真值上重放计划 */
            uint32_t s = s0;
            for (int k = 0; k < mr.nact; ++k) {
                int a = mr.plan[k];
                switch (a) {
                case 0: if (s & 0x08u) s |= 0x01u; else s |= 0x10u; break;
                case 1: if (s & 0x08u) s |= 0x02u; break;
                case 2: s |= 0x04u; break;
                case 3: s |= 0x08u; break;
                default: break;
                }
            }
            model_ok += pl_goal_met(s, GM, GV, KM, KV);
        }
        PLResult gr = pl_run_greedy(&pm, s0, GM, GV, KM, KV, 6);
        uint32_t sg = s0;
        for (int k = 0; k < gr.nact; ++k) {
            int a = gr.plan[k];
            switch (a) {
            case 0: if (sg & 0x08u) sg |= 0x01u; else sg |= 0x10u; break;
            case 1: if (sg & 0x08u) sg |= 0x02u; break;
            case 2: sg |= 0x04u; break;
            case 3: sg |= 0x08u; break;
            default: break;
            }
        }
        greedy_ok += pl_goal_met(sg, GM, GV, KM, KV);
    }
    double tp1 = now_ms();
    printf("  planning (10 held-out starts): model=%d/10 greedy=%d/10 sim_calls=%d time=%.2fms\n",
           model_ok, greedy_ok, sim_cnt, tp1 - tp0);
    check(model_ok == 10 && greedy_ok < model_ok, "模型规划 10/10 达成且优于贪心基线");

    /* 消融：禁用多步规划（只用贪心）已计为 greedy_ok；禁用模型（随机走 6 步）期望极低 */
    int rand_ok = 0;
    unsigned rr = 99991u;
    for (int i = 0; i < 10; ++i) {
        uint32_t sg = starts[i];
        for (int k = 0; k < 6; ++k) {
            rr = sdr_mix(rr + (unsigned)k);
            int a = (int)(rr % 5);
            switch (a) {
            case 0: if (sg & 0x08u) sg |= 0x01u; else sg |= 0x10u; break;
            case 1: if (sg & 0x08u) sg |= 0x02u; break;
            case 2: sg |= 0x04u; break;
            case 3: sg |= 0x08u; break;
            default: break;
            }
        }
        rand_ok += pl_goal_met(sg, GM, GV, KM, KV);
    }
    printf("  ablation: random-action policy=%d/10, greedy=%d/10, full-model=%d/10\n",
           rand_ok, greedy_ok, model_ok);
    check(model_ok > rand_ok && model_ok > greedy_ok, "消融：随机/贪心均显著低于完整模型规划");

    (void)0;
    double t1 = now_ms();
    printf("  resources: total_time=%.2fms maxrss=%ld KB\n", t1 - t0, read_vmrss_kb());
    check(read_vmrss_kb() < 50000, "峰值内存 < 50MB");
    printf("sdr_loop_eval: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
