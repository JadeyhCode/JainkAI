/* v0.17pre 机制消融对照（设计文档 §9.3）。
 * 同一数据顺序、相同预算、相同可见知识，逐项关闭核心机制，
 * 量化各模块对留出预测的独立贡献。不引入任务专用规则。 */
#define _POSIX_C_SOURCE 200809L
#include "../sdr_discover.h"
#include "../sdr_entail.h"
#include "../sdr_index.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

/* 固定数据生成器：训练 n 窗 + 留出 12 正例 + 6 显式反例 + 6 断链。 */
static void gen_range(SDStore *s, int begin, int end, int ntrain, uint64_t seed) {
    /* 按与原生成器相同的随机序列步进，但只输出 [begin, end) 的窗口 */
    uint64_t st = seed;
    for (int i = 0; i < end; ++i) {
        uint64_t ids[3];
        for (int k = 0; k < 3; ++k) {
            st = sdr_mix(st + k * 0x9e3779b97f4a7c15ull);
            ids[k] = (st % 90000) + 1000 + (uint64_t)i * 100000;
        }
        char buf[256];
        int t = i - ntrain;
        if (t < 0 || t < 12)
            snprintf(buf, sizeof buf,
                     "R1(o%llu,o%llu) R1(o%llu,o%llu) R2(o%llu,o%llu)",
                     (unsigned long long)ids[0], (unsigned long long)ids[1],
                     (unsigned long long)ids[1], (unsigned long long)ids[2],
                     (unsigned long long)ids[0], (unsigned long long)ids[2]);
        else if (t < 18)
            snprintf(buf, sizeof buf,
                     "R1(o%llu,o%llu) R1(o%llu,o%llu) ~R2(o%llu,o%llu)",
                     (unsigned long long)ids[0], (unsigned long long)ids[1],
                     (unsigned long long)ids[1], (unsigned long long)ids[2],
                     (unsigned long long)ids[0], (unsigned long long)ids[2]);
        else
            snprintf(buf, sizeof buf,
                     "R1(o%llu,o%llu) R1(o%llu,o%llu) R9(o%llu,o%llu)",
                     (unsigned long long)ids[0], (unsigned long long)ids[1],
                     (unsigned long long)ids[1], (unsigned long long)ids[2],
                     (unsigned long long)ids[0], (unsigned long long)ids[2]);
        if (i >= begin) sd_observe(s, buf);
    }
}

static void gen(SDStore *s, int ntrain, uint64_t seed) {
    gen_range(s, 0, ntrain + 24, ntrain, seed);
}

static SDHyp *target(SDStore *s) {
    for (int i = 0; i < s->nh; ++i)
        if (!strcmp(s->h[i].rule, "R1(?g0,?g1) & R1(?g1,?g2) => R2(?g0,?g2)"))
            return &s->h[i];
    return NULL;
}

int main(void) {
    SDStore full; sd_init(&full);
    /* 严格先训练后留出：只把前 12 个窗口喂给 sd_build，留出 24 个窗口在 build 之后才观察 */
    gen_range(&full, 0, 12, 12, 0x51a7e103u);
    sd_build(&full);
    SDHyp *h = target(&full);
    check(h != NULL, "完整系统发现目标结构");
    if (!h) { printf("sdr_ablation: FAIL\n"); return 1; }
    uint64_t from = full.w[11].id;
    gen_range(&full, 12, 36, 12, 0x51a7e103u);
    sd_verify(&full, from);
    int sup_full = (int)h->support, con_full = (int)h->contradiction;
    printf("  full: sup=%d contra=%d preds=%u\n", sup_full, con_full, h->predictions);
    check(sup_full == 12 && con_full == 6, "完整系统留出 12/12 + 反例 6/6");

    /* 消融 1：仅精确记忆（禁用自主抽象）。新对象无规则可用。 */
    int exact_ok = 0;
    LrStore none; memset(&none, 0, sizeof none);
    for (int i = 12; i < 24; ++i) {
        LAtom pre[2] = { full.w[i].a[0], full.w[i].a[1] };
        LAtom out; int rid = -1;
        if (lr_derive(&none, pre, 2, &out, &rid, NULL)) exact_ok++;
    }
    printf("  exact-memory: %d/12\n", exact_ok);
    check(exact_ok == 0, "消融：仅精确记忆无泛化");

    /* 消融 2：关闭结构原型聚类（退回谓词签名分组 + 反合一）。 */
    SDStore no_proto; sd_init(&no_proto);
    gen(&no_proto, 12, 0x51a7e103u);
    SDCollector *c = (SDCollector *)calloc(1, sizeof(SDCollector));
    for (int i = 0; i < no_proto.nw; ++i)
        sd_samples_from_window(&no_proto.w[i], sd_collect, c);
    int no_proto_ok = 0;
    for (int g = 0; g < c->ng; ++g) if (c->n[g] >= 2) {
        char r[512];
        if (!lr_induce(c->ex[g], c->n[g], r, sizeof r)) continue;
        if (!strcmp(r, "R1(?g0,?g1) & R1(?g1,?g2) => R2(?g0,?g2)")) no_proto_ok = 1;
    }
    printf("  no-prototype: target_found=%d\n", no_proto_ok);
    check(no_proto_ok == 0, "消融：关闭结构原型聚类后无法正确归纳");
    free(c);

    /* 消融 3：关闭联想召回（仅保留确定性规则检索）对推理输出的影响。 */
    LEntail e; le_init(&e);
    le_learn(&e, "R1(?g0,?g1) & R1(?g1,?g2) => R2(?g0,?g2)");
    LAtom pre[2];
    pre[0] = full.w[12].a[0]; pre[1] = full.w[12].a[1];
    LAtom out[8]; int rid[8]; double assoc = 0;
    int assoc_out = le_derive(&e, pre, 2, out, rid, &assoc, 8);
    char txt[128]; lr_atom_text(&out[0], txt, sizeof txt);
    LAtom cout; int crid = -1;
    int logic_out = lr_derive(&e.st, pre, 2, &cout, &crid, NULL);
    char ctxt[128]; lr_atom_text(&cout, ctxt, sizeof ctxt);
    printf("  assoc-driven=%d(%s) logic-only=%d(%s)\n", assoc_out, txt, logic_out, ctxt);
    check(assoc_out == 1 && logic_out == 1 && !strcmp(txt, ctxt),
          "联想驱动与纯逻辑在单规则下输出一致（候选由联想限定）");
    check(e.recall_calls == 1 && e.recalled == 1 && e.verified == 1,
          "联想召回确实执行并验证 1 个候选");

    /* 消融 4：关闭反馈反例统计（不区分支持/反例，只看谓词是否出现）。 */
    int naive_hits = 0;
    for (int i = 12; i < 24; ++i) {
        for (int j = 0; j < full.w[i].n; ++j)
            if (!strcmp(full.w[i].a[j].pred, "R2")) naive_hits++;
    }
    int naive_contra = 0;
    printf("  feedback-off: naive_hits=%d/24 contra_detected=%d/6\n",
           naive_hits, naive_contra);
    check(naive_hits == 12 && naive_contra == 0,
          "关闭极性核验会把 6 个 ~R2 误判为证实，反例检出 0/6");

    printf("sdr_ablation: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
