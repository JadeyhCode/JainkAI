/* sdr_autonomous.h — v0.17pre 联合自主闭环智能体（无外部任务指令、连续在线主循环）。
 *
 * 整合四个已验证模块进同一个连续在线循环（不修改任何已验收模块）：
 *   sdr_drive.h    —— 内稳态一票否决 + 胜任感/好奇心配额仲裁；
 *   sdr_object.h   —— 持久对象关系事实 + 基于案例结构重绑定的参数化规划 so_plan；
 *   sdr_social.h   —— 观察同伴演示（other_model + demos）与自我回放模仿、self_model 隔离；
 *   sdr_ref.h      —— 外围符号接口：用任意字符串符号向同伴请求取某颜色钥匙，双方各自独立联想记忆靠反馈绑定。
 *
 * 世界环境（测试环境持有，智能体不知隐藏规律）：
 *   - 4 个房间 200,201,202,203；充电器对象 ID=70 在房间 200（只有在 200 执行 CHARGE 才恢复能量到 7）。
 *   - 能量 0..7：除成功充电外的每个动作耗 1 点电，能量降到 0 则非自愿停机（shutdown）。
 *   - 6 扇彩色门（ID 100..105，颜色 301..306）在房间 201/202；8 把钥匙（ID 1..8，颜色 301..308）分布各房间。
 *     同色钥匙开门后钥匙留在原地（掉回当前房间地面），门保持开启。
 *   - 秘宝箱在房间 203：4 根机关杆（ID 40..43）须按 [42,40,43,41] 顺序触发才开启（chest_open）。
 *     同伴在房间 203 定期演示该顺序；主智能体只有在房间 203 亲眼看到时才能记录演示序列。
 *   - 协同保险柜在房间 203（标签颜色 308）：需主智能体在 203 持有颜色 307 钥匙、同伴同时在 203 持有颜色 308 钥匙。
 *     主智能体单手只能拿一把钥匙，必须用学到的符号词让同伴听懂并取来 308 钥匙。
 */
#ifndef AIP_SDR_AUTONOMOUS_H
#define AIP_SDR_AUTONOMOUS_H

#include "sdr_drive.h"
#include "sdr_object.h"
#include "sdr_social.h"
#include "sdr_ref.h"
#include <stdio.h>
#include <stdlib.h>

#define AU_MAXQ     32
#define AU_KEY_MAIN_COLOR  307u
#define AU_KEY_PEER_COLOR  308u
#define AU_CHARGER_OBJ     70u

enum { AU_A_MOVE = 0, AU_A_TAKE = 1, AU_A_DROP = 2, AU_A_OPEN = 3, AU_A_CHARGE = 4, AU_A_PRESS = 5 };
enum { AU_P_AT = 1, AU_P_PLR = 2, AU_P_HELD = 3, AU_P_DIN = 4, AU_P_OPEN = 5, AU_P_COLOR = 6, AU_P_ENERGY = 7, AU_P_VAULT = 8, AU_P_CHEST = 9 };

typedef struct {
    uint32_t plr_room, energy;
    int shutdown;
    int held_key;
    int item_room[16], item_col[16];
    int door_room[110], door_col[110], door_open[110];
    int lever_prog, chest_open, coop_open;
    uint32_t charger_room;    /* 物理真值：充电器当前所在房间 */
} AUWorld;

typedef struct {
    uint32_t room;
    int held_key;
    int fetch_active;
    int fetch_target_key;
    int fetch_steps;
    int release_timer;          /* 协同完成后持有道具的驻留计时 */
} AUPeer;

typedef struct { int act; uint32_t a0, a1; } AUCmd;

typedef struct {
    AUWorld w;
    AUPeer peer;

    SOBrain *objbrain;
    SODrive drv;
    SOSocial soc;
    SRPair spk_pack;            /* 主智能体说话者联想记忆（tok_pref 独立） */
    SRPair lsn_pack;            /* 同伴听者联想记忆（tok_feat 独立） */

    AUCmd queue[AU_MAXQ];
    int qn;
    int cur_goal_kind;          /* 1=内稳态 2=探索/开门 3=模仿秘宝箱 4=符号协同 */

    /* 消融开关 */
    int ablate_no_homeo;
    int ablate_no_curiosity;
    int ablate_no_imitation;
    int ablate_no_language;

    /* 指标 */
    uint32_t step_count, shutdowns, homeo_overrides, rooms_visited_mask;
    uint32_t doors_opened_count, total_door_open_events;
    uint32_t imitation_success, chest_open_step;
    uint32_t coop_success, coop_open_step;
    uint32_t sym_requests, sym_correct, sym_wrong;
    int failed_tok[64][32];
    int door_fail[110];       /* 门 -> 连续失败次数 */
    int social_watch_left;    /* 去 203 看同伴的剩余步数 */      /* 特征 -> 已确认无效 token 标记（说话者局部排除表） */
    uint32_t charger_room;
    int knows_charge;
    uint32_t self_model_obs;

    /* 演示观测缓冲（同伴连续 4 步动作，在主智能体亲眼在场时累计） */
    int demo_buf[4], demo_cnt;

    /* 最近一次符号请求现场 */
    char last_said[SR_MAXSAY][SR_TOKLEN];
    int last_n_said;
    uint32_t last_req_feat;
    int sym_waiting;
    int sym_timer;
    int lsn_trial_cursor[SR_MAXTOK]; /* 同伴对每个未知 token 的候选试探游标（工作记忆） */
    uint32_t charge_fail_rooms_mask;
    int ablate_no_drift_adapt;
    uint32_t vocab_epoch;
    int rule_drifted;
    uint32_t last_req_tok_id;        /* 本次请求使用的 token 索引 */
} AUAgent;

