#include "../learn.h"
#include <assert.h>

/* Independent truth tables: positive/negative literals and unordered pairs. */
static int cost(unsigned truth, int active) {
    IlSession s = {.nf = 4};
    il_rebuild(&s);
    assert(s.count == 32);
    int n = 0;
    while (s.count > 1) {
        int x = active ? il_query(&s) : n;
        assert(x >= 0 && x < 16 && !s.label[x]);
        s.label[x] = truth & (1u << x) ? 1 : -1;
        int prev = s.count;
        il_rebuild(&s);
        assert(s.count && (!active || s.count < prev));
        ++n;
    }
    assert(il_query(&s) == -1);
    for (int x = 0; x < 16; ++x) assert(il_votes(&s, x) == (int)((truth >> x) & 1));
    return n;
}

static void test_composition(void) {
    /* A third bit is irrelevant. No single signed conjunction fits XOR. */
    IlSession s = {.nf = 3, .compose = 1};
    s.label[0] = -1; s.label[1] = s.label[2] = 1; s.label[3] = -1;
    il_rebuild(&s);
    assert(s.paired && s.count == 1 && il_query(&s) == -1);
    for (unsigned x = 4; x < 8; ++x)
        assert(il_votes(&s, x) == (int)((x & 1) ^ ((x >> 1) & 1)));
    s.label[2] = -1;
    il_rebuild(&s);
    assert(!s.paired && s.count == 1 && il_votes(&s, 6) == 0);
    s.label[2] = 1;
    il_rebuild(&s);
    assert(s.paired && il_votes(&s, 6) == 1);

    /* Same disjunction expressed with and without a guard. */
    assert(il_pair_key((IlHyp){1,1}, (IlHyp){2,2}) ==
           il_pair_key((IlHyp){1,1}, (IlHyp){3,2}));
    /* Every input of three-bit parity is isolated: two terms cannot fit. */
    for (unsigned x = 0; x < 8; ++x) s.label[x] = (0x96u >> x) & 1 ? 1 : -1;
    il_rebuild(&s);
    assert(!s.count && il_query(&s) == -1);
    puts("composition: unseen=4/4 revision=ok parity=conflict");
}

int main(void) {
    test_composition();
    unsigned bits[] = {0xaaaa, 0xcccc, 0xf0f0, 0xff00};
    int total[2] = {0}, worst[2] = {0}, tasks = 0;
    for (int i = 0; i < 8; ++i) {
        unsigned a = bits[i/2] ^ (i%2 ? 0xffff : 0);
        for (int j = -1; j < 8; ++j) {
            if (j >= 0 && j/2 <= i/2) continue;
            unsigned truth = j < 0 ? a : a & (bits[j/2] ^ (j%2 ? 0xffff : 0));
            for (int mode = 0; mode < 2; ++mode) {
                int steps = cost(truth, mode);
                total[mode] += steps;
                if (steps > worst[mode]) worst[mode] = steps;
            }
            ++tasks;
        }
    }
    assert(tasks == 32 && total[1] < total[0]);
    IlSession wide = {.nf = IL_MAX_F};
    il_rebuild(&wide);
    assert(wide.count == 288 && il_query(&wide) >= 0);
    printf("tasks=%d fixed=%d active=%d worst=%d/%d\n", tasks, total[0], total[1], worst[0], worst[1]);
    learn_cmd("active new one 1");
    learn_cmd("active new two 1");
    learn_cmd("active teach one 0 -");
    learn_cmd("active predict one 1");
    learn_cmd("active predict two 1");
    learn_cmd("active teach one 1 -");
    learn_cmd("active predict one 1");
    learn_cmd("active teach one 0 +");
    learn_cmd("active predict one 1");
    learn_cmd("active teach one 1 ?");
    learn_cmd("active teach one 0 ?");
    learn_cmd("active ask one");
    learn_cmd("active drop one");
    learn_cmd("active ask one");
    return 0;
}
