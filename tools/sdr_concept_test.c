/* v0.17pre：概念层最小验证（SDR 模式压缩成新符号、去重、容量淘汰）。 */
#include "../sdr.h"
#include "../am.h"
#include "../concepts.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

int main(void) {
    ConceptStore cs; cn_init(&cs);
    Sdr x, y, z;
    sdr_encode("apple", &x); sdr_encode("apple", &y); sdr_encode("banana", &z);
    int a = cn_observe(&cs, &x);
    int b = cn_observe(&cs, &y);
    check(a >= 0 && a == b, "相同模式并入同一概念");
    int c = cn_observe(&cs, &z);
    check(c >= 0 && c != a, "不同模式新建概念");
    check(cn_live(&cs) == 2, "概念数量为 2");

    /* 反复观察同一模式不会无限新建。 */
    for (int i = 0; i < 50; ++i) cn_observe(&cs, &x);
    check(cn_live(&cs) == 2 && cs.c[a].uses >= 50, "重复观察只增加使用计数");

    /* 组合模式：两个词的绑定，可作为新概念。 */
    /* 组合模式与两个单概念都不同；先把重复观察的计数衰减，避免
     * 组合模式与某个高频概念的相似度刚好越过门槛。 */
    Sdr combo; sdr_bind(&x, &z, &combo);
    printf("  combo sim apple=%.3f banana=%.3f\n",
           sdr_sim(&combo, &x), sdr_sim(&combo, &z));
    /* XOR 绑定的组合与任一成员相似度约 0.5；这里观察它，看是否会被
     * 并入门槛（0.35）吞掉。 */
    int d = cn_observe(&cs, &combo);
    check(d >= 0, "组合模式被观察");
    check(d != a && d != c, "组合模式形成新概念");
    check(cn_live(&cs) >= 3, "概念数量增加");

    /* 衰减不改变存活概念数，但降低长期不用者的计数。 */
    uint32_t before = cs.c[d].uses;
    cn_decay(&cs);
    check(cn_live(&cs) == 3, "衰减后概念仍存活");
    printf("  decay uses %u -> %u\n", before, cs.c[d].uses);

    /* 概念代表可继续参与联想记忆：教 概念->词，能召回。 */
    Am m; check(am_init(&m, SDR_DIM), "联想记忆初始化");
    am_learn(&m, cn_rep(&cs, a), &z);
    Sdr out; am_predict(&m, cn_rep(&cs, a), &out);
    check(sdr_sim(&out, &z) > 0.3, "概念代表参与联想并召回");
    am_free(&m);

    /* 不同表示（不同编码器）默认仍各自成概念；行为等价合并尚未实现。 */
    ConceptStore cs2; cn_init(&cs2);
    Sdr p1, p2;
    sdr_encode_comp("cat", &p1);
    sdr_encode("cat", &p2);              /* 不同编码器，表示不同 */
    int i1 = cn_observe(&cs2, &p1);
    int i2 = cn_observe(&cs2, &p2);
    check(i1 >= 0 && i2 >= 0, "两种表示都可观察");
    check(cn_live(&cs2) == 2, "不同表示各自成概念（行为合并未实现）");
    printf("  behavior merge: i1=%d i2=%d live=%d\n", i1, i2, cn_live(&cs2));

    printf("concepts: created=%d merged=%d evicted=%d live=%d\n",
           cs.created, cs.merged, cs.evicted, cn_live(&cs));
    printf("sdr_concept: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
