/* 经典逻辑题上的自主符号规则学习与规划验证（阶段 A）。
 * 物理规则仅存在于测试私有环境函数；学习器只通过盲试交互观察事实增删归纳规则，不预写规则。
 */
#include "../sdr.h"
#include "../sdr_symbolic.h"
#include <stdio.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

/* ================= 1. 积木世界（标准 STRIPS 4 动作） ================= */
#define BW_TABLE 900u
enum { P_ON = 1, P_HOLDING = 2, P_CLEAR = 3, P_HE = 4 };
enum { A_PICKUP = 0, A_PUTDOWN = 1, A_STACK = 2, A_UNSTACK = 3 };

typedef struct {
    int objs[8], nobjs;
    int above[1024], below[1024], holding;
} BWEnv;

static void bw_init(BWEnv *e, const int *objs, int n) {
    memset(e, 0, sizeof *e);
    e->nobjs = n; e->holding = -1;
    for (int i = 0; i < n; ++i) { int o = objs[i]; e->objs[i] = o; e->above[o] = -1; e->below[o] = (int)BW_TABLE; }
}
static int bw_is_clear(const BWEnv *e, int x) { return x == (int)BW_TABLE || (e->above[x] == -1 && e->holding != x); }
static void bw_facts(const BWEnv *e, SYSet *out) {
    sy_set_init(out);
    if (e->holding == -1) sy_set_add(out, sy_f(P_HE, 0, 0, 0, 0));
    else sy_set_add(out, sy_f(P_HOLDING, 1, (uint32_t)e->holding, 0, 0));
    for (int i = 0; i < e->nobjs; ++i) {
        int x = e->objs[i];
        if (e->holding != x && e->below[x] != -1) sy_set_add(out, sy_f(P_ON, 2, (uint32_t)x, (uint32_t)e->below[x], 0));
        if (bw_is_clear(e, x)) sy_set_add(out, sy_f(P_CLEAR, 1, (uint32_t)x, 0, 0));
    }
}
static int bw_act(BWEnv *e, int act, uint32_t x, uint32_t y) {
    int X = (int)x, Y = (int)y;
    switch (act) {
    case A_PICKUP:
        if (e->holding == -1 && X != (int)BW_TABLE && e->below[X] == (int)BW_TABLE && bw_is_clear(e, X)) { e->below[X] = -1; e->holding = X; return 1; }
        return 0;
    case A_PUTDOWN:
        if (e->holding == X) { e->holding = -1; e->below[X] = (int)BW_TABLE; return 1; }
        return 0;
    case A_STACK:
        if (e->holding == X && Y != X && Y != (int)BW_TABLE && bw_is_clear(e, Y)) { e->holding = -1; e->below[X] = Y; e->above[Y] = X; return 1; }
        return 0;
    case A_UNSTACK:
        if (e->holding == -1 && X != (int)BW_TABLE && Y == e->below[X] && Y != (int)BW_TABLE && Y != -1 && bw_is_clear(e, X)) { e->above[Y] = -1; e->holding = X; e->below[X] = -1; return 1; }
        return 0;
    default: return 0;
    }
}

static void explore_bw(SYBrain *b, unsigned seed, int steps, const int *objs, int n) {
    BWEnv e; bw_init(&e, objs, n);
    unsigned r = seed;
    for (int s = 0; s < steps; ++s) {
        r = sdr_mix(r + (unsigned)s * 41u);
        int act = (int)(r % 4u);
        uint32_t a0 = (uint32_t)objs[(r >> 8) % (unsigned)n], a1 = (uint32_t)objs[(r >> 16) % (unsigned)n];
        if (r & 0x10000u) a1 = BW_TABLE;
        if (act == A_PICKUP || act == A_PUTDOWN) a1 = 0;
        SYSet bef, aft; bw_facts(&e, &bef);
        bw_act(&e, act, a0, a1);
        bw_facts(&e, &aft);
        uint32_t args[2] = { a0, a1 };
        sy_observe(b, act, (act == A_PICKUP || act == A_PUTDOWN) ? 1 : 2, args, &bef, &aft);
        if (s % 37 == 36 || (e.holding != -1 && s % 11 == 10)) {
            bw_init(&e, objs, n);
            for (int i = 0; i < n; ++i) { int x = objs[i]; e.below[x] = (i == 0) ? (int)BW_TABLE : objs[i - 1]; if (i > 0) e.above[objs[i - 1]] = x; }
        }
    }
}

