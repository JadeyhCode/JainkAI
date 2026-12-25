/* induce.h — v0.11c 第一刀：从正/反例归纳布尔合取规则
 *
 * 输入：::glearn induce Q | + f1,f2 ; + f1,f3 ; - f1
 * 每个例子是一组特征；找最小合取（特征/负特征），覆盖全部正例且不含反例。
 * 找不到一致规则 => unknown(no_consistent_hypothesis)，不硬猜。
 * `AIP_NOLEARN=1` 消融。
 */
#ifndef AIP_INDUCE_H
#define AIP_INDUCE_H

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* v0.16c: the learner may be used without the Horn engine or graph store.
 * Only the declaration is visible here; the definition lives in the
 * translation unit that includes horn.h and ugraph.h first. */
struct IlSessionFwd;
typedef struct IlSessionFwd IlSessionFwd;

/* v0.16c: optional bridge to the Horn engine and the typed graph. The
 * implementation lives in learnbridge.h, which is included after ugraph.h.
 * learn.h alone must stay independent of both. */
typedef void (*IlExportHook)(const char *text);
static IlExportHook il_export_hook;
typedef int (*IlIngestHook)(const char *task, void *dst);
static IlIngestHook il_ingest_hook;
typedef int (*IlGraphHook)(const char *task, const char *rel, void *dst);
static IlGraphHook il_graph_hook;
typedef void (*IlConceptHook)(const char *op, void *payload);
static IlConceptHook il_concept_hook;
typedef void (*IlSdrHook)(const char *arg);
static IlSdrHook il_sdr_hook;

/* v0.16c: the bridge is optional. Registering it is the only way the
 * learner can touch the Horn store or the typed graph. */
static inline void il_export_install(IlExportHook hook) {
    il_export_hook = hook;
}
static inline void il_ingest_install(IlIngestHook hook) {
    il_ingest_hook = hook;
}
static inline void il_graph_install(IlGraphHook hook) {
    il_graph_hook = hook;
}
static inline void il_concept_install(IlConceptHook hook) {
    il_concept_hook = hook;
}
static inline void il_sdr_install(IlSdrHook hook) {
    il_sdr_hook = hook;
}

#define IL_MAX_EX 32
#define IL_MAX_F 12
#define IL_LEN 24

typedef struct { int n; char f[IL_MAX_F][IL_LEN]; } IlEx;
typedef struct {
    IlEx pos[IL_MAX_EX], neg[IL_MAX_EX];
    int np, nn;
    char feat[IL_MAX_F][IL_LEN]; int nf;
} IlData;

static inline int learn_enabled(void) {
    const char *e = getenv("AIP_NOLEARN");
    return !(e && *e && strcmp(e, "0") != 0);
}
static inline void il_trim(char *s) {
    char *p = s; while (*p == ' ' || *p == '\t') p++;
    memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s); while (n && (s[n-1] == ' ' || s[n-1] == '\t')) s[--n] = 0;
}
static inline int il_has(const IlEx *e, const char *f) {
    for (int i = 0; i < e->n; ++i) if (strcmp(e->f[i], f) == 0) return 1;
    return 0;
}
static inline int il_feat(IlData *d, const char *f) {
    for (int i = 0; i < d->nf; ++i) if (strcmp(d->feat[i], f) == 0) return i;
    if (d->nf >= IL_MAX_F) return -1;
    snprintf(d->feat[d->nf], IL_LEN, "%s", f);
    return d->nf++;
}
static inline int il_ex(const char *s, IlEx *e, IlData *d) {
    memset(e, 0, sizeof *e);
    char buf[256]; snprintf(buf, sizeof buf, "%s", s); il_trim(buf);
    char *p = buf;
    while (*p && e->n < IL_MAX_F) {
        char *comma = strchr(p, ','); char item[IL_LEN];
        size_t n = comma ? (size_t)(comma - p) : strlen(p);
        if (n >= sizeof item) return 0;
        memcpy(item, p, n); item[n] = 0; il_trim(item);
        if (item[0]) { il_feat(d, item); snprintf(e->f[e->n++], IL_LEN, "%s", item); }
        if (!comma) break;
        p = comma + 1;
    }
    return e->n > 0;
}
static inline int il_covers(const IlEx *e, const char *f, int sign) {
    int has = il_has(e, f);
    return sign > 0 ? has : !has;
}
static inline int il_consistent(const IlData *d, const char *f, int sign) {
    for (int i = 0; i < d->np; ++i) if (!il_covers(&d->pos[i], f, sign)) return 0;
    for (int i = 0; i < d->nn; ++i) if (il_covers(&d->neg[i], f, sign)) return 0;
    return 1;
}

static inline int il_find(const IlData *d, char *out, size_t cap,
                          int fi[2], int sg[2], int *nl) {
    if (nl) *nl = 0;
    if (!d || d->np <= 0) return 0;   /* 没有正例不允许归纳 */
    for (int i = 0; i < d->nf; ++i)
        for (int sign = 1; sign >= -1; sign -= 2)
            if (il_consistent(d, d->feat[i], sign)) {
                snprintf(out, cap, "%s%s(x)", sign < 0 ? "not " : "", d->feat[i]);
                if (fi) fi[0] = i;
                if (sg) sg[0] = sign;
                if (nl) *nl = 1;
                return 1;
            }
    for (int i = 0; i < d->nf; ++i)
        for (int si = 1; si >= -1; si -= 2)
            for (int j = 0; j < d->nf; ++j) {
                if (j == i) continue;
                for (int sj = 1; sj >= -1; sj -= 2) {
                    int ok = 1;
                    for (int p = 0; p < d->np && ok; ++p)
                        if (!il_covers(&d->pos[p], d->feat[i], si) || !il_covers(&d->pos[p], d->feat[j], sj)) ok = 0;
                    for (int q = 0; q < d->nn && ok; ++q)
                        if (il_covers(&d->neg[q], d->feat[i], si) && il_covers(&d->neg[q], d->feat[j], sj)) ok = 0;
                    if (ok) {
                        snprintf(out, cap, "%s%s(x), %s%s(x)",
                                 si < 0 ? "not " : "", d->feat[i], sj < 0 ? "not " : "", d->feat[j]);
                        if (fi) { fi[0] = i; fi[1] = j; }
                        if (sg) { sg[0] = si; sg[1] = sj; }
                        if (nl) *nl = 2;
                        return 1;
                    }
                }
            }
    return 0;
}

static inline int il_parse(const char *text, IlData *d) {
    memset(d, 0, sizeof *d);
    const char *s = text;
    while (s && *s) {
        const char *semi = strchr(s, ';'); char item[256];
        size_t n = semi ? (size_t)(semi - s) : strlen(s);
        if (n >= sizeof item) break;
        memcpy(item, s, n); item[n] = 0; il_trim(item);
        if (item[0] == '+' || item[0] == '-') {
            int sign = item[0] == '+';
            IlEx e;
            if (il_ex(item + 1, &e, d)) {
                if (sign && d->np < IL_MAX_EX) d->pos[d->np++] = e;
                if (!sign && d->nn < IL_MAX_EX) d->neg[d->nn++] = e;
            }
        }
        if (!semi) break;
        s = semi + 1;
    }
    return d->np > 0;
}

static inline int il_rule_ok(const IlData *d, const IlEx *e, const int fi[2], const int sg[2], int nl) {
    for (int l = 0; l < nl; ++l)
        if (!il_covers(e, d->feat[fi[l]], sg[l])) return 0;
    return 1;
}

/* v0.16c: active learning, same signed one/two-literal space as il_find.
 * Bit i denotes feature i. Keep observations rather than destructively
 * pruning rules: a corrected label can revive an earlier hypothesis. */
