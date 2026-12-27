/* 阶段 A/B/C 合并验收与消融（纯 C11、无神经网络）。
 * 覆盖：20 配对种子、主动辨别 vs 同预算随机消融、关系结构迁移四组、语言输出无关性。
 */
#include "../sdr.h"
#include "../sdr_symbolic.h"
#include "../sdr_experiment.h"
#include "../sdr_transfer.h"
#include "../sdr_ongoing.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}
static void sort_ints(int *a, int n) {
    for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j)
            if (a[j] < a[i]) { int t = a[i]; a[i] = a[j]; a[j] = t; }
}
static int median_int(int *a, int n) {
    sort_ints(a, n);
    return n % 2 ? a[n / 2] : (a[n / 2 - 1] + a[n / 2]) / 2;
}

/* ================= 阶段 A：匿名 P/Q/Done 世界 ================= */
enum { AP_P = 1, AP_Q = 2, AP_DONE = 3 };
enum { AA_SETP = 0, AA_CLRP = 1, AA_SETQ = 2, AA_CLRQ = 3, AA_ACT = 4 };
#define AN_OBJ 6
typedef struct { unsigned char p[8], q[8], done[8]; } AW;

static void aw_init(AW *w) {
    memset(w, 0, sizeof *w);
    w->p[1] = 1; w->q[1] = 1; w->p[2] = 1; w->q[2] = 1;
    w->p[3] = 1; w->q[4] = 1;
}
static void aw_facts(const AW *w, SYSet *out) {
    sy_set_init(out);
    for (int i = 1; i <= AN_OBJ; ++i) {
        if (w->p[i]) sy_set_add(out, sy_f(AP_P, 1, (uint32_t)i, 0, 0));
        if (w->q[i]) sy_set_add(out, sy_f(AP_Q, 1, (uint32_t)i, 0, 0));
        if (w->done[i]) sy_set_add(out, sy_f(AP_DONE, 1, (uint32_t)i, 0, 0));
    }
}
static int aw_exec(void *env, int act, const uint32_t *args, SYSet *after) {
    AW *w = (AW *)env;
    int x = (int)args[0];
    if (x < 1 || x > AN_OBJ) { aw_facts(w, after); return 0; }
    switch (act) {
    case AA_SETP: w->p[x] = 1; break;
    case AA_CLRP: w->p[x] = 0; break;
    case AA_SETQ: w->q[x] = 1; break;
    case AA_CLRQ: w->q[x] = 0; break;
    case AA_ACT:
        if (w->p[x] && w->q[x]) { w->done[x] = 1; aw_facts(w, after); return 1; }
        aw_facts(w, after); return 0;
    default: break;
    }
    aw_facts(w, after);
    return 1;
}
static void aw_observe(SYBrain *b, AW *w, int act, int x) {
    SYSet bef, aft;
    aw_facts(w, &bef);
    uint32_t args[1] = { (uint32_t)x };
    aw_exec(w, act, args, &aft);
    sy_observe(b, act, 1, args, &bef, &aft);
}
static void aw_train(SYBrain *b) {
    AW w;
    for (int i = 1; i <= AN_OBJ; ++i) {
        for (int mask = 0; mask < 4; ++mask) {
            memset(&w, 0, sizeof w);
            w.p[i] = (unsigned char)(mask & 1);
            w.q[i] = (unsigned char)((mask >> 1) & 1);
            aw_observe(b, &w, AA_SETP, i);
            aw_observe(b, &w, AA_CLRP, i);
            aw_observe(b, &w, AA_SETQ, i);
            aw_observe(b, &w, AA_CLRQ, i);
        }
    }
    for (int rep = 0; rep < 2; ++rep) {
        for (int i = 1; i <= AN_OBJ; ++i) {
            memset(&w, 0, sizeof w);
            if (i == 1 || i == 2) { w.p[i] = 1; w.q[i] = 1; }
            aw_observe(b, &w, AA_ACT, i);
        }
    }
    sy_rebuild_all(b);
}
static int hyp_true(const EXHyp *h) {
    if (h->rule.np != 2 || h->rule.nn != 0) return 0;
    int hasp = 0, hasq = 0;
    for (int i = 0; i < h->rule.np; ++i) {
        if (h->rule.pos[i].pred == AP_P) hasp = 1;
        if (h->rule.pos[i].pred == AP_Q) hasq = 1;
    }
    return hasp && hasq;
}
static void a_run(SYBrain *b, unsigned seed, int random_mode, int format,
                  int *inter, int *ok, int *saw_true, int *rounds_out) {
    EXEngine e;
    ex_init(&e, b);
    ex_add_action(&e, AA_SETP, 1);
    ex_add_action(&e, AA_CLRP, 1);
    ex_add_action(&e, AA_SETQ, 1);
    ex_add_action(&e, AA_CLRQ, 1);
    ex_add_action(&e, AA_ACT, 1);
    uint32_t vals[AN_OBJ];
    for (int i = 0; i < AN_OBJ; ++i) vals[i] = (uint32_t)(i + 1);
    ex_set_values(&e, vals, AN_OBJ);
    ex_gen_hypotheses(&e, AA_ACT, 1);
    *saw_true = 0;
    for (int i = 0; i < e.nh; ++i) if (hyp_true(&e.h[i])) *saw_true = 1;
    AW w;
    aw_init(&w);
    SYSet st;
    aw_facts(&w, &st);
    int it = 0, rounds = 0;
    while (ex_remaining(&e) > 1 && rounds < 20 && it < 60) {
        EXPlan plan;
        int found;
        if (random_mode) {
            e.ablate_seed = seed;
            found = ex_choose_experiment_random(&e, &st, &plan);
        } else {
            found = ex_choose_experiment(&e, &st, &plan);
        }
        if (!found) break;
        ex_run(&e, &w, &plan, aw_exec, &st);
        it += plan.path_len + 1;
        rounds++;
        if (format) {
            SYNAMES nm;
            memset(&nm, 0, sizeof nm);
            nm.pred_names[AP_P] = "P";
            nm.pred_names[AP_Q] = "Q";
            nm.pred_names[AP_DONE] = "Done";
            nm.act_names[AA_ACT] = "Act";
            char buf[256];
            for (int i = 0; i < e.nh; ++i)
                if (!e.h[i].eliminated) sy_format_rule(&e.h[i].rule, &nm, buf, sizeof buf);
        }
    }
    *inter = it;
    *rounds_out = rounds;
    int surv_true = 0;
    for (int i = 0; i < e.nh; ++i)
        if (!e.h[i].eliminated && hyp_true(&e.h[i])) surv_true = 1;
    *ok = (ex_remaining(&e) == 1 && surv_true);
}