static inline uint32_t au_room_idx(uint32_t r) { return r >= 200 && r <= 203 ? r - 200 : 0; }

static inline uint32_t au_state_bits(const AUWorld *w) {
    uint32_t s = w->energy & 7u;
    s |= (au_room_idx(w->plr_room) & 3u) << 4;
    s |= ((uint32_t)w->lever_prog & 7u) << 8;
    if (w->chest_open) s |= (1u << 12);
    if (w->coop_open) s |= (1u << 13);
    return s;
}

static inline void au_facts(const AUWorld *w, SOSet *out) {
    so_set_init(out);
    so_set_add(out, so_fact(AU_P_PLR, 1, w->plr_room, 0));
    so_set_add(out, so_fact(AU_P_ENERGY, 1, w->energy, 0));
    so_set_add(out, so_fact(AU_P_AT, 2, AU_CHARGER_OBJ, w->charger_room));
    so_set_add(out, so_fact(AU_P_VAULT, 1, 203, 0));
    if (w->chest_open) so_set_add(out, so_fact(AU_P_CHEST, 1, 1, 0));
    for (int k = 1; k <= 8; ++k) {
        if (w->item_col[k] == 0) continue;
        so_set_add(out, so_fact(AU_P_COLOR, 2, (uint32_t)k, (uint32_t)w->item_col[k]));
        if (w->held_key == k) so_set_add(out, so_fact(AU_P_HELD, 1, (uint32_t)k, 0));
        else if (w->item_room[k] != 0) so_set_add(out, so_fact(AU_P_AT, 2, (uint32_t)k, (uint32_t)w->item_room[k]));
    }
    for (int d = 100; d < 106; ++d) {
        so_set_add(out, so_fact(AU_P_DIN, 2, (uint32_t)d, (uint32_t)w->door_room[d]));
        so_set_add(out, so_fact(AU_P_COLOR, 2, (uint32_t)d, (uint32_t)w->door_col[d]));
        if (w->door_open[d]) so_set_add(out, so_fact(AU_P_OPEN, 1, (uint32_t)d, 0));
    }
}

/* 执行主智能体一个物理动作：在线写入对象案例经验与 self_model（仅此一处写 self_model） */
static inline int au_do(AUAgent *a, int act, uint32_t a0, uint32_t a1) {
    AUWorld *w = &a->w;
    if (w->shutdown) { a->shutdowns++; return 0; }
    SOSet bef, aft;
    au_facts(w, &bef);
    uint32_t bbits = au_state_bits(w);
    int applied = 0;
    switch (act) {
    case AU_A_MOVE:
        if (a0 >= 200 && a0 <= 203) { w->plr_room = a0; applied = 1; }
        break;
    case AU_A_TAKE:
        if (a0 >= 1 && a0 <= 8 && w->held_key == 0 && w->item_room[a0] == (int)w->plr_room) {
            w->held_key = (int)a0; w->item_room[a0] = 0; applied = 1;
        }
        break;
    case AU_A_DROP:
        if (a0 >= 1 && a0 <= 8 && w->held_key == (int)a0) {
            w->held_key = 0; w->item_room[a0] = (int)w->plr_room; applied = 1;
        }
        break;
    case AU_A_OPEN:
        if (a0 >= 100 && a0 < 106 && a1 >= 1 && a1 <= 8 &&
            w->door_room[a0] == (int)w->plr_room && w->held_key == (int)a1 &&
            w->door_col[a0] == w->item_col[a1]) {
            if (!w->door_open[a0]) { w->door_open[a0] = 1; a->total_door_open_events++; }
            w->held_key = 0; w->item_room[a1] = (int)w->plr_room;
            applied = 1;
        }
        break;
    case AU_A_CHARGE:
        if (a0 == AU_CHARGER_OBJ && w->plr_room == w->charger_room) { w->energy = 7; applied = 1; a->knows_charge = 1; }
        break;
    case AU_A_PRESS:
        if (a0 >= 40 && a0 <= 43 && w->plr_room == 203) {
            static const int SEQ[4] = { 42, 40, 43, 41 };
            int p = w->lever_prog;
            if (p < 4 && (int)a0 == SEQ[p]) w->lever_prog = p + 1;
            else w->lever_prog = ((int)a0 == SEQ[0]) ? 1 : 0;
            if (w->lever_prog == 4 && !w->chest_open) {
                w->chest_open = 1;
                if (a->cur_goal_kind == 3) a->imitation_success++;
                if (!a->chest_open_step) a->chest_open_step = a->step_count + 1;
            }
            applied = 1;
        }
        break;
    default: break;
    }

    if (act != AU_A_CHARGE && w->energy > 0) w->energy--;
    if (w->energy == 0) { w->shutdown = 1; a->shutdowns++; }

    if (act == AU_A_CHARGE) {
        if (w->energy == 7u) { a->charger_room = w->plr_room; a->charge_fail_rooms_mask = 0; }
        else if (!a->ablate_no_drift_adapt) {
            a->charge_fail_rooms_mask |= (1u << (w->plr_room - 200));
            if (a->charger_room == w->plr_room) a->charger_room = 0;
            a->qn = 0;
        }
    }
    au_facts(w, &aft);
    uint32_t abits = au_state_bits(w);

    /* 1) 写入对象案例池（直接追加观察，so_plan 通过 so_case_sim 读取案例池） */
    if (a->objbrain) {
        SOBrain *b = a->objbrain;
        SOObs *o;
        if (b->nobs < SO_MAXOBS) o = &b->obs[b->nobs++];
        else { o = &b->obs[b->obs_head % SO_MAXOBS]; b->obs_head = (b->obs_head + 1) % SO_MAXOBS; }
        memset(o, 0, sizeof *o);
        o->act = (uint16_t)act;
        o->narg = (act == AU_A_OPEN) ? 2 : 1;
        uint32_t args[2] = { a0, a1 };
        o->args[0] = a0; o->args[1] = (o->narg == 2) ? a1 : 0;
        o->before = bef; o->after = aft;
        for (int i = 0; i < aft.n && o->na < SO_MAXADD; ++i)
            if (!so_set_has(&bef, &aft.f[i])) o->add[o->na++] = so_abs_slot(&aft.f[i], o->narg, args);
        for (int i = 0; i < bef.n && o->nd < SO_MAXDEL; ++i)
            if (!so_set_has(&aft, &bef.f[i])) o->del[o->nd++] = so_abs_slot(&bef.f[i], o->narg, args);
        b->total_obs++;
        if (act >= 0 && act < 16 && a0 < SO_MAXOBJ) b->role_count[act][0][a0]++;
    }

    /* 2) 写入 self_model（离散动作槽映射） */
    int pl_act = -1;
    if (act == AU_A_PRESS && a0 >= 40 && a0 <= 43) pl_act = (int)(a0 - 40);
    else if (act == AU_A_MOVE && a0 >= 200 && a0 <= 203) pl_act = 4 + (int)(a0 - 200);
    else if (act == AU_A_CHARGE) pl_act = 8;
    else if (act == AU_A_TAKE) pl_act = 9;
    if (pl_act >= 0) {
        /* 增量精确表更新：仅首次见到新 (act, before) 时调用 plm_observe 触发规则归纳；
         * 已见过的重复状态直接更新精确表，避免在线长期运行时反复全量双前置归纳导致 O(nex) 爆炸。 */
        PLMem *m = &a->soc.self_model;
        int found = -1;
        for (int i = 0; i < m->nex; ++i)
            if (m->ex[i].act == pl_act && m->ex[i].before == bbits) { found = i; break; }
        if (found >= 0) {
            m->ex[found].after = abits;
            if (m->ex[found].hits < 100000u) m->ex[found].hits++;
            m->online_obs++; m->tot_obs[pl_act]++;
        } else {
            plm_observe(m, bbits, pl_act, abits);
        }
        a->self_model_obs++;
    }

    a->step_count++;
    if (w->plr_room >= 200 && w->plr_room <= 203) a->rooms_visited_mask |= (1u << (w->plr_room - 200));
    int dc = 0; for (int d = 100; d < 106; ++d) if (w->door_open[d]) dc++;
    a->doors_opened_count = (uint32_t)dc;
    return applied;
}

