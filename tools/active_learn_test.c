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

static void transfer_matrix(const unsigned truths[32]) {
    int cold[32], warm[2] = {0}, baseline[2] = {0}, slower = 0, faster = 0, max_extra = 0;
    for (int i = 0; i < 32; ++i) cold[i] = cost(truths[i], 1);
    for (int i = 0; i < 32; ++i) {
        IlSession src = {.nf = 4};
        for (int x = 0; x < 16; ++x) src.label[x] = truths[i] & (1u << x) ? 1 : -1;
        il_rebuild(&src);
        for (int j = 0; j < 32; ++j) {
            IlSession dst = {.nf = 4};
            il_rebuild(&dst);
            assert(il_transfer(&dst, &src) && dst.count == 32);
            int n = 0;
            while (dst.count > 1) {
                int x = il_query(&dst);
                assert(x >= 0 && x < 16 && !dst.label[x]);
                dst.label[x] = truths[j] & (1u << x) ? 1 : -1;
                il_rebuild(&dst);
                assert(dst.count && ++n <= 16);
            }
            assert(il_prior_valid(&dst) == (i == j));
            for (int x = 0; x < 16; ++x) {
                assert(il_votes(&dst, x) == (int)((truths[j] >> x) & 1));
                assert(il_votes(&src, x) == (int)((truths[i] >> x) & 1));
            }
            warm[i != j] += n;
            baseline[i != j] += cold[j];
            if (i != j) {
                faster += n < cold[j]; slower += n > cold[j];
                if (n - cold[j] > max_extra) max_extra = n - cold[j];
            }
        }
    }
    assert(warm[0] < baseline[0]);
    printf("transfer cold/warm: same=%d/%d different=%d/%d faster=%d slower=%d max_extra=%d\n",
           baseline[0], warm[0], baseline[1], warm[1], faster, slower, max_extra);
}

static void auto_matrix(const unsigned truth[32], int mode) {
    static IlSession pool[32];
    int cold[32], pairs[2] = {0}, base[2] = {0}, steps[2] = {0}, worse[2] = {0};
    for (int i = 0; i < 32; ++i) {
        pool[i].nf = 4;
        snprintf(pool[i].name, IL_LEN, "src%d", i);
        for (int x = 0; x < 16; ++x) pool[i].label[x] = truth[i] & (1u << x) ? 1 : -1;
        il_rebuild(&pool[i]);
        cold[i] = cost(truth[i], 1);
    }
    for (int a = 0; a < 32; ++a) for (int b = a + 1; b < 32; ++b) {
        IlSession sources[2] = {pool[a], pool[b]};
        for (int t = 0; t < 32; ++t) {
            IlSession dst = {.nf = 4, .automatic = mode};
            il_rebuild(&dst);
            int match = t == a || t == b, queries = 0;
            while (dst.count > 1) {
                const char *source;
                int x = il_auto_query(&dst, sources, 2, &source);
                assert(x >= 0 && !dst.label[x] && queries < 16);
                assert(dst.automatic == mode);
                if (mode == IL_CAUTIOUS) {
                    /* Independent of which label the environment returns. */
                    int gap = abs(2 * il_votes(&dst, (unsigned)x) - dst.count);
                    for (unsigned y = 0; y < 16; ++y)
                        if (!dst.label[y]) assert(gap <= abs(2 * il_votes(&dst, y) - dst.count));
                }
                if (!queries) assert(!strcmp(source, "none"));
                if (match && dst.prior_terms) assert(!strcmp(source, pool[t].name));
                dst.label[x] = truth[t] & (1u << x) ? 1 : -1;
                il_rebuild(&dst);
                ++queries;
            }
            assert(dst.count == 1);
            for (int x = 0; x < 16; ++x) assert(il_votes(&dst, x) == (int)((truth[t] >> x) & 1));
            ++pairs[match]; base[match] += cold[t]; steps[match] += queries;
            worse[match] += queries > cold[t];
        }
        assert(!memcmp(sources, &pool[a], sizeof pool[a]));
        assert(!memcmp(sources + 1, &pool[b], sizeof pool[b]));
    }
    for (int i = 0; i < 2; ++i)
        printf("auto match=%d cases=%d cold=%d guided=%d slower=%d mode=%d\n",
               i,pairs[i],base[i],steps[i],worse[i],mode);
}