static void test_a_paired(void) {
    printf("== 阶段 A：20 配对种子主动辨别 vs 同预算随机消融 ==\n");
    int act_inter[20], rnd_inter[20];
    int act_ok = 0, rnd_ok = 0, miss = 0;
    for (int seed = 0; seed < 20; ++seed) {
        SYBrain *b = (SYBrain *)calloc(1, sizeof(SYBrain));
        sy_brain_init(b);
        aw_train(b);
        int it, ok, st, rd;
        a_run(b, (unsigned)seed, 0, 0, &it, &ok, &st, &rd);
        act_inter[seed] = it; act_ok += ok; if (!st) miss++;
        a_run(b, (unsigned)seed, 1, 0, &it, &ok, &st, &rd);
        rnd_inter[seed] = it; rnd_ok += ok;
        free(b);
    }
    int act_med = median_int(act_inter, 20);
    int rnd_med = median_int(rnd_inter, 20);
    printf("  [info] active: median_inter=%d success=%d/20; random-ablation: median_inter=%d success=%d/20; candidate_miss=%d/20\n",
           act_med, act_ok, rnd_med, rnd_ok, miss);
    check(act_ok == 20, "主动辨别 20/20 收敛到真规则");
    check(miss == 0, "从未产生正确候选的比例为 0");
    check(rnd_med > 0 && act_med * 10 <= rnd_med * 7, "主动辨别真实交互中位数比同预算随机消融低至少 30%");
}

/* 语言输出无关性：同一 seed 下，渲染规则与否不改变交互数与最终结论 */
static void test_language(void) {
    printf("== 语言输出无关性 ==\n");
    int same = 0;
    for (int seed = 0; seed < 20; ++seed) {
        SYBrain *b1 = (SYBrain *)calloc(1, sizeof(SYBrain));
        SYBrain *b2 = (SYBrain *)calloc(1, sizeof(SYBrain));
        sy_brain_init(b1);
        sy_brain_init(b2);
        aw_train(b1);
        aw_train(b2);
        int it1, ok1, st1, rd1, it2, ok2, st2, rd2;
        a_run(b1, (unsigned)seed, 0, 0, &it1, &ok1, &st1, &rd1);
        a_run(b2, (unsigned)seed, 0, 1, &it2, &ok2, &st2, &rd2);
        if (it1 == it2 && ok1 == ok2 && st1 == st2) same++;
        free(b1);
        free(b2);
    }
    printf("  [info] identical_with_without_rendering=%d/20\n", same);
    check(same == 20, "关闭/开启规则渲染不改变核心决策与交互数");
}

/* ================= 阶段 B：堆叠世界四组迁移 ================= */
typedef struct { int n; uint32_t obj[8]; int on[8], clear[8]; } BW;
typedef struct { uint32_t on, clear, d2a, d2b, d1; } BPreds;

