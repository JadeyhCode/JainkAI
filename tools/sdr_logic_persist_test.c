/* v0.17pre：逻辑库持久化（规则 + 事实）与跨进程行为一致。 */
#define _POSIX_C_SOURCE 200809L
#include "../sdr_logic.h"
#include <unistd.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

int main(void) {
    char path[128];
    snprintf(path, sizeof path, "/tmp/sdr_logic_%ld.logic", (long)getpid());
    LrStore st; memset(&st, 0, sizeof st);
    LFactSet fs; memset(&fs, 0, sizeof fs);
    lr_learn(&st, "parent(?x,?y) & parent(?y,?z) => grandparent(?x,?z)");
    LAtom a; lr_parse_atom("parent(tom,bob)", &a); lr_fact_add(&fs, &a);
    lr_parse_atom("parent(bob,ann)", &a); lr_fact_add(&fs, &a);
    check(lr_save(&st, &fs, path), "保存逻辑库");

    LrStore st2; memset(&st2, 0, sizeof st2);
    LFactSet fs2; memset(&fs2, 0, sizeof fs2);
    check(lr_load(&st2, &fs2, path), "加载逻辑库");
    check(st2.n == st.n && fs2.n == fs.n, "规则/事实数量一致");
    Sdr lhs1 = st.r[0].lhs, lhs2 = st2.r[0].lhs;
    check(!memcmp(&lhs1, &lhs2, sizeof lhs1), "加载后结构 SDR 与保存前一致");
    LAtom out[8]; int nout = 0;
    lr_chain(&st2, &fs2, 4, out, NULL, 8, &nout);
    int got = 0;
    for (int i = 0; i < nout; ++i) {
        char t[128]; lr_atom_text(&out[i], t, sizeof t);
        if (!strcmp(t, "grandparent(tom,ann)")) got = 1;
    }
    check(got, "加载后推理结果一致");
    /* 坏文件不破坏旧状态。 */
    FILE *bad = fopen(path, "w");
    if (bad) { fputs("rule ???\n", bad); fclose(bad); }
    check(!lr_load(&st2, &fs2, path), "坏文件加载失败");
    check(st2.n == 1 && fs2.n == 3, "失败不破坏旧状态");
    unlink(path);
    printf("sdr_logic_persist: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
