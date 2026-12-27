/* 阶段 B：从复用对象变量到复用关系结构（纯 C11、无神经网络、不预写领域规则）。
 * 旧世界与新世界的谓词/动作编号完全不同；学习器只收到观测差分与 SDR 召回。
 */
#include "../sdr.h"
#include "../sdr_symbolic.h"
#include "../sdr_transfer.h"
#include <stdio.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

/* 通用世界：对象 1..N；on[i]=j 表示对象 i 叠在对象 j 上；clear[i] 表示 i 顶上没东西。
 * 物理：Move(src,dst) 成功当且仅当 On(src,dst) && Clear(src)，效果为移除 On(src,dst) 并置 Clear(dst)。 */
typedef struct {
    int n;
    uint32_t obj[8];
    int on[8], clear[8];
} W;

typedef struct {
    uint32_t P_ON, P_CLEAR;
} Preds;

static void w_init(W *w, int n) {
    memset(w, 0, sizeof *w);
    w->n = n;
    for (int i = 0; i < n; ++i) { w->obj[i] = (uint32_t)(i + 1); w->on[i] = -1; w->clear[i] = 1; }
}
/* 初始堆叠：0 在 1 上，1 在 2 上；3 单独 */
static void w_stack(W *w) {
    w_init(w, 4);
    w->on[0] = 1; w->on[1] = 2;
    w->clear[1] = 0; w->clear[2] = 0;
}
static int w_move(W *w, int src, int dst) {
    if (src == dst || src < 0 || src >= w->n || dst < 0 || dst >= w->n) return 0;
    if (!w->clear[src] || w->on[src] != dst) return 0;
    w->on[src] = -1;
    w->clear[dst] = 1;
    return 1;
}
static void facts(const W *w, const Preds *p, SYSet *out) {
    sy_set_init(out);
    for (int i = 0; i < w->n; ++i) {
        if (w->on[i] >= 0) sy_set_add(out, sy_f((int)p->P_ON, 2, w->obj[i], w->obj[w->on[i]], 0));
        if (w->clear[i]) sy_set_add(out, sy_f((int)p->P_CLEAR, 1, w->obj[i], 0, 0));
    }
}

/* 在给定世界与谓词/动作编号下随机盲试；只观察前后事实差分。 */
static void explore(SYBrain *b, W *w, const Preds *p, int act, int steps, unsigned seed, int perturb) {
    unsigned r = seed;
    for (int s = 0; s < steps; ++s) {
        r = (unsigned)sdr_mix(r + 1u);
        int src = (int)(r % 4u), dst = (int)((r >> 8) % 4u);
        SYSet bef, aft;
        facts(w, p, &bef);
        w_move(w, src, dst);
        facts(w, p, &aft);
        uint32_t args[2] = { w->obj[src], w->obj[dst] };
        sy_observe(b, act, 2, args, &bef, &aft);
        if (s % 23 == 22) w_stack(w);
        if (perturb && s % 5 == 4 && w->on[src] < 0 && dst != src) {
            w->on[src] = dst;
            w->clear[src] = 0;
        }
    }
}

static void learn_world(SYBrain *b, const Preds *p, int act, int steps, unsigned seed) {
    W w;
    w_stack(&w);
    explore(b, &w, p, act, steps, seed, 1);
    sy_rebuild_all(b);
}