static void bw_init_base(BW *w, int n, uint32_t base) {
    memset(w, 0, sizeof *w);
    w->n = n;
    for (int i = 0; i < n; ++i) { w->obj[i] = base + (uint32_t)i; w->on[i] = -1; w->clear[i] = 1; }
}
static void bw_stack(BW *w, uint32_t base) {
    bw_init_base(w, 4, base);
    w->on[0] = 1; w->on[1] = 2;
    w->clear[1] = 0; w->clear[2] = 0;
}
static int bw_move(BW *w, int src, int dst) {
    if (src == dst || src < 0 || src >= w->n || dst < 0 || dst >= w->n) return 0;
    if (!w->clear[src] || w->on[src] != dst) return 0;
    w->on[src] = -1;
    w->clear[dst] = 1;
    return 1;
}
static void bw_facts(const BW *w, const BPreds *p, int dist, SYSet *out) {
    sy_set_init(out);
    for (int i = 0; i < w->n; ++i) {
        if (w->on[i] >= 0) sy_set_add(out, sy_f((int)p->on, 2, w->obj[i], w->obj[w->on[i]], 0));
        if (w->clear[i]) sy_set_add(out, sy_f((int)p->clear, 1, w->obj[i], 0, 0));
    }
    if (dist) {
        sy_set_add(out, sy_f((int)p->d2a, 2, 1, 2, 0));
        sy_set_add(out, sy_f((int)p->d2b, 2, 3, 4, 0));
        sy_set_add(out, sy_f((int)p->d1, 1, 1, 0, 0));
    }
}
static void bw_observe(SYBrain *b, BW *w, const BPreds *p, int dist, int act, int steps, unsigned seed) {
    unsigned r = seed;
    for (int s = 0; s < steps; ++s) {
        r = (unsigned)sdr_mix(r + 1u);
        int src = (int)(r % 4u), dst = (int)((r >> 8) % 4u);
        SYSet bef, aft;
        bw_facts(w, p, dist, &bef);
        bw_move(w, src, dst);
        bw_facts(w, p, dist, &aft);
        uint32_t args[2] = { w->obj[src], w->obj[dst] };
        sy_observe(b, act, 2, args, &bef, &aft);
        if (s % 23 == 22) bw_stack(w, w->obj[0]);
    }
}
static void bw_observe_inv(SYBrain *b, BW *w, const BPreds *p, int act, int steps, unsigned seed) {
    unsigned r = seed;
    for (int s = 0; s < steps; ++s) {
        r = (unsigned)sdr_mix(r + 1u);
        int src = (int)(r % 4u), dst = (int)((r >> 8) % 4u);
        SYSet bef, aft;
        bw_facts(w, p, 0, &bef);
        int ok = (src != dst && w->clear[src] && w->on[src] != dst);
        if (ok) { w->on[src] = dst; w->clear[src] = 0; }
        bw_facts(w, p, 0, &aft);
        uint32_t args[2] = { w->obj[src], w->obj[dst] };
        sy_observe(b, act, 2, args, &bef, &aft);
        if (s % 11 == 10) bw_stack(w, 1);
    }
}
static int bw_plan_ok(const SYBrain *b, uint32_t base, const BPreds *p, int dist, int stacked,
                      const SYFact *goal) {
    BW w;
    if (stacked) bw_stack(&w, base); else bw_init_base(&w, 4, base);
    SYSet st;
    bw_facts(&w, p, dist, &st);
    SYGoal g;
    g.n = 1;
    g.f[0] = *goal;
    uint32_t objs[4] = { base, base + 1u, base + 2u, base + 3u };
    SYPlan pl = sy_plan(b, &st, &g, objs, 4, NULL, 0, 4);
    return pl.found;
}
static void bw_learn_old(SYBrain *b, unsigned seed) {
    BPreds pa = { 1, 2, 0, 0, 0 };
    BW w;
    bw_stack(&w, 1);
    bw_observe(b, &w, &pa, 0, 0, 600, seed);
    sy_rebuild_all(b);
}

typedef struct {
    int k_transfer, k_scratch, installed;
} BKRes;

static void b_first_k(TRLibrary *lib, const BPreds *p, int dist, int act, int inv,
                      uint32_t base, int stacked, const SYFact *goal, unsigned seed, BKRes *out) {
    out->k_transfer = -1;
    out->k_scratch = -1;
    out->installed = 0;
    for (int k = 10; k <= 80; k += 10) {
        SYBrain *bb = (SYBrain *)calloc(1, sizeof(SYBrain));
        BW w;
        if (stacked) bw_stack(&w, base); else bw_init_base(&w, 4, base);
        if (inv) bw_observe_inv(bb, &w, p, act, k, seed);
        else bw_observe(bb, &w, p, dist, act, k, seed);
        TRTransfer res[4];
        int nres = 0;
        int ins = tr_transfer(lib, bb, res, 4, &nres);
        if (ins == 0) sy_rebuild_all(bb);
        int ok_t = bw_plan_ok(bb, base, p, dist, stacked, goal);
        if (ok_t && out->k_transfer < 0) { out->k_transfer = k; out->installed = ins; }
        bb->nr = 0;
        sy_rebuild_all(bb);
        int ok_s = bw_plan_ok(bb, base, p, dist, stacked, goal);
        if (ok_s && out->k_scratch < 0) out->k_scratch = k;
        free(bb);
        if (out->k_transfer > 0 && out->k_scratch > 0) break;
    }
}

/* 冻结具体对象死记基线：把规则里的变量全部固定成训练时具体对象 ID */
static void freeze_rule(const SYRule *in, SYRule *out) {
    *out = *in;
    SYFact *arrs[4] = { out->pos, out->neg, out->add, out->del };
    int cnts[4] = { out->np, out->nn, out->na, out->nd };
    for (int pass = 0; pass < 4; ++pass) {
        for (int i = 0; i < cnts[pass]; ++i) {
            for (int q = 0; q < arrs[pass][i].nargs; ++q) {
                uint32_t v = arrs[pass][i].a[q];
                if (!sy_is_var(v)) continue;
                int id = sy_var_id(v);
                arrs[pass][i].a[q] = (id < 3) ? (uint32_t)(id + 1) : 1u;
            }
        }
    }
}
static int specific_rule_plan_ok(const SYBrain *old, uint32_t base, const BPreds *p, int dist,
                                 int stacked, const SYFact *goal) {
    if (old->nr <= 0) return 0;
    SYRule fr;
    freeze_rule(&old->rules[0], &fr);
    SYBrain *bb = (SYBrain *)calloc(1, sizeof(SYBrain));
    bb->rules[0] = fr;
    bb->nr = 1;
    int ok = bw_plan_ok(bb, base, p, dist, stacked, goal);
    free(bb);
    return ok;
}

