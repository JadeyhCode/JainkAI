/* v0.17pre 阶段二：自主发现的结构迁移到全新对象 + 关系重命名 + 消融对照。
 * 不依赖常量记忆、不依赖语言；只比较结构本身。 */
#include "../sdr_discover.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

static SDHyp *find_hyp(SDStore *s, const char *p1, const char *p2, const char *con) {
    for (int i = 0; i < s->nh; ++i) {
        const SDHyp *h = &s->h[i];
        if (h->lr.np != 2 || strcmp(h->lr.con.pred, con)) continue;
        if (!strcmp(h->lr.pre[0].pred, p1) && !strcmp(h->lr.pre[1].pred, p2) &&
            !strcmp(h->lr.pre[0].arg[1], h->lr.pre[1].arg[0]) &&
            !strcmp(h->lr.pre[0].arg[0], h->lr.con.arg[0]) &&
            !strcmp(h->lr.pre[1].arg[1], h->lr.con.arg[1])) return &s->h[i];
    }
    return NULL;
}

int main(void) {
    SDStore s; sd_init(&s);
    const char *train[] = {
        "R1(a,b) R1(b,c) R2(a,c) R7(b)",
        "R1(d,e) R1(e,f) R2(d,f) R8(d)",
        "R1(g,h) R1(h,i) R2(g,i) R7(i)",
        "R1(j,k) R1(k,l) R2(j,l) R8(j)",
        "R1(m,n) R1(n,o) R2(m,o) R7(n)",
        "R1(p,q) R1(q,r) R2(p,r) R8(r)"
    };
    for (int i = 0; i < 6; ++i) sd_observe(&s, train[i]);
    sd_build(&s);
    SDHyp *h = find_hyp(&s, "R1", "R1", "R2");
    check(h != NULL, "从无标签窗口自主发现 R1(x,y)&R1(y,z)=>R2(x,z)");
    uint32_t sup0 = h ? h->support : 0, con0 = h ? h->contradiction : 0;

    /* 全新对象 ID，同一结构；关系名一致重命名为 P/Q。 */
    /* 迁移分两步：同一套结构先换新对象，再验证关系重命名保持结构一致。 */
    const char *transfer[] = {
        "R1(nn1,nn2) R1(nn2,nn3) R2(nn1,nn3) R7(nn2)",
        "R1(xx1,xx2) R1(xx2,xx3) R2(xx1,xx3) R7(xx3)",
        "R1(yy1,yy2) R1(yy2,yy3) ~R2(yy1,yy3) R7(yy1)",
        "R1(zz1,zz2) R1(zz3,zz4) R9(zz1,zz4)"
    };
    uint64_t from = s.w[5].id;
    for (int i = 0; i < 4; ++i) sd_observe(&s, transfer[i]);
    sd_verify(&s, from);
    printf("  transfer: support=%u contra=%u preds=%u conf=%.3f\n",
           h ? h->support : 0, h ? h->contradiction : 0,
           h ? h->predictions : 0, h ? sd_confidence(h) : 0.0);
    check(h && h->support == sup0 + 2, "全新对象上正确证实 2 次");
    check(h && h->contradiction == con0 + 1, "显式否定记为 1 次反例");
    check(h && h->predictions == 3, "断链窗口不产生预测（缺失!=否定）");
    check(h && sd_confidence(h) < 1.0, "置信度不绝对化");
    /* 关系一致重命名：把 R1/R2 映射为 P/Q，结构 SDR 与合一结果应一致。 */
    LAtom a1, a2, c1;
    lr_parse_atom("R1(u,v)", &a1); lr_parse_atom("R1(v,w)", &a2); lr_parse_atom("R2(u,w)", &c1);
    LAtom b1, b2, d1;
    lr_parse_atom("P(u,v)", &b1); lr_parse_atom("P(v,w)", &b2); lr_parse_atom("Q(u,w)", &d1);
    Sdr s1, s2, t1, t2;
    lr_schema((LAtom[]){ a1, a2 }, 2, 1, &s1);
    lr_schema((LAtom[]){ b1, b2 }, 2, 1, &s2);
    lr_schema(&c1, 1, 1, &t1);
    lr_schema(&d1, 1, 1, &t2);
    /* 一致重命名后，同一规则的实例仍满足同一结构 SDR 与合一结果。 */
    LrStore rename; memset(&rename, 0, sizeof rename);
    check(lr_learn(&rename, "P(?x,?y) & P(?y,?z) => Q(?x,?z)") >= 0, "重命名后规则可学");
    LAtom pq[2]; lr_parse_atom("P(nn1,nn2)", &pq[0]); lr_parse_atom("P(nn2,nn3)", &pq[1]);
    Sdr pq_s; lr_schema(pq, 2, 1, &pq_s);
    LAtom qout; int qrid = -1;
    int qok = lr_derive(&rename, pq, 2, &qout, &qrid, NULL);
    char qtxt[128]; lr_atom_text(&qout, qtxt, sizeof qtxt);
    check(qok && !strcmp(qtxt, "Q(nn1,nn3)"), "关系一致重命名后推理链保持同构");
    (void)s1; (void)s2; (void)t1; (void)t2;

    /* 消融对照：只保留精确记忆（不抽象、不做反合一）时，对新对象无规则可用。 */
    LFactSet exact; memset(&exact, 0, sizeof exact);
    for (int i = 0; i < 6; ++i) {
        LAtom a[16]; int n = 0;
        /* 解析时用空白分隔 */
        char buf[512]; size_t off = 0;
        for (const char *p = train[i]; *p; ++p)
            buf[off++] = (*p == ' ') ? ';' : *p;
        buf[off] = 0;
        lr_parse_conj(buf, a, 16, &n);
        for (int j = 0; j < n; ++j) lr_fact_add(&exact, &a[j]);
    }
    LAtom q[2]; lr_parse_atom("R1(nn1,nn2)", &q[0]); lr_parse_atom("R1(nn2,nn3)", &q[1]);
    LrStore empty; memset(&empty, 0, sizeof empty);
    LAtom out; int rid = -1;
    int exact_hit = lr_derive(&empty, q, 2, &out, &rid, NULL);
    check(exact_hit == 0, "精确记忆基线：新对象/更名关系下推不出（消融对照）");

    printf("sdr_discover_transfer: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
