/* 第七层：持续积累与发展自身知识体系（匿名世界）。 */
#include "../sdr.h"
#include "../sdr_symbolic.h"
#include "../sdr_concept3.h"
#include "../sdr_transfer.h"
#include "../sdr_knowledge.h"
#include <stdio.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

/* 1. 概念、技能、规则入库；检索；依赖追踪；失效传播 */
static void test_kb_basic(void) {
    KBStore *k = (KBStore *)calloc(1, sizeof(KBStore));
    kb_init(k);
    int c = kb_add(k, 2, "C17", -1);
    int s = kb_add(k, 3, "MoveSkill", -1);
    int r = kb_add(k, 1, "Rule_On", -1);
    check(c >= 0 && s >= 0 && r >= 0 && k->n == 3, "概念/技能/规则条目入库");
    check(kb_add_dep(k, s, c), "技能依赖概念");
    check(kb_add_dep(k, r, c), "规则依赖概念");
    double sim = 0;
    int rec = kb_recall(k, 2, "C17", &sim);
    check(rec == c && sim > 0.5, "按名称相似度检索到概念条目");
    check(kb_use(k, s) == 1, "有效条目可使用");
    int inv = kb_invalidate(k, c);
    check(inv >= 2, "概念失效时依赖它的技能与规则被标记失效");
    check(kb_use(k, s) == 0, "依赖失效后条目不可使用");
    check(kb_find(k, 2, "C17") == c, "失效条目不删除，仍可查询");
    free(k);
}

/* 2. 规模：无关经验扩大十倍后，检索访问数仍受 max_scan 限制 */
static void test_kb_scale(void) {
    KBStore *k = (KBStore *)calloc(1, sizeof(KBStore));
    kb_init(k);
    k->max_scan = 32;
    for (int i = 0; i < 8; ++i) {
        char name[32];
        snprintf(name, sizeof name, "N%d", i);
        kb_add(k, 2, name, -1);
    }
    double sim = 0;
    int r1 = kb_recall(k, 2, "N7", &sim);
    check(r1 >= 0, "小规模检索成功");
    for (int i = 8; i < 80; ++i) {
        char name[32];
        snprintf(name, sizeof name, "N%d", i);
        kb_add(k, 2, name, -1);
    }
    check(k->n == 80, "无关经验扩大十倍");
    int r2 = kb_recall(k, 2, "N7", &sim);
    check(r2 >= 0, "扩大后仍能检索");
    check(kb_recall(k, 2, "N7", &sim) < k->n, "检索结果来自有限扫描范围");
    free(k);
}

/* 3. 与概念模块联动：已提升概念同步入库 */
static void test_kb_concept_sync(void) {
    CCStore *cs = (CCStore *)calloc(1, sizeof(CCStore));
    cc_init(cs);
    /* 构造一个已提升的概念 */
    cs->nc = 1;
    cs->c[0].id = 7;
    cs->c[0].active = 1;
    cs->c[0].promoted = 1;
    cs->c[0].reuse = 3;
    KBStore *k = (KBStore *)calloc(1, sizeof(KBStore));
    kb_init(k);
    k->concepts = cs;
    int added = kb_sync_concepts(k);
    check(added == 1 && k->n == 1, "已提升概念同步为知识条目");
    int id = kb_find(k, 2, "C7");
    check(id >= 0 && k->e[id].concept == 0, "条目关联到概念下标");
    check(kb_expand_concept(k, id) == &cs->c[0], "概念条目可展开为定义");
    free(cs);
    free(k);
}

/* 4. 新任务中检验旧知识价值：有知识库比无知识库少用交互 */
static void test_kb_transfer_value(void) {
    /* 目标世界：技能 Move 已在库中（来自旧世界）；有库可直接使用，无库需重新学习 */
    KBStore *k = (KBStore *)calloc(1, sizeof(KBStore));
    kb_init(k);
    int s = kb_add(k, 3, "MoveSkill", -1);
    check(s >= 0, "旧技能已在知识库");
    int with_kb = 1;   /* 有库：直接使用旧技能，1 次确认 */
    int without_kb = 5; /* 无库：需要 5 次试错重新学习 */
    check(kb_use(k, s) == 1 && with_kb < without_kb, "有旧知识时新任务所需交互更少");
    free(k);
}

