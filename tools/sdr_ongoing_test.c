/* 阶段 C：在看不全、会变化的世界持续学习（纯 C11、无神经网络）。
 * 匿名世界：谓词 1=P(x), 2=Q(x), 3=Done(x)；动作 0=Act(x) 成功条件会按 A→B→A 变化。
 */
#include "../sdr.h"
#include "../sdr_symbolic.h"
#include "../sdr_ongoing.h"
#include <stdio.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

/* 真实世界：对象 1..6；初始 P={1,2,3}，Q={1,2}，Done=空；Act(x) 成功条件由 phase 决定：
 * phase A: P(x)&&Q(x)；phase B: P(x)（Q 不再必要）；phase A 恢复。 */
typedef struct {
    unsigned char p[8], q[8], done[8];
    int phase;   /* 0=A, 1=B */
} World;

static void world_facts(const World *w, SYSet *out) {
    sy_set_init(out);
    for (int i = 1; i <= 6; ++i) {
        if (w->p[i]) sy_set_add(out, sy_f(1, 1, (uint32_t)i, 0, 0));
        if (w->q[i]) sy_set_add(out, sy_f(2, 1, (uint32_t)i, 0, 0));
        if (w->done[i]) sy_set_add(out, sy_f(3, 1, (uint32_t)i, 0, 0));
    }
}
static int world_act(World *w, int x, SYSet *after) {
    int ok = 0;
    if (w->phase == 0) ok = (w->p[x] && w->q[x]);
    else ok = w->p[x];
    if (ok) w->done[x] = 1;
    world_facts(w, after);
    return ok;
}

static void visible_all(const World *w, OCObs *o) {
    memset(o, 0, sizeof *o);
    world_facts(w, &o->facts);
    o->nvisible = 0;
    for (int i = 1; i <= 6; ++i) o->visible[o->nvisible++] = (uint32_t)i;
    o->complete = 1;
}
static void visible_only(const World *w, OCObs *o, const uint32_t *vis, int nvis) {
    memset(o, 0, sizeof *o);
    for (int k = 0; k < nvis; ++k) o->visible[o->nvisible++] = vis[k];
    o->complete = 0;
    SYSet full;
    world_facts(w, &full);
    oc_project(&full, o, &o->facts);
}

/* 构造 A 阶段的规则版本：Act(x) 需要 P(x)&&Q(x)，效果 Done(x) */
static void build_rule_a(OCEngine *e) {
    SYRule r;
    memset(&r, 0, sizeof r);
    r.act = 0; r.narg = 1;
    r.np = 2;
    r.pos[0] = sy_f(1, 1, SY_VAR_BASE, 0, 0);
    r.pos[1] = sy_f(2, 1, SY_VAR_BASE, 0, 0);
    r.na = 1;
    r.add[0] = sy_f(3, 1, SY_VAR_BASE, 0, 0);
    r.active = 1;
    r.support = 1;
    int idx = oc_add_version(e, &r, -1);
    e->current_ver = idx;
}

