/* v0.17pre：逻辑核心最小验证（语言不是核心，语言是逻辑推理后的输出层）。
 * 验证：逻辑结构 SDR、变量规范化（alpha 等价）、联想检索 + 合一、
 * 两前提推理、未见常量实例、无匹配时不猜测、在线更新。 */
#include "../sdr_logic.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

static void mk(const char *t, LAtom *out, int *n) { *n = 0; lr_parse_conj(t, out, 8, n); }

int main(void) {
    /* 1. 结构编码：共享对象/谓词更相似，角色不同可区分。 */
    LAtom a[8], b[8], c[8]; int na = 0, nb = 0, nc = 0;
    mk("parent(a,b)", a, &na); mk("parent(a,c)", b, &nb); mk("parent(c,d)", c, &nc);
    Sdr sa, sb, sc;
    lr_schema(a, na, 0, &sa);
    lr_schema(b, nb, 0, &sb);
    lr_schema(c, nc, 0, &sc);
    printf("  sim parent(a,b)~parent(a,c)=%.3f  ~parent(c,d)=%.3f\n",
           sdr_sim(&sa, &sb), sdr_sim(&sa, &sc));
    check(sdr_sim(&sa, &sb) > sdr_sim(&sa, &sc), "共享对象的结构更相似");
    check(sdr_count(&sa) == SDR_ACTIVE, "逻辑结构编码固定激活数");

    /* 2. alpha 等价：不同变量名、不同常量，纯结构编码相同。 */
    LAtom p1[8], p2[8]; int n1 = 0, n2 = 0;
    mk("parent(?x,?y) & parent(?y,?z)", p1, &n1);
    mk("parent(?u,?v) & parent(?v,?w)", p2, &n2);
    Sdr sp1, sp2;
    lr_schema(p1, n1, 1, &sp1);
    lr_schema(p2, n2, 1, &sp2);
    check(sdr_sim(&sp1, &sp2) == 1.0, "alpha 等价结构编码一致（变量名无关）");
    LAtom q1[8], q2[8]; int m1 = 0, m2 = 0;
    mk("parent(?x,?y) & parent(?y,?z)", q1, &m1);
    mk("parent(tom,bob) & parent(bob,ann)", q2, &m2);
    Sdr sq1, sq2;
    lr_schema(q1, m1, 0, &sq1);       /* 规则：变量规范化 */
    lr_schema(q2, m2, 1, &sq2);       /* 实例：纯结构（变量化） */
    printf("  sim rule_schema~instance_structure=%.3f\n", sdr_sim(&sq1, &sq2));
    check(sdr_sim(&sq1, &sq2) > 0.30, "具体实例的纯结构与规则前提有重叠");
    /* 纯结构检索才是「规则用于任意常量」的通道：实例变量化后与规则前提同形。 */
    Sdr sq3; lr_schema(q1, m1, 1, &sq3);
    check(sdr_sim(&sq3, &sq2) == 1.0, "实例纯结构 = 规则前提纯结构");

    /* 3. 学规则 → 两前提推出结论（含未见常量）。 */
    LrStore st; memset(&st, 0, sizeof st);
    check(lr_learn(&st, "parent(?x,?y) & parent(?y,?z) => grandparent(?x,?z)") >= 0,
          "规则学习（两前提）");
    LFactSet fs; memset(&fs, 0, sizeof fs);
    LAtom f1, f2;
    lr_parse_atom("parent(tom,bob)", &f1); lr_fact_add(&fs, &f1);
    lr_parse_atom("parent(bob,ann)", &f2); lr_fact_add(&fs, &f2);
    LAtom out[4]; int rid = -1, nout = 0;
    lr_chain(&st, &fs, 4, out, &rid, 4, &nout);
    int ok_gp = 0;
    for (int i = 0; i < nout; ++i) {
        char t[128]; lr_atom_text(&out[i], t, sizeof t);
        printf("  derived: %s\n", t);
        if (!strcmp(t, "grandparent(tom,ann)")) ok_gp = 1;
    }
    check(ok_gp, "两前提推出 grandparent(tom,ann)");
    check(rid >= 0, "结论带规则来源（可审计）");

    /* 4. 无匹配不猜测：缺少第二条边。 */
    LFactSet fs2; memset(&fs2, 0, sizeof fs2);
    LAtom g1, g2;
    lr_parse_atom("parent(tom,bob)", &g1); lr_fact_add(&fs2, &g1);
    lr_parse_atom("parent(carol,dave)", &g2); lr_fact_add(&fs2, &g2);
    nout = 0;
    lr_chain(&st, &fs2, 4, out, NULL, 4, &nout);
    check(nout == 0, "前提不成立时不猜测");

    /* 5. 单前提规则 + 在线更新：先无规则，学了才推。 */
    LrStore st2; memset(&st2, 0, sizeof st2);
    LFactSet fs3; memset(&fs3, 0, sizeof fs3);
    LAtom h1, h2;
    lr_parse_atom("parent(ann,lee)", &h1); lr_fact_add(&fs3, &h1);
    lr_parse_atom("parent(lee,mary)", &h2); lr_fact_add(&fs3, &h2);
    nout = 0;
    lr_chain(&st2, &fs3, 3, out, NULL, 4, &nout);
    check(nout == 0, "学之前推不出");
    check(lr_learn(&st2, "parent(?x,?y) & parent(?y,?z) => grandparent(?x,?z)") >= 0,
          "在线补学规则");
    nout = 0;
    lr_chain(&st2, &fs3, 3, out, NULL, 4, &nout);
    int ok2 = 0;
    for (int i = 0; i < nout; ++i) {
        char t[128]; lr_atom_text(&out[i], t, sizeof t);
        if (!strcmp(t, "grandparent(ann,mary)")) ok2 = 1;
    }
    check(ok2, "在线学习后推出未见实例 grandparent(ann,mary)");

    /* 6. 多规则检索：单前提与两前提规则并存，按前提个数选对规则。 */
    LrStore st3; memset(&st3, 0, sizeof st3);
    lr_learn(&st3, "parent(?x,?y) => ancestor(?x,?y)");
    lr_learn(&st3, "parent(?x,?y) & parent(?y,?z) => ancestor(?x,?z)");
    LAtom qp[2]; int nqp = 0;
    mk("parent(zed,yan)", qp, &nqp);
    LAtom c1; int r1 = -1; double s1 = 0;
    int d1 = lr_derive(&st3, qp, 1, &c1, &r1, &s1);
    char t1[128]; lr_atom_text(&c1, t1, sizeof t1);
    printf("  single-premise rule: %s sim=%.3f\n", d1 ? t1 : "(none)", s1);
    check(d1 && r1 == 0 && !strcmp(t1, "ancestor(zed,yan)"), "单前提检索选中直接规则");
    LAtom qp2[2]; int nqp2 = 0;
    mk("parent(zed,yan) & parent(yan,xi)", qp2, &nqp2);
    LAtom c2; int r2 = -1; double s2 = 0;
    int d2 = lr_derive(&st3, qp2, 2, &c2, &r2, &s2);
    char t2[128]; lr_atom_text(&c2, t2, sizeof t2);
    printf("  two-premise rule: %s sim=%.3f\n", d2 ? t2 : "(none)", s2);
    check(d2 && r2 == 1 && !strcmp(t2, "ancestor(zed,xi)"), "两前提检索选中传递规则");

    printf("sdr_logic: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
