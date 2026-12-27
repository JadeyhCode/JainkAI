/* 阶段 A：自主设计辨别竞争性假设的实验（匿名可控世界，不预写规则）。
 * 物理真值只存在于测试私有的环境函数里；学习器只看 (before, act, args, after) 事实差分。
 */
#include "../sdr.h"
#include "../sdr_experiment.h"
#include <stdio.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

/* 谓词：1=P(x), 2=Q(x), 3=Done(x) */
enum { P_P = 1, P_Q = 2, P_DONE = 3 };
enum { A_SETP = 0, A_CLRP = 1, A_SETQ = 2, A_CLRQ = 3, A_ACT = 4 };
#define N_OBJ 6

typedef struct {
    unsigned char p[8], q[8], done[8];
} ExWorld;

static void ew_init(ExWorld *w) {
    memset(w, 0, sizeof *w);
    /* 1,2: P 且 Q；3: 仅 P；4: 仅 Q；5,6: 都无 */
    w->p[1] = 1; w->q[1] = 1;
    w->p[2] = 1; w->q[2] = 1;
    w->p[3] = 1;
    w->q[4] = 1;
}
static void ew_facts(const ExWorld *w, SYSet *out) {
    sy_set_init(out);
    for (int i = 1; i <= N_OBJ; ++i) {
        if (w->p[i]) sy_set_add(out, sy_f(P_P, 1, (uint32_t)i, 0, 0));
        if (w->q[i]) sy_set_add(out, sy_f(P_Q, 1, (uint32_t)i, 0, 0));
        if (w->done[i]) sy_set_add(out, sy_f(P_DONE, 1, (uint32_t)i, 0, 0));
    }
}
/* 真实物理：Act(x) 成功当且仅当 P(x) && Q(x)（此规律不告知学习器） */
static int ew_exec(void *env, int act, const uint32_t *args, SYSet *after) {
    ExWorld *w = (ExWorld *)env;
    int x = (int)args[0];
    if (x < 1 || x > N_OBJ) { ew_facts(w, after); return 0; }
    switch (act) {
    case A_SETP: w->p[x] = 1; break;
    case A_CLRP: w->p[x] = 0; break;
    case A_SETQ: w->q[x] = 1; break;
    case A_CLRQ: w->q[x] = 0; break;
    case A_ACT:
        if (w->p[x] && w->q[x]) { w->done[x] = 1; ew_facts(w, after); return 1; }
        ew_facts(w, after);
        return 0;
    default: break;
    }
    ew_facts(w, after);
    return 1;
}

static void ew_observe(SYBrain *b, ExWorld *w, int act, int x) {
    SYSet bef, aft;
    ew_facts(w, &bef);
    uint32_t args[1] = { (uint32_t)x };
    ew_exec(w, act, args, &aft);
    sy_observe(b, act, 1, args, &bef, &aft);
}

/* 训练：动作 SetP/ClearP/SetQ/ClearQ 在多种 P/Q 组合上盲试；Act 只在「都真」与「都假」样本上观察，
 * 使 P 与 Q 在观察中完全共现（正例 1,2；负例 5,6），从而留下 P-only / Q-only / P&Q 三个竞争解释。 */
static void train(SYBrain *b) {
    ExWorld w;
    for (int i = 1; i <= N_OBJ; ++i) {
        for (int mask = 0; mask < 4; ++mask) {
            memset(&w, 0, sizeof w);
            w.p[i] = (unsigned char)(mask & 1);
            w.q[i] = (unsigned char)((mask >> 1) & 1);
            ew_observe(b, &w, A_SETP, i);
            ew_observe(b, &w, A_CLRP, i);
            ew_observe(b, &w, A_SETQ, i);
            ew_observe(b, &w, A_CLRQ, i);
        }
    }
    for (int rep = 0; rep < 2; ++rep) {
        for (int i = 1; i <= N_OBJ; ++i) {
            if (i == 1 || i == 2) {
                memset(&w, 0, sizeof w); w.p[i] = 1; w.q[i] = 1;
                ew_observe(b, &w, A_ACT, i);   /* 正例 */
            } else if (i == 5 || i == 6) {
                memset(&w, 0, sizeof w);
                ew_observe(b, &w, A_ACT, i);   /* 负例 */
            }
        }
    }
    sy_rebuild_all(b);
}