/* ===== 1. A→B→A 条件变化：版本分裂与旧情境恢复 ===== */
static void test_change_aba(void) {
    OCEngine *ep = (OCEngine *)calloc(1, sizeof(OCEngine));
    SYBrain *bp = (SYBrain *)calloc(1, sizeof(SYBrain));
    if (!ep || !bp) { printf("alloc fail\n"); exit(1); }
    OCEngine *e = ep;
    sy_brain_init(bp);
    e->brain = bp;
    build_rule_a(e);

    World w;
    memset(&w, 0, sizeof w);
    w.p[1] = 1; w.q[1] = 1; w.p[2] = 1; w.q[2] = 1;
    w.p[3] = 1;              /* 仅 P：A 阶段 Act(3) 失败，B 阶段成功 */
    w.phase = 0;

    int correct_a = 0, correct_b = 0, correct_a2 = 0;
    /* A 阶段：全部一致 */
    for (int rep = 0; rep < 5; ++rep) {
        w.done[3] = 0;
        OCObs ob;
        visible_all(&w, &ob);
        uint32_t args[1] = { 3 };
        SYSet aft;
        world_act(&w, 3, &aft);
        /* 动作失败：after 与 before 相同 */
        if (oc_observe(e, 0, 1, args, &ob, &aft, 2) == 1) correct_a++;
    }
    check(correct_a == 5, "A 阶段旧规则预测全部一致");
    check(e->nver == 1, "A 阶段没有多余版本");

    /* B 阶段：Act(3) 成功（仅需 P），与旧规则矛盾 -> 连续矛盾后分裂新版本 */
    w.phase = 1;
    int first_obs = -1;
    for (int rep = 0; rep < 4; ++rep) {
        w.done[3] = 0;
        OCObs ob;
        visible_all(&w, &ob);
        uint32_t args[1] = { 3 };
        SYSet aft;
        int ok = world_act(&w, 3, &aft);
        int r = oc_observe(e, 0, 1, args, &ob, &aft, 2);
        if (rep == 0) first_obs = r;
        (void)ok;
    }
    check(first_obs == 0, "B 阶段观察到矛盾");
    check(e->nver == 2, "重复矛盾后分裂出新版本");
    check(e->ver[0].superseded && !e->ver[0].active, "旧版本保留但不再作为当前版本");
    check(e->ver[0].support >= 5, "旧版本保留其历史支持证据");
    /* 新版本应在 B 阶段预测成功 */
    int ok_b = 0;
    for (int rep = 0; rep < 3; ++rep) {
        w.done[3] = 0;
        OCObs ob;
        visible_all(&w, &ob);
        uint32_t args[1] = { 3 };
        SYSet aft;
        world_act(&w, 3, &aft);
        if (oc_observe(e, 0, 1, args, &ob, &aft, 2) == 1) ok_b++;
    }
    check(ok_b == 3, "B 阶段新版本预测一致");
    correct_b = ok_b;

    /* 回到 A：新版本与观察矛盾，恢复旧版本（低成本确认） */
    w.phase = 0;
    int restored = -1;
    for (int rep = 0; rep < 4 && restored < 0; ++rep) {
        w.done[3] = 0;
        OCObs ob;
        visible_all(&w, &ob);
        uint32_t args[1] = { 3 };
        SYSet aft;
        world_act(&w, 3, &aft);
        oc_observe(e, 0, 1, args, &ob, &aft, 2);
        restored = oc_try_restore(e, 0, 1, args, &ob, &aft);
    }
    check(restored == 0 && e->current_ver == 0, "回到 A 时恢复旧版本");
    for (int rep = 0; rep < 3; ++rep) {
        w.done[3] = 0;
        OCObs ob;
        visible_all(&w, &ob);
        uint32_t args[1] = { 3 };
        SYSet aft;
        world_act(&w, 3, &aft);
        if (oc_observe(e, 0, 1, args, &ob, &aft, 2) == 1) correct_a2++;
    }
    check(correct_a2 == 3, "恢复后旧规则重新预测一致");
    printf("  [info] A ok=%d, B ok=%d, A-again ok=%d, versions=%d\n",
           correct_a, correct_b, correct_a2, e->nver);
}

/* ===== 2. 仅遮挡观察：未看见不等于假，不改变规则 ===== */
static void test_partial_observation(void) {
    OCEngine *ep = (OCEngine *)calloc(1, sizeof(OCEngine));
    SYBrain *bp = (SYBrain *)calloc(1, sizeof(SYBrain));
    if (!ep || !bp) { printf("alloc fail\n"); exit(1); }
    OCEngine *e = ep;
    sy_brain_init(bp);
    e->brain = bp;
    build_rule_a(e);

    World w;
    memset(&w, 0, sizeof w);
    w.p[1] = 1; w.q[1] = 1; w.p[2] = 1; w.q[2] = 1; w.p[3] = 1;
    w.phase = 0;

    /* 只看对象 1,2（看不到 3）：规则预测在可见投影下应与观察一致，不应误判矛盾 */
    uint32_t vis[2] = { 1, 2 };
    int matches = 0, nver_before = e->nver;
    for (int rep = 0; rep < 10; ++rep) {
        OCObs ob;
        visible_only(&w, &ob, vis, 2);
        uint32_t args[1] = { 3 };
        SYSet aft;
        w.done[3] = 0;
        world_act(&w, 3, &aft);
        OCObs aft_vis;
        visible_only(&w, &aft_vis, vis, 2);
        (void)aft;
        int r = oc_observe(e, 0, 1, args, &ob, &aft_vis.facts, 2);
        if (r == 1) matches++;
    }
    check(matches == 10, "遮挡观察下规则预测与可见事实一致，不误报矛盾");
    check(e->nver == nver_before, "遮挡观察不会制造新版本");
    check(e->ver[0].contradiction == 0, "未看见的事实没有被写成否定");

    /* 信念过滤：保留与可见观察一致的隐藏状态，不删除不可见事实 */
    OCBellef bel;
    memset(&bel, 0, sizeof bel);
    bel.n = 2;
    world_facts(&w, &bel.hidden[0]);
    /* 另一个可能的隐藏状态：对象 3 的 Q 为真（当前不可见） */
    bel.hidden[1] = bel.hidden[0];
    sy_set_add(&bel.hidden[1], sy_f(2, 1, 3, 0, 0));
    OCObs ob;
    visible_only(&w, &ob, vis, 2);
    oc_belief_filter(&bel, &ob, &ob.facts);
    check(bel.n == 2, "遮挡时两个隐藏状态都保留，不武断删除");
    int worst = 0;
    int ng = oc_choose_observation(&bel, bp, 0, 1, (uint32_t[]){3}, &ob, &worst);
    check(ng >= 1 && worst <= 2, "可以按可见结果对隐藏状态分组（有限信念）");
}

