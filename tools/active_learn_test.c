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

int main(void) {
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