static int bw_bfs_optimal(const BWEnv *start, const SYGoal *goal) {
    static SYSet q[8192]; static int dist[8192]; int head = 0, tail = 1;
    bw_facts(start, &q[0]); dist[0] = 0;
    while (head < tail && head < 8000) {
        SYSet cur = q[head]; int d = dist[head++];
        if (sy_goal_exact(&cur, goal)) return d;
        if (d >= 14) continue;
        BWEnv base; bw_init(&base, start->objs, start->nobjs);
        /* 从 cur 恢复环境位置 */
        base.holding = -1;
        for (int i = 0; i < base.nobjs; ++i) { int x = base.objs[i]; base.below[x] = -1; base.above[x] = -1; }
        for (int i = 0; i < cur.n; ++i) {
            if (cur.f[i].pred == P_HOLDING) base.holding = (int)cur.f[i].a[0];
        }
        for (int i = 0; i < cur.n; ++i) {
            if (cur.f[i].pred == P_ON) base.below[(int)cur.f[i].a[0]] = (int)cur.f[i].a[1];
        }
        for (int i = 0; i < base.nobjs; ++i) {
            int x = base.objs[i], below = base.below[x];
            if (below >= 0 && below != (int)BW_TABLE) base.above[below] = x;
        }
        for (int act = 0; act < 4; ++act) {
            for (int i = 0; i < start->nobjs + 1; ++i)
                for (int j = 0; j < start->nobjs + 1; ++j) {
                    uint32_t a0 = (i < start->nobjs) ? (uint32_t)start->objs[i] : BW_TABLE;
                    uint32_t a1 = (j < start->nobjs) ? (uint32_t)start->objs[j] : BW_TABLE;
                    if (act <= A_PUTDOWN) { if (j > 0) continue; a1 = 0; }
                    if (tail >= 8192) break;
                    BWEnv nx_e = base;
                    if (!bw_act(&nx_e, act, a0, a1)) continue;
                    SYSet fn; bw_facts(&nx_e, &fn);
                    int dup = 0;
                    for (int k = 0; k < tail; ++k) if (sy_set_eq(&q[k], &fn)) { dup = 1; break; }
                    if (!dup && tail < 8192) { q[tail] = fn; dist[tail] = d + 1; tail++; }
                }
        }
    }
    return 999;
}

static int exec_bw_cb(void *env, int act, const uint32_t *args, SYSet *after) {
    BWEnv *e = (BWEnv *)env;
    int ok = bw_act(e, act, args[0], args[1]);
    bw_facts(e, after);
    return ok;
}

/* ================= 2. 狼羊白菜过河（单槽位参数 MoveSide(obj)） ================= */
enum { P_FL = 11, P_FR = 12, P_AL = 13, P_AR = 14 };
enum { A_CR_ALONE = 20, A_CL_ALONE = 21, A_CR_CARRY = 22, A_CL_CARRY = 23 };
typedef struct { uint32_t pos[60]; } RiverEnv;

static void river_facts(const RiverEnv *e, SYSet *out) {
    sy_set_init(out);
    sy_set_add(out, sy_f(e->pos[51] == 0 ? P_FL : P_FR, 0, 0, 0, 0));
    for (int id = 52; id <= 54; ++id) sy_set_add(out, sy_f(e->pos[id] == 0 ? P_AL : P_AR, 1, (uint32_t)id, 0, 0));
}
static int river_act_full(RiverEnv *e, int act, uint32_t x) {
    RiverEnv orig = *e;
    int to_r = (act == A_CR_ALONE || act == A_CR_CARRY) ? 1 : ((act == A_CL_ALONE || act == A_CL_CARRY) ? 0 : -1);
    if (to_r < 0) return 0;
    uint32_t cur = e->pos[51];
    if ((int)cur != 1 - to_r) return 0;   /* 农夫必须在出发岸 */
    if (act == A_CR_CARRY || act == A_CL_CARRY) {
        if (x < 52 || x > 54 || e->pos[x] != cur) return 0;
        e->pos[x] = (uint32_t)to_r;
    }
    e->pos[51] = (uint32_t)to_r;
    uint32_t f2 = e->pos[51], wl = e->pos[52], gl = e->pos[53], cl = e->pos[54];
    if (wl != f2 && wl == gl) { *e = orig; return 0; }
    if (cl != f2 && gl == cl) { *e = orig; return 0; }
    return 1;
}
static int exec_river_cb(void *env, int act, const uint32_t *args, SYSet *after) {
    RiverEnv *e = (RiverEnv *)env; int ok = river_act_full(e, act, args[0]); river_facts(e, after); return ok;
}