/* 1. 关系与动作全部重命名：结构迁移后新世界可直接规划 */
static void test_rename_relations(void) {
    Preds pa = { 1, 2 };
    SYBrain *ba = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(ba);
    learn_world(ba, &pa, 0, 600, 0x1234u);
    TRLibrary lib;
    memset(&lib, 0, sizeof lib);
    for (int i = 0; i < ba->nr; ++i) tr_skill_add_rule(&lib, &ba->rules[i]);
    check(lib.nsk >= 1, "旧世界学到关系结构技能");

    Preds pb = { 21, 22 };
    SYBrain *bb = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(bb);
    W w;
    w_stack(&w);
    explore(bb, &w, &pb, 7, 40, 0x99u, 0);
    TRTransfer res[4];
    int nres = 0;
    int installed = tr_transfer(&lib, bb, res, 4, &nres);
    check(installed >= 1, "关系/动作重命名后结构迁移安装了规则");
    check(nres >= 1 && res[0].npred >= 2, "迁移报告谓词角色映射");
    if (nres >= 1) {
        printf("  [info] renamed map: ON=%u CLEAR=%u fire=%d cons=%d/%d\n",
               res[0].map[0], res[0].map[1], res[0].nfire, res[0].ncons, res[0].nobs);
        check(res[0].ncons == res[0].nobs, "迁移规则在新世界观测上零矛盾");
    }
    /* 新世界规划：目标 Clear(2) 从堆叠 1->2->3 出发，Move(1,2) 一步即可清除 on(1,2) 并置 Clear(2) */
    SYSet st;
    w_stack(&w);
    facts(&w, &pb, &st);
    SYGoal goal;
    goal.n = 1;
    goal.f[0] = sy_f((int)pb.P_CLEAR, 1, 2, 0, 0);
    uint32_t objs[4] = { 1, 2, 3, 4 };
    SYPlan plan = sy_plan(bb, &st, &goal, objs, 4, NULL, 0, 4);
    printf("  [info] plan found=%d steps=%d\n", plan.found, plan.nact);
    check(plan.found && plan.nact >= 1, "迁移规则支撑新世界规划");
    free(ba);
    free(bb);
}

/* 2. 仅换对象编号：同一谓词/动作结构、新对象 ID 11..14 */
static void test_rename_objects(void) {
    Preds pa = { 1, 2 };
    SYBrain *ba = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(ba);
    learn_world(ba, &pa, 0, 600, 0x1234u);
    TRLibrary lib;
    memset(&lib, 0, sizeof lib);
    for (int i = 0; i < ba->nr; ++i) tr_skill_add_rule(&lib, &ba->rules[i]);
    SYBrain *bb = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(bb);
    W w;
    memset(&w, 0, sizeof w);
    w.n = 4;
    for (int i = 0; i < 4; ++i) { w.obj[i] = (uint32_t)(11 + i); w.on[i] = -1; w.clear[i] = 1; }
    w.on[0] = 1; w.on[1] = 2; w.clear[1] = 0; w.clear[2] = 0;
    explore(bb, &w, &pa, 0, 40, 0x77u, 0);
    TRTransfer res[4];
    int nres = 0;
    int installed = tr_transfer(&lib, bb, res, 4, &nres);
    check(installed >= 1, "仅换对象编号时迁移成功");
    free(ba);
    free(bb);
}

/* 3. 反转组：动作结构相似但规律反转（成功条件改为 On(src,dst) 为假时），迁移必须被校验拒绝 */
static void test_inverted_rule(void) {
    Preds pa = { 1, 2 };
    SYBrain *ba = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(ba);
    learn_world(ba, &pa, 0, 600, 0x1234u);
    TRLibrary lib;
    memset(&lib, 0, sizeof lib);
    for (int i = 0; i < ba->nr; ++i) tr_skill_add_rule(&lib, &ba->rules[i]);
    Preds pb = { 31, 32 };
    SYBrain *bb = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(bb);
    W w;
    w_stack(&w);
    unsigned r = 0x55u;
    for (int s = 0; s < 60; ++s) {
        r = (unsigned)sdr_mix(r + 1u);
        int src = (int)(r % 4u), dst = (int)((r >> 8) % 4u);
        SYSet bef, aft;
        facts(&w, &pb, &bef);
        int ok = (src != dst && w.clear[src] && w.on[src] != dst);
        if (ok) { w.on[src] = dst; w.clear[src] = 0; }
        facts(&w, &pb, &aft);
        uint32_t args[2] = { w.obj[src], w.obj[dst] };
        sy_observe(bb, 9, 2, args, &bef, &aft);
        if (s % 11 == 10) w_stack(&w);
    }
    TRTransfer res[4];
    int nres = 0;
    int installed = tr_transfer(&lib, bb, res, 4, &nres);
    int consistent = 1;
    for (int i = 0; i < nres; ++i) if (res[i].ncons != res[i].nobs) consistent = 0;
    check(installed == 0 || consistent, "反转世界不会安装与真实观测矛盾的规则");
    free(ba);
    free(bb);
}