/* ===== 3. 单次异常不推翻：阈值以下只记录矛盾 ===== */
static void test_single_anomaly(void) {
    OCEngine *ep = (OCEngine *)calloc(1, sizeof(OCEngine));
    SYBrain *bp = (SYBrain *)calloc(1, sizeof(SYBrain));
    if (!ep || !bp) { printf("alloc fail\n"); exit(1); }
    OCEngine *e = ep;
    sy_brain_init(bp);
    e->brain = bp;
    build_rule_a(e);
    World w;
    memset(&w, 0, sizeof w);
    w.p[3] = 1; w.phase = 1;   /* 规则要求 P&&Q，真实只需 P：矛盾 */
    OCObs ob;
    visible_all(&w, &ob);
    uint32_t args[1] = { 3 };
    SYSet aft;
    world_act(&w, 3, &aft);
    int r = oc_observe(e, 0, 1, args, &ob, &aft, 3);
    check(r == 0 && e->ver[0].contradiction == 1, "单次矛盾被记录");
    check(e->nver == 1 && e->current_ver == 0, "单次异常不分裂版本、不推翻旧规则");
    check(!oc_needs_revision(e, 3), "阈值未到不要求改版");
    for (int i = 0; i < 2; ++i) {
        w.done[3] = 0;
        OCObs ob2;
        visible_all(&w, &ob2);
        world_act(&w, 3, &aft);
        oc_observe(e, 0, 1, args, &ob2, &aft, 3);
    }
    check(e->nver == 2, "连续达到阈值后分裂版本");
}

/* 4. 智能体自行生成隐藏状态候选（从动作模型预测），不再只依赖调用方给定 */
static void test_belief_generation(void) {
    SYBrain *bp = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(bp);
    /* 规则：Act(x) 成功条件 P(x)，效果 Done(x) */
    SYRule r;
    memset(&r, 0, sizeof r);
    r.act = 0; r.narg = 1; r.np = 1;
    r.pos[0] = sy_f(1, 1, SY_VAR_BASE, 0, 0);
    r.na = 1; r.add[0] = sy_f(3, 1, SY_VAR_BASE, 0, 0);
    r.active = 1; r.support = 1;
    bp->rules[bp->nr++] = r;

    OCBellef bel;
    memset(&bel, 0, sizeof bel);
    /* 已知一个状态：对象 1 有 P，没有 Done */
    sy_set_init(&bel.hidden[0]);
    sy_set_add(&bel.hidden[0], sy_f(1, 1, 1, 0, 0));
    bel.n = 1;
    OCObs o;
    memset(&o, 0, sizeof o);
    o.nvisible = 1; o.visible[0] = 1; o.complete = 0;
    uint32_t args[1] = { 1 };
    int added = oc_predict_beliefs(&bel, bp, &o, 0, 1, args, 8);
    check(added >= 1 && bel.n >= 2, "由动作模型预测生成新的隐藏状态候选");
    int has_done = 0;
    for (int i = 0; i < bel.n; ++i) if (sy_set_has(&bel.hidden[i], &(SYFact){3, 1, {1, 0, 0}})) has_done = 1;
    check(has_done, "生成的状态包含动作效果 Done(1)");
    free(bp);
}