typedef struct { unsigned mask, value; } IlHyp;
#define IL_ATOMS (2 * IL_MAX_F * IL_MAX_F)
#define IL_PAIRS (IL_ATOMS * (IL_ATOMS - 1) / 2)
typedef struct { unsigned short a, b; } IlPair;
#define IL_HISTORY 8
typedef struct {
    unsigned long long episode;
    unsigned mask;
    int expected, observed;
} IlTrial;
typedef struct {
    char name[IL_LEN];
    int nf;
    /* v0.16c: 领域命名。fname[i] 是第 i 个原始位的名字，hname 是结论名。
     * 空字符串表示未命名，导出时退回 f<i>/holds 形式。 */
    char fname[IL_MAX_F][IL_LEN];
    char hname[IL_LEN];
    signed char label[1u << IL_MAX_F]; /* zero unknown, +/-1 observed */
    int derived, frozen_feature;
    unsigned long long concept_bits; /* snapshot, indexed by raw input, nf <= 6 */
    IlHyp live[IL_ATOMS];
    IlPair pairs[IL_PAIRS];
    int compose, paired;
    int prior_terms, automatic;
    IlHyp prior[2]; /* copied rule, never evidence */
    unsigned long long episode, pending_source;
    unsigned pending_mask;
    int pending_expected, guided;
    IlTrial history[IL_HISTORY];
    unsigned cursor;
    int count;
} IlSession;

static inline int il_match(IlHyp h, unsigned x) {
    return (x & h.mask) == h.value;
}

/* An OR of two signed conjunctions depends on at most four bits. Canonicalize
 * by truth table on those bits so equivalent programs get just one vote.
 * An inessential bit can only yield a tautology or a single conjunction:
 * fixing it to falsify one term leaves at most the other term. */
static inline unsigned il_pair_key(IlHyp a, IlHyp b) {
    unsigned mask = a.mask | b.mask, table = 0, row = 0, x = 0;
    do {
        if (il_match(a, x) || il_match(b, x)) table |= 1u << row;
        ++row;
        x = (x - mask) & mask;
    } while (x);
    if (table == (1u << row) - 1u) return 1u; /* constant true, no support bits */
    for (unsigned bit = 1; bit < row; bit <<= 1) {
        unsigned k = 0;
        for (; k < row; ++k)
            if (((table >> k) ^ (table >> (k ^ bit))) & 1u) break;
        if (k == row) return 0;
    }
    return (mask << 16) | table;
}

static inline void il_compose(IlSession *s, int atoms) {
    unsigned short eligible[IL_ATOMS];
    unsigned positives[1u << IL_MAX_F];
    int ne = 0, np = 0;
    for (unsigned x = 0; x < (1u << s->nf); ++x)
        if (s->label[x] > 0) positives[np++] = x;
    if (!np) return;
    /* Both terms must reject every negative; together they cover all positives. */
    for (int i = 0; i < atoms; ++i) {
        unsigned x = 0;
        for (; x < (1u << s->nf); ++x)
            if (s->label[x] < 0 && il_match(s->live[i], x)) break;
        if (x == (1u << s->nf)) eligible[ne++] = (unsigned short)i;
    }
    /* At most 41328 pairs. Scratch is reused by the single-threaded CLI. */
    static unsigned keys[65536];
    memset(keys, 0, sizeof keys);
    for (int i = 0; i < ne; ++i) for (int j = i + 1; j < ne; ++j) {
        IlHyp a = s->live[eligible[i]], b = s->live[eligible[j]];
        int k = 0;
        for (; k < np; ++k)
            if (!il_match(a, positives[k]) && !il_match(b, positives[k])) break;
        if (k != np) continue;
        unsigned key = il_pair_key(a, b);
        if (!key) continue;
        unsigned slot = ((key * 2654435761u) >> 16) & 65535u;
        while (keys[slot] && keys[slot] != key) slot = (slot + 1) & 65535u;
        if (keys[slot]) continue;
        keys[slot] = key;
        s->pairs[s->count++] = (IlPair){eligible[i], eligible[j]};
    }
    s->paired = s->count > 0;
}

static inline unsigned il_features(const IlSession *s, unsigned x) {
    if (!s->derived) return x;
    return x | ((unsigned)((s->concept_bits >> x) & 1u) << s->nf);
}

/* Dependent features create aliases. Keep a single vote per behavior on
 * realizable raw inputs; never ask the user for an invented feature bit. */
static inline void il_unique_atoms(IlSession *s) {
    unsigned long long tables[IL_ATOMS];
    int keep = 0;
    for (int i = 0; i < s->count; ++i) {
        unsigned long long table = 0;
        for (unsigned x = 0; x < (1u << s->nf); ++x)
            if (il_match(s->live[i], il_features(s, x))) table |= 1ull << x;
        int j = 0;
        while (j < keep && tables[j] != table) ++j;
        if (j == keep) {
            tables[keep] = table;
            s->live[keep++] = s->live[i];
        }
    }
    s->count = keep;
}

static inline void il_rebuild(IlSession *s) {
    s->paired = 0;
    if (s->frozen_feature) {
        unsigned bit = 1u << s->nf;
        s->live[0] = (IlHyp){bit, bit};
        s->count = 1;
        return;
    }
    s->count = 0;
    int width = s->nf + s->derived;
    for (int i = 0; i < width; ++i) {
        unsigned a = 1u << i;
        for (int j = i; j < width; ++j) {
            unsigned b = 1u << j;
            for (int k = 0; k < (i == j ? 2 : 4); ++k)
                s->live[s->count++] = (IlHyp){a | b, (k & 1 ? a : 0) | (k & 2 ? b : 0)};
        }
    }
    if (s->derived) il_unique_atoms(s);
    int atoms = s->count;
    IlHyp original[IL_ATOMS];
    if (s->compose) memcpy(original, s->live, (size_t)atoms * sizeof *original);
    for (unsigned x = 0; x < (1u << s->nf) && s->count; ++x) {
        if (!s->label[x]) continue;
        int keep = 0;
        for (int i = 0; i < s->count; ++i) {
            IlHyp h = s->live[i];
            if (il_match(h, il_features(s, x)) == (s->label[x] > 0))
                s->live[keep++] = h;
        }
        s->count = keep;
    }
    if (!s->count && s->compose) {
        memcpy(s->live, original, (size_t)atoms * sizeof *original);
        il_compose(s, atoms);
    }
}

static inline int il_vote_at(const IlSession *s, int i, unsigned x) {
    if (!s->paired) return il_match(s->live[i], il_features(s, x));
    IlPair p = s->pairs[i];
    return il_match(s->live[p.a], x) || il_match(s->live[p.b], x);
}

static inline int il_votes(const IlSession *s, unsigned x) {
    int yes = 0;
    for (int i = 0; i < s->count; ++i) yes += il_vote_at(s, i, x);
    return yes;
}

static inline int il_extract(IlSession *dst, const IlSession *src) {
    if (dst->nf || !src || !src->derived || src->frozen_feature || src->count != 1 ||
        src->nf < 1 || src->nf > 6) return 0;
    memset(dst, 0, sizeof *dst);
    dst->nf = src->nf;
    dst->derived = dst->frozen_feature = 1;
    dst->concept_bits = src->concept_bits;
    il_rebuild(dst);
    return 1;
}

static inline int il_derive(IlSession *dst, const IlSession *src) {
    if (dst->nf || !src || src->count != 1 || src->nf < 1 || src->nf > 6) return 0;
    unsigned long long bits = 0;
    for (unsigned x = 0; x < (1u << src->nf); ++x)
        if (il_votes(src, x)) bits |= 1ull << x;
    memset(dst, 0, sizeof *dst);
    dst->nf = src->nf;
    dst->derived = 1;
    dst->concept_bits = bits;
    il_rebuild(dst);
    return 1;
}