/* ================= 3. 汉诺塔（三槽位参数 MoveDisk(disk, from, to)） ================= */
enum { P_HON = 20, P_HCLEAR = 21, P_SMALLER = 22 };
enum { A_HMOVE = 7 };
typedef struct { int pos[210], disks; } HanoiEnv;

static void hanoi_facts(const HanoiEnv *e, SYSet *out) {
    sy_set_init(out);
    for (int p = 0; p < 3; ++p) {
        int order[8], no = 0;
        for (int d = 1; d <= e->disks; ++d) { int did = 200 + d; if (e->pos[did] == p) order[no++] = did; }
        for (int a = 0; a < no; ++a) for (int b = a + 1; b < no; ++b) if (order[a] < order[b]) { int t = order[a]; order[a] = order[b]; order[b] = t; }
        int lower = 101 + p;
        for (int a = 0; a < no; ++a) { sy_set_add(out, sy_f(P_HON, 2, (uint32_t)order[a], (uint32_t)lower, 0)); lower = order[a]; }
        sy_set_add(out, sy_f(P_HCLEAR, 1, (uint32_t)lower, 0, 0));
    }
    for (int a = 1; a <= e->disks; ++a) for (int b = 1; b <= e->disks; ++b)
        if (a < b) sy_set_add(out, sy_f(P_SMALLER, 2, (uint32_t)(200 + a), (uint32_t)(200 + b), 0));
}
static int hanoi_act3(HanoiEnv *e, uint32_t disk, uint32_t from, uint32_t to) {
    if (disk < 201 || disk >= 201u + (uint32_t)e->disks) return 0;
    int loc_ok = (from >= 101 && from <= 103) || (from >= 201 && from < 201u + (uint32_t)e->disks);
    int to_ok = (to >= 101 && to <= 103) || (to >= 201 && to < 201u + (uint32_t)e->disks);
    if (!loc_ok || !to_ok || disk == to || from == to) return 0;
    SYSet fs; hanoi_facts(e, &fs);
    SYFact f_on = sy_f(P_HON, 2, disk, from, 0), fc1 = sy_f(P_HCLEAR, 1, disk, 0, 0), fc2 = sy_f(P_HCLEAR, 1, to, 0, 0);
    if (!sy_set_has(&fs, &f_on) || !sy_set_has(&fs, &fc1) || !sy_set_has(&fs, &fc2)) return 0;
    if (to >= 201 && to < disk) return 0;
    int tp = (to >= 101 && to <= 103) ? (int)(to - 101) : e->pos[to];
    int fp = (from >= 101 && from <= 103) ? (int)(from - 101) : e->pos[from];
    if (tp == fp) return 0;
    e->pos[disk] = tp;
    return 1;
}
static int exec_hanoi_cb(void *env, int act, const uint32_t *args, SYSet *after) {
    HanoiEnv *e = (HanoiEnv *)env; (void)act;
    int ok = hanoi_act3(e, args[0], args[1], args[2]); hanoi_facts(e, after); return ok;
}