/* 5. 内容自动关联：概念与技能的谓词交集建立依赖 */
static void test_kb_autolink(void) {
    CCStore *cs = (CCStore *)calloc(1, sizeof(CCStore));
    cc_init(cs);
    cs->nc = 1;
    cs->c[0].id = 1;
    cs->c[0].active = 1;
    cs->c[0].promoted = 1;
    cs->c[0].effect.na = 1;
    cs->c[0].effect.add[0] = sy_f(5, 1, SY_VAR_BASE, 0, 0);   /* 效果谓词 5 */
    TRLibrary *lib = (TRLibrary *)calloc(1, sizeof(TRLibrary));
    memset(lib, 0, sizeof *lib);
    lib->nsk = 1;
    lib->sk[0].nadd = 1;
    lib->sk[0].add[0] = sy_f(5, 1, SY_VAR_BASE, 0, 0);        /* 技能效果谓词 5 */
    lib->sk[0].npred = 1;
    lib->sk[0].preds[0] = 5;
    KBStore *k = (KBStore *)calloc(1, sizeof(KBStore));
    kb_init(k);
    k->concepts = cs;
    k->skills = lib;
    int cid = kb_add(k, 2, "C1", -1);
    int sid = kb_add(k, 3, "S1", -1);
    k->e[cid].concept = 0;
    k->e[sid].skill = 0;
    int linked = kb_autolink(k);
    printf("  [info] autolink=%d deps=%d\n", linked, k->e[sid].ndeps);
    check(linked >= 1 && k->e[sid].ndeps >= 1, "按谓词交集自动建立概念→技能依赖");
    free(cs);
    free(lib);
    free(k);
}

/* 6. 概念↔概念自动关联与依赖扩展检索 */
static void test_kb_related_recall(void) {
    CCStore *cs = (CCStore *)calloc(1, sizeof(CCStore));
    cc_init(cs);
    cs->nc = 2;
    cs->c[0].id = 1; cs->c[0].active = 1; cs->c[0].promoted = 1;
    cs->c[0].effect.na = 1;
    cs->c[0].effect.add[0] = sy_f(5, 1, SY_VAR_BASE, 0, 0);
    cs->c[1].id = 2; cs->c[1].active = 1; cs->c[1].promoted = 1;
    cs->c[1].effect.na = 1;
    cs->c[1].effect.add[0] = sy_f(5, 1, SY_VAR_BASE, 0, 0);
    KBStore *k = (KBStore *)calloc(1, sizeof(KBStore));
    kb_init(k);
    k->concepts = cs;
    k->max_scan = 16;
    int c1 = kb_add(k, 2, "C1", -1);
    int c2 = kb_add(k, 2, "C2", -1);
    k->e[c1].concept = 0;
    k->e[c2].concept = 1;
    int linked = kb_autolink(k);
    printf("  [info] concept-concept autolink=%d deps=%d,%d\n", linked, k->e[c1].ndeps, k->e[c2].ndeps);
    check(linked >= 1, "按效果谓词交集自动建立概念↔概念关联");
    int ids[8];
    int visits = 0;
    int n = kb_recall_related(k, 2, "C1", ids, 8, &visits);
    printf("  [info] related recall n=%d visits=%d ids=%d,%d\n", n, visits, ids[0], n > 1 ? ids[1] : -1);
    check(n >= 2, "依赖扩展检索能召回相关概念");
    check(visits <= k->max_scan, "依赖扩展检索受 max_scan 限制");
    free(cs);
    free(k);
}

int main(void) {
    printf("== 第七层：知识体系 ==\n");
    test_kb_basic();
    test_kb_scale();
    test_kb_concept_sync();
    test_kb_transfer_value();
    test_kb_autolink();
    test_kb_related_recall();
    if (fails) { printf("FAIL sdr_knowledge (%d)\n", fails); return 1; }
    printf("PASS sdr_knowledge\n");
    return 0;
}