static inline int il_transfer(IlSession *dst, const IlSession *src) {
    if (src == dst || src->nf != dst->nf || src->count != 1 ||
        src->derived || (src->paired && !dst->compose)) return 0;
    dst->automatic = 0;
    dst->prior_terms = src->paired ? 2 : 1;
    dst->prior[0] = src->live[src->paired ? src->pairs[0].a : 0];
    if (src->paired) dst->prior[1] = src->live[src->pairs[0].b];
    return 1;
}

static inline int il_prior_yes(const IlSession *s, unsigned x) {
    return il_match(s->prior[0], x) || (s->prior_terms == 2 && il_match(s->prior[1], x));
}

static inline int il_prior_valid(const IlSession *s) {
    if (!s->prior_terms) return 0;
    for (unsigned x = 0; x < (1u << s->nf); ++x)
        if (s->label[x] && il_prior_yes(s, x) != (s->label[x] > 0)) return 0;
    return 1;
}

enum { IL_AUTO = 1, IL_CAUTIOUS = 2, IL_ADAPT = 3 };

/* Reliability belongs to the source, not the target. Only score a prediction
 * made before the answer arrived, at most once per source/target episode. */
static inline int il_trusted(const IlSession *src) {
    int n = 0, hits = 0;
    for (int i = 0; i < IL_HISTORY; ++i) {
        const IlTrial *t = &src->history[i];
        if (!t->observed) continue;
        ++n;
        hits += t->expected == t->observed;
    }
    return n >= 3 && 4 * hits >= 3 * n;
}

static inline void il_feedback(IlSession *dst, IlSession *tasks, size_t n,
                               unsigned x, int label) {
    if (dst->frozen_feature) return;
    for (size_t i = 0; i < n; ++i) {
        IlSession *src = &tasks[i];
        if (!src->episode || src == dst) continue;
        int recorded = 0;
        for (int k = 0; k < IL_HISTORY; ++k) {
            IlTrial *t = &src->history[k];
            if (t->episode != dst->episode) continue;
            recorded = 1;
            if (t->mask == x) t->observed = label;
        }
        if (!recorded && label && !dst->label[x] && dst->pending_source == src->episode &&
            dst->pending_mask == x) {
            src->history[src->cursor] = (IlTrial){dst->episode, x, dst->pending_expected, label};
            src->cursor = (src->cursor + 1) % IL_HISTORY;
        }
    }
    dst->pending_source = 0;
    /* If this task is itself used as a source, a counterexample or
     * retraction invalidates its previous reputation and outstanding bets. */
    if (dst->count == 1 && ((!label && dst->label[x]) ||
        (label && il_votes(dst, x) != (label > 0)))) {
        memset(dst->history, 0, sizeof dst->history);
        dst->cursor = 0;
        for (size_t i = 0; i < n; ++i)
            if (tasks[i].pending_source == dst->episode) tasks[i].pending_source = 0;
    }
    dst->label[x] = (signed char)label;
    il_rebuild(dst);
}

static inline int il_query(const IlSession *s) {
    int best = -1, gain = 0, tie = 0;
    /* Ask which experiment eliminates most rivals if the source transfers.
     * A contradiction immediately restores the minimax strategy. */
    int guided = il_prior_valid(s);
    int cautious = guided && (s->automatic == IL_CAUTIOUS ||
                               (s->automatic == IL_ADAPT && !s->guided));
    for (unsigned x = 0; x < (1u << s->nf) && s->count > 1; ++x) {
        if (s->label[x]) continue;
        int yes = il_votes(s, x), no = s->count - yes;
        if (!yes || !no) continue;
        int guaranteed = yes < no ? yes : no;
        int predicted = guided ? (il_prior_yes(s, x) ? no : yes) : 0;
        int score = guided && !cautious ? predicted : guaranteed;
        if (score > gain || (cautious && score == gain && predicted > tie)) {
            gain = score; tie = predicted; best = (int)x;
        }
        if (cautious) {
            if (gain == s->count / 2 && tie == s->count - gain) break;
        } else if (gain == (guided ? s->count - 1 : s->count / 2)) break;
    }
    return best;
}

/* A read-only two-question decision tree. Plan only over the current
 * version space: a later expansion to disjunctions invalidates this plan. */
typedef struct { int first, next[2], worst; } IlPlan;

static inline IlPlan il_plan(const IlSession *s, unsigned budget) {
    IlPlan best = {-1, {-1, -1}, -1};
    if (s->count < 2) return best;
    unsigned limit = 1u << s->nf, free_count = 0;
    for (unsigned x = 0; x < limit; ++x) free_count += !s->label[x];
    /* Bound work before starting. Avoid overflow for 12-bit paired tasks. */
    if (!free_count || budget / free_count / (free_count + 1) < (unsigned)s->count) {
        best.first = il_query(s);
        return best;
    }
    int best_first = s->count + 1;
    for (unsigned x = 0; x < limit; ++x) {
        if (s->label[x]) continue;
        int yes = il_votes(s, x);
        if (!yes || yes == s->count) continue;
        int size[2] = {s->count - yes, yes};
        int remaining[2] = {size[0], size[1]};
        int next[2] = {-1, -1};
        for (unsigned y = 0; y < limit; ++y) {
            if (x == y || s->label[y]) continue;
            int positive[2] = {0, 0};
            for (int i = 0; i < s->count; ++i)
                positive[il_vote_at(s, i, x)] += il_vote_at(s, i, y);
            for (int b = 0; b < 2; ++b) {
                int other = size[b] - positive[b];
                int worst = positive[b] > other ? positive[b] : other;
                if (worst < remaining[b]) { remaining[b] = worst; next[b] = (int)y; }
            }
        }
        int worst = remaining[0] > remaining[1] ? remaining[0] : remaining[1];
        int first = size[0] > size[1] ? size[0] : size[1];
        if (best.first < 0 || worst < best.worst || (worst == best.worst && first < best_first)) {
            best = (IlPlan){(int)x, {next[0], next[1]}, worst};
            best_first = first;
        }
    }
    return best;
}

/* Reconsider sources on each query. Never transfer labels. Distinct tasks
 * with the same truth function are a single alternative, not extra votes. */
static inline int il_auto_query(IlSession *dst, const IlSession *tasks, size_t n,
                                const char **selected) {
    *selected = "none";
    dst->prior_terms = 0;
    dst->pending_source = 0;
    dst->guided = 0;
    if (dst->count <= 1) return -1;
    int observed = 0;
    for (unsigned x = 0; x < (1u << dst->nf); ++x) observed += dst->label[x] != 0;
    if (!observed) return il_query(dst);
    const IlSession *choice = NULL;
    for (size_t i = 0; i < n; ++i) {
        const IlSession *src = &tasks[i];
        if (src == dst || src->nf != dst->nf || src->count != 1 || src->derived ||
            (src->paired && !dst->compose)) continue;
        int consistent = 1;
        for (unsigned x = 0; x < (1u << dst->nf); ++x)
            if (dst->label[x] && il_votes(src, x) != (dst->label[x] > 0)) {
                consistent = 0; break;
            }
        if (!consistent) continue;
        if (choice) {
            for (unsigned x = 0; x < (1u << dst->nf); ++x)
                if (il_votes(src, x) != il_votes(choice, x)) {
                    *selected = "ambiguous";
                    return il_query(dst);
                }
            if (strcmp(src->name, choice->name) >= 0) continue;
        }
        choice = src;
    }
    int mode = dst->automatic;
    if (choice && il_transfer(dst, choice)) {
        dst->automatic = mode;
        *selected = choice->name;
        if (mode == IL_ADAPT) {
            dst->guided = il_trusted(choice);
            int x = il_query(dst);
            if (x >= 0) {
                dst->pending_source = choice->episode;
                dst->pending_mask = (unsigned)x;
                dst->pending_expected = il_prior_yes(dst, (unsigned)x) ? 1 : -1;
            }
            return x;
        }
    }
    return il_query(dst);
}