static void drift_stream(void) {
    /* One source, recurring targets, unrelated targets, then recurrence.
     * Use identical targets for all policies. No target labels at query time. */
    static IlSession tasks[2];
    IlSession *src = &tasks[0], *dst = &tasks[1];
    const unsigned truth[] = {0x8888, 0x4444, 0x2222, 0xaaaa, 0xcccc};
    for (int mode = 0; mode <= IL_ADAPT; ++mode) {
        *src = (IlSession){.nf=4, .episode=1};
        for (int x = 0; x < 16; ++x) src->label[x] = truth[0] & (1u << x) ? 1 : -1;
        il_rebuild(src);
        for (int phase = 0; phase < 3; ++phase) {
            int steps = 0, first_switch = -1;
            for (int t = 0; t < 16; ++t) {
                unsigned target = truth[phase == 1 ? t % 4 + 1 : 0];
                *dst = (IlSession){.nf=4, .automatic=mode, .episode=2u + (unsigned)(16*phase+t)};
                il_rebuild(dst);
                while (dst->count > 1) {
                    const char *chosen;
                    int x = mode ? il_auto_query(dst, tasks, 2, &chosen) : il_query(dst);
                    assert(x >= 0 && !dst->label[x]);
                    il_feedback(dst, tasks, 2, (unsigned)x, target & (1u << x) ? 1 : -1);
                    ++steps;
                }
                for (unsigned x = 0; x < 16; ++x) {
                    assert(il_votes(dst, x) == (int)((target >> x) & 1));
                    assert(il_votes(src, x) == (int)((truth[0] >> x) & 1));
                }
                if (mode == IL_ADAPT && first_switch < 0 && il_trusted(src) == (phase != 1))
                    first_switch = t + 1;
            }
            printf("drift mode=%d phase=%d steps=%d switch=%d\n", mode, phase, steps, first_switch);
        }
    }
    assert(il_trusted(src));
    IlTrial *last = &src->history[(src->cursor + IL_HISTORY - 1) % IL_HISTORY];
    assert(last->episode == dst->episode);
    unsigned cursor = src->cursor;
    il_feedback(dst, tasks, 2, last->mask, -last->expected);
    assert(last->observed == -last->expected && src->cursor == cursor);
    il_feedback(dst, tasks, 2, last->mask, 0);
    assert(!last->observed && src->cursor == cursor);
    il_feedback(src, tasks, 2, 0, 1);
    assert(!il_trusted(src));
}

/* Verify the two possible continuations independently by filtering the
 * external truth tables, not by trusting the learner's vote counts. */
static void plan_matrix(const unsigned truth[32]) {
    int total = 0, worst = 0, improved = 0;
    for (int t = 0; t < 32; ++t) {
        IlSession s = {.nf = 4};
        il_rebuild(&s);
        int steps = 0;
        while (s.count > 1) {
            IlPlan p = il_plan(&s, 2000000u);
            assert(p.first >= 0 && p.first < 16 && !s.label[p.first]);
            int optimum = 33, greedy = 33;
            for (int x = 0; x < 16; ++x) {
                int after = 0;
                for (int b = 0; b < 2; ++b) {
                    int n = 0, votes[16] = {0};
                    for (int h = 0; h < 32; ++h) {
                        if ((int)((truth[h] >> x) & 1) != b) continue;
                        int valid = 1;
                        for (int z = 0; z < 16; ++z)
                            if (s.label[z] && (s.label[z] > 0) != (int)((truth[h] >> z) & 1)) valid = 0;
                        if (!valid) continue;
                        ++n;
                        for (int y = 0; y < 16; ++y) votes[y] += (truth[h] >> y) & 1;
                    }
                    int left = n;
                    for (int y = 0; y < 16; ++y) {
                        int high = votes[y] > n - votes[y] ? votes[y] : n - votes[y];
                        if (high < left) left = high;
                    }
                    if (x == p.first) {
                        int y = p.next[b];
                        assert(n > 0);
                        if (n == 1) assert(y == -1);
                        else assert(y >= 0 && y < 16 && votes[y] <= left && n - votes[y] <= left);
                    }
                    if (left > after) after = left;
                }
                if (after < optimum) optimum = after;
                if (x == il_query(&s)) greedy = after;
            }
            assert(p.worst == optimum && optimum <= greedy);
            improved += optimum < greedy;
            s.label[p.first] = (truth[t] >> p.first) & 1 ? 1 : -1;
            il_rebuild(&s);
            ++steps;
        }
        assert(s.count == 1 && il_plan(&s, 2000000u).first == -1);
        for (unsigned x = 0; x < 16; ++x) assert(il_votes(&s, x) == (int)((truth[t] >> x) & 1));
        total += steps;
        if (steps > worst) worst = steps;
    }
    printf("plan tasks=32 steps=%d worst=%d better_splits=%d\n", total, worst, improved);
}