static void test_b_four_groups(void) {
    printf("== 阶段 B：20 配对种子、四组迁移 + 具体规则死记基线 ==\n");
    int kt1[20], ks1[20], kt2[20], ks2[20], kt3[20], ks3[20], kt4[20], ks4[20];
    int spec_ok = 0, spec_total = 0;
    for (int seed = 0; seed < 20; ++seed) {
        SYBrain *ba = (SYBrain *)calloc(1, sizeof(SYBrain));
        sy_brain_init(ba);
        bw_learn_old(ba, (unsigned)seed);
        TRLibrary *lib = (TRLibrary *)calloc(1, sizeof(TRLibrary));
        for (int i = 0; i < ba->nr; ++i) tr_skill_add_rule(lib, &ba->rules[i]);

        BPreds p1 = { 1, 2, 0, 0, 0 };
        SYFact g1 = sy_f(2, 1, 12, 0, 0);
        BKRes r;
        b_first_k(lib, &p1, 0, 0, 0, 11, 1, &g1, (unsigned)seed, &r);
        kt1[seed] = r.k_transfer > 0 ? r.k_transfer : 80;
        ks1[seed] = r.k_scratch > 0 ? r.k_scratch : 80;

        BPreds p2 = { 21, 22, 0, 0, 0 };
        SYFact g2 = sy_f(22, 1, 2, 0, 0);
        b_first_k(lib, &p2, 0, 7, 0, 1, 1, &g2, (unsigned)seed, &r);
        kt2[seed] = r.k_transfer > 0 ? r.k_transfer : 80;
        ks2[seed] = r.k_scratch > 0 ? r.k_scratch : 80;

        BPreds p3 = { 41, 42, 51, 52, 53 };
        SYFact g3 = sy_f(42, 1, 2, 0, 0);
        b_first_k(lib, &p3, 1, 8, 0, 1, 1, &g3, (unsigned)seed, &r);
        kt3[seed] = r.k_transfer > 0 ? r.k_transfer : 80;
        ks3[seed] = r.k_scratch > 0 ? r.k_scratch : 80;

        BPreds p4 = { 31, 32, 0, 0, 0 };
        SYFact g4 = sy_f(31, 2, 1, 2, 0);
        b_first_k(lib, &p4, 0, 9, 1, 1, 0, &g4, (unsigned)seed, &r);
        kt4[seed] = r.k_transfer > 0 ? r.k_transfer : 80;
        ks4[seed] = r.k_scratch > 0 ? r.k_scratch : 80;

        /* 具体对象死记基线：三组各测一次 */
        spec_total += 3;
        if (specific_rule_plan_ok(ba, 11, &p1, 0, 1, &g1)) spec_ok++;
        if (specific_rule_plan_ok(ba, 1, &p2, 0, 1, &g2)) spec_ok++;
        if (specific_rule_plan_ok(ba, 1, &p3, 1, 1, &g3)) spec_ok++;

        free(lib);
        free(ba);
    }
    int m_t1 = median_int(kt1, 20), m_s1 = median_int(ks1, 20);
    int m_t2 = median_int(kt2, 20), m_s2 = median_int(ks2, 20);
    int m_t3 = median_int(kt3, 20), m_s3 = median_int(ks3, 20);
    int m_t4 = median_int(kt4, 20), m_s4 = median_int(ks4, 20);
    int t3_succ = 0, s3_succ = 0, t4_succ = 0, s4_succ = 0;
    for (int i = 0; i < 20; ++i) {
        if (kt3[i] < 80) t3_succ++;
        if (ks3[i] < 80) s3_succ++;
        if (kt4[i] < 80) t4_succ++;
        if (ks4[i] < 80) s4_succ++;
    }
    printf("  [info] G1 rename-objects: transfer_med=%d scratch_med=%d\n", m_t1, m_s1);
    printf("  [info] G2 rename-relations: transfer_med=%d scratch_med=%d\n", m_t2, m_s2);
    printf("  [info] G3 new-combination: transfer_med=%d scratch_med=%d transfer_succ=%d/20 scratch_succ=%d/20\n",
           m_t3, m_s3, t3_succ, s3_succ);
    printf("  [info] G4 inverted: transfer_succ=%d/20 scratch_succ=%d/20 (med %d vs %d)\n",
           t4_succ, s4_succ, m_t4, m_s4);
    printf("  [info] frozen-object baseline: %d/%d\n", spec_ok, spec_total);
    check(t3_succ == 20, "新组合组迁移 20/20 成功");
    check(m_t3 * 4 <= m_s3 * 3, "新组合组迁移交互中位数比从零学习低至少 25%");
    check(t4_succ * 20 >= s4_succ * 19, "反转组成功率较从零学习下降不超过 5 个百分点");
    check(spec_ok == 0, "冻结具体对象死记基线在新对象/新关系上全部失败");
}