/* Store outcomes oldest first, never transient task IDs or pending bets. */
static inline int il_save_session(const IlSession *s, const char *path) {
    if (s->derived && (s->nf < 1 || s->nf > 6 || s->compose)) return 0;
    FILE *f = fopen(path, "wbx");
    if (!f) return 0;
    int version = s->frozen_feature ? 4 : s->derived ? 3 : 2;
    int ok = fprintf(f, "IL%d %s %d %d\n", version, s->name, s->nf, s->compose) > 0;
    for (unsigned x = 0; ok && x < (1u << s->nf); ++x)
        ok = fputc("-?+"[s->label[x] + 1], f) != EOF;
    if (ok) ok = fputs("\nTRUST ", f) >= 0;
    for (unsigned i = 0; ok && i < IL_HISTORY; ++i) {
        const IlTrial *t = &s->history[(s->cursor + i) % IL_HISTORY];
        ok = fputc(!t->observed ? '?' : t->observed == t->expected ? 'H' : 'M', f) != EOF;
    }
    if (ok && s->derived) {
        ok = fputs("\nCONCEPT ", f) >= 0;
        for (unsigned x = 0; ok && x < (1u << s->nf); ++x)
            ok = fputc((s->concept_bits >> x) & 1ull ? '1' : '0', f) != EOF;
    }
    if (ok) ok = fputs("\nEND\n", f) >= 0;
    return fclose(f) == 0 && ok;
}

static inline int il_load_session(IlSession *slot, const char *name, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char header[64], canonical[64], saved[IL_LEN];
    signed char labels[1u << IL_MAX_F];
    IlTrial history[IL_HISTORY] = {0};
    unsigned long long concept_bits = 0;
    int nf, compose;
    size_t len = 0;
    for (int c; (c = fgetc(f)) != '\n'; ) {
        if (c == EOF || !c || len + 1 >= sizeof header) goto invalid;
        header[len++] = (char)c;
    }
    header[len] = 0;
    int version;
    if (sscanf(header, "IL%1d %23s %2d %1d", &version, saved, &nf, &compose) != 4 ||
        version < 1 || version > 4 || (version >= 3 && (nf > 6 || compose)) ||
        strcmp(name, saved) || nf < 1 || nf > IL_MAX_F || (compose != 0 && compose != 1)) goto invalid;
    snprintf(canonical, sizeof canonical, "IL%d %s %d %d", version, saved, nf, compose);
    if (strcmp(header, canonical)) goto invalid;
    for (unsigned x = 0; x < (1u << nf); ++x) {
        int c = fgetc(f);
        if (c != '-' && c != '?' && c != '+') goto invalid;
        if (version == 4 && c != '?') goto invalid;
        labels[x] = c == '?' ? 0 : c == '+' ? 1 : -1;
    }
    if (version >= 2) {
        for (const char *p = "\nTRUST "; *p; ++p) if (fgetc(f) != *p) goto invalid;
        for (int i = 0; i < IL_HISTORY; ++i) {
            int c = fgetc(f);
            if (c != '?' && c != 'H' && c != 'M') goto invalid;
            if (version == 4 && c != '?') goto invalid;
            /* Detached outcomes use reserved episode zero and a normalized sign. */
            history[i].expected = 1;
            history[i].observed = c == '?' ? 0 : c == 'H' ? 1 : -1;
        }
    }
    if (version >= 3) {
        for (const char *p = "\nCONCEPT "; *p; ++p) if (fgetc(f) != *p) goto invalid;
        for (unsigned x = 0; x < (1u << nf); ++x) {
            int c = fgetc(f);
            if (c != '0' && c != '1') goto invalid;
            if (c == '1') concept_bits |= 1ull << x;
        }
    }
    for (const char *p = "\nEND\n"; *p; ++p) if (fgetc(f) != *p) goto invalid;
    if (fgetc(f) != EOF || ferror(f)) goto invalid;
    if (fclose(f)) return 0;
    memset(slot, 0, sizeof *slot);
    strcpy(slot->name, saved);
    slot->nf = nf;
    slot->compose = compose;
    slot->derived = version >= 3;
    slot->frozen_feature = version == 4;
    slot->concept_bits = concept_bits;
    memcpy(slot->label, labels, 1u << nf);
    memcpy(slot->history, history, sizeof history);
    il_rebuild(slot);
    return 1;
invalid:
    fclose(f);
    return 0;
}

/* Evaluate two complete question trees on exactly the same live rules.
 * Work lists contain hypothesis indices only: no simulated observations
 * are written to either task. A branch that contradicts the source uses
 * independent minimax selection from then on. */
#define IL_COMPARE_MAX 128
typedef struct { int low, high, wins, losses, cold, guided; } IlGain;
static inline int il_cost_tree(const IlSession *s, const IlSession *src, int *ids,
                               int n, int depth, int *cost, unsigned *budget) {
    if (n == 1) { cost[ids[0]] = depth; return 1; }
    int best = -1, score = 0;
    for (unsigned x = 0; x < (1u << s->nf); ++x) {
        if (s->label[x]) continue;
        if (*budget < (unsigned)n) return 0;
        *budget -= (unsigned)n;
        int yes = 0;
        for (int i = 0; i < n; ++i) yes += il_vote_at(s, ids[i], x);
        int no = n - yes;
        if (!yes || !no) continue;
        int gain = src ? (il_votes(src, x) ? no : yes) : (yes < no ? yes : no);
        if (gain > score) { score = gain; best = (int)x; }
        if (score == (src ? n - 1 : n / 2)) break;
    }
    if (best < 0) return 0;
    int split = 0;
    for (int i = 0; i < n; ++i) if (!il_vote_at(s, ids[i], (unsigned)best)) {
        int tmp = ids[split]; ids[split++] = ids[i]; ids[i] = tmp;
    }
    int positive = src && il_votes(src, (unsigned)best);
    return il_cost_tree(s, positive ? NULL : src, ids, split, depth+1, cost, budget) &&
           il_cost_tree(s, positive ? src : NULL, ids+split, n-split, depth+1, cost, budget);
}

static inline const char *il_compare(const IlSession *s, const IlSession *src,
                                     unsigned budget, IlGain *out) {
    *out = (IlGain){0};
    if (!src || s == src || src->count != 1 || src->nf != s->nf || src->derived ||
        (src->paired && !s->compose)) return "incompatible";
    if (!s->count) return "conflict";
    if (s->count > IL_COMPARE_MAX) return "budget";
    for (unsigned x = 0; x < (1u << s->nf); ++x)
        if (s->label[x] && il_votes(src, x) != (s->label[x] > 0)) return "rejected";
    int ids[IL_COMPARE_MAX], cold[IL_COMPARE_MAX], guided[IL_COMPARE_MAX];
    for (int i = 0; i < s->count; ++i) ids[i] = i;
    if (!il_cost_tree(s, NULL, ids, s->count, 0, cold, &budget) ||
        !il_cost_tree(s, src, ids, s->count, 0, guided, &budget)) return "budget";
    for (int i = 0; i < s->count; ++i) {
        int delta = cold[i] - guided[i];
        if (!i || delta < out->low) out->low = delta;
        if (!i || delta > out->high) out->high = delta;
        out->wins += delta > 0;
        out->losses += delta < 0;
        out->cold += cold[i]; out->guided += guided[i];
    }
    return "ok";
}