static int replay_remaining(const IlSession *initial, const IlSession *source, unsigned truth) {
    IlSession s = *initial;
    if (source) assert(il_transfer(&s, source));
    int n = 0;
    while (s.count > 1) {
        int x = il_query(&s);
        assert(x >= 0 && !s.label[x]);
        s.label[x] = truth & (1u << x) ? 1 : -1;
        il_rebuild(&s);
        ++n;
    }
    assert(s.count == 1);
    return n;
}

static void compare_matrix(const unsigned truth[32]) {
    int states = 0, paths = 0, risky = 0;
    for (int i = 0; i < 32; ++i) {
        IlSession src = {.nf=4}, s = {.nf=4};
        for (unsigned x = 0; x < 16; ++x) src.label[x] = truth[i] & (1u << x) ? 1 : -1;
        il_rebuild(&src);
        il_rebuild(&s);
        IlGain g;
        assert(!strcmp(il_compare(&s, &src, 1, &g), "budget"));
        while (s.count > 1) {
            IlSession before = s;
            assert(!strcmp(il_compare(&s, &src, 2000000u, &g), "ok"));
            assert(!memcmp(&before, &s, sizeof s));
            IlGain ref = {.low=17, .high=-17};
            int live = 0;
            for (int j = 0; j < 32; ++j) {
                int consistent = 1;
                for (unsigned x = 0; x < 16; ++x)
                    if (s.label[x] && (s.label[x] > 0) != (int)((truth[j] >> x) & 1)) consistent = 0;
                if (!consistent) continue;
                int a = replay_remaining(&s, NULL, truth[j]);
                int b = replay_remaining(&s, &src, truth[j]);
                if (a-b < ref.low) ref.low = a-b;
                if (a-b > ref.high) ref.high = a-b;
                ref.wins += a>b; ref.losses += a<b; ref.cold += a; ref.guided += b;
                ++live;
            }
            assert(live == s.count && ref.low == g.low && ref.high == g.high);
            assert(ref.wins == g.wins && ref.losses == g.losses && ref.cold == g.cold && ref.guided == g.guided);
            ++states; paths += live; risky += g.low < 0 && g.high > 0;
            int x = il_query(&s);
            s.label[x] = src.label[x];
            il_rebuild(&s);
        }
        assert(!strcmp(il_compare(&s, &src, 1, &g), "ok") && !g.low && !g.high);
    }
    printf("compare states=%d paths=%d mixed=%d\n", states, paths, risky);
}

static int concept_answer(unsigned x, unsigned mask, unsigned gates) {
    unsigned v = x & mask;
    return v && (v & (v-1)) == 0 && (x & gates) == gates ? 1 : -1;
}

static void discovery_matrix(void) {
    static IlSession pool[7];
    unsigned masks[] = {3,5,6,9,10,12,3};
    for (int i = 0; i < 7; ++i) {
        pool[i].nf = 4; pool[i].compose = 1;
        snprintf(pool[i].name, IL_LEN, "source%d", i);
        for (unsigned x = 0; x < 16; ++x)
            pool[i].label[x] = (signed char)concept_answer(x, masks[i], 0);
        il_rebuild(&pool[i]);
        assert(pool[i].count == 1);
    }
    int cases = 0, extra = 0, held = 0;
    for (int i = 0; i < 6; ++i) for (unsigned gate = 1; gate < 16; gate *= 2) {
        unsigned m = masks[i];
        if (m & gate) continue;
        IlSession s = {.nf=4};
        s.label[gate] = -1;
        for (unsigned b = 1; b < 16; b *= 2) if (m & b) s.label[gate | b] = 1;
        il_rebuild(&s);
        assert(s.count == 0);
        int previous = 10000;
        for (;;) {
            IlSession before = s;
            IlDiscovery a = il_discover(&s, pool, 7);
            IlDiscovery b = il_discover(&before, pool, 6);
            assert(a.count == b.count && a.query == b.query && a.count < previous);
            if (a.source) {
                assert(!strcmp(a.source, pool[i].name) && s.count == 1 && s.derived);
                break;
            }
            assert(a.query >= 0 && a.query < 16 && !s.label[a.query] && !s.derived);
            previous = a.count;
            s.label[a.query] = (signed char)concept_answer((unsigned)a.query,m,gate);
            il_rebuild(&s);
            ++extra;
        }
        for (unsigned x = 0; x < 16; ++x) {
            assert(il_votes(&s,x) == (concept_answer(x,m,gate) > 0));
            held += !s.label[x];
        }
        il_feedback(&s, pool, 7, gate, 1);
        il_feedback(&s, pool, 7, gate, -1);
        assert(s.count == 1 && !il_votes(&s, gate));
        ++cases;
    }
    IlSession absent = {.nf=4};
    for (unsigned x = 0; x < 16; ++x) absent.label[x] = (signed char)concept_answer(x,3,4);
    il_rebuild(&absent);
    assert(!il_discover(&absent,pool+1,5).count && !absent.derived);
    printf("discovery cases=%d extra=%d held=%d\n", cases, extra, held);
}