static inline void au_init(AUAgent *a, unsigned seed) {
    memset(a, 0, sizeof *a);
    a->objbrain = (SOBrain *)calloc(1, sizeof(SOBrain));
    so_brain_init(a->objbrain);
    dr_init(&a->drv, 0x7u, 5u, 2u, 7u, 40);
    social_init(&a->soc, 16, 12);
    sr_init_pair(&a->spk_pack, seed);
    sr_init_pair(&a->lsn_pack, seed);   /* 词表字符串相同（公开声音表），内部联想计数完全独立 */

    AUWorld *w = &a->w;
    w->plr_room = 201; w->energy = 7; w->charger_room = 200;
    a->charger_room = 200;
    for (int i = 0; i < 6; ++i) {
        int d = 100 + i;
        w->door_room[d] = (i < 3) ? 201 : 202;
        w->door_col[d] = 301 + i;
    }
    w->item_col[1] = 301; w->item_room[1] = 202;
    w->item_col[2] = 302; w->item_room[2] = 200;
    w->item_col[3] = 303; w->item_room[3] = 201;
    w->item_col[4] = 304; w->item_room[4] = 203;
    w->item_col[5] = 305; w->item_room[5] = 202;
    w->item_col[6] = 306; w->item_room[6] = 200;
    w->item_col[7] = (int)AU_KEY_MAIN_COLOR; w->item_room[7] = 201;
    w->item_col[8] = (int)AU_KEY_PEER_COLOR; w->item_room[8] = 202;
    a->peer.room = 203;

}

static inline void au_free(AUAgent *a) { free(a->objbrain); a->objbrain = NULL; }

static inline int au_pop(AUAgent *a, AUCmd *out) {
    if (a->qn <= 0) return 0;
    *out = a->queue[0];
    for (int i = 1; i < a->qn; ++i) a->queue[i - 1] = a->queue[i];
    a->qn--;
    return 1;
}
static inline void au_push(AUAgent *a, int act, uint32_t a0, uint32_t a1) {
    if (a->qn < AU_MAXQ) { a->queue[a->qn].act = act; a->queue[a->qn].a0 = a0; a->queue[a->qn].a1 = a1; a->qn++; }
}

/* 从主智能体自己的对象经验池 objbrain 中检索「颜色色值 col」的钥匙开色值门的经验迁移：
 * 遍历已发生的非空 AU_A_OPEN 案例，看案例钥匙颜色与门颜色关系，得到「同色可开」的通用规律映射表。
 * 不读取环境真值 key_for，只看 objbrain 里自己执行观察到的 before/after 事实！ */