/* Compare all candidate concepts on realizable inputs. A pending query is
 * advice only: leave the target intact until all surviving predictions agree. */
typedef struct { int count, query; const char *source; } IlDiscovery;

static inline IlDiscovery il_discover(IlSession *dst, const IlSession *pool, size_t n) {
    IlDiscovery result = {0, -1, NULL};
    if (dst->nf < 1 || dst->nf > 6 || dst->count || dst->compose || n > 8) return result;
    unsigned long long outcomes[8 * IL_ATOMS];
    const IlSession *choice = NULL;
    unsigned limit = 1u << dst->nf;
    for (size_t j = 0; j < n; ++j) {
        const IlSession *src = pool + j;
        if (src == dst || src->nf != dst->nf || src->count != 1) continue;
        IlSession trial = {0};
        if (!il_derive(&trial, src)) continue;
        memcpy(trial.label, dst->label, limit);
        il_rebuild(&trial);
        if (!trial.count) continue;
        if (!choice || strcmp(src->name, choice->name) < 0) choice = src;
        for (int i = 0; i < trial.count; ++i) {
            unsigned long long bits = 0;
            for (unsigned x = 0; x < limit; ++x)
                if (il_vote_at(&trial, i, x)) bits |= 1ull << x;
            int k = 0;
            while (k < result.count && outcomes[k] != bits) ++k;
            if (k == result.count) outcomes[result.count++] = bits;
        }
    }
    if (result.count == 1) {
        /* Copy only the source concept, never its labels or the simulated
         * target answers. Later feedback still rebuilds from observations. */
        dst->concept_bits = 0;
        for (unsigned x = 0; x < limit; ++x)
            if (il_votes(choice, x)) dst->concept_bits |= 1ull << x;
        dst->derived = 1;
        dst->pending_source = 0;
        il_rebuild(dst);
        result.source = choice->name;
    } else if (result.count > 1) {
        int best = 0;
        for (unsigned x = 0; x < limit; ++x) {
            if (dst->label[x]) continue;
            int yes = 0;
            for (int k = 0; k < result.count; ++k) yes += (int)((outcomes[k] >> x) & 1ull);
            int no = result.count - yes;
            int gain = yes < no ? yes : no;
            if (gain > best) { best = gain; result.query = (int)x; }
        }
    }
    return result;
}

/* Synthesize a two-input truth function, optionally gated by a third
 * signed literal. Search from observations alone, not an existing pool.
 * At six bits: 15 pairs * 16 tables * (1 + 2*4 gates) = 2160 programs.
 * Include projections, constants, and both polarities so adopting a
 * concept cannot introduce an untested raw or negated alternative. */
static inline IlDiscovery il_invent(IlSession *s) {
    IlDiscovery d = {0, -1, NULL};
    if (s->nf < 2 || s->nf > 6 || s->compose || s->derived) return d;
    unsigned long long rows[6] = {0}, known = 0, positive = 0, domain = 0;
    unsigned long long outputs[2160], chosen = 0;
    unsigned limit = 1u << s->nf;
    for (unsigned x = 0; x < limit; ++x) {
        unsigned long long bit = 1ull << x;
        domain |= bit;
        if (s->label[x]) known |= bit;
        if (s->label[x] > 0) positive |= bit;
        for (int i = 0; i < s->nf; ++i) if (x & (1u << i)) rows[i] |= bit;
    }
    for (int a = 0; a < s->nf; ++a) for (int b = a+1; b < s->nf; ++b) {
        unsigned long long cell[4] = {domain & ~(rows[a] | rows[b]), rows[a] & ~rows[b],
                                      rows[b] & ~rows[a], rows[a] & rows[b]};
        for (unsigned f = 0; f < 16; ++f) {
            unsigned long long feature = 0;
            for (int j = 0; j < 4; ++j) if (f & (1u << j)) feature |= cell[j];
            for (int g = -1; g < 2*s->nf; ++g) {
                if (g >= 0 && (g/2 == a || g/2 == b)) continue;
                unsigned long long out = feature;
                if (g >= 0) out &= (g & 1) ? rows[g/2] : ~rows[g/2];
                if ((out & known) != positive) continue;
                int k = 0;
                while (k < d.count && outputs[k] != out) ++k;
                if (k != d.count) continue;
                if (!d.count) chosen = feature;
                outputs[d.count++] = out;
            }
        }
    }
    if (d.count == 1) {
        if (s->count != 1) {
            s->derived = 1;
            s->concept_bits = chosen;
            s->pending_source = 0;
            il_rebuild(s);
        }
        d.source = s->derived ? "synthesized" : "raw";
    } else if (d.count > 1) {
        int best = 0;
        for (unsigned x = 0; x < limit; ++x) {
            if (s->label[x]) continue;
            int yes = 0;
            for (int k = 0; k < d.count; ++k) yes += (int)((outputs[k] >> x) & 1ull);
            int no = d.count - yes, gain = yes < no ? yes : no;
            if (gain > best) { best = gain; d.query = (int)x; }
        }
    }
    return d;
}

static IlSession il_tasks[8];
static unsigned long long il_episode;

/* v0.16c：自主概念注册表。
 * 概念 = 输入空间上的一个布尔位表，按行为（真值表）去重；
 * 名称由注册表按序分配，稳定且可复用。持有者引用计数用于淘汰长期无用概念。
 * 概念本身不携带答案标签，也不自动进入任何任务。 */
#define IL_CONCEPT_MAX 32
typedef struct {
    char name[IL_LEN];
    int nf;
    unsigned long long bits;
    int uses, hits;
    unsigned long long created, last_used;
} IlConcept;
static IlConcept il_concepts[IL_CONCEPT_MAX];
static int il_nconcepts = 0;
static unsigned long long il_clock = 0;

static inline unsigned long long il_concept_bits(const IlHyp *h, int nf) {
    unsigned long long b = 0;
    for (unsigned i = 0; i < (1u << nf); ++i)
        if (il_match(*h, i)) b |= 1ull << i;
    return b;
}

static inline IlConcept *il_concept_find(unsigned long long bits, int nf) {
    for (int i = 0; i < il_nconcepts; ++i)
        if (il_concepts[i].nf == nf && il_concepts[i].bits == bits) return &il_concepts[i];
    return NULL;
}

static inline IlConcept *il_concept_by_name(const char *name) {
    if (!name || !*name) return NULL;
    for (int i = 0; i < il_nconcepts; ++i)
        if (!strcmp(il_concepts[i].name, name)) return &il_concepts[i];
    return NULL;
}

/* 容量满时淘汰最久未用且无持有者的概念；全被持有则拒绝新增。 */
static inline IlConcept *il_concept_register(unsigned long long bits, int nf) {
    if (nf < 1 || nf > 6) return NULL;
    IlConcept *c = il_concept_find(bits, nf);
    if (c) {
        /* 持有者复用不刷新最后使用时间：否则持有者能永久冻结旧概念的淘汰顺序。 */
        if (c->uses == 0) c->last_used = ++il_clock;
        c->uses++;
        return c;
    }
    int slot = -1;
    if (il_nconcepts < IL_CONCEPT_MAX) slot = il_nconcepts++;
    else {
        unsigned long long oldest = ~0ull;
        for (int i = 0; i < il_nconcepts; ++i) {
            if (il_concepts[i].uses > 0 || il_concepts[i].bits == bits ||
                il_concepts[i].nf != nf) continue;
            /* 创建时间更早者优先淘汰，避免高频复用冻结旧概念。 */
            if (il_concepts[i].created < oldest) { oldest = il_concepts[i].created; slot = i; }
        }
        /* 若被选槽位与请求同行为，尝试另找一个不同行为的可淘汰槽位。 */
        if (slot >= 0 && il_concepts[slot].bits == bits) {
            int alt = -1;
            for (int i = 0; i < il_nconcepts; ++i)
                if (il_concepts[i].uses == 0 && il_concepts[i].nf == nf &&
                    il_concepts[i].bits != bits) { alt = i; break; }
            slot = alt;
        }
        if (slot < 0) return NULL;
    }
    c = &il_concepts[slot];
    memset(c, 0, sizeof *c);
    snprintf(c->name, IL_LEN, "c%llu", ++il_clock);
    c->nf = nf; c->bits = bits; c->uses = 1;
    c->created = c->last_used = il_clock;
    if (il_concept_hook) il_concept_hook("save", c);
    return c;
}

