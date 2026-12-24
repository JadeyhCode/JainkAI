/* v0.17pre 阶段二：匿名逻辑概念（从自主假设提升、实例化、复用、效用、分裂）。 */
#include "../sdr_concept2.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

int main(void) {
    SDStore d; sd_init(&d);
    const char *win[] = {
        "R1(a) R2(a) R3(a) R7(b)",
        "R1(b) R2(b) R3(b) R7(c)",
        "R1(c) R2(c) R3(c) R7(d)",
        "R1(d) R2(d) R3(d) R7(e)"
    };
    for (int i = 0; i < 4; ++i) check(sd_observe(&d, win[i]) >= 0, "无标签窗口");
    sd_build(&d);
    /* 在独立窗口上核验假设，再提升有实证的概念 */
    uint64_t train_end = d.w[3].id;
    check(sd_observe(&d, "R1(zz) R2(zz) R3(zz) R7(ww)") >= 0, "独立核验窗口");
    sd_verify(&d, train_end);
    SDHyp *h = NULL;
    for (int i = 0; i < d.nh; ++i)
        if (d.h[i].lr.np == 2 && !strcmp(d.h[i].lr.con.pred, "R3") &&
            d.h[i].support >= 1) { h = &d.h[i]; break; }
    check(h != NULL, "自主发现并证实共同属性假设");
    if (!h) { printf("sdr_concept2: FAIL\n"); return 1; }
    printf("  hyp: %s support=%u\n", h->rule, h->support);

    SConceptStore cs; sc_init(&cs);
    int cid = sc_promote(&cs, h, 1);
    check(cid >= 0, "提升为匿名概念");
    if (cid < 0) { printf("sdr_concept2: FAIL\n"); return 1; }
    check(!strcmp(cs.c[cid].name, "C0"), "概念匿名 ID 稳定");
    check(cs.c[cid].np == 3 && cs.c[cid].free_vars == 1, "概念定义为 3 个共享单变量关系");
    check(cs.c[cid].active == 1, "概念启用");

    /* 支持不足时不提升。 */
    check(sc_promote(&cs, h, 1000) < 0, "支持不足不创建概念");

    /* 在新对象上实例化概念（不是对象别名）。 */
    LFactSet fs; memset(&fs, 0, sizeof fs);
    LAtom f1, f2, f3, f4;
    lr_parse_atom("R1(zz)", &f1); lr_fact_add(&fs, &f1);
    lr_parse_atom("R2(zz)", &f2); lr_fact_add(&fs, &f2);
    lr_parse_atom("R3(zz)", &f3); lr_fact_add(&fs, &f3);
    lr_parse_atom("R1(yy)", &f4); lr_fact_add(&fs, &f4);
    char vals[SC_MAXP][LR_LEN]; memset(vals, 0, sizeof vals);
    int n = sc_instantiate(&cs.c[cid], &fs, vals, SC_MAXP);
    printf("  instances=%d", n);
    for (int i = 0; i < n; ++i) printf(" ?g0=%s", vals[i]);
    printf("\n");
    check(n == 1 && !strcmp(vals[0], "zz"), "新对象上实例化正确（共享变量一致）");

    sc_reuse(&cs, cid);
    check(cs.c[cid].reuse == 2, "复用计数增加");
    printf("  utility=%.3f\n", sc_utility(&cs.c[cid]));
    check(sc_utility(&cs.c[cid]) > 0, "概念效用为正");

    /* 低收益概念停用，定义保留。 */
    int pruned = sc_prune(&cs, 100.0);
    check(pruned == 1 && cs.c[cid].active == 0 && cs.c[cid].np == 3,
          "低收益停用但定义保留");

    /* 分裂：反例集中时用额外条件拆分。 */
    sc_reuse(&cs, cid);
    SDHyp neg; memset(&neg, 0, sizeof neg);
    neg.support = 3; neg.contradiction = 0;
    int sid = sc_split(&cs, cid, "R9", &neg, 2);
    check(sid > 0 && cs.c[sid].np == cs.c[cid].np + 1, "反例支持时分裂出新概念");
    check(cs.c[cid].active == 0, "旧概念停用");
    printf("sdr_concept2: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