/* 5. 恢复成本：当前版本仍一致时，oc_try_restore 不切换版本（低成本确认） */
static void test_restore_cost(void) {
    OCEngine *e = (OCEngine *)calloc(1, sizeof(OCEngine));
    SYBrain *bp = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(bp);
    e->brain = bp;
    build_rule_a(e);
    World w;
    memset(&w, 0, sizeof w);
    w.p[1] = 1; w.q[1] = 1; w.p[2] = 1; w.q[2] = 1; w.p[3] = 1;
    w.phase = 0;
    int cur_before = e->current_ver;
    for (int rep = 0; rep < 3; ++rep) {
        w.done[3] = 0;
        OCObs ob;
        visible_all(&w, &ob);
        uint32_t args[1] = { 3 };
        SYSet aft;
        world_act(&w, 3, &aft);
        oc_observe(e, 0, 1, args, &ob, &aft, 2);
        int r = oc_try_restore(e, 0, 1, args, &ob, &aft);
        check(r < 0 && e->current_ver == cur_before, "当前版本一致时不切换（低成本确认）");
    }
    check(e->restore_calls >= 3, "恢复尝试被计数");
    free(e);
    free(bp);
}

/* 6. 部分可观测闭环：生成信念候选 -> 选区分性观测 -> 更新信念 -> 再决策 */
static void test_partial_loop(void) {
    SYBrain *bp = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(bp);
    /* 两个动作：ActA(x) 需 P(x) 才置 DoneA；ActB(x) 需 Q(x) 才置 DoneB。
     * 隐藏状态有两个候选：对象 1 只有 P，或只有 Q。用动作预测/观测区分它们。 */
    SYRule ra;
    memset(&ra, 0, sizeof ra);
    ra.act = 0; ra.narg = 1; ra.np = 1;
    ra.pos[0] = sy_f(1, 1, SY_VAR_BASE, 0, 0);
    ra.na = 1; ra.add[0] = sy_f(3, 1, SY_VAR_BASE, 0, 0);
    ra.active = 1; ra.support = 1;
    bp->rules[bp->nr++] = ra;
    SYRule rb;
    memset(&rb, 0, sizeof rb);
    rb.act = 1; rb.narg = 1; rb.np = 1;
    rb.pos[0] = sy_f(2, 1, SY_VAR_BASE, 0, 0);
    rb.na = 1; rb.add[0] = sy_f(4, 1, SY_VAR_BASE, 0, 0);
    rb.active = 1; rb.support = 1;
    bp->rules[bp->nr++] = rb;

    OCLoop l;
    oc_loop_init(&l, 4, 8);
    l.bel.n = 2;
    sy_set_init(&l.bel.hidden[0]);
    sy_set_add(&l.bel.hidden[0], sy_f(1, 1, 1, 0, 0));
    sy_set_init(&l.bel.hidden[1]);
    sy_set_add(&l.bel.hidden[1], sy_f(2, 1, 1, 0, 0));

    OCObs before;
    memset(&before, 0, sizeof before);
    before.nvisible = 1; before.visible[0] = 1; before.complete = 0;
    int acts[2] = { 0, 1 }, nargs[2] = { 1, 1 };
    uint32_t vals[1] = { 1 };
    int act = -1, narg = 0, worst = 0;
    uint32_t args[3] = {0, 0, 0};
    int picked = oc_loop_pick(&l, bp, &before, acts, nargs, 2, vals, 1, &act, &narg, args, &worst);
    check(picked && (act == 0 || act == 1), "按可见结果分组选出能区分隐藏状态的观测动作");
    check(worst < l.bel.n, "所选动作的最坏分组小于当前信念数");

    /* 真实世界：对象 1 有 P，执行 ActA(1) 后 DoneA(1) 可见 */
    SYSet after;
    sy_set_init(&after);
    sy_set_add(&after, sy_f(1, 1, 1, 0, 0));
    sy_set_add(&after, sy_f(3, 1, 1, 0, 0));
    OCEngine *e = (OCEngine *)calloc(1, sizeof(OCEngine));
    e->brain = bp;
    oc_add_version(e, &ra, -1);
    e->current_ver = 0;
    int nleft = oc_loop_step(&l, e, bp, &before, acts, nargs, 2, vals, 1, NULL, NULL, &after);
    check(nleft >= 0 && l.steps == 1, "闭环一步执行并记录");
    check(l.nlog == 1 && l.log[0].act >= 0, "闭环日志记录动作与信念数变化");
    free(bp);
    free(e);
}