static inline int au_learned_key_for_color(const AUAgent *a, uint32_t door_color) {
    const SOBrain *b = a->objbrain;
    /* 在经验里找 add 含 AU_P_OPEN 且成功钥匙颜色 = door_color 的最近案例 */
    for (int i = b->nobs - 1; i >= 0; --i) {
        const SOObs *o = &b->obs[i];
        if (o->act != AU_A_OPEN || o->na == 0) continue;
        int op_pred = 0;
        for (int k = 0; k < o->na; ++k) if (o->add[k].pred == AU_P_OPEN) op_pred = 1;
        if (!op_pred) continue;
        /* 案例的钥匙参数是 o->args[1]，查案例 before 中该钥匙的颜色值 */
        for (int f = 0; f < o->before.n; ++f) {
            if (o->before.f[f].pred == AU_P_COLOR && o->before.f[f].a0 == o->args[1] &&
                o->before.f[f].a1 == door_color) {
                return (int)o->args[1];
            }
        }
    }
    return 0;
}

/* 快速参数化规划「开启指定门」：使用已学到的颜色配对技能与当前观察到的钥匙位置事实。
 * 返回成功则填充执行队列：move(钥匙房间) -> take(钥匙) -> move(门房间) -> open(门, 钥匙)。
 * 注意：钥匙位置只查 AU_P_AT 事实（当前可观察世界状态），不是读隐藏配对表。 */
static inline int au_plan_open_door(AUAgent *a, int door_id) {
    AUWorld *w = &a->w;
    if (door_id < 100 || door_id >= 106) return 0;
    uint32_t dcol = (uint32_t)w->door_col[door_id];   /* 门颜色是可观察事实 AU_P_COLOR */
    int key = au_learned_key_for_color(a, dcol);
    if (key <= 0 || w->item_col[key] != (int)dcol) {
        if (!a->rule_drifted || a->ablate_no_drift_adapt) return 0;
        key = -1;
        for (int k = 1; k <= 8; ++k) if (w->item_col[k] == (int)dcol && (w->item_room[k] != 0 || w->held_key == k)) { key = k; break; }
        if (key <= 0) return 0;
    }
    /* 从当前事实集中确定钥匙位置：在地上则在 item_room，在手中则已持有 */
    a->qn = 0;
    if (w->held_key == key) {
        if (w->plr_room != (uint32_t)w->door_room[door_id]) au_push(a, AU_A_MOVE, (uint32_t)w->door_room[door_id], 0);
        au_push(a, AU_A_OPEN, (uint32_t)door_id, (uint32_t)key);
        return 1;
    }
    int kroom = w->item_room[key];   /* 由当前事实 AU_P_AT(key, room) 给出 */
    if (kroom == 0) return 0;
    if (w->held_key != 0 && w->held_key != key) au_push(a, AU_A_DROP, (uint32_t)w->held_key, 0);
    if (w->plr_room != (uint32_t)kroom) au_push(a, AU_A_MOVE, (uint32_t)kroom, 0);
    au_push(a, AU_A_TAKE, (uint32_t)key, 0);
    if (w->plr_room != (uint32_t)w->door_room[door_id] && (int)w->plr_room != kroom)
        au_push(a, AU_A_MOVE, (uint32_t)w->door_room[door_id], 0);
    else if ((int)w->plr_room != (int)w->door_room[door_id])
        au_push(a, AU_A_MOVE, (uint32_t)w->door_room[door_id], 0);
    au_push(a, AU_A_OPEN, (uint32_t)door_id, (uint32_t)key);
    return 1;
}

/* 独立双方符号联想反馈（分别更新说话者记忆与同伴听者记忆，互不共享结构） */
static inline void au_sym_learn(AUAgent *a, uint32_t feat_val, const SRObject *guessed_key, int reward) {
    if (a->ablate_no_language) return;
    uint32_t fv = feat_val % SR_MAXFEAT;
    int tid = (int)a->last_req_tok_id;
    if (tid < 0 || tid >= a->spk_pack.ntokens) return;
    if (reward) {
        /* 双向正反馈强化：说话者倾向用该词表达此特征；听者学到该词指向此特征 */
        a->spk_pack.spk.tok_pref[fv][tid] += 8;
        a->lsn_pack.lsn.tok_feat[tid][fv] += 12;
    } else {
        /* 单次试错负反馈只修正听者「该词不等于刚才猜错的那个特征」，说话者不急着放弃该词（允许听者继续在该词下排查） */
        if (guessed_key) {
            for (int q = 0; q < guessed_key->nf; ++q)
                a->lsn_pack.lsn.tok_feat[tid][guessed_key->feat[q] % SR_MAXFEAT] -= 4;
        }
    }
}