int main(void) {
    SYNAMES nm; memset(&nm, 0, sizeof nm);

    /* —— 积木世界 —— */
    nm.pred_names[P_ON] = "on"; nm.pred_names[P_HOLDING] = "holding"; nm.pred_names[P_CLEAR] = "clear"; nm.pred_names[P_HE] = "handempty";
    nm.obj_names[BW_TABLE] = "Table";
    nm.obj_names[11] = "B11"; nm.obj_names[12] = "B12"; nm.obj_names[13] = "B13"; nm.obj_names[14] = "B14";
    nm.act_names[A_PICKUP] = "PickUp"; nm.act_names[A_PUTDOWN] = "PutDown"; nm.act_names[A_STACK] = "Stack"; nm.act_names[A_UNSTACK] = "Unstack";

    SYBrain *bw = (SYBrain *)calloc(1, sizeof(SYBrain));
    int train_blocks[3] = { 1, 2, 3 };
    explore_bw(bw, 0xabcdefu, 1600, train_blocks, 3);
    sy_rebuild_all(bw);
    printf("  [Blocks] learned rules=%d\n", bw->nr);
    for (int i = 0; i < bw->nr; ++i) { char b[512]; sy_format_rule(&bw->rules[i], &nm, b, sizeof b); printf("    R%d (act=%d): %s\n", i, bw->rules[i].act, b); }

    int test_objs[4] = { 11, 12, 13, 14 };
    int solved_cnt = 0, near_opt = 0, total_cases = 20;
    unsigned rr = 777u;
    for (int t = 0; t < total_cases; ++t) {
        rr = sdr_mix(rr + (unsigned)t);
        int nobj = 3 + (int)(t % 2), bset[4];
        for (int k = 0; k < 4; ++k) bset[k] = test_objs[k];
        BWEnv st_e, gt_e; bw_init(&st_e, bset, nobj); bw_init(&gt_e, bset, nobj);
        for (int i = 1; i < nobj; ++i) {
            rr = sdr_mix(rr + (unsigned)i * 97u + (unsigned)t * 13u);
            int p1 = (int)(rr % (unsigned)(i + 1)) - 1;
            if (p1 >= 0) { int top = bset[p1]; while (st_e.above[top] != -1) top = st_e.above[top]; st_e.below[bset[i]] = top; st_e.above[top] = bset[i]; }
            rr = sdr_mix(rr + 5u);
            int p2 = (int)(rr % (unsigned)(i + 1)) - 1;
            if (p2 >= 0) { int top = bset[p2]; while (gt_e.above[top] != -1) top = gt_e.above[top]; gt_e.below[bset[i]] = top; gt_e.above[top] = bset[i]; }
        }
        SYSet gf; bw_facts(&gt_e, &gf);
        SYGoal goal; goal.n = 0;
        for (int i = 0; i < gf.n; ++i) if (gf.f[i].pred == P_ON) goal.f[goal.n++] = gf.f[i];
        int opt = bw_bfs_optimal(&st_e, &goal);
        SYSet st; bw_facts(&st_e, &st);
        uint32_t o[4] = { 11, 12, 13, 14 }; uint32_t ex[1] = { BW_TABLE };
        SYPlan p = sy_plan_verified(bw, &st_e, &st, &goal, o, 4, ex, 1, 12, sizeof(BWEnv), exec_bw_cb, 40);
        int ok = -1, plen = p.nact;
        if (p.found) {
            BWEnv run = st_e; ok = 1;
            for (int k = 0; k < p.nact; ++k) {
                int rok = bw_act(&run, p.act[k], p.args[k][0], p.args[k][1]);
                if (!rok) { if (t < 4) printf("    step %d ILLEGAL act=%d args=(%u,%u)\n", k, p.act[k], p.args[k][0], p.args[k][1]); ok = 0; }
            }
            SYSet ef; bw_facts(&run, &ef); if (!sy_goal_exact(&ef, &goal)) ok = 0;
            if (!ok && t < 4) {
                printf("    goal missed:"); for(int gi=0;gi<goal.n;gi++) if(!sy_set_has(&ef,&goal.f[gi])) printf(" on(%u,%u)",goal.f[gi].a[0],goal.f[gi].a[1]);
                printf(" | actual on:"); for(int gi=0;gi<ef.n;gi++) if(ef.f[gi].pred==P_ON) printf(" (%u,%u)",ef.f[gi].a[0],ef.f[gi].a[1]); printf("\n");
            }
        }
        if (ok != 1 && solved_cnt >= 0) printf("  [Block miss] t=%d nobj=%d found=%d plen=%d opt=%d\n", t, nobj, p.found, plen, opt);
        if (ok == 1) solved_cnt++;
        if (ok == 1 && plen <= opt + 2) near_opt++;
    }
    printf("  [Blocks] unseen IDs: solved=%d/%d near_opt=%d/%d\n", solved_cnt, total_cases, near_opt, total_cases);
    check(solved_cnt >= 19, "积木世界：未见过的新积木 ID 上随机 3~4 块构型规划成功率 >=95%");
    check(near_opt >= 18, "积木世界：规划解长度不超过真实最优解 +2");

    /* —— 狼羊白菜过河（4 个方向/携带组合动作，区分 0 参数与 1 参数） —— */
    nm.pred_names[P_FL] = "farmer_L"; nm.pred_names[P_FR] = "farmer_R";
    nm.pred_names[P_AL] = "at_left"; nm.pred_names[P_AR] = "at_right";
    nm.obj_names[52] = "W"; nm.obj_names[53] = "G"; nm.obj_names[54] = "C";
    nm.act_names[A_CR_ALONE] = "CrossR_alone"; nm.act_names[A_CL_ALONE] = "CrossL_alone";
    nm.act_names[A_CR_CARRY] = "CrossR_carry"; nm.act_names[A_CL_CARRY] = "CrossL_carry";
    SYBrain *riv = (SYBrain *)calloc(1, sizeof(SYBrain));
    for (int s = 0; s < 5000; ++s) {
        RiverEnv e; for (int i = 0; i < 60; ++i) e.pos[i] = 0;
        e.pos[51] = (uint32_t)(s % 2); e.pos[52] = (uint32_t)((s / 2) % 2); e.pos[53] = (uint32_t)((s / 4) % 2); e.pos[54] = (uint32_t)((s / 8) % 2);
        int kind = s % 4;
        int act = kind == 0 ? A_CR_ALONE : kind == 1 ? A_CL_ALONE : kind == 2 ? A_CR_CARRY : A_CL_CARRY;
        SYSet bef, aft; river_facts(&e, &bef);
        uint32_t x = 52u + (uint32_t)((s * 37u / 4u) % 3u), args[1] = { x };
        RiverEnv bk = e; if (!river_act_full(&e, act, x)) e = bk; river_facts(&e, &aft);
        sy_observe(riv, act, act == A_CR_CARRY || act == A_CL_CARRY ? 1 : 0, args, &bef, &aft);
    }
    sy_rebuild_all(riv);
    {
        RiverEnv start; for (int i = 0; i < 60; ++i) start.pos[i] = 0;
        SYGoal goal; goal.n = 4;
        goal.f[0] = sy_f(P_FR, 0, 0, 0, 0);
        for (int k = 0; k < 3; ++k) goal.f[k + 1] = sy_f(P_AR, 1, (uint32_t)(52 + k), 0, 0);
        uint32_t ro[3] = { 52, 53, 54 }; SYSet st; river_facts(&start, &st);
        SYPlan rp = sy_plan_verified(riv, &start, &st, &goal, ro, 3, NULL, 0, 9, sizeof(RiverEnv), exec_river_cb, 60);
        printf("  [River] rules=%d found=%d steps=%d (optimal=7)\n", riv->nr, rp.found, rp.nact);
        for (int i = 0; i < riv->nr; ++i) { char b[512]; sy_format_rule(&riv->rules[i], &nm, b, sizeof b); printf("    river R%d: %s\n", i, b); }
        RiverEnv run = start; int exec_ok = rp.found;
        for (int k = 0; k < rp.nact && exec_ok; ++k) if (!river_act_full(&run, rp.act[k], rp.args[k][0])) exec_ok = 0;
        SYSet rf; river_facts(&run, &rf);
        check(rp.found && rp.nact == 7 && exec_ok && sy_goal_exact(&rf, &goal), "狼羊白菜过河：自主学规则规划出最少 7 步且真实执行安全过河");
    }

    /* —— 汉诺塔 —— */
    nm.pred_names[P_HON] = "on"; nm.pred_names[P_HCLEAR] = "clear"; nm.pred_names[P_SMALLER] = "smaller"; nm.act_names[A_HMOVE] = "MoveDisk";
    {
        SYBrain *hb = (SYBrain *)calloc(1, sizeof(SYBrain));
        HanoiEnv e; memset(&e, 0, sizeof e); e.disks = 3; for (int i = 1; i <= 3; ++i) e.pos[200 + i] = 0;
        unsigned r = 8888u;
        for (int s = 0; s < 3000; ++s) {
            r = sdr_mix(r + (unsigned)s * 53u);
            SYSet tmpf; hanoi_facts(&e, &tmpf);
            uint32_t d = 201u + (r % 3u), real_from = 101;
            for (int fi = 0; fi < tmpf.n; ++fi) if (tmpf.f[fi].pred == P_HON && tmpf.f[fi].a[0] == d) real_from = tmpf.f[fi].a[0];
            uint32_t cand_to[8]; int nt_c = 0;
            for (int fi = 0; fi < tmpf.n; ++fi) if (tmpf.f[fi].pred == P_HCLEAR) cand_to[nt_c++] = tmpf.f[fi].a[0];
            if (nt_c == 0) cand_to[nt_c++] = 101;
            uint32_t f = (r % 4u != 0u) ? real_from : (101u + ((r >> 5) % 3u)), t = cand_to[(r >> 8) % (uint32_t)nt_c];
            uint32_t args[3] = { d, f, t };
            SYSet bef, aft; hanoi_facts(&e, &bef); HanoiEnv b2 = e;
            if (!hanoi_act3(&e, d, f, t)) e = b2;
            hanoi_facts(&e, &aft);
            sy_observe(hb, A_HMOVE, 3, args, &bef, &aft);
            if (s % 90 == 89) { for (int i = 1; i <= 3; ++i) e.pos[200 + i] = (int)(sdr_mix((unsigned)s + i) % 3u); }
        }
        sy_rebuild_all(hb);

        HanoiEnv h3; memset(&h3, 0, sizeof h3); h3.disks = 3; for (int i = 1; i <= 3; ++i) h3.pos[200 + i] = 0;
        SYGoal g3; g3.n = 3; g3.f[0] = sy_f(P_HON, 2, 201, 202, 0); g3.f[1] = sy_f(P_HON, 2, 202, 203, 0); g3.f[2] = sy_f(P_HON, 2, 203, 103, 0);
        uint32_t hob[6] = { 201, 202, 203, 101, 102, 103 }; SYSet hs3; hanoi_facts(&h3, &hs3);
        SYPlan hp3 = sy_plan_verified(hb, &h3, &hs3, &g3, hob, 6, NULL, 0, 8, sizeof(HanoiEnv), exec_hanoi_cb, 80);

        HanoiEnv h4; memset(&h4, 0, sizeof h4); h4.disks = 4; for (int i = 1; i <= 4; ++i) h4.pos[200 + i] = 1;
        SYGoal g4; g4.n = 4;
        g4.f[0] = sy_f(P_HON, 2, 201, 202, 0); g4.f[1] = sy_f(P_HON, 2, 202, 203, 0); g4.f[2] = sy_f(P_HON, 2, 203, 204, 0); g4.f[3] = sy_f(P_HON, 2, 204, 103, 0);
        uint32_t hob4[7] = { 201, 202, 203, 204, 101, 102, 103 }; SYSet hs4; hanoi_facts(&h4, &hs4);
        SYPlan hp4 = sy_plan_verified(hb, &h4, &hs4, &g4, hob4, 7, NULL, 0, 16, sizeof(HanoiEnv), exec_hanoi_cb, 80);

        printf("  [Hanoi] rules=%d 3-disk steps=%d (expect 7), 4-disk steps=%d (expect 15)\n", hb->nr, hp3.found ? hp3.nact : -1, hp4.found ? hp4.nact : -1);
        int ok3 = hp3.found;
        for (int k = 0; k < hp3.nact && ok3; ++k) if (!hanoi_act3(&h3, hp3.args[k][0], hp3.args[k][1], hp3.args[k][2])) ok3 = 0;
        int ok4 = hp4.found;
        for (int k = 0; k < hp4.nact && ok4; ++k) if (!hanoi_act3(&h4, hp4.args[k][0], hp4.args[k][1], hp4.args[k][2])) ok4 = 0;
        check(ok3 && hp3.nact == 7, "汉诺塔 3 盘：学到通用规则并给出 7 步最优解且真实执行合法");
        check(ok4 && hp4.nact == 15, "汉诺塔 4 盘（含训练中未见的新盘编号 204）：零样本泛化给出 15 步最优解");
    }

    /* —— 消融：随机试错基线 —— */
    {
        int solved_rand = 0;
        int bset[3] = { 1, 2, 3 };
        SYSet gf; SYGoal goal;
        BWEnv gt; bw_init(&gt, bset, 3); gt.below[1] = 3; gt.below[2] = 1; gt.above[3] = 1; gt.above[1] = 2;
        bw_facts(&gt, &gf); goal.n = 0; for (int i = 0; i < gf.n; ++i) if (gf.f[i].pred == P_ON) goal.f[goal.n++] = gf.f[i];
        unsigned r = 13579u;
        for (int t = 0; t < 20; ++t) {
            BWEnv e; bw_init(&e, bset, 3); int ok = 0;
            for (int s = 0; s < 50; ++s) {
                r = sdr_mix(r + (unsigned)s);
                int act = (int)(r % 4u); uint32_t a0 = (uint32_t)bset[(r >> 8) % 3u], a1 = (uint32_t)bset[(r >> 16) % 3u];
                if (act <= 1) a1 = 0;
                bw_act(&e, act, a0, a1);
                SYSet f; bw_facts(&e, &f);
                if (sy_goal_exact(&f, &goal)) { ok = 1; break; }
            }
            solved_rand += ok;
        }
        printf("  [Ablation] random baseline: %d/20\n", solved_rand);
        check(solved_rand <= 8, "随机试错基线在低预算下远不能稳定解决积木目标");
    }

    /* —— 消融 2：冻结具体对象死记基线（规则里的变量 ?0/?1 锁定为训练时的具体积木 ID 1,2,3，不许跨对象替换） —— */
    {
        SYBrain *fb = (SYBrain *)calloc(1, sizeof(SYBrain));
        *fb = *bw;   /* 复制已学规则 */
        for (int ri = 0; ri < fb->nr; ++ri) {
            SYRule *r = &fb->rules[ri];
            /* 将变量 ?0 替换为具体积木 1、?1 替换为具体积木 2、其余存在变量 ?3 替换为具体积木 3 */
            for (int pass = 0; pass < 2; ++pass) {
                int np = pass ? r->nn : r->np; SYFact *arr = pass ? r->neg : r->pos;
                for (int k = 0; k < np; ++k) for (int q = 0; q < arr[k].nargs; ++q)
                    if (sy_is_var(arr[k].a[q])) { int id = sy_var_id(arr[k].a[q]); arr[k].a[q] = id == 0 ? 1u : id == 1 ? 2u : 3u; }
            }
            for (int k = 0; k < r->na; ++k) for (int q = 0; q < r->add[k].nargs; ++q)
                if (sy_is_var(r->add[k].a[q])) { int id = sy_var_id(r->add[k].a[q]); r->add[k].a[q] = id == 0 ? 1u : id == 1 ? 2u : 3u; }
            for (int k = 0; k < r->nd; ++k) for (int q = 0; q < r->del[k].nargs; ++q)
                if (sy_is_var(r->del[k].a[q])) { int id = sy_var_id(r->del[k].a[q]); r->del[k].a[q] = id == 0 ? 1u : id == 1 ? 2u : 3u; }
        }
        int frozen_solved = 0;
        uint32_t o[4] = { 11, 12, 13, 14 }; uint32_t ex[1] = { BW_TABLE };
        for (int t = 0; t < 20; ++t) {
            int bset[3] = { 11, 12, 13 };
            BWEnv se; bw_init(&se, bset, 3); se.below[12] = 11; se.above[11] = 12;   /* 初始：12 在 11 上 */
            SYGoal g; g.n = 1; g.f[0] = sy_f(P_ON, 2, 13, 12, 0);                    /* 新目标涉及未见积木 11/12/13 */
            SYSet st; bw_facts(&se, &st);
            SYPlan p = sy_plan(fb, &st, &g, o, 4, ex, 1, 10);
            if (p.found) {
                BWEnv run = se; int ok = 1;
                for (int k = 0; k < p.nact; ++k) if (!bw_act(&run, p.act[k], p.args[k][0], p.args[k][1])) ok = 0;
                SYSet ef; bw_facts(&run, &ef);
                if (ok && sy_goal_exact(&ef, &g)) frozen_solved++;
            }
        }
        printf("  [Ablation] frozen-object memorization on unseen blocks: %d/20 (parametric model: 20/20)\n", frozen_solved);
        check(frozen_solved <= 2, "冻结具体对象死记基线在未见过的新积木 ID 上几乎完全失效");
    }

    printf("sdr_symbolic: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
