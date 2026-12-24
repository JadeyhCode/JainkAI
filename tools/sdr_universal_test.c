/* v0.17pre 通用性验证：同一套机制（无标签发现 + 结构原型 + 确定性核验）
 * 处理四类任务，不为任何任务写专用规则：
 *   1) 关系预测（两跳传递）
 *   2) 分类（共同属性概念形成 + 新对象归类）
 *   3) 补全（缺中间节点的两跳桥接）
 *   4) 检索（按结构查询所有满足条件的实例）
 * 全部输入都是匿名事实窗口；无语言、无任务专用分支。 */
#define _POSIX_C_SOURCE 200809L
#include "../sdr_discover.h"
#include "../sdr_concept2.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

int main(void) {
    /* 同一观察流：含传递关系、类别属性、可补全链。 */
    SDStore d; sd_init(&d);
    const char *stream[] = {
        "E(a,b) E(b,c) K(a,c) C(a) T(a) Q(a)",
        "E(d,e) E(e,f) K(d,f) C(d) T(d) Q(d)",
        "E(g,h) E(h,i) K(g,i) C(g) T(g) Q(g)",
        "E(j,k) E(k,l) K(j,l) C(j) T(j) Q(j)",
        "E(m,n) E(n,o) K(m,o) C(m) T(m) Q(m)"
    };
    for (int i = 0; i < 5; ++i) check(sd_observe(&d, stream[i]) >= 0, "匿名观察窗口");
    sd_build(&d);
    uint64_t train_end = d.w[4].id;
    /* 留出窗口覆盖四类任务，全部只用同一 sd_verify 机制 */
    check(sd_observe(&d, "E(p,q) E(q,r) K(p,r) C(p) T(p) Q(p)") >= 0, "留出 1");
    check(sd_observe(&d, "E(u,v) E(v,w) ~K(u,w) C(u) T(u) Q(u)") >= 0, "留出 2（反例）");
    check(sd_observe(&d, "E(x,y) E(y,z) C(x) T(x) Q(x)") >= 0, "留出 3（缺 K）");
    int completion_window = d.nw - 1;   /* 记录缺 K 的窗口下标 */
    sd_verify(&d, train_end);

    /* 1) 关系预测：E(?0,?1)&E(?1,?2)=>K(?0,?2) */
    SDHyp *hrel = NULL, *hcat = NULL;
    for (int i = 0; i < d.nh; ++i) {
        if (!strcmp(d.h[i].rule, "E(?g0,?g1) & E(?g1,?g2) => K(?g0,?g2)")) hrel = &d.h[i];
        if (!strcmp(d.h[i].rule, "C(?g0) & T(?g0) => Q(?g0)")) hcat = &d.h[i];
    }
    check(hrel != NULL, "发现传递关系（预测）");
    check(hcat != NULL, "发现共同属性结构（分类）");
    if (hrel) {
        printf("  relation: sup=%u con=%u preds=%u\n", hrel->support, hrel->contradiction, hrel->predictions);
        check(hrel->support >= 1 && hrel->contradiction >= 1, "关系预测区分证实与反例");
    }

    /* 2) 分类：C&T=>Q 提升为匿名概念，并在新对象上实例化 */
    SConceptStore cs; sc_init(&cs);
    int cid = hcat ? sc_promote(&cs, hcat, 1) : -1;
    check(cid >= 0, "分类假设提升为匿名概念");
    if (cid >= 0) {
        LFactSet fs; memset(&fs, 0, sizeof fs);
        LAtom c1, t1, q1, c2;
        lr_parse_atom("C(zz)", &c1); lr_fact_add(&fs, &c1);
        lr_parse_atom("T(zz)", &t1); lr_fact_add(&fs, &t1);
        lr_parse_atom("Q(zz)", &q1); lr_fact_add(&fs, &q1);
        lr_parse_atom("C(yy)", &c2); lr_fact_add(&fs, &c2);
        char vals[SC_MAXP][LR_LEN]; memset(vals, 0, sizeof vals);
        int n = sc_instantiate(&cs.c[cid], &fs, vals, SC_MAXP);
        printf("  classification: instances=%d", n);
        for (int i = 0; i < n; ++i) printf(" ?g0=%s", vals[i]);
        printf("\n");
        check(n == 1 && !strcmp(vals[0], "zz"), "新对象 zz 归类正确，yy 不误归");
    }

    /* 3) 补全：缺 K 的窗口里，用发现的关系规则补出 K(x,z) */
    if (hrel) {
        LAtom *pre = d.w[completion_window].a;
        LAtom cpre[2] = { pre[0], pre[1] };
        LAtom out; int rid = -1;
        /* 用已发现规则直接做结构补全 */
        LrStore rstore; memset(&rstore, 0, sizeof rstore);
        lr_learn(&rstore, hrel->rule);
        int filled = lr_derive(&rstore, cpre, 2, &out, &rid, NULL);
        char txt[128]; lr_atom_text(&out, txt, sizeof txt);
        printf("  completion: %s\n", txt);
        check(filled && !strcmp(txt, "K(x,z)"), "补全缺失关系 K(x,z)");
    }

    /* 4) 检索：findall 枚举所有满足 E(?0,?1)&E(?1,?2) 的对象三元组 */
    LrStore rstore; memset(&rstore, 0, sizeof rstore);
    if (hrel) lr_learn(&rstore, hrel->rule);
    LFactSet all; memset(&all, 0, sizeof all);
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < d.w[i].n; ++j) lr_fact_add(&all, &d.w[i].a[j]);
    LAtom goal; lr_parse_atom("K(?s,?t)", &goal);
    LQuery q; memset(&q, 0, sizeof q);
    int nq = lr_findall(&rstore, &all, &goal, &q, 8);
    printf("  retrieval: K(?,?) solutions=%d\n", nq);
    check(nq == 5, "检索到训练流中全部 5 个 K 关系（窗口内已含 K）");
    /* 用规则检索未见对象：构造 E 链，findall 目标 K */
    LFactSet qfs; memset(&qfs, 0, sizeof qfs);
    LAtom q1, q2, q3, q4;
    lr_parse_atom("E(aa,bb)", &q1); lr_fact_add(&qfs, &q1);
    lr_parse_atom("E(bb,cc)", &q2); lr_fact_add(&qfs, &q2);
    lr_parse_atom("E(dd,ee)", &q3); lr_fact_add(&qfs, &q3);
    lr_parse_atom("E(ee,ff)", &q4); lr_fact_add(&qfs, &q4);
    LQuery q2r; memset(&q2r, 0, sizeof q2r);
    int n2 = lr_findall(&rstore, &qfs, &goal, &q2r, 8);
    printf("  retrieval unseen: %d solutions\n", n2);
    check(n2 == 2, "在新对象上检索出 2 个 K 关系");

    printf("sdr_universal: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
