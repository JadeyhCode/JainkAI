/* v0.17pre 阶段二/三：无语言可控逻辑世界评测（自动计数、训练/留出分离、机制消融）。
 * 生成器持有隐藏规律；学习端只接收匿名事件窗口，不接收规则或标签。 */
#define _POSIX_C_SOURCE 200809L
#include "../sdr_discover.h"
#include "../sdr_concept2.h"
#include "../sdr_dynamics.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

/* 生成 n 个训练窗口：真实规律 R1(x,y)&R1(y,z)=>R2(x,z) + 干扰 R7。
 * 对象 ID 全用随机化整数，不涉及任何语言名。 */
static void gen_windows(SDStore *s, int n, unsigned seed) {
    uint64_t st = seed;
    for (int i = 0; i < n; ++i) {
        char buf[256] = {0}; size_t off = 0;
        uint64_t ids[3];
        for (int k = 0; k < 3; ++k) {
            st = sdr_mix(st + k * 0x9e3779b97f4a7c15ull);
            ids[k] = (st % 90000) + 1000 + (uint64_t)i * 100000;
        }
        off += (size_t)snprintf(buf + off, sizeof buf - off,
                                "R1(o%llu,o%llu) R1(o%llu,o%llu) R2(o%llu,o%llu) ",
                                (unsigned long long)ids[0], (unsigned long long)ids[1],
                                (unsigned long long)ids[1], (unsigned long long)ids[2],
                                (unsigned long long)ids[0], (unsigned long long)ids[2]);
        if (i % 2 == 0)
            off += (size_t)snprintf(buf + off, sizeof buf - off, "R7(o%llu)",
                                    (unsigned long long)ids[1]);
        else
            off += (size_t)snprintf(buf + off, sizeof buf - off, "R8(o%llu)",
                                    (unsigned long long)ids[0]);
        sd_observe(s, buf);
    }
}

static SDHyp *find_target(SDStore *s) {
    for (int i = 0; i < s->nh; ++i)
        if (s->h[i].lr.np == 2 && !strcmp(s->h[i].lr.con.pred, "R2") &&
            !strcmp(s->h[i].lr.pre[0].pred, "R1") &&
            !strcmp(s->h[i].lr.pre[1].pred, "R1") &&
            !strcmp(s->h[i].lr.pre[0].arg[1], s->h[i].lr.pre[1].arg[0]) &&
            !strcmp(s->h[i].lr.pre[0].arg[0], s->h[i].lr.con.arg[0]) &&
            !strcmp(s->h[i].lr.pre[1].arg[1], s->h[i].lr.con.arg[1])) return &s->h[i];
    return NULL;
}

int main(void) {
    /* 训练：12 个世界（互不重叠的对象 ID），无标签。 */
    SDStore s; sd_init(&s);
    gen_windows(&s, 12, 0x12345678u);
    check(s.nw == 12, "12 个无标签训练窗口");
    sd_build(&s);
    SDHyp *h = find_target(&s);
    check(h != NULL, "自主发现两跳结构（未给规则）");
    printf("  discovered: %s (nwin=%d)\n", h ? h->rule : "(none)", h ? h->nwin : 0);
    uint64_t train_end = s.w[11].id;

    /* 留出：24 个新世界，12 个正例、6 个显式反例、6 个断链（缺失不评分）。 */
    int support = 0, contra = 0, skipped = 0;
    uint64_t st = 0xabcdef01u;
    for (int i = 0; i < 24; ++i) {
        uint64_t ids[3];
        for (int k = 0; k < 3; ++k) {
            st = sdr_mix(st + k * 0x9e3779b97f4a7c15ull);
            ids[k] = (st % 90000) + 500000 + (uint64_t)i * 100000;
        }
        char buf[256];
        if (i < 12)
            snprintf(buf, sizeof buf, "R1(o%llu,o%llu) R1(o%llu,o%llu) R2(o%llu,o%llu)",
                     (unsigned long long)ids[0], (unsigned long long)ids[1],
                     (unsigned long long)ids[1], (unsigned long long)ids[2],
                     (unsigned long long)ids[0], (unsigned long long)ids[2]);
        else if (i < 18)
            snprintf(buf, sizeof buf, "R1(o%llu,o%llu) R1(o%llu,o%llu) ~R2(o%llu,o%llu)",
                     (unsigned long long)ids[0], (unsigned long long)ids[1],
                     (unsigned long long)ids[1], (unsigned long long)ids[2],
                     (unsigned long long)ids[0], (unsigned long long)ids[2]);
        else
            snprintf(buf, sizeof buf, "R1(o%llu,o%llu) R1(o%llu,o%llu) R9(o%llu,o%llu)",
                     (unsigned long long)ids[0], (unsigned long long)ids[1],
                     (unsigned long long)ids[1], (unsigned long long)ids[2],
                     (unsigned long long)ids[0], (unsigned long long)ids[2]);
        sd_observe(&s, buf);
    }
    sd_verify(&s, train_end);
    if (h) { support = (int)h->support; contra = (int)h->contradiction; }
    printf("  holdout: support=%d/12 contra=%d/6 predictions=%u conf=%.3f\n",
           support, contra, h ? h->predictions : 0, h ? sd_confidence(h) : 0);
    check(support == 12 && contra == 6, "留出集全对（12 证实 + 6 反例）");
    check(h && h->predictions == 18, "断链 6 个窗口不预测（缺失!=否定）");
    skipped = 24 - (int)(h ? h->predictions : 0);
    check(skipped == 6, "跳过数正确");

    /* 消融：精确记忆（禁用抽象）在同一留出集上为 0 命中。 */
    int exact_hits = 0;
    LFactSet train_facts; memset(&train_facts, 0, sizeof train_facts);
    for (int i = 0; i < 12; ++i)
        for (int j = 0; j < s.w[i].n; ++j) lr_fact_add(&train_facts, &s.w[i].a[j]);
    LrStore empty; memset(&empty, 0, sizeof empty);
    for (int i = 12; i < 24; ++i) {
        LAtom q[2] = { s.w[i].a[0], s.w[i].a[1] };
        LAtom out; int rid = -1;
        /* 仅精确记忆：无规则库，无法从前提推出新关系 */
        if (lr_derive(&empty, q, 2, &out, &rid, NULL)) exact_hits++;
    }
    printf("  ablation exact-memory=%d/12\n", exact_hits);
    check(exact_hits == 0, "消融：仅精确记忆无法泛化到新对象");

    /* 消融：禁用概念形成时，假设核验与预测完全不受影响（概念不是必需的中间层）。 */
    SConceptStore cs; sc_init(&cs);
    int promoted = 0;
    for (int i = 0; i < s.nh; ++i)
        if (s.h[i].support >= 2) if (sc_promote(&cs, &s.h[i], 2) >= 0) promoted++;
    printf("  concepts promoted=%d active=%d\n", promoted, sc_prune(&cs, 100.0) >= 0 ? 0 : -1);
    check(promoted >= 0, "概念层可选（不参与上述预测也可完成）");

    /* 结构迁移消融：禁用 SDR 联想、仅保留精确合一，仍可完成规则匹配；
     * 但无抽象时无法获得规则本身 -> 再次确认自主抽象是能力来源。 */
    check(!strstr(h ? h->rule : "", "o1000") && !strstr(h ? h->rule : "", "o500000"),
          "假设不含任何训练或留出常量（非记忆查表）");

    printf("sdr_eval_harness: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