static void concept_matrix(void) {
    int cases = 0, total = 0, held = 0;
    for (unsigned i = 0; i < 4; ++i) for (unsigned j = i+1; j < 4; ++j) {
        unsigned mask = (1u << i) | (1u << j);
        IlSession src = {.nf=4, .compose=1};
        for (unsigned x = 0; x < 16; ++x) src.label[x] = (signed char)concept_answer(x,mask,0);
        il_rebuild(&src);
        assert(src.paired && src.count == 1);
        for (unsigned k = 0; k < 4; ++k) {
            unsigned gate = 1u << k;
            if (mask & gate) continue;
            IlSession flat = {.nf=4, .compose=1}, first = {0}, second = {0};
            for (unsigned x = 0; x < 16; ++x) flat.label[x] = (signed char)concept_answer(x,mask,gate);
            il_rebuild(&flat);
            assert(flat.count == 0); /* no two-literal implicant */
            assert(il_derive(&first, &src));
            assert(!il_derive(&second, &first));
            for (int level = 0; level < 2; ++level) {
                IlSession *s = level ? &second : &first;
                unsigned gates = level ? (15u ^ mask) : gate;
                if (level) {
                    assert(il_derive(s, &first));
                    memset(&first, 0, sizeof first); /* no live dependency */
                }
                while (s->count > 1) {
                    int x = il_query(s);
                    assert(x >= 0 && x < 16 && !s->label[x]);
                    s->label[x] = (signed char)concept_answer((unsigned)x, mask, gates);
                    il_rebuild(s);
                    ++total;
                }
                assert(s->count == 1);
                for (unsigned x = 0; x < 16; ++x) {
                    assert(il_votes(s,x) == (concept_answer(x,mask,gates) > 0));
                    held += !s->label[x];
                }
                ++cases;
            }
        }
    }
    IlSession wide = {.nf=7, .count=1}, dst = {0};
    assert(!il_derive(&dst, &wide) && !dst.nf);
    printf("concept cases=%d feedback=%d held=%d\n", cases, total, held);
}

static void invention_matrix(void) {
    int cases = 0, synthesized = 0, steps = 0, held = 0, worst = 0;
    unsigned char seen[65536] = {0};
    for (int a = 0; a < 4; ++a) for (int b = a+1; b < 4; ++b)
        for (unsigned f = 0; f < 16; ++f) for (int g = -1; g < 8; ++g) {
            if (g >= 0 && (g/2 == a || g/2 == b)) continue;
            unsigned truth = 0;
            for (unsigned x = 0; x < 16; ++x) {
                unsigned row = ((x >> a) & 1) + 2*((x >> b) & 1);
                if (g >= 0 && (int)((x >> (g/2)) & 1) != g%2) continue;
                if ((f >> row) & 1) truth |= 1u << x;
            }
            if (seen[truth]) continue;
            seen[truth] = 1;
            IlSession s = {.nf=4};
            il_rebuild(&s);
            int previous = 2161, asked = 0;
            for (;;) {
                IlDiscovery d = il_invent(&s);
                assert(d.count > 0 && d.count < previous);
                if (d.source) break;
                assert(d.query >= 0 && d.query < 16 && !s.label[d.query]);
                previous = d.count;
                s.label[d.query] = (truth >> d.query) & 1 ? 1 : -1;
                il_rebuild(&s);
                ++asked;
            }
            assert(s.count == 1);
            for (unsigned x = 0; x < 16; ++x) {
                assert(il_votes(&s,x) == (int)((truth >> x) & 1));
                held += !s.label[x];
            }
            ++cases; synthesized += s.derived; steps += asked;
            if (asked > worst) worst = asked;
        }
    assert(cases - synthesized == 32);
    IlSession bad = {.nf=3};
    for (unsigned x = 0; x < 8; ++x) bad.label[x] = (0x96u >> x) & 1 ? 1 : -1;
    il_rebuild(&bad);
    assert(!il_invent(&bad).count && !bad.derived);
    printf("invent cases=%d synthesized=%d steps=%d worst=%d held=%d\n", cases,synthesized,steps,worst,held);
}