/* 4. 效果结构相同、前置结构不同：整规则映射失败，但效果模板迁移 + 前置重学成功 */
static void test_effect_only_transfer(void) {
    Preds pa = { 1, 2 };
    SYBrain *ba = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(ba);
    learn_world(ba, &pa, 0, 600, 0x1234u);
    TRLibrary lib;
    memset(&lib, 0, sizeof lib);
    for (int i = 0; i < ba->nr; ++i) tr_skill_add_rule(&lib, &ba->rules[i]);

    /* 新世界：效果仍是「删 on(src,dst)、加 clear(dst)」，但前置改成只用 on(src,dst)（不再要求 clear(src)），
     * 谓词与动作重命名：On=21, Clear=22, 动作 7。整规则映射会因前置结构不同而校验失败。 */
    Preds pb = { 21, 22 };
    SYBrain *bb = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(bb);
    W w;
    w_stack(&w);
    unsigned r = 0x77u;
    for (int s = 0; s < 60; ++s) {
        r = (unsigned)sdr_mix(r + 1u);
        int src = (int)(r % 4u), dst = (int)((r >> 8) % 4u);
        SYSet bef, aft;
        facts(&w, &pb, &bef);
        int ok = (src != dst && w.on[src] == dst);   /* 只要求 on，不要求 clear */
        if (ok) { w.on[src] = -1; w.clear[dst] = 1; }
        facts(&w, &pb, &aft);
        uint32_t args[2] = { w.obj[src], w.obj[dst] };
        sy_observe(bb, 7, 2, args, &bef, &aft);
        if (s % 13 == 12) w_stack(&w);
    }
    TRTransfer res[4];
    int nres = 0;
    int installed = tr_transfer(&lib, bb, res, 4, &nres);
    printf("  [info] effect-only: installed=%d effect_transfers=%d\n", installed, lib.effect_transfers);
    check(installed >= 1, "前置结构不同时，效果模板迁移仍能安装规则");
    check(lib.effect_transfers >= 1, "走的是效果模板迁移 + 前置重学路径");
    check(nres >= 1 && res[0].ncons == res[0].nobs, "重学的前置在新世界观测上零矛盾");
    free(ba);
    free(bb);
}

/* 5. 跨元数/不同效果结构：不应安装错误规则，也不应崩溃 */
static void test_cross_arity(void) {
    Preds pa = { 1, 2 };
    SYBrain *ba = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(ba);
    learn_world(ba, &pa, 0, 600, 0x1234u);
    TRLibrary lib;
    memset(&lib, 0, sizeof lib);
    for (int i = 0; i < ba->nr; ++i) tr_skill_add_rule(&lib, &ba->rules[i]);

    /* 新世界：谓词改为二元/三元，效果结构不同（只置一个二元关系），动作 9 */
    SYBrain *bb = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(bb);
    unsigned r = 0x31u;
    for (int s = 0; s < 40; ++s) {
        r = (unsigned)sdr_mix(r + 1u);
        SYSet bef, aft;
        sy_set_init(&bef);
        sy_set_add(&bef, sy_f(71, 2, 1, 2, 0));
        sy_set_init(&aft);
        sy_set_add(&aft, sy_f(72, 3, 1, 2, 3));
        uint32_t args[2] = { 1, 2 };
        sy_observe(bb, 9, 2, args, &bef, &aft);
    }
    TRTransfer res[4];
    int nres = 0;
    int installed = tr_transfer(&lib, bb, res, 4, &nres);
    check(installed == 0 || (nres > 0 && res[0].ncons == res[0].nobs), "跨元数/不同效果结构不安装矛盾规则");
    free(ba);
    free(bb);
}