/* 会话贡献一个新概念：来自 invent 的二元特征，或已识别任务的完整预测。
 * 返回注册名，NULL 表示未产生新概念。 */
static inline const char *il_contribute(const IlSession *s) {
    if (!s || !s->nf || s->nf > 6) return NULL;
    unsigned long long bits = 0;
    if (s->derived) bits = s->concept_bits;
    else if (s->count == 1) bits = il_concept_bits(&s->live[0], s->nf);
    else return NULL;
    IlConcept *c = il_concept_register(bits, s->nf);
    return c ? c->name : NULL;
}

static inline void il_active(const char *arg) {
    if (arg && !strcmp(arg, "concepts")) {
        printf("[glearn] concepts=%d", il_nconcepts);
        for (int i = 0; i < il_nconcepts; ++i)
            printf(" %s:%d:%d", il_concepts[i].name, il_concepts[i].nf, il_concepts[i].uses);
        putchar('\n');
        return;
    }
    char op[12], name[IL_LEN], number[16], sign[2], extra;
    int end = 0;
    if (sscanf(arg, "%11s %23s%n", op, name, &end) != 2 ||
        (arg[end] && arg[end] != ' ' && arg[end] != '\t')) goto bad;
    const char *rest = arg + end;
    rest += strspn(rest, " \t");
    IlSession *s = NULL, *free_slot = NULL;
    for (size_t i = 0; i < sizeof il_tasks / sizeof il_tasks[0]; ++i) {
        if (!il_tasks[i].nf) free_slot = &il_tasks[i];
        else if (!strcmp(il_tasks[i].name, name)) s = &il_tasks[i];
    }
    if (!strcmp(op, "fromgraph")) {
        if (!il_graph_hook) { puts("[glearn] fromgraph status=unavailable"); return; }
        if (s || !free_slot) { printf("[glearn] active status=%s\n", s ? "exists" : "full"); return; }
        memset(free_slot, 0, sizeof *free_slot);
        if (!il_graph_hook(name, *rest ? rest : NULL, (void *)free_slot)) {
            puts("[glearn] fromgraph status=missing"); return;
        }
        strcpy(free_slot->name, name);
        free_slot->episode = ++il_episode;
        printf("[glearn] active=%s live=%d status=%s", name, free_slot->count,
               !free_slot->count ? "conflict" : free_slot->count == 1 ? "identified" : "query");
        if (free_slot->count > 1) {
            int q = il_query(free_slot);
            if (q >= 0) printf(" mask=%d yes=%d", q, il_votes(free_slot, (unsigned)q));
        }
        putchar('\n');
        return;
    }
    if (!strcmp(op, "ingest")) {
        if (!il_ingest_hook) { puts("[glearn] ingest status=unavailable"); return; }
        if (s || !free_slot) { printf("[glearn] active status=%s\n", s ? "exists" : "full"); return; }
        char source[IL_LEN];
        snprintf(source, sizeof source, "%s", *rest ? rest : name);
        if (!strcmp(source, name)) {
            /* 同名：释放槽位让钩子直接写入，避免自命中 exists。 */
            memset(free_slot, 0, sizeof *free_slot);
        }
        memset(free_slot, 0, sizeof *free_slot);
        if (!il_ingest_hook(source, (void *)free_slot)) { puts("[glearn] ingest status=missing"); return; }
        strcpy(free_slot->name, name);
        free_slot->episode = ++il_episode;
        printf("[glearn] active=%s live=%d status=%s", name, free_slot->count,
               !free_slot->count ? "conflict" : free_slot->count == 1 ? "identified" : "query");
        if (free_slot->count > 1) {
            int q = il_query(free_slot);
            if (q >= 0) printf(" mask=%d yes=%d", q, il_votes(free_slot, (unsigned)q));
        }
        putchar('\n');
        return;
    }
    if (!strcmp(op, "export") || !strcmp(op, "verify")) {
        if (!il_export_hook) { puts("[glearn] export status=unavailable"); return; }
        il_export_hook(arg);
        return;
    }
    if (!strcmp(op, "invent") && !*rest) {
        if (!s) { puts("[glearn] active status=missing"); return; }
        if (s->nf < 2 || s->nf > 6 || s->compose || s->derived) {
            puts("[glearn] active status=incompatible"); return;
        }
        IlDiscovery d = il_invent(s);
        printf("[glearn] active=%s invent=%s behaviors=%d", name,
               d.source ? d.source : d.count ? "query" : "none", d.count);
        if (d.query >= 0) printf(" mask=%d", d.query);
        if (d.source) {
            /* 只登记"新发明"的概念；原始合取不算新概念，不污染体系。 */
            if (!strcmp(d.source, "synthesized")) {
                const char *cn = il_contribute(s);
                if (cn) printf(" concept=%s", cn);
            }
        }
        putchar('\n');
        return;
    }
    /* v0.17pre：让旧的 active 接口也能用新的 SDR 学习主体。
     * 不建任务、不占布尔位；直接读写全局 SDR 联想记忆与概念层。 */
    if (!strcmp(op, "sdrteach") || !strcmp(op, "sdrpredict") || !strcmp(op, "sdrmode")) {
        if (il_sdr_hook) { il_sdr_hook(arg); return; }
        puts("[glearn] sdr status=unavailable");
        return;
    }
    if (!strcmp(op, "discover") && !*rest) {
        if (!s) { puts("[glearn] active status=missing"); return; }
        if (s->nf > 6 || s->compose) { puts("[glearn] active status=incompatible"); return; }
        if (s->count) { puts("[glearn] active status=not_needed"); return; }
        IlDiscovery d = il_discover(s, il_tasks, sizeof il_tasks / sizeof il_tasks[0]);
        printf("[glearn] active=%s discover=%s behaviors=%d", name,
               d.source ? "identified" : d.count ? "query" : "none", d.count);
        if (d.source) printf(" source=%s", d.source);
        if (d.query >= 0) printf(" mask=%d", d.query);
        putchar('\n');
        return;
    }
    if (!strcmp(op, "derive") || !strcmp(op, "extract")) {
        if (s || !free_slot) { printf("[glearn] active status=%s\n", s ? "exists" : "full"); return; }
        const IlSession *src = NULL;
        for (size_t i = 0; i < sizeof il_tasks / sizeof il_tasks[0]; ++i)
            if (il_tasks[i].nf && !strcmp(il_tasks[i].name, rest)) src = &il_tasks[i];
        int created = !strcmp(op, "extract") ? il_extract(free_slot, src) : il_derive(free_slot, src);
        if (!created) { puts("[glearn] active status=incompatible"); return; }
        IlConcept *c = il_concept_find(free_slot->concept_bits, free_slot->nf);
        if (c) { c->uses++; c->last_used = ++il_clock; }
        s = free_slot;
        strcpy(s->name, name);
        s->episode = ++il_episode;
        strcpy(op, "ask");
        rest = "";
    }
    if (!strcmp(op, "compare")) {
        if (!s) { puts("[glearn] active status=missing"); return; }
        const IlSession *src = NULL;
        for (size_t i = 0; i < sizeof il_tasks / sizeof il_tasks[0]; ++i)
            if (il_tasks[i].nf && !strcmp(il_tasks[i].name, rest)) src = &il_tasks[i];
        IlGain g;
        const char *status = il_compare(s, src, 2000000u, &g);
        printf("[glearn] active=%s compare=%s", name, status);
        if (!strcmp(status, "ok"))
            printf(" live=%d savings=%d..%d faster=%d slower=%d cold=%d guided=%d",
                   s->count, g.low, g.high, g.wins, g.losses, g.cold, g.guided);
        putchar('\n');
        return;
    }
    if (!strcmp(op, "transfer")) {
        if (!s) { puts("[glearn] active status=missing"); return; }
        if (!strcmp(rest, "-")) s->prior_terms = s->automatic = 0;
        else {
            const IlSession *src = NULL;
            for (size_t i = 0; i < sizeof il_tasks / sizeof il_tasks[0]; ++i)
                if (il_tasks[i].nf && !strcmp(il_tasks[i].name, rest)) src = &il_tasks[i];
            if (!src || !il_transfer(s, src)) { puts("[glearn] active status=incompatible"); return; }
        }
        s->pending_source = 0;
        strcpy(op, "ask");
        rest = "";
    }
    if (!strcmp(op, "save")) {
        if (!*rest) goto bad;
        printf("[glearn] active=%s status=%s\n", name,
               !s ? "missing" : il_save_session(s, rest) ? "saved" : "save_error");
        return;
    }
    if (!strcmp(op, "load")) {
        if (!*rest) goto bad;
        if (s || !free_slot) { printf("[glearn] active status=%s\n", s ? "exists" : "full"); return; }
        if (!il_load_session(free_slot, name, rest)) { puts("[glearn] active status=load_error"); return; }
        s = free_slot;
        s->episode = ++il_episode;
        strcpy(op, "ask"); /* report restored state without reinitializing it */
        rest = "";
    }
    if (!strcmp(op, "name") || !strcmp(op, "head")) {
        /* 这两条命令的参数是"位 + 名称"，不是数字掩码；单独解析。 */
        if (!s) { puts("[glearn] active status=missing"); return; }
        if (!strcmp(op, "name")) {
            unsigned bit = 0; char word[IL_LEN] = {0}; int used = 0;
            if (sscanf(rest, "%u %23s%n", &bit, word, &used) != 2 || rest[used] != 0) {
                puts("[glearn] active status=bad_args"); return;
            }
            if (bit >= (unsigned)s->nf) { puts("[glearn] active status=bad_bit"); return; }
            snprintf(s->fname[bit], IL_LEN, "%.23s", word);
            puts("[glearn] active status=named");
        } else {
            char word[IL_LEN] = {0}; int used = 0;
            if (sscanf(rest, "%23s%n", word, &used) != 1 || rest[used] != 0) {
                puts("[glearn] active status=bad_args"); return;
            }
            snprintf(s->hname, IL_LEN, "%.23s", word);
            puts("[glearn] active status=head");
        }
        return;
    }
    int fields = *rest ? 2 + sscanf(rest, "%15s %1s %c", number, sign, &extra) : 2;
    unsigned long x = 0;
    if (fields >= 3) {
        if (strspn(number, "0123456789") != strlen(number) || strlen(number) > 4) goto bad;
        x = strtoul(number, NULL, 10);
    }
    if (!strcmp(op, "new") || !strcmp(op, "compose")) {
        if (fields != 3 || !x || x > IL_MAX_F) goto bad;
        if (s || !free_slot) { printf("[glearn] active status=%s\n", s ? "exists" : "full"); return; }
        s = free_slot;
        s->episode = ++il_episode;
        strcpy(s->name, name);
        s->nf = (int)x;
        s->compose = !strcmp(op, "compose");
        il_rebuild(s);
    } else if (!s) { puts("[glearn] active status=missing"); return; }
    else if ((!strcmp(op, "auto") || !strcmp(op, "cautious") || !strcmp(op, "adapt")) && fields == 2) {
        s->automatic = !strcmp(op, "adapt") ? IL_ADAPT : !strcmp(op, "cautious") ? IL_CAUTIOUS : IL_AUTO;
    } else if (!strcmp(op, "drop") && fields == 2) {
        if (s->derived) {
            const IlConcept *c = il_concept_find(s->concept_bits, s->nf);
            if (c && c->uses > 0) ((IlConcept *)c)->uses--;
        }
        memset(s, 0, sizeof *s); puts("[glearn] active status=dropped"); return;
    } else if (!strcmp(op, "teach") && fields == 4 && x < (1u << s->nf) && strchr("+-?", sign[0])) {
        if (s->frozen_feature) { puts("[glearn] active status=read_only"); return; }
        il_feedback(s, il_tasks, sizeof il_tasks / sizeof il_tasks[0], (unsigned)x,
                    sign[0] == '?' ? 0 : sign[0] == '+' ? 1 : -1);
    } else if (!strcmp(op, "predict") && fields == 3 && x < (1u << s->nf)) {
        int yes = il_votes(s, (unsigned)x);
        printf("[glearn] active=%s predict=%s live=%d\n", name,
               !s->count ? "conflict" : !yes ? "-" : yes == s->count ? "+" : "unknown", s->count);
        return;
    } else if (!strcmp(op, "plan") && fields == 2) {
        IlPlan p = il_plan(s, 2000000u);
        printf("[glearn] active=%s plan=%s first=%d if_negative=%d if_positive=%d worst=%d\n",
               name, p.first < 0 ? "none" : p.worst < 0 ? "fallback" : "two",
               p.first, p.next[0], p.next[1], p.worst);
        return;
    } else if (strcmp(op, "ask") || fields != 2) goto bad;
    const char *selected = NULL;
    int next = s->automatic ? il_auto_query(s, il_tasks, sizeof il_tasks / sizeof il_tasks[0], &selected)
                            : il_query(s);
    printf("[glearn] active=%s live=%d status=%s", name, s->count,
           !s->count ? "conflict" : s->count == 1 ? "identified" : "query");
    if (next >= 0) printf(" mask=%d yes=%d", next, il_votes(s, (unsigned)next));
    if (s->paired) printf(" form=or");
    if (s->frozen_feature) printf(" feature=snapshot");
    else if (s->derived) printf(" feature=concept");
    if (s->prior_terms) printf(" prior=%s", il_prior_valid(s) ? "consistent" : "rejected");
    if (selected) printf(" auto=%s", selected);
    if (s->automatic == IL_CAUTIOUS) printf(" mode=cautious");
    if (s->automatic == IL_ADAPT) printf(" mode=adapt policy=%s",
        !s->prior_terms ? "independent" : s->guided ? "guided" : "cautious");
    putchar('\n');
    return;
bad:
    puts("[glearn] active: new|compose NAME N | name NAME BIT FEATURE | head NAME PREDICATE | derive|extract NAME SOURCE | teach NAME MASK +|-|? | ask|plan|discover|invent NAME | predict NAME MASK | auto|cautious|adapt NAME | compare NAME SOURCE | transfer NAME SOURCE|- | save|load|ingest NAME [PATH] | fromgraph NAME [REL] | concepts | concept NAME MASK | sdrteach <上下文> <下一项> | sdrpredict <上下文> | drop NAME");
}

