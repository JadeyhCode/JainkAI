/* v0.17pre：语言只是逻辑推理之后的输出层。
 * 验证：逻辑推理得到结论原子 → 外围模板解码成句子；
 * 无模板时退回逻辑写法（不编造）；模板可在线教、可改。 */
#include "../sdr_logic.h"
#include "../sdr_lang.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

int main(void) {
    LrStore st; memset(&st, 0, sizeof st);
    lr_learn(&st, "parent(?x,?y) & parent(?y,?z) => grandparent(?x,?z)");
    LFactSet fs; memset(&fs, 0, sizeof fs);
    LAtom a, b;
    lr_parse_atom("parent(tom,bob)", &a); lr_fact_add(&fs, &a);
    lr_parse_atom("parent(bob,ann)", &b); lr_fact_add(&fs, &b);
    LAtom out[8]; int nout = 0;
    lr_chain(&st, &fs, 4, out, NULL, 8, &nout);
    LAtom con; memset(&con, 0, sizeof con);
    int got = 0;
    for (int i = 0; i < nout; ++i) {
        char t[128]; lr_atom_text(&out[i], t, sizeof t);
        if (!strcmp(t, "grandparent(tom,ann)")) { con = out[i]; got = 1; }
    }
    check(got, "逻辑推理得到 grandparent(tom,ann)");

    SLang lang; sl_init(&lang);
    char s[512];
    int used = sl_render(&lang, &con, s, sizeof s);
    printf("  no-template: %s (used=%d)\n", s, used);
    check(used == 0 && !strcmp(s, "grandparent(tom,ann)"), "无模板时退回逻辑写法，不编造");

    check(sl_teach(&lang, "grandparent", "{1} is the grandparent of {2}") >= 0, "教模板");
    used = sl_render(&lang, &con, s, sizeof s);
    printf("  template: %s (used=%d)\n", s, used);
    check(used == 1 && !strcmp(s, "tom is the grandparent of ann"), "模板解码成句子");

    check(sl_teach(&lang, "grandparent", "{1} 是 {2} 的祖父/祖母") >= 0, "改模板（同谓词覆盖）");
    used = sl_render(&lang, &con, s, sizeof s);
    printf("  retemplated: %s\n", s);
    check(used == 1 && !strcmp(s, "tom 是 ann 的祖父/祖母"), "模板在线更新生效");

    /* 否定原子不走模板（避免把「不」说反）。 */
    LAtom ncon = con; ncon.neg = 1;
    used = sl_render(&lang, &ncon, s, sizeof s);
    printf("  negated: %s (used=%d)\n", s, used);
    check(used == 0 && !strcmp(s, "~grandparent(tom,ann)"), "否定不套肯定模板");

    printf("sdr_lang: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
