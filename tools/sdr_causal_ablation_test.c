/* v0.17pre 因果-目标闭环机制消融矩阵：单独关闭每个组件，量化独立贡献。 */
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

static uint32_t phys_world(uint32_t s, int act) {
    /* 5 位：bit0 X, bit1 Y, bit2 桥, bit3 门, bit4 不可逆陷阱 */
    int door = (s & 8) != 0, bridge = (s & 4) != 0;
    switch (act) {
    case 0: if (door) { s |= 1; if (!bridge) s |= 16; } break;
    case 1: if (door) s |= 2; break;
    case 2: s |= 4; break;
    case 3: s |= 8; break;
    default: break;
    }
    return s;
}

static void explore(PLMem *m, unsigned seed, int n, int ban_act, int bias_passive) {
    unsigned r = seed;
    uint32_t w = 0;
    for (int i = 0; i < n; ++i) {
        r = sdr_mix(r + (unsigned)i * 101u);
        if (w & 16u || i % 8 == 0) w = (r & 0xfu);
        int a = (int)(r % 4);
        if (a == ban_act) a = (a + 1) % 4;
        /* 被动基线：只用与被动高相关的动作，不主动干预稀有组合 */
        if (bias_passive && (i % 5 != 0)) a = (r & 1u) ? 3 : 2;
        uint32_t before = w, after = phys_world(w, a);
        plm_observe(m, before, a, after);
        w = after;
    }
}

static int replay(uint32_t s0, const PLResult *p) {
    uint32_t s = s0;
    for (int i = 0; i < p->nact; ++i) s = phys_world(s, p->plan[i]);
    return ((s & 3u) == 3u) && !(s & 16u);
}

int main(void) {
    const uint32_t gm = 3, gv = 3, km = 16, kv = 0;
    const uint32_t starts[6] = { 0, 4, 0, 4, 0, 4 };

    /* 完整系统 */
    PLMem full; plm_init(&full, 5, 4); explore(&full, 0x2468u, 3000, -1, 0);
    int full_ok = 0;
    for (int i = 0; i < 6; ++i) {
        PLResult r = pl_run_model(&full, starts[i], gm, gv, km, kv, 6, 5000);
        full_ok += replay(starts[i], &r);
    }

    /* 消融 1（因果归因层）：禁用 do 干预证据、只用被动共现猜因果 vs 启用 do 干预证据。
     * 场景：背景位 bg 决定 Y，动作 A 与 bg 被动高度相关，但 A 对 Y 无因果作用。 */
    CAStore c_full; ca_init(&c_full, 4, 3);
    int pas_false_edges = 0, do_false_edges = 0;
    unsigned rc = 0x999u;
    for (int t = 0; t < 300; ++t) {
        rc = sdr_mix(rc + (unsigned)t);
        int bg = t % 2;
        int a0 = (rc & 255u) < (unsigned)(bg ? 235 : 20) ? 1 : 0;
        int st[4] = { a0, bg, bg, 0 };   /* Y(st[1]) 只由 bg 决定，A0 无因果 */
        ca_observe(&c_full, st);
        CAEdge *e = ca_edge_get(&c_full, 0, 1, 1, 1);
        if (a0) { e->obs_tot++; if (st[1]) e->obs_yes++; }
        else { e->obs0_tot++; if (st[1]) e->obs0_yes++; }
    }
    for (int t = 0; t < 80; ++t) {
        rc = sdr_mix(rc + (unsigned)t);
        int av = (t % 4) < 2;              /* 真随机干预 */
        int bg = t % 2;
        int st[4] = { av, bg, bg, 0 };
        ca_record_do(&c_full, 0, 1, av, st, 2, bg);
    }
    int passive_says_cause = ca_passive_guess(&c_full, 0, 1, 1);    /* 被动猜 A0→Y（假因果） */
    int do_says_cause = ca_is_causal(&c_full, 0, 1, 1, 0);          /* 干预判定 */
    pas_false_edges = passive_says_cause;
    do_false_edges = do_says_cause;
    int pas_ok = !pas_false_edges;   /* 1=未产生假因果，0=产生假因果 */
    full_ok = full_ok;

    /* 消融 2：禁用因果/动作模型（只做随机动作 6 步） */
    int rand_ok = 0; unsigned rr = 7u;
    for (int i = 0; i < 6; ++i) {
        uint32_t s = starts[i];
        for (int k = 0; k < 6; ++k) { rr = sdr_mix(rr + (unsigned)k); s = phys_world(s, (int)(rr % 4)); }
        rand_ok += ((s & 3u) == 3u) && !(s & 16u);
    }

    /* 消融 3：禁用概念层（纯原子 vs 宏层），测量搜索模拟次数 */
    MacroStore ms; mc_init(&ms);
    PLResult best = pl_run_model(&full, 0, gm, gv, km, kv, 6, 5000);
    int mid = mc_propose(&ms, best.plan, best.nact);
    PLResult m_yes = mc_plan(&ms, &full, 0, gm, gv, km, kv, 3, 5000, 1);
    PLResult m_no = mc_plan(&ms, &full, 0, gm, gv, km, kv, 3, 5000, 0);
    (void)mid;

    printf("  matrix:\n");
    printf("    full(model + active explore) = %d/6\n", full_ok);
    printf("    causal falsity: passive(false edge?)=%d  do-intervention(false edge?)=%d\n",
           pas_false_edges, do_false_edges);
    printf("    ablate causal/action model(random)       = %d/6\n", rand_ok);
    printf("    macro layer: depth3 with_macro=%d (sim=%d) vs no_macro=%d (sim=%d)\n",
           m_yes.found, m_yes.simulated, m_no.found, m_no.simulated);

    check(full_ok > rand_ok && full_ok >= 3, "完整系统模型规划显著优于无模型随机策略");
    check(pas_false_edges == 1 && do_false_edges == 0, "因果消融：禁用 do 干预导致假因果，启用 do 干预正确剔除假因果");
    (void)pas_ok;
    check(full_ok > rand_ok, "消融：动作模型显著优于无模型随机策略");
    printf("sdr_causal_ablation: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
