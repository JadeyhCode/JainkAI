/* v0.17pre：组合编码 + 通用性检验。
 * 关键点：共享字符的词应得到相似 SDR；未见词与已见词有重叠（不是查表）。
 * 同时检验分类任务：用同一套 SDR+联想机制，不做任务专用规则。 */
#include "../sdr.h"
#include "../am.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

int main(void) {
    Sdr cat, car, dog, caterpillar;
    sdr_encode_comp("cat", &cat);
    sdr_encode_comp("car", &car);
    sdr_encode_comp("dog", &dog);
    sdr_encode_comp("caterpillar", &caterpillar);
    double s_share = sdr_sim(&cat, &car);
    double s_diff = sdr_sim(&cat, &dog);
    double s_prefix = sdr_sim(&cat, &caterpillar);
    printf("  sim cat~car=%.3f cat~dog=%.3f cat~caterpillar=%.3f\n",
           s_share, s_diff, s_prefix);
    check(s_share > s_diff, "共享字符的词更相似");
    check(s_prefix > s_diff, "前缀相同的未见词与已见词有重叠");
    check(sdr_count(&cat) == SDR_ACTIVE, "组合编码仍固定激活数");

    /* 分类：给若干词标类别，用 SDR+联想记忆学「词 -> 类别」，测未见词。
     * 词形相近（同前缀）应倾向于同类，这是组合编码带来的泛化。 */
    Am m; check(am_init(&m, SDR_DIM), "初始化");
    const char *animals[] = {"cat","caracal","cattle","canary"};
    const char *vehicles[] = {"car","cart","cab","canoe"};
    Sdr animal_lbl, vehicle_lbl;
    sdr_encode("animal", &animal_lbl);
    sdr_encode("vehicle", &vehicle_lbl);
    for (int i = 0; i < 4; ++i) {
        Sdr x; sdr_encode_comp(animals[i], &x); am_learn(&m, &x, &animal_lbl);
        sdr_encode_comp(vehicles[i], &x); am_learn(&m, &x, &vehicle_lbl);
    }
    int correct = 0, total = 0;
    const char *tests[] = {"catnip","cargo","candle","cabin"};
    const int want[] = {1,0,0,0}; /* 1=animal, 0=vehicle */
    for (int i = 0; i < 4; ++i) {
        Sdr x, out; sdr_encode_comp(tests[i], &x); am_predict(&m, &x, &out);
        int is_animal = sdr_sim(&out, &animal_lbl) > sdr_sim(&out, &vehicle_lbl);
        printf("  unseen=%s pred=%s\n", tests[i], is_animal ? "animal" : "vehicle");
        correct += (is_animal == want[i]); total++;
    }
    check(correct >= 3, "未见词分类（同一机制，无专用规则）");
    am_free(&m);
    printf("sdr_comp: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