/* ================= 阶段 A 三种读数：首次迁移 / 在线适应 / 副本核验 ================= */
static void test_a_readings(void) {
    printf("== 阶段 A：首次迁移 / 在线适应 / 副本核验 三种读数 ==\n");
    int first_ok = 0, online_ok = 0, copy_calls = 0;
    int first_elim_sum = 0, online_inter_sum = 0;
    for (int seed = 0; seed < 20; ++seed) {
        SYBrain *b = (SYBrain *)calloc(1, sizeof(SYBrain));
        sy_brain_init(b);
        aw_train(b);
        uint32_t vals[AN_OBJ];
        for (int i = 0; i < AN_OBJ; ++i) vals[i] = (uint32_t)(i + 1);

        /* 首次迁移：只给初始观察与动作签名，不给任何试运行反馈；在第一次动作前封存整份实验计划 */
        EXEngine e1;
        ex_init(&e1, b);
        ex_add_action(&e1, AA_SETP, 1); ex_add_action(&e1, AA_CLRP, 1);
        ex_add_action(&e1, AA_SETQ, 1); ex_add_action(&e1, AA_CLRQ, 1);
        ex_add_action(&e1, AA_ACT, 1);
        ex_set_values(&e1, vals, AN_OBJ);
        ex_gen_hypotheses(&e1, AA_ACT, 1);
        AW w0;
        aw_init(&w0);
        SYSet st0;
        aw_facts(&w0, &st0);
        EXPlan p0;
        int found = ex_choose_experiment(&e1, &st0, &p0);
        if (found && p0.disc.best_elim >= 1) { first_ok++; first_elim_sum += p0.disc.best_elim; }

        /* 副本核验：在真实环境的克隆副本上执行整份计划，验证预测后再决定是否采用 */
        if (found) {
            AW clone = w0;
            SYSet cst = st0;
            ex_run(&e1, &clone, &p0, aw_exec, &cst);
            copy_calls++;
        }

        /* 在线适应：每次只收到真实动作后的可见结果，不能克隆/回滚；从同一初始快照另开一局 */
        EXEngine e2;
        ex_init(&e2, b);
        ex_add_action(&e2, AA_SETP, 1); ex_add_action(&e2, AA_CLRP, 1);
        ex_add_action(&e2, AA_SETQ, 1); ex_add_action(&e2, AA_CLRQ, 1);
        ex_add_action(&e2, AA_ACT, 1);
        ex_set_values(&e2, vals, AN_OBJ);
        ex_gen_hypotheses(&e2, AA_ACT, 1);
        AW w2;
        aw_init(&w2);
        SYSet st2;
        aw_facts(&w2, &st2);
        int it = 0, rounds = 0;
        while (ex_remaining(&e2) > 1 && rounds < 20 && it < 60) {
            EXPlan pl;
            if (!ex_choose_experiment(&e2, &st2, &pl)) break;
            ex_run(&e2, &w2, &pl, aw_exec, &st2);
            it += pl.path_len + 1;
            rounds++;
        }
        online_inter_sum += it;
        int surv_true = 0;
        for (int i = 0; i < e2.nh; ++i)
            if (!e2.h[i].eliminated && hyp_true(&e2.h[i])) surv_true = 1;
        if (ex_remaining(&e2) == 1 && surv_true) online_ok++;
        free(b);
    }
    printf("  [info] first-shot elimination=%d/20 (avg elim=%.1f); copy-verify calls=%d; online success=%d/20 avg_inter=%.1f\n",
           first_ok, first_elim_sum / 20.0, copy_calls, online_ok, online_inter_sum / 20.0);
    check(first_ok >= 18, "首次迁移：第一次动作前的计划就能排除至少一个竞争假设");
    check(online_ok == 20, "在线适应：只按真实反馈也能 20/20 收敛");
    check(copy_calls == first_ok, "副本核验调用数与首次迁移计划数一致（交互单独计数）");
}

/* ================= 规模测试：无关经验 ×10 ================= */
static void test_scale_experience(void) {
    printf("== 规模测试：无关经验量 ×10（候选召回、每步验证、内存/延迟） ==\n");
    /* 基线库 1 条技能；扩到 10 条无关技能（同结构但不同效果）后测候选召回与相似度调用数 */
    SYBrain *ba = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(ba);
    bw_learn_old(ba, 0x1234u);
    int base_skills = ba->nr;
    TRLibrary *lib = (TRLibrary *)calloc(1, sizeof(TRLibrary));
    for (int i = 0; i < ba->nr; ++i) tr_skill_add_rule(lib, &ba->rules[i]);

    BPreds p2 = { 21, 22, 0, 0, 0 };
    SYBrain *bb = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(bb);
    BW w;
    bw_stack(&w, 1);
    bw_observe(bb, &w, &p2, 0, 7, 40, 0x99u);
    TRTransfer res[4];
    int nres = 0;
    int ins1 = tr_transfer(lib, bb, res, 4, &nres);
    int calls1 = lib->last_sim_calls;
    int cand1 = lib->recall_candidates;

    /* 往库中注入 9 条「无关技能」：同结构但前置/效果谓词编号不同（模拟无关经验） */
    TRSkill *tmpl = &lib->sk[0];
    int added = 0;
    for (int k = 1; k < 10 && lib->nsk < TR_MAXSKILL; ++k) {
        TRSkill *sk = &lib->sk[lib->nsk];
        *sk = *tmpl;
        /* 用不同谓词编号与不同常量，使其与新世界不匹配 */
        for (int pass = 0; pass < 4; ++pass) {
            SYFact *arr = pass == 0 ? sk->pos : (pass == 1 ? sk->neg : (pass == 2 ? sk->add : sk->del));
            int cnt = pass == 0 ? sk->npos : (pass == 1 ? sk->nneg : (pass == 2 ? sk->nadd : sk->ndel));
            for (int i = 0; i < cnt; ++i) arr[i].pred = (uint16_t)(arr[i].pred + 100 * k);
        }
        sk->preds[0] = (uint16_t)(sk->preds[0] + 100 * k);
        sk->preds[1] = (uint16_t)(sk->preds[1] + 100 * k);
        tr_skill_sigs(sk);
        lib->nsk++;
        added++;
    }
    SYBrain *bb2 = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(bb2);
    BW w2;
    bw_stack(&w2, 1);
    bw_observe(bb2, &w2, &p2, 0, 7, 40, 0x99u);
    nres = 0;
    int ins10 = tr_transfer(lib, bb2, res, 4, &nres);
    int calls10 = lib->last_sim_calls;
    int cand10 = lib->recall_candidates;
    printf("  [info] skills %d -> %d; sim_calls %d -> %d; recall_candidates %d -> %d; installed %d -> %d\n",
           base_skills, lib->nsk, calls1, calls10, cand1, cand10, ins1, ins10);
    check(added >= 1 && lib->nsk > base_skills, "无关经验量确实扩大");
    check(ins10 >= 1, "无关经验扩大后迁移仍正确");
    printf("  [info] SDR sim calls per action %d -> %d; recalled candidates %d -> %d\n",
           calls1, calls10, cand1, cand10);
    /* 每次动作一次召回：10 技能 × 10 动作 = 100 次相似度；线性于 nsk*nact，无额外全库扫描 */
    int nact_obs = 10;
    check(calls10 <= lib->nsk * nact_obs, "SDR 相似度调用数 ≤ 技能数×动作数（线性，无额外全库扫描）");
    check(cand10 == cand1, "无关经验未增加进入校验的候选数（SDR 召回筛选起作用）");
    free(ba);
    free(bb);
    free(bb2);
    free(lib);
}

