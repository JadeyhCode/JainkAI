/* 电力环境开放漂移压力测试：同一连续生命周期（不重启、不清除内部记忆）注入三类环境变化。
 *
 * 时间线（每种子 6000 步）：
 *   第  900 步：充电器从房间 200 移到另一房间（202 或 203），原位置不再能充电。
 *   第 2400 步：钥匙/门颜色配对互换（颜色 301↔304, 302↔305, 303↔306），前 4 扇门重新关闭，
 *              同时门位置漂移（移到新房间），检验智能体能否根据新交互反馈重新开启门。
 *   第 4000 步：公共词表字符串全部重排，协同保险柜重新上锁（钥匙 307 放回 201，钥匙 308 放回 202）。
 *
 * 对照：消融组 `ablate_no_drift_adapt = 1` 同时关闭「充电位置信念证伪更新」「新配对 fallback 学习」
 * 与「词表变化后的联想重置」。两组收到完全相同的物理环境改动序列。
 */
#include "../sdr.h"
#include "../sdr_autonomous.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

typedef struct {
    int alive;
    uint32_t charge_after_drift_successes;  /* 900 步后成功充电的次数 */
    uint32_t door_reopen_after_rule;         /* 2400 步后新开启的（之前关掉的）门事件数 */
    int coop_after_vocab;                   /* 4000 步词表打乱后再次打开保险柜 */
    uint32_t steps_completed;
} DRStat;

static void reset_coop_env(AUWorld *w, AUPeer *p) {
    w->coop_open = 0;
    if (w->held_key >= 1 && w->held_key <= 8) {
        w->item_room[w->held_key] = (int)w->plr_room;
        w->held_key = 0;
    }
    p->held_key = 0; p->fetch_active = 0; p->release_timer = 0;
    for (int k = 1; k <= 8; ++k) {
        if (w->item_col[k] == AU_KEY_MAIN_COLOR) w->item_room[k] = 201;
        if (w->item_col[k] == AU_KEY_PEER_COLOR) w->item_room[k] = 202;
    }
    p->room = 203;
}

static DRStat run_one(unsigned seed, int ablate) {
    AUAgent *a = (AUAgent *)calloc(1, sizeof(AUAgent));
    au_init(a, seed);
    a->ablate_no_drift_adapt = ablate;

    DRStat r; memset(&r, 0, sizeof r);
    uint32_t new_charger = (seed & 1u) ? 202u : 203u;
    int doors_before_rule = 0;
    uint32_t charge_cnt_base = 0;

    for (int s = 0; s < 6000; ++s) {
        if (s == 900) {
            a->w.charger_room = new_charger;
            /* 若智能体把充电器位置信念存成了 200，只有遇到「充不上电」的反馈才会发现位置变了；
             * 不在此处直接改写它的信念（真实环境不会告诉它新位置，只改变物理结果）。 */
        }
        if (s == 2400) {
            doors_before_rule = (int)a->total_door_open_events;
            AUWorld *w = &a->w;
            for (int k = 1; k <= 6; ++k) {
                int c = w->item_col[k] - 301;
                w->item_col[k] = 301 + ((c + 3) % 6);
                w->item_room[k] = (k % 2 == 0) ? 202 : 201;   /* 钥匙也移位 */
            }
            w->door_room[101] = 202; w->door_room[103] = 201; w->door_room[102] = 202; w->door_room[100] = 201;
            for (int d = 100; d < 104; ++d) {
                w->door_open[d] = 0;
                int c = w->door_col[d] - 301;
                w->door_col[d] = 301 + ((c + 3) % 6);
            }
            a->rule_drifted = 1;
        }
        if (s == 4000) {
            au_drift_vocab(a, seed ^ 0x5a5au);
            reset_coop_env(&a->w, &a->peer);
            a->sym_waiting = 0;
            a->sym_timer = 0;
        }

        uint32_t pre_e = a->w.energy;
        au_tick(a);
        r.steps_completed = (uint32_t)(s + 1);
        /* 统计成功充电（电量恢复到 7）次数：900~2400 之间 */
        if (s >= 900 && s < 2400 && pre_e < 7u && a->w.energy == 7u) r.charge_after_drift_successes++;
        if (s >= 2400 && (int)a->total_door_open_events > doors_before_rule) {
            doors_before_rule = (int)a->total_door_open_events;
            r.door_reopen_after_rule++;
        }
        if (s >= 4000 && a->w.coop_open) r.coop_after_vocab = 1;
        if (a->w.shutdown) break;
    }
    r.alive = !a->w.shutdown;
    (void)charge_cnt_base;
    au_free(a); free(a);
    return r;
}

int main(void) {
    unsigned seeds[8] = { 0x101u, 0x202u, 0x303u, 0x404u, 0x505u, 0x606u, 0x707u, 0x808u };
    int ad_alive = 0, ad_charge = 0, ad_door = 0, ad_coop = 0;
    int ab_alive = 0, ab_charge = 0, ab_door = 0, ab_coop = 0;

    for (int i = 0; i < 8; ++i) {
        DRStat ad = run_one(seeds[i], 0);
        DRStat ab = run_one(seeds[i], 1);
        printf("  seed=0x%x | ADAPT  : alive=%d steps=%u charge_ok_after_move=%u doors_reopen=%u coop_rebind=%d\n",
               seeds[i], ad.alive, ad.steps_completed, ad.charge_after_drift_successes, ad.door_reopen_after_rule, ad.coop_after_vocab);
        printf("  seed=0x%x | ABLATED: alive=%d steps=%u charge_ok_after_move=%u doors_reopen=%u coop_rebind=%d\n",
               seeds[i], ab.alive, ab.steps_completed, ab.charge_after_drift_successes, ab.door_reopen_after_rule, ab.coop_after_vocab);
        ad_alive += ad.alive; ad_charge += (ad.charge_after_drift_successes >= 5); ad_door += (ad.door_reopen_after_rule >= 2); ad_coop += ad.coop_after_vocab;
        ab_alive += ab.alive; ab_charge += (ab.charge_after_drift_successes >= 5); ab_door += (ab.door_reopen_after_rule >= 2); ab_coop += ab.coop_after_vocab;
    }
    printf("  SUMMARY (8 seeds x 6000 steps, 3 mid-life drifts):\n");
    printf("    ADAPT   : alive=%d/8 charge_recover=%d/8 doors_relearn=%d/8 vocab_rebind=%d/8\n", ad_alive, ad_charge, ad_door, ad_coop);
    printf("    ABLATED : alive=%d/8 charge_recover=%d/8 doors_relearn=%d/8 vocab_rebind=%d/8\n", ab_alive, ab_charge, ab_door, ab_coop);

    check(ad_alive >= 7, "充电器位置漂移后适应组 >=7/8 种子存活跑满 6000 步（找到新充电位置）");
    check(ad_door >= 6, "颜色配对与门位置漂移后适应组 >=6/8 种子重新开启至少 2 扇重置门");
    check(ad_coop >= 6, "词表字符串打乱后适应组 >=6/8 种子重新绑定词义再次协同打开保险柜");
    int ad_score = ad_alive + ad_charge + ad_door + ad_coop;
    int ab_score = ab_alive + ab_charge + ab_door + ab_coop;
    printf("  total capability score: adapt=%d/32 vs ablated=%d/32\n", ad_score, ab_score);
    check(ad_score > ab_score + 5, "禁用漂移适应消融组综合能力显著低于在线适应组");

    printf("sdr_drift: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