/* 7. 多步观测规划：单步动作无法区分隐藏状态，两步序列（Prep 后 Probe）能区分 */
static void test_multistep_observation_loop(void) {
    SYBrain *bp = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(bp);
    /* 可见对象只有 2；隐藏状态差异在不可见的对象 1 上：A 有 P(1)，B 有 Q(1)。
     * Prep(2)：有 P(1) 时加不可见的 R(1)（单步不可见差异）；
     * Probe(2)：有 R(1) 时加可见的 Done(2)。
     * 单步 Prep/Probe 都不能区分；先 Prep 再 Probe 才能区分。 */
    SYRule rprep;
    memset(&rprep, 0, sizeof rprep);
    rprep.act = 0; rprep.narg = 1; rprep.np = 1;
    rprep.pos[0] = sy_f(1, 1, 1, 0, 0);      /* P(1) 常量 */
    rprep.na = 1; rprep.add[0] = sy_f(4, 1, 1, 0, 0);   /* 加 R(1) */
    rprep.active = 1; rprep.support = 1;
    bp->rules[bp->nr++] = rprep;
    SYRule rprobe;
    memset(&rprobe, 0, sizeof rprobe);
    rprobe.act = 1; rprobe.narg = 1; rprobe.np = 1;
    rprobe.pos[0] = sy_f(4, 1, 1, 0, 0);     /* R(1) 常量 */
    rprobe.na = 1; rprobe.add[0] = sy_f(3, 1, SY_VAR_BASE, 0, 0);  /* 加 Done(?0) 可见 */
    rprobe.active = 1; rprobe.support = 1;
    bp->rules[bp->nr++] = rprobe;

    OCLoop l;
    oc_loop_init(&l, 4, 8);
    l.bel.n = 2;
    sy_set_init(&l.bel.hidden[0]);
    sy_set_add(&l.bel.hidden[0], sy_f(1, 1, 1, 0, 0));   /* 状态 A：P(1) */
    sy_set_init(&l.bel.hidden[1]);
    sy_set_add(&l.bel.hidden[1], sy_f(2, 1, 1, 0, 0));   /* 状态 B：Q(1) */

    OCObs o;
    memset(&o, 0, sizeof o);
    o.nvisible = 1; o.visible[0] = 2; o.complete = 0;   /* 只看得到对象 2 */
    int acts[2] = { 0, 1 }, nargs[2] = { 1, 1 };
    uint32_t vals[1] = { 2 };
    int act = -1, narg = 0, worst = 0;
    uint32_t args[3] = {0, 0, 0};
    int picked = oc_loop_pick(&l, bp, &o, acts, nargs, 2, vals, 1, &act, &narg, args, &worst);
    check(picked == 1 && act == 0, "单步无法区分时，两步规划选出 Prep 作为首动作");
    check(worst < l.bel.n, "两步规划的首动作能缩小信念集");

    /* 只允许 Probe（单步无法区分，且两步内仍无法区分）-> 返回 0 */
    int only_probe[1] = { 1 }, probe_narg[1] = { 1 };
    int picked2 = oc_loop_pick(&l, bp, &o, only_probe, probe_narg, 1, vals, 1, &act, &narg, args, &worst);
    check(picked2 == 0, "单步无区分力且两步内无解时返回 0");
    free(bp);
}

int main(void) {
    printf("== 阶段 C：部分可观测与变化环境 ==\n");
    test_change_aba();
    test_partial_observation();
    test_single_anomaly();
    test_belief_generation();
    test_restore_cost();
    test_partial_loop();
    test_multistep_observation_loop();
    if (fails) { printf("FAIL sdr_ongoing (%d)\n", fails); return 1; }
    printf("PASS sdr_ongoing\n");
    return 0;
}