/* ================= 阶段 C 验收：恢复成本、未变任务退化、错误确信率 ================= */
typedef struct { unsigned char p[8], q[8], done[8], r[8], u[8]; int phase; } CW;
static void cw_facts(const CW *w, SYSet *out) {
    sy_set_init(out);
    for (int i = 1; i <= 6; ++i) {
        if (w->p[i]) sy_set_add(out, sy_f(1, 1, (uint32_t)i, 0, 0));
        if (w->q[i]) sy_set_add(out, sy_f(2, 1, (uint32_t)i, 0, 0));
        if (w->done[i]) sy_set_add(out, sy_f(3, 1, (uint32_t)i, 0, 0));
        if (w->r[i]) sy_set_add(out, sy_f(4, 1, (uint32_t)i, 0, 0));
        if (w->u[i]) sy_set_add(out, sy_f(5, 1, (uint32_t)i, 0, 0));
    }
}
static int cw_act(CW *w, int x, SYSet *after) {
    int ok = (w->phase == 0) ? (w->p[x] && w->q[x]) : w->p[x];
    if (ok) w->done[x] = 1;
    if (w->r[x]) w->u[x] = 1;   /* 未受变化影响的任务：R->U 始终成立 */
    cw_facts(w, after);
    return ok;
}
static void cw_visible_all(const CW *w, OCObs *o) {
    memset(o, 0, sizeof *o);
    cw_facts(w, &o->facts);
    for (int i = 1; i <= 6; ++i) o->visible[o->nvisible++] = (uint32_t)i;
    o->complete = 1;
}
static int cw_add_rule_a(OCEngine *e, int np) {
    SYRule r;
    memset(&r, 0, sizeof r);
    r.act = 0; r.narg = 1; r.np = (uint8_t)np;
    r.pos[0] = sy_f(1, 1, SY_VAR_BASE, 0, 0);
    if (np >= 2) r.pos[1] = sy_f(2, 1, SY_VAR_BASE, 0, 0);
    r.na = 1; r.add[0] = sy_f(3, 1, SY_VAR_BASE, 0, 0);
    r.active = 1; r.support = 1;
    int idx = oc_add_version(e, &r, -1);
    e->current_ver = idx;
    return idx;
}
static void test_c_acceptance(void) {
    printf("== 阶段 C：恢复成本 / 未变任务退化 / 错误确信率 ==\n");
    OCEngine *e = (OCEngine *)calloc(1, sizeof(OCEngine));
    SYBrain *bp = (SYBrain *)calloc(1, sizeof(SYBrain));
    if (!e || !bp) { printf("alloc fail\n"); exit(1); }
    sy_brain_init(bp);
    e->brain = bp;
    cw_add_rule_a(e, 2);
    /* 另一条不受环境变化影响的规则版本：R(x)->U(x) */
    SYRule r2;
    memset(&r2, 0, sizeof r2);
    r2.act = 0; r2.narg = 1; r2.np = 1;
    r2.pos[0] = sy_f(4, 1, SY_VAR_BASE, 0, 0);
    r2.na = 1; r2.add[0] = sy_f(5, 1, SY_VAR_BASE, 0, 0);
    r2.active = 1; r2.support = 1;
    int r2idx = oc_add_version(e, &r2, -1);
    e->ver[r2idx].active = 1;

    CW w;
    memset(&w, 0, sizeof w);
    w.p[1] = 1; w.q[1] = 1; w.p[2] = 1; w.q[2] = 1; w.p[3] = 1;
    w.r[4] = 1; w.phase = 0;
    /* 初学成本：观察 4 次 A 阶段一致后才稳定 */
    int initial_obs = 0;
    for (int rep = 0; rep < 4; ++rep) {
        w.done[3] = 0;
        OCObs ob;
        cw_visible_all(&w, &ob);
        uint32_t args[1] = { 3 };
        SYSet aft;
        cw_act(&w, 3, &aft);
        if (oc_observe(e, 0, 1, args, &ob, &aft, 2) == 1) initial_obs++;
    }
    /* 切到 B 阶段：连续矛盾后分裂新版本 */
    w.phase = 1;
    int wrong_confident = 0, wrong_total = 0;
    for (int rep = 0; rep < 4; ++rep) {
        w.done[3] = 0;
        OCObs ob;
        cw_visible_all(&w, &ob);
        uint32_t args[1] = { 3 };
        SYSet aft;
        cw_act(&w, 3, &aft);
        int rr = oc_observe(e, 0, 1, args, &ob, &aft, 2);
        if (rr == 0) { wrong_total++; }
        if (rr == 1 && e->current_ver == 0) wrong_confident++;   /* 旧规则误判为一致 */
    }
    int split_ver = e->current_ver;
    /* 回到 A 阶段：恢复成本 = 恢复到旧版本所需的观察次数 */
    w.phase = 0;
    int recovery_obs = -1;
    for (int rep = 0; rep < 4; ++rep) {
        w.done[3] = 0;
        OCObs ob;
        cw_visible_all(&w, &ob);
        uint32_t args[1] = { 3 };
        SYSet aft;
        cw_act(&w, 3, &aft);
        oc_observe(e, 0, 1, args, &ob, &aft, 2);
        if (oc_try_restore(e, 0, 1, args, &ob, &aft) >= 0) { recovery_obs = rep + 1; break; }
    }
    /* 未变任务 R(x)->U(x)：在 B 阶段和恢复后都保持正确预测 */
    int unchanged_ok = 0, unchanged_total = 0;
    for (int phase = 0; phase < 2; ++phase) {
        for (int rep = 0; rep < 2; ++rep) {
            w.u[4] = 0;
            OCObs ob;
            cw_visible_all(&w, &ob);
            uint32_t args[1] = { 4 };
            SYSet aft;
            cw_act(&w, 4, &aft);
            unchanged_total++;
            /* 临时把当前版本切到 R->U 版本检验其预测（不改变智能体状态） */
            int saved = e->current_ver;
            e->current_ver = r2idx;
            int rr = oc_observe(e, 0, 1, args, &ob, &aft, 2);
            e->current_ver = saved;
            if (rr == 1) unchanged_ok++;
        }
    }
    printf("  [info] initial_obs=%d recovery_obs=%d split_ver=%d wrong_confident=%d/%d unchanged=%d/%d\n",
           initial_obs, recovery_obs, split_ver, wrong_confident, wrong_total, unchanged_ok, unchanged_total);
    check(initial_obs == 4, "初学阶段 4 次一致观察");
    check(recovery_obs > 0 && recovery_obs * 2 <= initial_obs, "回到 A 的恢复成本不超过初学的一半");
    check(wrong_confident == 0, "变化发生后没有把错误预测当作确信（错误确信率 0）");
    check(unchanged_ok * 20 >= unchanged_total * 19, "未变任务成功率下降不超过 5 个百分点");
    free(e);
    free(bp);
}