static inline void learn_cmd(const char *arg) {
    if (!learn_enabled()) { printf("[glearn] 关（AIP_NOLEARN=1）\n"); return; }
    if (arg && !strncmp(arg, "active", 6) && (!arg[6] || arg[6] == ' ')) {
        const char *sub = arg + 6;
        while (*sub == ' ') sub++;
        if (!strcmp(sub, "concepts")) {
            printf("[glearn] concepts=%d", il_nconcepts);
            for (int i = 0; i < il_nconcepts; ++i)
                printf(" %s:%d:%d", il_concepts[i].name, il_concepts[i].nf, il_concepts[i].uses);
            putchar('\n');
            return;
        }
        if (!strcmp(sub, "concepts-save") || !strcmp(sub, "concepts-load")) {
            if (!il_concept_hook) { puts("[glearn] concepts status=unavailable"); return; }
            il_concept_hook(!strcmp(sub, "concepts-save") ? "save-all" : "load", NULL);
            return;
        }
        if (!strncmp(sub, "concept ", 8)) {
            char cname[IL_LEN] = {0}, mask[16] = {0};
            const char *p = sub + 8;
            if (sscanf(p, "%23s %15s", cname, mask) != 2 ||
                strspn(mask, "0123456789") != strlen(mask) || strlen(mask) > 4) {
                puts("[glearn] concept 用法：concept NAME MASK"); return;
            }
            unsigned x = (unsigned)strtoul(mask, NULL, 10);
            const IlConcept *c = il_concept_by_name(cname);
            if (!c || x >= (1u << c->nf)) { puts("[glearn] concept status=missing"); return; }
            printf("[glearn] concept=%s nf=%d uses=%d last=%llu value=%s\n",
                   c->name, c->nf, c->uses, c->last_used,
                   (c->bits >> x) & 1ull ? "1" : "0");
            return;
        }
        il_active(arg + 6); return;
    }
    int mode = 0;   /* 0 induce, 1 curve, 2 revise */
    if (arg && strncmp(arg, "induce ", 7) == 0) mode = 0;
    else if (arg && strncmp(arg, "curve ", 6) == 0) mode = 1;
    else if (arg && strncmp(arg, "revise ", 7) == 0) mode = 2;
    else if (arg && strncmp(arg, "cv ", 3) == 0) mode = 3;
    else if (arg && strncmp(arg, "tohorn ", 7) == 0) mode = 4;
    else { printf("[glearn] 用法：induce|curve|cv|tohorn|revise <谓词> | + f1,f2 ; - f1 [|| + hold ; - hold]\n"); return; }
    const char *q = arg + (mode == 1 ? 6 : mode == 3 ? 3 : 7);
    char buf[1024]; snprintf(buf, sizeof buf, "%s", q);
    char *bar = strchr(buf, '|'); if (!bar) { printf("[glearn] 缺 |\n"); return; }
    *bar = 0;
    char pred[IL_LEN]; snprintf(pred, sizeof pred, "%.23s", buf); il_trim(pred);
    char *sep = strstr(bar + 1, "||");
    IlData hold; memset(&hold, 0, sizeof hold);
    if (sep) { *sep = 0; il_parse(sep + 2, &hold); }
    IlData d;
    if (!il_parse(bar + 1, &d)) { printf("[glearn] 没有正例\n"); return; }

    char rule[128]; int fi[2] = {0,0}, sg[2] = {1,1}, nl = 0;
    int have = il_find(&d, rule, sizeof rule, fi, sg, &nl);
    if (mode == 0) {
        if (!have) { printf("[glearn] status=unknown reason=no_consistent_hypothesis pos=%d neg=%d\n", d.np, d.nn); return; }
        printf("[glearn] status=induced pred=%s rule=%s(x) :- %s\n", pred, pred, rule);
        printf("[glearn] pos=%d neg=%d\n", d.np, d.nn);
        return;
    }
    if (mode == 4) {
        if (!have) { printf("[glearn] horn=unknown reason=no_consistent_hypothesis\n"); return; }
        printf("[glearn] horn=%s(?x) :- ", pred);
        for (int l = 0; l < nl; ++l) {
            if (l) printf(", ");
            printf("%s%s(?x)", sg[l] < 0 ? "not " : "", d.feat[fi[l]]);
        }
        printf("\n");
        return;
    }
    if (mode == 3) {
        int total = d.np + d.nn, correct = 0, train_fail = 0;
        for (int holdp = 0; holdp < d.np; ++holdp) {
            IlData sub = d; sub.np = d.np - 1;
            for (int i = 0, k = 0; i < d.np; ++i) if (i != holdp) sub.pos[k++] = d.pos[i];
            char r[128]; int f2[2] = {0,0}, s2[2] = {1,1}, n2 = 0;
            if (!il_find(&sub, r, sizeof r, f2, s2, &n2)) { train_fail++; continue; }
            if (il_rule_ok(&sub, &d.pos[holdp], f2, s2, n2)) correct++;
        }
        for (int holdn = 0; holdn < d.nn; ++holdn) {
            IlData sub = d; sub.nn = d.nn - 1;
            for (int i = 0, k = 0; i < d.nn; ++i) if (i != holdn) sub.neg[k++] = d.neg[i];
            char r[128]; int f2[2] = {0,0}, s2[2] = {1,1}, n2 = 0;
            if (!il_find(&sub, r, sizeof r, f2, s2, &n2)) { train_fail++; continue; }
            if (!il_rule_ok(&sub, &d.neg[holdn], f2, s2, n2)) correct++;
        }
        printf("[glearn] cv folds=%d correct=%d acc=%.2f train_fail=%d\n",
               total, correct, total ? (double)correct / total : 0.0, train_fail);
        return;
    }
    if (mode == 1) {
        for (int k = 1; k <= d.np; ++k) {
            IlData sub = d; sub.np = k;
            char r[128]; int f2[2] = {0,0}, s2[2] = {1,1}, n2 = 0;
            int h = il_find(&sub, r, sizeof r, f2, s2, &n2);
            int correct = 0, total = d.np + d.nn;
            if (h) {
                for (int i = 0; i < d.np; ++i) if (il_rule_ok(&d, &d.pos[i], f2, s2, n2)) correct++;
                for (int i = 0; i < d.nn; ++i) if (!il_rule_ok(&d, &d.neg[i], f2, s2, n2)) correct++;
            }
            printf("[glearn] curve k=%d rule=%s acc=%.2f\n", k, h ? r : "none",
                   total ? (double)correct / total : 0.0);
        }
        return;
    }

    /* revise：先用训练集归纳，再用留出集否决；否决后把留出例并入重学 */
    if (!hold.np && !hold.nn) { printf("[glearn] revise 需要 || 后的留出例\n"); return; }
    if (!have) { printf("[glearn] status=unknown reason=no_consistent_hypothesis pos=%d neg=%d\n", d.np, d.nn); return; }
    int bad = 0;
    for (int i = 0; i < hold.np; ++i) if (!il_rule_ok(&d, &hold.pos[i], fi, sg, nl)) bad = 1;
    for (int i = 0; i < hold.nn; ++i) if (il_rule_ok(&d, &hold.neg[i], fi, sg, nl)) bad = 1;
    if (!bad) { printf("[glearn] status=accepted rule=%s(x) :- %s holdout=%d\n", pred, rule, hold.np + hold.nn); return; }
    printf("[glearn] status=rejected rule=%s(x) :- %s holdout=%d\n", pred, rule, hold.np + hold.nn);
    for (int i = 0; i < hold.np && d.np < IL_MAX_EX; ++i) d.pos[d.np++] = hold.pos[i];
    for (int i = 0; i < hold.nn && d.nn < IL_MAX_EX; ++i) d.neg[d.nn++] = hold.neg[i];
    if (!il_find(&d, rule, sizeof rule, fi, sg, &nl)) {
        printf("[glearn] status=revised rule=none reason=no_consistent_hypothesis\n"); return;
    }
    printf("[glearn] status=revised rule=%s(x) :- %s pos=%d neg=%d\n", pred, rule, d.np, d.nn);
}

#endif