static int hyp_is_true_rule(const EXHyp *h) {
    /* 真规律是 P(?0) && Q(?0)。检查两条正前置且无负前置。 */
    if (h->rule.np != 2 || h->rule.nn != 0) return 0;
    int hasp = 0, hasq = 0;
    for (int i = 0; i < h->rule.np; ++i) {
        if (h->rule.pos[i].pred == P_P) hasp = 1;
        if (h->rule.pos[i].pred == P_Q) hasq = 1;
    }
    return hasp && hasq;
}

/* ============ 1. 可区分组：主动实验 vs 随机盲试 ============ */
static void test_distinguishable(void) {
    SYBrain *b = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(b);
    train(b);

    EXEngine e;
    ex_init(&e, b);
    ex_add_action(&e, A_SETP, 1); ex_add_action(&e, A_CLRP, 1);
    ex_add_action(&e, A_SETQ, 1); ex_add_action(&e, A_CLRQ, 1);
    ex_add_action(&e, A_ACT, 1);
    uint32_t vals[N_OBJ];
    for (int i = 0; i < N_OBJ; ++i) vals[i] = (uint32_t)(i + 1);
    ex_set_values(&e, vals, N_OBJ);

    int nh = ex_gen_hypotheses(&e, A_ACT, 1);
    check(nh >= 2, "生成多个竞争性假设（不保留唯一拟合规则）");
    int has_true = 0;
    for (int i = 0; i < e.nh; ++i) if (hyp_is_true_rule(&e.h[i])) has_true = 1;
    check(has_true, "真假设（P 且 Q）在候选集合中");

    ExWorld w; ew_init(&w);
    SYSet st; ew_facts(&w, &st);
    int interactions = 0, rounds = 0;
    while (ex_remaining(&e) > 1 && rounds < 8) {
        EXPlan plan;
        if (!ex_choose_experiment(&e, &st, &plan)) { e.undetermined = 1; break; }
        check(plan.disc.best_elim >= 1, "选出的实验能排除至少一个竞争假设");
        ex_run(&e, &w, &plan, ew_exec, &st);
        interactions += plan.path_len + 1;
        rounds++;
    }
    check(ex_remaining(&e) == 1, "可区分组经自主实验后收敛到唯一假设");
    check(!e.undetermined, "可区分组不误报无法区分");
    check(e.nlog >= 1 && e.nlog <= 8, "预测-行动-淘汰日志有记录");
    int saw_elim = 0;
    for (int i = 0; i < e.nlog; ++i) if (e.log[i].n_elim >= 1) saw_elim = 1;
    check(saw_elim, "每次实验都记录了被真实观测淘汰的假设");
    int survivor_true = 0;
    for (int i = 0; i < e.nh; ++i)
        if (!e.h[i].eliminated && hyp_is_true_rule(&e.h[i])) survivor_true = 1;
    check(survivor_true, "最终留下的是与真物理一致的假设");

    /* 用留下的规则预测三个关键对象 */
    int true_id = -1;
    for (int i = 0; i < e.nh; ++i) if (!e.h[i].eliminated) true_id = i;
    SYSet pred;
    int ok3 = ex_predict(&e.h[true_id], &st, A_ACT, 1, (uint32_t[]){3}, &pred);
    int ok4 = ex_predict(&e.h[true_id], &st, A_ACT, 1, (uint32_t[]){4}, &pred);
    check(ok3 == 0 && !sy_set_has(&pred, &(SYFact){P_DONE, 1, {3, 0, 0}}), "留下的规则预测仅 P 的对象失败");
    check(ok4 == 0 && !sy_set_has(&pred, &(SYFact){P_DONE, 1, {4, 0, 0}}), "留下的规则预测仅 Q 的对象失败");
    printf("  [info] active interactions=%d rounds=%d hypotheses=%d\n", interactions, rounds, e.nh);

    /* 随机盲试基线：相同假设集合，随机选 (动作, 对象)，同样按真实观测淘汰，直到唯一或预算 80 */
    int rnd_steps[20];
    int rnd_ok = 0;
    for (int seed = 0; seed < 20; ++seed) {
        EXEngine re;
        ex_init(&re, b);
        ex_add_action(&re, A_SETP, 1); ex_add_action(&re, A_CLRP, 1);
        ex_add_action(&re, A_SETQ, 1); ex_add_action(&re, A_CLRQ, 1);
        ex_add_action(&re, A_ACT, 1);
        ex_set_values(&re, vals, N_OBJ);
        ex_gen_hypotheses(&re, A_ACT, 1);
        ExWorld rw; ew_init(&rw);
        SYSet rst; ew_facts(&rw, &rst);
        unsigned r = 0x12345u + (unsigned)seed * 7919u;
        int steps = 0;
        while (ex_remaining(&re) > 1 && steps < 80) {
            r = (unsigned)sdr_mix(r + 1u);
            int act = (int)(r % 5u);
            int obj = 1 + (int)((r >> 8) % N_OBJ);
            uint32_t args[1] = { (uint32_t)obj };
            SYSet aft;
            int ok = ew_exec(&rw, act, args, &aft);
            for (int i = 0; i < re.nh; ++i) {
                if (re.h[i].eliminated) continue;
                if (re.h[i].rule.act != act || re.h[i].rule.narg != 1) continue;
                SYSet p;
                sy_set_init(&p);
                int pok = ex_predict(&re.h[i], &rst, act, 1, args, &p);
                if (pok != ok || !sy_set_eq(&p, &aft)) re.h[i].eliminated = 1;
            }
            rst = aft;
            steps++;
        }
        if (ex_remaining(&re) == 1) rnd_ok++;
        rnd_steps[seed] = steps;
    }
    for (int i = 0; i < 20; ++i)
        for (int j = i + 1; j < 20; ++j)
            if (rnd_steps[j] < rnd_steps[i]) { int t = rnd_steps[i]; rnd_steps[i] = rnd_steps[j]; rnd_steps[j] = t; }
    int rnd_med = (rnd_steps[9] + rnd_steps[10]) / 2;
    printf("  [info] random blind median=%d steps (success %d/20)\n", rnd_med, rnd_ok);
    check(rnd_ok >= 18, "随机盲试在同等预算下多数也能最终识别");
    check(interactions * 10 <= rnd_med * 7, "主动实验的真实交互中位数比随机盲试至少低 30%");
    free(b);
}