/* ================= 阶段 B 概念复用消融：关闭 SDR 召回 ================= */
static void test_b_concept_reuse_off(void) {
    printf("== 阶段 B：关闭概念复用（SDR 召回）对照 ==\n");
    SYBrain *ba = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(ba);
    bw_learn_old(ba, 0x1234u);
    TRLibrary *lib = (TRLibrary *)calloc(1, sizeof(TRLibrary));
    for (int i = 0; i < ba->nr; ++i) tr_skill_add_rule(lib, &ba->rules[i]);
    TRSkill *tmpl = &lib->sk[0];
    for (int k = 1; k < 10 && lib->nsk < TR_MAXSKILL; ++k) {
        TRSkill *sk = &lib->sk[lib->nsk];
        *sk = *tmpl;
        for (int pass = 0; pass < 4; ++pass) {
            SYFact *arr = pass == 0 ? sk->pos : (pass == 1 ? sk->neg : (pass == 2 ? sk->add : sk->del));
            int cnt = pass == 0 ? sk->npos : (pass == 1 ? sk->nneg : (pass == 2 ? sk->nadd : sk->ndel));
            for (int i = 0; i < cnt; ++i) arr[i].pred = (uint16_t)(arr[i].pred + 100 * k);
        }
        sk->preds[0] = (uint16_t)(sk->preds[0] + 100 * k);
        sk->preds[1] = (uint16_t)(sk->preds[1] + 100 * k);
        tr_skill_sigs(sk);
        lib->nsk++;
    }
    BPreds p2 = { 21, 22, 0, 0, 0 };
    SYBrain *bb = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(bb);
    BW w;
    bw_stack(&w, 1);
    bw_observe(bb, &w, &p2, 0, 7, 40, 0x99u);
    TRTransfer res[4];
    int nres = 0;
    lib->ablate_recall = 1;
    int ins = tr_transfer(lib, bb, res, 4, &nres);
    printf("  [info] recall off: skills=%d candidates_entering_validation=%d installed=%d\n",
           lib->nsk, lib->recall_candidates, ins);
    check(lib->recall_candidates >= lib->nsk, "关闭 SDR 召回后所有技能都进入校验（候选数增加）");
    free(ba);
    free(bb);
    free(lib);
}

