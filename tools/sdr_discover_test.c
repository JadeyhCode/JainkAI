/* v0.17pre 阶段二：从无标签观察窗口自主发现关系，并在独立窗口核验。
 * 学习端只看到匿名事实窗口；不提供规则、不标注前提和结论。 */
#include "../sdr_discover.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

static SDHyp *find_rule(SDStore *s, const char *want) {
    for (int i = 0; i < s->nh; ++i) if (!strcmp(s->h[i].rule, want)) return &s->h[i];
    return NULL;
}

int main(void) {
    SDStore s; sd_init(&s);
    /* 训练窗口：真实规律 R1(x,y) & R1(y,z) => R2(x,z)，另有干扰关系 R7/R8。
     * 只用常量事实，顺序打乱，不给任何规则或标签。 */
    const char *train[] = {
        "R1(a,b) R1(b,c) R2(a,c) R7(b)",
        "R1(d,e) R1(e,f) R2(d,f) R8(d)",
        "R1(g,h) R1(h,i) R2(g,i) R7(i)",
        "R1(j,k) R1(k,l) R2(j,l) R8(j)",
        "R1(m,n) R1(n,o) R2(m,o) R7(n)"
    };
    for (int i = 0; i < 5; ++i) {
        int id = sd_observe(&s, train[i]);
        check(id >= 0, "观察窗口被接受");
    }
    int created = sd_build(&s);
    printf("  hypotheses=%d created=%d windows=%d\n", s.nh, created, s.windows_scanned);
    check(created > 0, "从无标签窗口生成候选假设");
    SDHyp *h = find_rule(&s, "R1(?g0,?g1) & R1(?g1,?g2) => R2(?g0,?g2)");
    check(h != NULL, "自主发现目标结构（反合一得到共享变量）");
    if (h) {
        printf("  found: %s nwin=%d\n", h->rule, h->nwin);
        check(h->nwin >= 2, "假设由多个独立窗口支持");
    }

    /* 后续独立窗口：先预测再核验，不把预测写成观察。 */
    const char *test[] = {
        "R1(p,q) R1(q,r) R2(p,r) R7(q)",
        "R1(u,v) R1(v,w) ~R2(u,w) R8(u)",
        "R1(x,y) R1(z,k) R9(x,k)"
    };
    uint64_t train_end = s.w[4].id;
    for (int i = 0; i < 3; ++i) check(sd_observe(&s, test[i]) >= 0, "测试窗口被接受");
    int changed = sd_verify(&s, train_end);
    printf("  verified=%d support=%u contra=%u preds=%u conf=%.3f\n",
           changed, h ? h->support : 0, h ? h->contradiction : 0,
           h ? h->predictions : 0, h ? sd_confidence(h) : 0.0);
    check(h && h->support >= 1, "独立窗口证实");
    check(h && h->contradiction >= 1, "显式否定被记为反例");
    check(h && h->predictions == 2, "无结论的窗口不产生预测计分（缺失!=否定）");
    check(h && sd_confidence(h) > 0.4 && sd_confidence(h) < 0.7, "置信度反映正反证据");
    check(s.w[5].n == 4 && s.w[6].n == 4, "预测未写回观察窗口");

    /* 假设库不含具体常量：迁移到新对象不靠记忆。 */
    if (h) {
        check(!strstr(h->rule, "R1(a,") && !strstr(h->rule, "R1(p,"), "假设不含训练常量");
    }

    printf("sdr_discover: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