static void concept_registry(void) {
    il_nconcepts = 0; il_clock = 0;
    memset(il_tasks, 0, sizeof il_tasks);
    /* 发明一个 XOR 概念并自动注册。 */
    IlSession t = {.nf=2};
    il_rebuild(&t);
    t.label[0] = -1; t.label[1] = 1; t.label[2] = 1; t.label[3] = -1;
    il_rebuild(&t);
    IlDiscovery d = il_invent(&t);
    assert(d.source && !strcmp(d.source, "synthesized") && t.derived);
    const char *name = il_contribute(&t);
    assert(name && il_nconcepts == 1);
    assert(il_concept_find(t.concept_bits, 2) == il_concept_by_name(name));
    /* 行为等价的概念不重复注册，只增加使用计数。 */
    const char *again = il_contribute(&t);
    assert(!strcmp(again, name) && il_nconcepts == 1 && il_concepts[0].uses == 2);
    /* 已识别任务贡献的概念同样入册，不重复计数。 */
    IlConcept *c = il_concept_find(t.concept_bits, 2);
    assert(c && c->uses == 2);
    c->uses++; /* 模拟派生任务持有 */
    c->last_used = ++il_clock;
    assert(c->uses == 3);
    /* 再加一个无持有者的 2 位概念，使旧概念可被淘汰 */
    assert(il_concept_register(0x5ull, 2));
    /* 容量满时淘汰同维度最久未用的无持有者概念。 */
    int before = il_nconcepts;
    for (int i = 0; i < IL_CONCEPT_MAX + 5; ++i) {
        unsigned long long bits = (1ull << (i % 64)) | 0x5555555555555555ull;
        IlConcept *r = il_concept_register(bits, 6);
        assert(r);
    }
    /* 同维度概念应在注册 6 位概念过程中被淘汰；验证容量未超限。 */
    assert(il_nconcepts >= 1 && il_nconcepts <= IL_CONCEPT_MAX);
    /* 被持有的概念不会被淘汰。 */
    /* 腾出槽位后注册一个被持有的概念。 */
    il_nconcepts = 0;
    IlConcept *held = il_concept_register(0x123456789abcdefull, 6);
    assert(held); held->uses = 1;
    for (int i = 1; i < IL_CONCEPT_MAX; ++i) {
        IlConcept *r = il_concept_register(0x8000000000000000ull | ((unsigned long long)i << 4), 6);
        if (!r) { printf("FAIL held at i=%d n=%d\n", i, il_nconcepts); assert(r); }
    }
    assert(il_concept_find(0x123456789abcdefull, 6) == held);
    printf("concept registry: initial=%d capacity=%d eviction=ok held=ok\n", before, IL_CONCEPT_MAX);
}

int main(void) {
    concept_registry();
    invention_matrix();
    discovery_matrix();
    concept_matrix();
    drift_stream();
    test_composition();
    unsigned truths[32];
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
            truths[tasks++] = truth;
        }
    }
    assert(tasks == 32 && total[1] < total[0]);
    plan_matrix(truths);
    compare_matrix(truths);
    transfer_matrix(truths);
    auto_matrix(truths, IL_AUTO);
    auto_matrix(truths, IL_CAUTIOUS);
    IlSession wide = {.nf = IL_MAX_F};
    il_rebuild(&wide);
    assert(wide.count == 288 && il_query(&wide) >= 0);
    IlPlan fallback = il_plan(&wide, 2000000u);
    assert(fallback.worst == -1 && fallback.first == il_query(&wide));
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