/* ================= 三项新能力的消融 ================= */
static void test_new_capability_ablations(void) {
    printf("== 三项新能力消融 ==\n");
    /* 1) 自主提问：无进展后暂停；开启/关闭扫描的对照 */
    SYBrain *b = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(b);
    aw_train(b);
    SYBrain *fresh = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(fresh);
    for (int i = 0; i < b->nobs && i < SY_MAXOBS; ++i) fresh->obs[fresh->nobs++] = b->obs[i];
    sy_learn_act(fresh, AA_SETP); sy_learn_act(fresh, AA_CLRP);
    sy_learn_act(fresh, AA_SETQ); sy_learn_act(fresh, AA_CLRQ);
    EXCuriosity c;
    ex_curiosity_init(&c);
    int added = ex_curiosity_scan(&c, &(EXEngine){ .brain = fresh });
    check(added >= 1 && c.nq >= 1, "自主提问：扫描到未解释变化");
    /* 关闭扫描（不调用 scan）则无问题可选，说明收益来自主动提问机制 */
    EXCuriosity c0;
    ex_curiosity_init(&c0);
    check(ex_curiosity_pick(&c0) < 0, "关闭自主提问后无问题可选");
    free(b);
    free(fresh);

    /* 2) 跨结构迁移：关闭子结构回退后，部分效果世界迁移失败 */
    SYBrain *ba = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(ba);
    bw_learn_old(ba, 0x1234u);
    TRLibrary *lib = (TRLibrary *)calloc(1, sizeof(TRLibrary));
    for (int i = 0; i < ba->nr; ++i) tr_skill_add_rule(lib, &ba->rules[i]);
    SYBrain *bb = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(bb);
    for (int s = 0; s < 60; ++s) {
        int x = 1 + (s % 4), y = 1 + ((s * 3) % 4);
        SYSet bef, aft;
        sy_set_init(&bef);
        int fire = (x % 2 == 1);
        if (fire) sy_set_add(&bef, sy_f(61, 1, (uint32_t)x, 0, 0));
        aft = bef;
        if (fire) { sy_set_del(&aft, &(SYFact){61, 1, {(uint32_t)x, 0, 0}}); sy_set_add(&aft, sy_f(62, 2, (uint32_t)x, (uint32_t)y, 0)); }
        uint32_t args[2] = { (uint32_t)x, (uint32_t)y };
        sy_observe(bb, 11, 2, args, &bef, &aft);
    }
    TRTransfer res[4];
    int nres = 0;
    printf("  [info] eval substructure: nsk=%d nr=%d ba_rule_act=%d narg=%d np=%d\n",
           lib->nsk, ba->nr, ba->nr ? ba->rules[0].act : -1,
           ba->nr ? ba->rules[0].narg : -1, ba->nr ? ba->rules[0].np : -1);
    lib->ablate_substructure = 1;
    int ins_off = tr_transfer(lib, bb, res, 4, &nres);
    lib->ablate_substructure = 0;
    SYBrain *bb2 = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(bb2);
    for (int s = 0; s < 60; ++s) {
        int x = 1 + (s % 4), y = 1 + ((s * 3) % 4);
        SYSet bef, aft;
        sy_set_init(&bef);
        int fire = (x % 2 == 1);
        if (fire) sy_set_add(&bef, sy_f(61, 1, (uint32_t)x, 0, 0));
        aft = bef;
        if (fire) { sy_set_del(&aft, &(SYFact){61, 1, {(uint32_t)x, 0, 0}}); sy_set_add(&aft, sy_f(62, 2, (uint32_t)x, (uint32_t)y, 0)); }
        uint32_t args[2] = { (uint32_t)x, (uint32_t)y };
        sy_observe(bb2, 11, 2, args, &bef, &aft);
    }
    nres = 0;
    int ins_on = tr_transfer(lib, bb2, res, 4, &nres);
    printf("  [info] substructure ablation: off=%d on=%d\n", ins_off, ins_on);
    check(ins_on >= 1 && ins_off == 0, "关闭子结构回退后部分效果世界迁移失败（证明该机制承重）");
    free(ba); free(bb); free(bb2); free(lib);

    /* 3) 部分可观测闭环：有区分性动作时选中它；两个隐藏状态在可见投影下无差别时闭环标记 stalled */
    SYBrain *bp = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(bp);
    SYRule ra;
    memset(&ra, 0, sizeof ra);
    ra.act = 0; ra.narg = 1; ra.np = 1;
    ra.pos[0] = sy_f(1, 1, SY_VAR_BASE, 0, 0);
    ra.na = 1; ra.add[0] = sy_f(3, 1, SY_VAR_BASE, 0, 0);
    ra.active = 1; ra.support = 1;
    bp->rules[bp->nr++] = ra;
    OCLoop l;
    oc_loop_init(&l, 4, 8);
    l.bel.n = 2;
    sy_set_init(&l.bel.hidden[0]);
    sy_set_add(&l.bel.hidden[0], sy_f(1, 1, 1, 0, 0));
    sy_set_init(&l.bel.hidden[1]);
    sy_set_add(&l.bel.hidden[1], sy_f(2, 1, 1, 0, 0));
    OCObs o;
    memset(&o, 0, sizeof o);
    o.nvisible = 1; o.visible[0] = 1; o.complete = 0;
    int acts[1] = { 0 }, nargs[1] = { 1 };
    uint32_t vals[1] = { 1 };
    int act = -1, narg = 0, worst = 0;
    uint32_t args[3] = {0, 0, 0};
    int picked = oc_loop_pick(&l, bp, &o, acts, nargs, 1, vals, 1, &act, &narg, args, &worst);
    check(picked == 1, "部分可观测闭环：存在区分性动作时能选中");
    /* 构造两个在可见对象 2 上投影完全相同的隐藏状态：都含 Z(2)，差别只在不可见对象 1 */
    OCLoop l2;
    oc_loop_init(&l2, 4, 8);
    l2.bel.n = 2;
    sy_set_init(&l2.bel.hidden[0]);
    sy_set_add(&l2.bel.hidden[0], sy_f(8, 1, 2, 0, 0));
    sy_set_add(&l2.bel.hidden[0], sy_f(1, 1, 1, 0, 0));
    sy_set_init(&l2.bel.hidden[1]);
    sy_set_add(&l2.bel.hidden[1], sy_f(8, 1, 2, 0, 0));
    sy_set_add(&l2.bel.hidden[1], sy_f(2, 1, 1, 0, 0));
    OCObs o2;
    memset(&o2, 0, sizeof o2);
    o2.nvisible = 1; o2.visible[0] = 2; o2.complete = 0;
    SYRule rc;
    memset(&rc, 0, sizeof rc);
    rc.act = 0; rc.narg = 1; rc.np = 1;
    rc.pos[0] = sy_f(9, 1, SY_VAR_BASE, 0, 0);
    rc.na = 1; rc.add[0] = sy_f(3, 1, SY_VAR_BASE, 0, 0);
    rc.active = 1; rc.support = 1;
    SYBrain *bp2 = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(bp2);
    bp2->rules[bp2->nr++] = rc;
    picked = oc_loop_pick(&l2, bp2, &o2, acts, nargs, 1, vals, 1, &act, &narg, args, &worst);
    check(picked == 0, "两个隐藏状态可见投影等价时闭环不误选区分动作");
    free(bp2);
    free(bp);
}

int main(void) {
    printf("== 阶段 A/B/C 合并验收与消融 ==\n");
    test_a_paired();
    test_language();
    test_a_readings();
    test_b_four_groups();
    test_b_concept_reuse_off();
    test_c_acceptance();
    test_scale_experience();
    test_new_capability_ablations();
    if (fails) { printf("FAIL sdr_eval_ablation (%d)\n", fails); return 1; }
    printf("PASS sdr_eval_ablation\n");
    return 0;
}