/* ============ 2. 不可区分组：不武断确认唯一解释 ============ */
static void test_indistinguishable(void) {
    /* 只有 SetBoth/ClearBoth 能同时改变 P,Q；Act 的真实条件只需 P，但观察中 P,Q 永远共现，
     * 任何可达状态都无法区分 P-only / Q-only / P&Q。 */
    SYBrain *b = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(b);
    ExWorld w;
    /* 训练 SetBoth/ClearBoth */
    for (int i = 1; i <= N_OBJ; ++i) {
        for (int mask = 0; mask < 2; ++mask) {
            memset(&w, 0, sizeof w);
            if (mask) { w.p[i] = 1; w.q[i] = 1; }
            SYSet bef, aft;
            ew_facts(&w, &bef);
            w.p[i] = 1; w.q[i] = 1;
            ew_facts(&w, &aft);
            uint32_t args[1] = { (uint32_t)i };
            sy_observe(b, A_SETP, 1, args, &bef, &aft);  /* 借用 A_SETP 作为 SetBoth */
            ew_facts(&w, &bef);
            w.p[i] = 0; w.q[i] = 0;
            ew_facts(&w, &aft);
            sy_observe(b, A_CLRP, 1, args, &bef, &aft);  /* 借用 A_CLRP 作为 ClearBoth */
        }
    }
    /* Act 观察：仅「都真」正例与「都假」负例 */
    for (int rep = 0; rep < 2; ++rep) {
        for (int i = 1; i <= N_OBJ; ++i) {
            memset(&w, 0, sizeof w);
            if (i == 1 || i == 2) { w.p[i] = 1; w.q[i] = 1; }
            SYSet bef, aft;
            ew_facts(&w, &bef);
            if (w.p[i] && w.q[i]) w.done[i] = 1;
            ew_facts(&w, &aft);
            uint32_t args[1] = { (uint32_t)i };
            sy_observe(b, A_ACT, 1, args, &bef, &aft);
        }
    }
    sy_rebuild_all(b);
    EXEngine e;
    ex_init(&e, b);
    ex_add_action(&e, A_SETP, 1); ex_add_action(&e, A_CLRP, 1); ex_add_action(&e, A_ACT, 1);
    uint32_t vals[N_OBJ];
    for (int i = 0; i < N_OBJ; ++i) vals[i] = (uint32_t)(i + 1);
    ex_set_values(&e, vals, N_OBJ);
    int nh = ex_gen_hypotheses(&e, A_ACT, 1);
    check(nh >= 2, "不可区分组同样保留多个竞争假设");
    ExWorld w2; memset(&w2, 0, sizeof w2);
    w2.p[1] = 1; w2.q[1] = 1; w2.p[2] = 1; w2.q[2] = 1;
    SYSet st; ew_facts(&w2, &st);
    EXPlan plan;
    int found = ex_choose_experiment(&e, &st, &plan);
    if (!found) e.undetermined = 1;
    check(!found && e.undetermined, "无任何实验能区分时标记 undetermined，不强行选一个");
    check(ex_remaining(&e) == e.nh, "不可区分时不淘汰任何假设");
    free(b);
}