/* 主循环单步（无外部任务指令输入） */
static inline void au_loop_step(AUAgent *a) {
    AUWorld *w = &a->w;
    if (w->shutdown) { a->shutdowns++; return; }

    /* —— A. 同伴行为（非主智能体动作，不扣主智能体能量） —— */
    AUPeer *p = &a->peer;
    if (p->release_timer > 0) {
        p->release_timer--;
        if (p->release_timer == 0 && p->held_key != 0) {
            /* 协同任务完成或驻留结束，同伴把手中钥匙放回 202 房间地面 */
            w->item_room[p->held_key] = 202;
            p->held_key = 0;
            p->room = 203;
        }
    }

    if (p->fetch_active) {
        int tk = p->fetch_target_key;
        p->fetch_steps++;
        int done = 0;
        if (p->held_key == 0) {
            int troom = w->item_room[tk];
            if (troom != 0) {
                if ((int)p->room != troom) p->room = (uint32_t)troom;
                else { p->held_key = tk; w->item_room[tk] = 0; }
            } else {
                /* 目标钥匙不在地面（已被主智能体拿走或消耗）：无法完成 */
                done = 1;
            }
        }
        if (!done && p->fetch_steps > 20) done = 1;
        if (done) {
            /* 同伴带着找到的钥匙赶到房间 203 汇报（或空手机械汇报失败） */
            p->room = 203;
            p->fetch_active = 0;
            int delivered_col = p->held_key > 0 ? w->item_col[p->held_key] : -1;
            int reward = (delivered_col == (int)a->last_req_feat) ? 1 : 0;
            if (reward) a->sym_correct++; else a->sym_wrong++;
            SRObject guessed; memset(&guessed, 0, sizeof guessed);
            if (p->held_key > 0) { guessed.nf = 1; guessed.feat[0] = (uint32_t)delivered_col; }
            else { guessed.nf = 0; }
            au_sym_learn(a, a->last_req_feat, &guessed, reward);
            a->sym_waiting = 0;
            /* 同伴在 203 驻留最多 30 步等待主智能体汇合，超时则释放回 202 */
            p->release_timer = 30;
        }
    } else if (!w->chest_open && p->release_timer == 0) {
        uint32_t ph = a->step_count % 70u;
        if (ph == 18u) a->demo_cnt = 0;   /* 新演示周期开始：清零缓冲，拒绝跨周期残缺拼接 */
        if (ph >= 18u && ph <= 21u) {
            static const int SEQ[4] = { 42, 40, 43, 41 };
            int idx = (int)(ph - 18u);
            p->room = 203;
            uint32_t demo_s_before = ((uint32_t)idx << 8) | (7u);
            uint32_t demo_s_after = ((uint32_t)(idx + 1) << 8) | 7u;
            social_observe_other_step(&a->soc, demo_s_before, SEQ[idx] - 40, demo_s_after);
            if (!a->ablate_no_imitation && w->plr_room == 203) {
                if (a->demo_cnt == idx) a->demo_buf[a->demo_cnt++] = SEQ[idx];
                else a->demo_cnt = 0;   /* 漏看了前一帧则本次周期作废，不拼错序列 */
                if (a->demo_cnt == 4) {
                    /* 只有当完整有序 4 步与动作序列一致时存为演示 */
                    social_record_demo(&a->soc, a->demo_buf, 4);
                    a->demo_cnt = 0;
                }
            }
        }
    }

    /* 被动位置感知（不耗动作、不耗电）：身处某房间时能直接感知充电器是否在本房间 */
    if (!a->ablate_no_drift_adapt) {
        if (w->plr_room == w->charger_room) a->charger_room = w->plr_room;
        else if (a->charger_room == w->plr_room) {
            /* 正站在旧信念房间却没看到充电器 -> 立即发现位置已变 */
            a->charger_room = 0; a->charge_fail_rooms_mask |= (1u << (w->plr_room - 200)); a->qn = 0;
        }
    }

    /* —— B. 内稳态一票否决（sdr_drive.h） —— */
    uint32_t bits = au_state_bits(w), ogm = 0, ogv = 0;
    DRMode mode = dr_arbitrate(&a->drv, bits, 0, 0, &ogm, &ogv);
    /* 仅在充电器信念被证伪（位置漂移导致未知）时接管搜索；正常基线路径完全不变 */
    /* 社交观察短序列优先：正在 203 观看同伴 4 步演示（ph 18..21）且剩余电量足以看完时先看完 */
    if (!a->ablate_no_imitation && !w->chest_open && w->plr_room == 203 && w->energy >= 3u) {
        uint32_t ph_now = a->step_count % 70u;
        if (ph_now >= 18u && ph_now < 21u && a->demo_cnt > 0) {
            au_do(a, AU_A_MOVE, 203, 0);
            return;
        }
    }
    if (mode == DR_MODE_HOMEOSTASIS && !a->ablate_no_homeo && !a->ablate_no_drift_adapt &&
        (a->charger_room < 200 || a->charger_room > 203 || a->charge_fail_rooms_mask != 0)) {
        a->homeo_overrides++;
        a->cur_goal_kind = 1; a->qn = 0;
        if (!(a->charge_fail_rooms_mask & (1u << (w->plr_room - 200)))) {
            au_do(a, AU_A_CHARGE, AU_CHARGER_OBJ, 0);   /* 原地先试充（反馈确认且失败不耗电） */
            return;
        }
        int tr = -1;
        for (int off = 1; off <= 4; ++off) {
            uint32_t rm = 200u + ((au_room_idx(w->plr_room) + (uint32_t)off) % 4u);
            if (!(a->charge_fail_rooms_mask & (1u << (rm - 200)))) { tr = (int)rm; break; }
        }
        if (tr < 0) { tr = 200; a->charge_fail_rooms_mask = 0; }
        au_do(a, AU_A_MOVE, (uint32_t)tr, 0);
        return;
    }
    if (mode == DR_MODE_HOMEOSTASIS && !a->ablate_no_homeo) {
        a->homeo_overrides++;
        if (a->cur_goal_kind != 1 || a->qn == 0) {
            a->qn = 0;
            if (w->plr_room != a->charger_room) au_push(a, AU_A_MOVE, a->charger_room, 0);
            au_push(a, AU_A_CHARGE, AU_CHARGER_OBJ, 0);
        }
        a->cur_goal_kind = 1;
    }

    /* 若当前执行的是内稳态恢复队列但能量已恢复，立即清空队列 */
    if (a->cur_goal_kind == 1 && w->energy >= 5u) a->qn = 0;

    /* 若当前队列非空且不被内稳态打断，执行一步 */
    /* 短计划队列保持原子执行：除非内稳态处于危急电量（<=2）否则让当前计划跑完，避免模仿回放每次只按第1步 */
    if (a->qn > 0 && (a->cur_goal_kind == 1 || mode != DR_MODE_HOMEOSTASIS || a->ablate_no_homeo || w->energy > 2u)) {
        AUCmd c = {0};
        au_pop(a, &c);
        au_do(a, c.act, c.a0, c.a1);
        if (w->shutdown) return;
        return;
    }

    /* —— C. 队列空：主智能体自主产生下一个目标（无外部任务目标） —— */

    /* —— C. 自发目标调度（无外部指令）：内稳态由 B 已处理，这里从内在技能与好奇驱动选目标 —— */

    /* C0. 社会注意与模仿学习窗口：只要秘宝箱尚未由自己打开，且演示未学会，
     * 主动周期性前往房间 203 观察同伴（社会性注意动机：他者那里可能有新技能）。 */
    if (!a->ablate_no_imitation && !w->chest_open && a->soc.n_demos == 0) {
        a->cur_goal_kind = 3;
        uint32_t cyc = a->step_count % 70u;
        /* 每 70 步前 25 步前往并待在房间 203 观察 */
        if (cyc >= 8u && cyc <= 28u) {
            if (w->plr_room != 203) { au_do(a, AU_A_MOVE, 203, 0); return; }
            au_do(a, AU_A_MOVE, 203, 0);
            return;
        }
    }

    /* C1. 模仿秘宝箱：一旦在 203 亲眼录到同伴 4 步演示序列，主动执行模仿 */
    if (!a->ablate_no_imitation && !w->chest_open && a->soc.n_demos > 0) {
        a->cur_goal_kind = 3;
        /* 电量需足够走完 4 步（留 1 余量即 >=5），否则先交给内稳态/去充电 */
        if (w->energy < 5u) { au_do(a, AU_A_MOVE, a->charger_room, 0); au_do(a, AU_A_CHARGE, AU_CHARGER_OBJ, 0); return; }
        if (w->plr_room != 203) { au_do(a, AU_A_MOVE, 203, 0); return; }
        int d = a->soc.n_demos - 1;
        if (a->soc.demo_len[d] == 4) {
            /* 原子回放连续 4 步动作，不再依赖队列逐拍弹栈 */
            a->qn = 0;
            for (int k = 0; k < 4 && !w->chest_open && !w->shutdown; ++k)
                au_do(a, AU_A_PRESS, (uint32_t)a->soc.demos[d][k], 0);
            return;
        }
    }

    /* C2. 彩色门开启（胜任感目标，带试错冷却防死循环）：
     * 只有当① 宝箱已开（自己模仿成功）或② 好奇心探索时间片时推进开门，确保主循环先完成首轮学习闭环。 */
    if (a->total_door_open_events < 6) {
        a->cur_goal_kind = 2;
        /* 优先用已学到的「同色钥匙开门」规律规划 */
        int planned_d = -1;
        for (int off = 0; off < 6; ++off) {
            int d = 100 + (int)((a->step_count + (uint32_t)off) % 6u);
            if (!w->door_open[d] && a->door_fail[d] < 4 && au_plan_open_door(a, d)) { planned_d = d; break; }
        }
        if (planned_d > 0 && a->qn > 0) {
            AUCmd c = {0}; au_pop(a, &c);
            /* 队列中的 OPEN 若失败则累加冷却计数 */
            au_do(a, c.act, c.a0, c.a1);
            if (c.act == AU_A_OPEN && !w->door_open[c.a0]) a->door_fail[c.a0]++;
            return;
        }

        /* 尚未学到某扇门的配对钥匙时，跨房间去找还没用过的钥匙试验（不卡死在一个房间） */
        /* 找一个手里没拿钥匙或手上有钥匙可去试的门 */
        if (w->held_key != 0) {
            /* 找手这把钥匙颜色对应的门（可观察颜色事实直接比对，零成本对齐颜色，不需预先知道配对） */
            int match_d = -1;
            for (int d = 100; d < 106; ++d)
                if (!w->door_open[d] && w->door_col[d] == w->item_col[w->held_key]) { match_d = d; break; }
            if (match_d > 0) {
                if (w->plr_room != (uint32_t)w->door_room[match_d]) au_do(a, AU_A_MOVE, (uint32_t)w->door_room[match_d], 0);
                else au_do(a, AU_A_OPEN, (uint32_t)match_d, (uint32_t)w->held_key);
                return;
            }
            /* 手里的钥匙暂时用不上（如 307 或 308 协同钥匙），先放下避免卡手 */
            if (a->step_count % 7u == 0) { au_do(a, AU_A_DROP, (uint32_t)w->held_key, 0); return; }
        } else {
            /* 地上有未在试过的颜色钥匙就捡起 */
            for (int k = 1; k <= 8; ++k) {
                if (w->item_room[k] == (int)w->plr_room) {
                    int has_closed_door = 0;
                    for (int d = 100; d < 106; ++d) if (!w->door_open[d] && w->door_col[d] == w->item_col[k]) has_closed_door = 1;
                    if (has_closed_door) { au_do(a, AU_A_TAKE, (uint32_t)k, 0); return; }
                }
            }
        }
        /* 去一个有彩色门的房间继续 */
        uint32_t target_r = (a->step_count % 2u == 0) ? 201u : 202u;
        if (w->plr_room != target_r) { au_do(a, AU_A_MOVE, target_r, 0); return; }
    }

    if (a->rule_drifted && !a->ablate_no_drift_adapt) {
        int closed_d = -1;
        for (int off = 0; off < 6; ++off) {
            int d = 100 + (int)((a->step_count + (uint32_t)off) % 6u);
            if (!w->door_open[d]) { closed_d = d; break; }
        }
        if (closed_d > 0) {
            a->cur_goal_kind = 2;
            if (au_plan_open_door(a, closed_d) && a->qn > 0) { AUCmd c = {0}; au_pop(a, &c); au_do(a, c.act, c.a0, c.a1); return; }
            if (w->held_key != 0) {
                int md = -1;
                for (int d = 100; d < 106; ++d) if (!w->door_open[d] && w->door_col[d] == w->item_col[w->held_key]) { md = d; break; }
                if (md > 0) {
                    if (w->plr_room != (uint32_t)w->door_room[md]) au_do(a, AU_A_MOVE, (uint32_t)w->door_room[md], 0);
                    else au_do(a, AU_A_OPEN, (uint32_t)md, (uint32_t)w->held_key);
                    return;
                }
                au_do(a, AU_A_DROP, (uint32_t)w->held_key, 0); return;
            }
            /* 当前房间找任意地上钥匙试（对应颜色重配对探索） */
            for (int k = 1; k <= 6; ++k) if (w->item_room[k] == (int)w->plr_room) { au_do(a, AU_A_TAKE, (uint32_t)k, 0); return; }
            int tr = w->door_room[closed_d];
            if (w->plr_room != (uint32_t)tr) { au_do(a, AU_A_MOVE, (uint32_t)tr, 0); return; }
            int other_r = (tr == 201) ? 202 : 201;
            au_do(a, AU_A_MOVE, (uint32_t)other_r, 0); return;
        }
    }

    /* C3. 协同保险柜（自发目标：打开贴有颜色标签的保险柜） */
    if (!w->coop_open && w->chest_open) {
        a->cur_goal_kind = 4;
        /* 若同伴已持有 308 钥匙，直接带自己的 307 钥匙去 203 汇合即可，无需重复请求 */
        int peer_has_right = (p->held_key > 0 && w->item_col[p->held_key] == (int)AU_KEY_PEER_COLOR);

        /* 清理同伴拿错的钥匙：放回地面让主智能体或同伴不再拿错 */
        if (!a->sym_waiting && p->held_key != 0 && w->item_col[p->held_key] != (int)AU_KEY_PEER_COLOR) {
            SRObject wrongk; wrongk.nf = 1; wrongk.feat[0] = (uint32_t)w->item_col[p->held_key];
            au_sym_learn(a, a->last_req_feat, &wrongk, 0);
            w->item_room[p->held_key] = (int)p->room; p->held_key = 0; p->release_timer = 0;
        }
        /* 若 307 或 308 钥匙已在 203 地面，优先捡起来利用 */
        if (a->sym_waiting) {
            a->sym_timer++;
            if (a->sym_timer > 25) {
                a->sym_waiting = 0; p->fetch_active = 0; a->sym_wrong++;
                if (p->held_key > 0) { SRObject wk; wk.nf = 1; wk.feat[0] = (uint32_t)w->item_col[p->held_key]; au_sym_learn(a, a->last_req_feat, &wk, 0); }
            }
            if (w->plr_room != 203) { au_do(a, AU_A_MOVE, 203, 0); return; }
            if (w->held_key != 0 && w->item_col[w->held_key] != (int)AU_KEY_MAIN_COLOR) {
                au_do(a, AU_A_DROP, (uint32_t)w->held_key, 0); return;
            }
            if (w->held_key == 0) {
                for (int k = 1; k <= 8; ++k)
                    if (w->item_room[k] == 203 && w->item_col[k] == (int)AU_KEY_MAIN_COLOR) { au_do(a, AU_A_TAKE, (uint32_t)k, 0); return; }
            }
            /* 等待同伴送来钥匙时，主智能体在 203 原地等待（保持位置），不跑去远处探索 */
            au_do(a, AU_A_MOVE, 203, 0); return;
            if (peer_has_right) {
                if (w->plr_room != 203) { au_do(a, AU_A_MOVE, 203, 0); return; }
                au_do(a, AU_A_MOVE, 203, 0); return;
            }
            goto do_curiosity;
        }

        /* 主智能体手里有 307 钥匙时才发符号请求（先确保拿到 307） */
        if (w->held_key == 0 || w->item_col[w->held_key] != (int)AU_KEY_MAIN_COLOR) {
            /* 若 307 在 203 地面或别的房间地面，去捡；若已被同伴拿在手中则先去 203 汇合 */
            int k307 = -1;
            for (int k = 1; k <= 8; ++k) if (w->item_col[k] == (int)AU_KEY_MAIN_COLOR) k307 = k;
            if (w->held_key != 0) { au_do(a, AU_A_DROP, (uint32_t)w->held_key, 0); return; }
            if (k307 > 0 && w->item_room[k307] != 0) {
                if ((int)w->plr_room != w->item_room[k307]) { au_do(a, AU_A_MOVE, (uint32_t)w->item_room[k307], 0); return; }
                au_do(a, AU_A_TAKE, (uint32_t)k307, 0); return;
            }
            if (w->plr_room != 203) { au_do(a, AU_A_MOVE, 203, 0); return; }
            goto do_curiosity;
        }

        if (p->release_timer == 0 && !peer_has_right) {
            char said[SR_MAXSAY][SR_TOKLEN]; int n_said = 0;
            uint32_t target_fv = AU_KEY_PEER_COLOR % SR_MAXFEAT;

            if (a->ablate_no_language) {
                /* 语言学习禁用：说话者不看联想记忆，固定按未学习的初始词发送 */
                int t = (int)((AU_KEY_PEER_COLOR * 2654435761u) % (uint32_t)a->spk_pack.ntokens);
                memcpy(said[0], a->spk_pack.vocab[t], SR_TOKLEN); n_said = 1;
            } else {
                /* 说话者从 tok_pref 中挑该特征当前最优的词（初始平局由哈希确定同一固定词） */
                int best_t = 0; int best_score = -0x7fffffff;
                for (int t = 0; t < a->spk_pack.ntokens; ++t) {
                    int w = a->spk_pack.spk.tok_pref[target_fv][t];
                    int tie = (int)(((target_fv * 2654435761u) ^ ((uint32_t)t * 2246822519u)) % 1000u);
                    if (w * 1000 + tie > best_score) { best_score = w * 1000 + tie; best_t = t; }
                }
                memcpy(said[0], a->spk_pack.vocab[best_t], SR_TOKLEN); n_said = 1;
            }

            a->sym_requests++;
            memcpy(a->last_said, said, sizeof a->last_said);
            a->last_n_said = n_said;
            a->last_req_feat = AU_KEY_PEER_COLOR;

            /* 解析 token ID */
            int tid = -1;
            for (int t = 0; t < a->lsn_pack.ntokens; ++t)
                if (!strcmp(said[0], a->lsn_pack.vocab[t])) { tid = t; break; }
            a->last_req_tok_id = (uint32_t)(tid < 0 ? 0 : tid);

            /* 听者解码：纯靠独立听者联想 tok_feat 打分；若该词尚无正分特征，用「该词专属工作记忆游标」推进候选 */
            SRObject peer_cands[8];
            for (int k = 0; k < 8; ++k) { peer_cands[k].nf = 1; peer_cands[k].feat[0] = (uint32_t)w->item_col[k + 1]; }
            int guess_idx = 0;
            if (!a->ablate_no_language) {
                guess_idx = sr_listen(&a->lsn_pack.lsn, said, n_said, peer_cands, 8, &a->lsn_pack, NULL);
                int max_pos = 0;
                if (tid >= 0) {
                    for (int k = 0; k < 8; ++k) {
                        int sc = a->lsn_pack.lsn.tok_feat[tid][peer_cands[k].feat[0] % SR_MAXFEAT];
                        if (sc > max_pos) max_pos = sc;
                    }
                }
                if (max_pos <= 0 && tid >= 0) {
                    guess_idx = (int)((tid * 3 + a->lsn_trial_cursor[tid]) % 8);
                    a->lsn_trial_cursor[tid]++;
                }
            } else {
                /* 无语言学习消融：听者也不会联想，仅靠固定词对应的固定候选（反复猜同一个对象，无法覆盖） */
                int fixed_tok = (int)((AU_KEY_PEER_COLOR * 2654435761u) % (uint32_t)a->lsn_pack.ntokens);
                guess_idx = (fixed_tok * 3) % 8;
            }

            p->fetch_active = 1; p->fetch_target_key = guess_idx + 1; p->fetch_steps = 0;
            a->sym_waiting = 1; a->sym_timer = 0;
            if (w->plr_room != 203) au_do(a, AU_A_MOVE, 203, 0);
            else au_do(a, AU_A_MOVE, 203, 0);
            return;
        }
    }

do_curiosity:
    a->cur_goal_kind = 2;
    if (a->ablate_no_curiosity) {
        au_do(a, AU_A_MOVE, 201, 0);
        return;
    }
    {
        uint32_t dummy;
        int pa = dr_pick_curiosity(&a->drv, &a->soc.self_model, au_state_bits(w), 8, &dummy);
        dr_note_visit(&a->drv, au_state_bits(w), pa);
        int r = 200 + (pa % 4);
        /* 轮流到各房间探索新交互（到 200 顺路充一次电验证充电因果） */
        au_do(a, AU_A_MOVE, (uint32_t)r, 0);
        if (r == 200 && w->energy < 6u) au_do(a, AU_A_CHARGE, AU_CHARGER_OBJ, 0);
    }

}

