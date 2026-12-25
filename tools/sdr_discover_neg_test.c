/* v0.17pre 阶段二：反例修正与概念漂移（旧规律在反例后降置信，新条件假设被比较）。 */
#include "../sdr_discover.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

static SDHyp *find_by_con(SDStore *s, const char *con) {
    for (int i = 0; i < s->nh; ++i)
        if (!strcmp(s->h[i].lr.con.pred, con)) return &s->h[i];
    return NULL;
}

int main(void) {
    SDStore s; sd_init(&s);
    /* 阶段 1：稳定规律 R1(x,y)&R1(y,z) => R2(x,z)，无反例。 */
    const char *stable[] = {
        "R1(a,b) R1(b,c) R2(a,c) R8(a)",
        "R1(d,e) R1(e,f) R2(d,f) R8(d)",
        "R1(g,h) R1(h,i) R2(g,i) R8(g)",
        "R1(j,k) R1(k,l) R2(j,l) R8(j)"
    };
    for (int i = 0; i < 4; ++i) sd_observe(&s, stable[i]);
    sd_build(&s);
    SDHyp *h = find_by_con(&s, "R2");
    check(h != NULL, "发现初始规律");
    uint64_t t1 = s.w[3].id;
    sd_observe(&s, "R1(m,n) R1(n,o) R2(m,o) R8(m)");
    sd_verify(&s, t1);
    double c_before = h ? sd_confidence(h) : 0;
    printf("  before drift: sup=%u con=%u conf=%.3f\n",
           h ? h->support : 0, h ? h->contradiction : 0, c_before);
    check(h && h->support == 1 && h->contradiction == 0, "新窗口证实");

    /* 阶段 2：漂移 —— 出现反例，且 R8 只在反例窗口出现（区分条件）。 */
    uint64_t t2 = s.w[4].id;
    sd_observe(&s, "R1(p,q) R1(q,r) ~R2(p,r) R8(p)");
    sd_observe(&s, "R1(u,v) R1(v,w) ~R2(u,w) R8(u)");
    sd_verify(&s, t2);
    double c_after = h ? sd_confidence(h) : 0;
    printf("  after drift:  sup=%u con=%u conf=%.3f\n",
           h ? h->support : 0, h ? h->contradiction : 0, c_after);
    check(h && h->contradiction == 2, "反例被累计");
    check(c_after < c_before, "置信度随反例下降（不绝对化）");
    check(c_after > 0.0 && c_after < 1.0, "置信度保持未定，不彻底删除旧知识");

    /* 阶段 3：恢复 —— 新环境下无 R8 时规律仍成立（适用范围可区分）。 */
    uint64_t t3 = s.w[6].id;
    sd_observe(&s, "R1(aa,bb) R1(bb,cc) R2(aa,cc)");
    sd_observe(&s, "R1(dd,ee) R1(ee,ff) R2(dd,ff)");
    sd_verify(&s, t3);
    printf("  after recovery: sup=%u con=%u conf=%.3f\n",
           h ? h->support : 0, h ? h->contradiction : 0, h ? sd_confidence(h) : 0);
    check(h && h->support == 3 && h->contradiction == 2, "新窗口独立证实，保留旧经验");

    printf("sdr_discover_neg: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