/* ============ 3. 多步实验：必须先用已学动作创造区分条件 ============ */
static void test_multistep(void) {
    /* 场景：Act 真条件为 P&&Q；初始只有「都真」与「都假」对象，但可用已学 SetQ 把「仅 P」对象变成
     * 「P,Q 都真」？那样三个假设都预测成功，无法区分 P-only 与 P&Q。改为：需要 ClearQ 把「都真」
     * 变成「仅 P」，再用 Act 区分。初始对象：1 都真，5 都假；对象 3 仅 P 不存在。
     * 真实条件 P&&Q。用已学 ClearQ(1) 得到仅 P 状态，Act(1) 应失败 -> 排除 P-only；剩下 Q-only 与
     * P&&Q 都能解释；再用 SetP(5)+SetQ(5)? 需区分 Q-only 与 P&&Q：需要「仅 Q」对象。用 ClearP(1) 得到仅 Q。 */
    SYBrain *b = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(b);
    train(b);
    /* 重置初始状态：1 都真；5 都假；其余都假（无仅 P/仅 Q 对象） */
    ExWorld w; memset(&w, 0, sizeof w); w.p[1] = 1; w.q[1] = 1;
    EXEngine e;
    ex_init(&e, b);
    ex_add_action(&e, A_SETP, 1); ex_add_action(&e, A_CLRP, 1);
    ex_add_action(&e, A_SETQ, 1); ex_add_action(&e, A_CLRQ, 1);
    ex_add_action(&e, A_ACT, 1);
    uint32_t vals[N_OBJ];
    for (int i = 0; i < N_OBJ; ++i) vals[i] = (uint32_t)(i + 1);
    ex_set_values(&e, vals, N_OBJ);
    ex_gen_hypotheses(&e, A_ACT, 1);
    SYSet st; ew_facts(&w, &st);
    EXPlan plan;
    int found = ex_choose_experiment(&e, &st, &plan);
    check(found, "存在需要多步才能区分的实验");
    if (found) {
        int uses_path = plan.path_len >= 1;
        printf("  [info] multistep plan path_len=%d act=%d args=%u,%u\n",
               plan.path_len, plan.act, plan.args[0], plan.args[1]);
        check(uses_path, "实验包含先创造区分条件的动作路径");
        ex_run(&e, &w, &plan, ew_exec, &st);
        check(ex_remaining(&e) < e.nh, "多步实验的真实观测淘汰了部分假设");
    }
    free(b);
}