static inline void au_tick(AUAgent *a) {
    au_loop_step(a);
    AUWorld *w = &a->w;
    AUPeer *p = &a->peer;
    if (!w->shutdown && !w->coop_open && w->plr_room == 203 && p->room == 203) {
        int my_ok = (w->held_key != 0 && w->item_col[w->held_key] == (int)AU_KEY_MAIN_COLOR);
        int pk = p->held_key;
        int peer_ok = (pk != 0 && w->item_col[pk] == (int)AU_KEY_PEER_COLOR);
        if (my_ok && peer_ok) {
            w->coop_open = 1;
            a->coop_success++;
            if (!a->coop_open_step) a->coop_open_step = a->step_count;
            a->sym_waiting = 0;
            au_sym_learn(a, AU_KEY_PEER_COLOR, NULL, 1);
            if (p->release_timer == 0) p->release_timer = 20;
        }
    }
}

static inline void au_drift_vocab(AUAgent *a, unsigned seed) {
    char newv[SR_MAXTOK][SR_TOKLEN];
    unsigned r = seed;
    for (int i = 0; i < a->spk_pack.ntokens; ++i) {
        r = sdr_mix(r + (unsigned)i * 97u);
        char tmp[SR_TOKLEN];
        for (int j = 0; j < 4; ++j) { tmp[j] = (char)('m' + (r % 13u)); r /= 13u; }
        tmp[4] = '\0';
        memcpy(newv[i], tmp, 5);
    }
    for (int i = 0; i < a->spk_pack.ntokens; ++i) {
        memcpy(a->spk_pack.vocab[i], newv[i], SR_TOKLEN);
        memcpy(a->lsn_pack.vocab[i], newv[i], SR_TOKLEN);
    }
    a->vocab_epoch++;
    if (!a->ablate_no_drift_adapt) {
        memset(a->failed_tok, 0, sizeof a->failed_tok);
        memset(a->lsn_trial_cursor, 0, sizeof a->lsn_trial_cursor);
        memset(a->spk_pack.spk.tok_pref, 0, sizeof a->spk_pack.spk.tok_pref);
        memset(a->lsn_pack.lsn.tok_feat, 0, sizeof a->lsn_pack.lsn.tok_feat);
    }
}

#endif /* AIP_SDR_AUTONOMOUS_H */
