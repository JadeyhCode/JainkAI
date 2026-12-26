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

int main(void) {
    printf("== 阶段 A/B/C 合并验收与消融 ==\n");
    test_a_paired();
    test_language();
    test_b_four_groups();
    test_scale_experience();
    if (fails) { printf("FAIL sdr_eval_ablation (%d)\n", fails); return 1; }
    printf("PASS sdr_eval_ablation\n");
    return 0;
}