/* 4. 无指令自主提问循环：扫描未解释变化 -> 登记问题 -> 选辨别实验 -> 连续无进展则暂停 */
static void test_curiosity(void) {
    SYBrain *b = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(b);
    train(b);
    /* 复制观察到一个尚未重建规则的大脑：这些变化暂时无法被规则解释 */
    SYBrain *fresh = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(fresh);
    for (int i = 0; i < b->nobs && i < SY_MAXOBS; ++i) fresh->obs[fresh->nobs++] = b->obs[i];
    /* 只为四个状态动作重建规则；Act 的变化尚未被规则解释 */
    sy_learn_act(fresh, A_SETP);
    sy_learn_act(fresh, A_CLRP);
    sy_learn_act(fresh, A_SETQ);
    sy_learn_act(fresh, A_CLRQ);

    EXCuriosity c;
    ex_curiosity_init(&c);
    int added = ex_curiosity_scan(&c, &(EXEngine){ .brain = fresh });
    check(added >= 1 && c.nq >= 1, "扫描到未解释变化并登记自主问题");

    EXEngine e;
    ex_init(&e, fresh);
    ex_add_action(&e, A_SETP, 1); ex_add_action(&e, A_CLRP, 1);
    ex_add_action(&e, A_SETQ, 1); ex_add_action(&e, A_CLRQ, 1);
    ex_add_action(&e, A_ACT, 1);
    uint32_t vals[N_OBJ];
    for (int i = 0; i < N_OBJ; ++i) vals[i] = (uint32_t)(i + 1);
    ex_set_values(&e, vals, N_OBJ);

    ExWorld w; ew_init(&w);
    SYSet st; ew_facts(&w, &st);
    EXPlan plan;
    int got = ex_curiosity_step(&c, &e, &st, &plan);
    check(got == 1 && plan.found, "无指令时自主生成辨别实验计划");
    int qi = ex_curiosity_pick(&c);
    check(qi >= 0 && c.q[qi].progress >= 1, "取得进展后问题保持未暂停");

    /* 连续无进展达到阈值 -> 暂停 */
    EXQuestion *q = &c.q[qi];
    q->act = 999;   /* 无观察的动作：生成不出假设 -> 无进展 */
    for (int i = 0; i < c.max_stagnant; ++i) ex_curiosity_step(&c, &e, &st, &plan);
    check(q->paused, "连续无进展达到阈值后暂停该问题");
    check(ex_curiosity_pick(&c) < 0, "暂停后不再选该问题");
    free(b);
    free(fresh);
}

/* 5. 兴趣值：影响其它动作规划的谓词分歧应比孤立分歧获得更高兴趣 */
static void test_curiosity_interest(void) {
    SYBrain *b = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(b);
    train(b);
    SYBrain *fresh = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(fresh);
    for (int i = 0; i < b->nobs && i < SY_MAXOBS; ++i) fresh->obs[fresh->nobs++] = b->obs[i];
    sy_learn_act(fresh, A_SETP); sy_learn_act(fresh, A_CLRP);
    sy_learn_act(fresh, A_SETQ); sy_learn_act(fresh, A_CLRQ);

    EXEngine e;
    ex_init(&e, fresh);
    ex_add_action(&e, A_SETP, 1); ex_add_action(&e, A_CLRP, 1);
    ex_add_action(&e, A_SETQ, 1); ex_add_action(&e, A_CLRQ, 1);
    ex_add_action(&e, A_ACT, 1);
    uint32_t vals[N_OBJ];
    for (int i = 0; i < N_OBJ; ++i) vals[i] = (uint32_t)(i + 1);
    ex_set_values(&e, vals, N_OBJ);

    EXCuriosity c;
    ex_curiosity_init(&c);
    ex_curiosity_scan(&c, &e);
    int act_interest = ex_curiosity_interest(&e, A_ACT, 1);
    check(act_interest >= 2, "兴趣值计入受影响的其他动作（ACT 涉及其它动作共享谓词）");

    /* 目标分歧：目标不可达时登记 reason=2 的问题 */
    ExWorld w; memset(&w, 0, sizeof w); w.p[1] = 1; w.q[1] = 1;
    SYSet st; ew_facts(&w, &st);
    SYGoal g;
    g.n = 1;
    g.f[0] = sy_f(P_DONE, 1, 5, 0, 0);   /* 对象 5 无 P/Q，目标不可达 */
    int noted = ex_curiosity_note_goal(&c, &e, &st, &g, vals, N_OBJ, 2);
    int has_goal_q = 0;
    for (int i = 0; i < c.nq; ++i) if (c.q[i].reason == 2) has_goal_q = 1;
    check(noted == 1 && has_goal_q, "目标不可达时登记目标分歧问题");
    check(ex_curiosity_interest(&e, A_ACT, 1) >= act_interest, "目标分歧的兴趣值不低于普通问题");
    free(b);
    free(fresh);
}

int main(void) {
    printf("== 阶段 A：自主设计辨别实验 ==\n");
    test_distinguishable();
    test_indistinguishable();
    test_multistep();
    test_curiosity();
    test_curiosity_interest();
    if (fails) { printf("FAIL sdr_experiment (%d)\n", fails); return 1; }
    printf("PASS sdr_experiment\n");
    return 0;
}