/* 6. 效果结构不完全一致：部分效果匹配（子结构召回）+ 新世界重学，仍能迁移 */
static void test_substructure_transfer(void) {
    Preds pa = { 1, 2 };
    SYBrain *ba = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(ba);
    learn_world(ba, &pa, 0, 600, 0x1234u);
    TRLibrary lib;
    memset(&lib, 0, sizeof lib);
    for (int i = 0; i < ba->nr; ++i) tr_skill_add_rule(&lib, &ba->rules[i]);

    /* 新世界：谓词 61(一元) 与 62(二元)，动作 11。效果是删 61(x) 加 62(x,y)，
     * 与旧技能的「删 on 加 clear」只有元数部分重叠，整规则/效果模板都无法直接映射。
     * 动作是否触发取决于前置：x 上有 61 时才执行（成功触发 30/60）。 */
    SYBrain *bb = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(bb);
    unsigned r = 0x5au;
    for (int s = 0; s < 60; ++s) {
        r = (unsigned)sdr_mix(r + 1u);
        int x = 1 + (int)(r % 4u), y = 1 + (int)((r >> 8) % 4u);
        SYSet bef, aft;
        sy_set_init(&bef);
        int fire = (x % 2 == 1);
        if (fire) sy_set_add(&bef, sy_f(61, 1, (uint32_t)x, 0, 0));
        sy_set_init(&aft);
        aft = bef;
        if (fire) { sy_set_del(&aft, &(SYFact){61, 1, {(uint32_t)x, 0, 0}}); sy_set_add(&aft, sy_f(62, 2, (uint32_t)x, (uint32_t)y, 0)); }
        uint32_t args[2] = { (uint32_t)x, (uint32_t)y };
        sy_observe(bb, 11, 2, args, &bef, &aft);
    }
    TRTransfer res[4];
    int nres = 0;
    int installed = tr_transfer(&lib, bb, res, 4, &nres);
    printf("  [info] substructure: installed=%d substructure=%d\n", installed, lib.substructure_transfers);
    check(installed >= 1, "效果结构不完全一致时，部分效果匹配迁移仍能安装规则");
    check(nres >= 1 && res[0].ncons == res[0].nobs, "子结构迁移安装的规则零矛盾");
    free(ba);
    free(bb);
}

/* 7. 跨谓词元数的效果结构：仅槽位变量角色方向重叠（旧技能 2 元/1 元，新世界 3 元/2 元） */
static void test_cross_arity_shared_slots(void) {
    SYBrain *ba = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(ba);
    Preds pa = { 1, 2 };
    W w;
    w_stack(&w);
    explore(ba, &w, &pa, 0, 600, 0x1234u, 1);
    sy_rebuild_all(ba);
    TRLibrary lib;
    memset(&lib, 0, sizeof lib);
    for (int i = 0; i < ba->nr; ++i) tr_skill_add_rule(&lib, &ba->rules[i]);
    if (lib.nsk == 0) { free(ba); return; }

    /* 新世界：删三元谓词 81(x,y,z)、加二元谓词 82(x,y)，槽位共享方向与旧技能部分重叠 */
    SYBrain *bb = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(bb);
    for (int s = 0; s < 60; ++s) {
        int x = 1 + (s % 4), y = 1 + ((s / 4) % 4), z = 1 + ((s / 16) % 4);
        SYSet bef, aft;
        sy_set_init(&bef);
        int fire = (x % 2 == 1);
        if (fire) sy_set_add(&bef, sy_f(81, 3, (uint32_t)x, (uint32_t)y, (uint32_t)z));
        aft = bef;
        if (fire) {
            sy_set_del(&aft, &(SYFact){81, 3, {(uint32_t)x, (uint32_t)y, (uint32_t)z}});
            sy_set_add(&aft, sy_f(82, 2, (uint32_t)x, (uint32_t)z, 0));
        }
        uint32_t args[3] = { (uint32_t)x, (uint32_t)y, (uint32_t)z };
        sy_observe(bb, 12, 3, args, &bef, &aft);
    }
    TRTransfer res[4];
    int nres = 0;
    int installed = tr_transfer(&lib, bb, res, 4, &nres);
    printf("  [info] cross-arity shared slots: installed=%d substructure=%d\n",
           installed, lib.substructure_transfers);
    check(installed >= 1, "跨谓词元数但槽位共享时仍可迁移");
    check(nres >= 1 && res[0].ncons == res[0].nobs, "跨元数迁移安装的规则零矛盾");
    free(ba);
    free(bb);
}

int main(void) {
    printf("== 阶段 B：关系结构迁移 ==\n");
    test_rename_relations();
    test_rename_objects();
    test_inverted_rule();
    test_effect_only_transfer();
    test_cross_arity();
    test_substructure_transfer();
    test_cross_arity_shared_slots();
    if (fails) { printf("FAIL sdr_transfer (%d)\n", fails); return 1; }
    printf("PASS sdr_transfer\n");
    return 0;
}
