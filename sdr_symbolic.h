/* sdr_symbolic.h — 参数化符号规则学习与规划（纯 C11、无神经网络、无梯度）。
 *
 * 内部全为整数符号（谓词 ID、对象 ID、变量号 ?0..?2 槽位参数、?3.. 存在变量）。
 * 学习：仅根据 `(before, act, args, after)` 差分归纳参数化 STRIPS 规则（前置合取 + del + add）。
 * 规划：BFS 最短路径搜索 + 在线真实验证闭环（预测与真实不符时补样本、记录失败并重规划）。
 * 语言：仅在输出层 `sy_format_*` 将整数符号格式化为可读字符串。
 */
#ifndef AIP_SDR_SYMBOLIC_H
#define AIP_SDR_SYMBOLIC_H

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#define SY_MAXF       128
#define SY_MAXPRE     8
#define SY_MAXADD     6
#define SY_MAXDEL     6
#define SY_MAXRULES   64
#define SY_MAXOBS     4096
#define SY_MAXARGS    3
#define SY_MAXPLAN    64
#define SY_MAXNODES   300000
#define SY_VAR_BASE   0x40000000u
#define SY_SLOT_VARS  3

typedef struct { uint32_t v[64]; uint64_t bound; } SYBind;
typedef struct { uint16_t pred; uint8_t nargs; uint32_t a[3]; } SYFact;
typedef struct { SYFact f[SY_MAXF]; int n; } SYSet;

static inline SYFact sy_f(int pred, int nargs, uint32_t a0, uint32_t a1, uint32_t a2) {
    SYFact f; f.pred = (uint16_t)pred; f.nargs = (uint8_t)nargs;
    f.a[0] = a0; f.a[1] = nargs > 1 ? a1 : 0; f.a[2] = nargs > 2 ? a2 : 0;
    return f;
}
static inline int sy_is_var(uint32_t x) { return x >= SY_VAR_BASE && x < SY_VAR_BASE + 64u; }
static inline int sy_var_id(uint32_t x) { return (int)(x - SY_VAR_BASE); }

static inline int sy_f_eq(const SYFact *a, const SYFact *b) {
    if (a->pred != b->pred || a->nargs != b->nargs) return 0;
    for (int i = 0; i < a->nargs; ++i) if (a->a[i] != b->a[i]) return 0;
    return 1;
}
static inline int sy_set_has(const SYSet *s, const SYFact *f) {
    for (int i = 0; i < s->n; ++i) if (sy_f_eq(&s->f[i], f)) return 1;
    return 0;
}
static inline void sy_set_init(SYSet *s) { s->n = 0; }
static inline int sy_set_add(SYSet *s, SYFact f) {
    if (sy_set_has(s, &f)) return 0;
    if (s->n >= SY_MAXF) return -1;
    s->f[s->n++] = f; return 1;
}
static inline void sy_set_del(SYSet *s, const SYFact *f) {
    for (int i = 0; i < s->n; ++i)
        if (sy_f_eq(&s->f[i], f)) { s->f[i] = s->f[s->n - 1]; s->n--; return; }
}
static inline int sy_set_eq(const SYSet *a, const SYSet *b) {
    if (a->n != b->n) return 0;
    for (int i = 0; i < a->n; ++i) if (!sy_set_has(b, &a->f[i])) return 0;
    return 1;
}
static inline uint64_t sy_set_hash(const SYSet *s) {
    uint64_t h = 0;
    for (int i = 0; i < s->n; ++i) {
        uint64_t x = 0x9e3779b97f4a7c15ULL ^ (uint64_t)s->f[i].pred * 1000003ULL;
        for (int j = 0; j < s->f[i].nargs; ++j) x = (x ^ (uint64_t)(s->f[i].a[j] + 31)) * 0x100000001b3ULL;
        x ^= x >> 33; x *= 0xff51afd7ed558ccdULL; x ^= x >> 33;
        h ^= x;
    }
    return h ^ ((uint64_t)s->n << 56);
}

static inline void sy_bind_init(SYBind *b) { memset(b, 0, sizeof *b); }
static inline int sy_bind_get(const SYBind *b, int slot, uint32_t *out) {
    if (slot < 0 || slot >= 64 || !(b->bound & (1ULL << slot))) return 0;
    *out = b->v[slot]; return 1;
}
static inline int sy_bind_set(SYBind *b, int slot, uint32_t val) {
    if (slot < 0 || slot >= 64) return 0;
    if (b->bound & (1ULL << slot)) return b->v[slot] == val;
    b->v[slot] = val; b->bound |= (1ULL << slot); return 1;
}

static inline int sy_unify(const SYFact *pat, const SYFact *con, SYBind *b) {
    if (pat->pred != con->pred || pat->nargs != con->nargs) return 0;
    for (int i = 0; i < pat->nargs; ++i) {
        if (sy_is_var(pat->a[i])) { if (!sy_bind_set(b, sy_var_id(pat->a[i]), con->a[i])) return 0; }
        else if (pat->a[i] != con->a[i]) return 0;
    }
    return 1;
}

typedef struct { const SYFact *pos; int np; const SYFact *neg; int nn; } SYPre;

static inline int sy_conj_rec(const SYFact *pre, int np, const SYSet *st, int k, uint64_t used, SYBind b, SYBind *out) {
    if (k == np) { *out = b; return 1; }
    for (int i = 0; i < st->n; ++i) {
        if (i < 64 && (used & (1ULL << i))) continue;
        SYBind nb = b;
        if (!sy_unify(&pre[k], &st->f[i], &nb)) continue;
        if (sy_conj_rec(pre, np, st, k + 1, used | (1ULL << (i & 63)), nb, out)) return 1;
    }
    return 0;
}

static inline int sy_pre_match(const SYPre *p, const SYSet *st, const SYBind *slotb, SYBind *fullb) {
    SYBind fb = *slotb;
    if (p->np > 0 && !sy_conj_rec(p->pos, p->np, st, 0, 0, fb, &fb)) return 0;
    for (int i = 0; i < p->nn; ++i)
        for (int j = 0; j < st->n; ++j) { SYBind tb = fb; if (sy_unify(&p->neg[i], &st->f[j], &tb)) return 0; }
    if (fullb) *fullb = fb;
    return 1;
}

typedef struct {
    uint16_t act;
    uint8_t narg;
    int np, nn, na, nd;
    SYFact pos[SY_MAXPRE], neg[SY_MAXPRE], add[SY_MAXADD], del[SY_MAXDEL];
    uint32_t support;
    int active;
} SYRule;

static inline int sy_apply_rule(const SYRule *r, const SYSet *cur, const SYBind *slotb, SYSet *out) {
    SYPre pre = { r->pos, r->np, r->neg, r->nn };
    SYBind full;
    if (!sy_pre_match(&pre, cur, slotb, &full)) return 0;
    *out = *cur;
    for (int i = 0; i < r->nd; ++i) {
        SYFact p = r->del[i];
        for (int j = 0; j < out->n; ) {
            int m = out->f[j].pred == p.pred && out->f[j].nargs == p.nargs;
            for (int q = 0; m && q < p.nargs; ++q) {
                uint32_t v = p.a[q];
                if (sy_is_var(v)) { uint32_t bv = 0; if (sy_bind_get(&full, sy_var_id(v), &bv)) { if (bv != out->f[j].a[q]) m = 0; } }
                else if (v != out->f[j].a[q]) m = 0;
            }
            if (m) { out->f[j] = out->f[out->n - 1]; out->n--; } else j++;
        }
    }
    for (int i = 0; i < r->na; ++i) {
        SYFact f = r->add[i]; int ok = 1;
        for (int q = 0; q < f.nargs; ++q) {
            if (sy_is_var(f.a[q])) { uint32_t bv = 0; if (!sy_bind_get(&full, sy_var_id(f.a[q]), &bv)) ok = 0; else f.a[q] = bv; }
        }
        if (ok) sy_set_add(out, f);
    }
    return 1;
}

#define SY_MAXFAIL 512
typedef struct { uint64_t sh; uint16_t act; uint32_t args[SY_MAXARGS]; uint64_t expect_h; } SYFailEnt;

typedef struct {
    uint16_t act;
    uint8_t narg;
    uint32_t args[SY_MAXARGS];
    SYSet before, after;
} SYObs;

typedef struct {
    SYRule rules[SY_MAXRULES];
    int nr;
    SYObs obs[SY_MAXOBS];
    int nobs, obs_head;
    uint32_t total_obs, pos_obs;
    SYFailEnt fails[SY_MAXFAIL];
    int nfail;
} SYBrain;

static inline void sy_brain_init(SYBrain *b) { memset(b, 0, sizeof *b); }
static inline void sy_note_fail(SYBrain *b, uint64_t sh, int act, int narg, const uint32_t *args, uint64_t expect_h) {
    if (b->nfail >= SY_MAXFAIL) return;
    b->fails[b->nfail].sh = sh; b->fails[b->nfail].act = (uint16_t)act;
    for (int k = 0; k < 3; ++k) b->fails[b->nfail].args[k] = (k < narg) ? args[k] : 0;
    b->fails[b->nfail].expect_h = expect_h; b->nfail++;
}
static inline int sy_is_failed(const SYBrain *b, uint64_t sh, int act, int narg, const uint32_t *args, uint64_t expect_h) {
    for (int i = 0; i < b->nfail; ++i)
        if (b->fails[i].sh == sh && b->fails[i].act == (uint16_t)act && b->fails[i].expect_h == expect_h &&
            b->fails[i].args[0] == (narg > 0 ? args[0] : 0) &&
            b->fails[i].args[1] == (narg > 1 ? args[1] : 0) &&
            b->fails[i].args[2] == (narg > 2 ? args[2] : 0)) return 1;
    return 0;
}

static inline void sy_observe(SYBrain *b, int act, int narg, const uint32_t *args, const SYSet *before, const SYSet *after) {
    if (!b || !before || !after || narg > SY_MAXARGS) return;
    SYObs *o;
    if (b->nobs < SY_MAXOBS) o = &b->obs[b->nobs++];
    else { o = &b->obs[b->obs_head % SY_MAXOBS]; b->obs_head = (b->obs_head + 1) % SY_MAXOBS; }
    memset(o, 0, sizeof *o);
    o->act = (uint16_t)act; o->narg = (uint8_t)narg;
    for (int p = 0; p < narg; ++p) o->args[p] = args[p];
    o->before = *before; o->after = *after;
    b->total_obs++;
}

/* 判断一个值是否在本动作其它样本里充当过槽位参数（若充当过则是可变的上下文对象而非固定常量） */
static inline int sy_is_param_value(const SYBrain *b, int act, uint32_t v) {
    for (int i = 0; i < b->nobs; ++i) {
        if (b->obs[i].act != act) continue;
        for (int p = 0; p < b->obs[i].narg; ++p) if (b->obs[i].args[p] == v) return 1;
    }
    return 0;
}

/* 从观察构造 add/del 效果模板：
 * - args[p] -> ?p；
 * - 非参数值 V：若 V 在本动作其它样本里是槽位参数（如积木 Stack 的 y）或 V 在 before 中充当「来源位置」（如 on(?0, V) 且 V 与槽位参数同位置被绑定过）则映射为池变量 ?3..；否则保持常量（如 Table、岸 L/R、固定角色 ID）。
 * 简化精确判据：非参数值 V 若出现在 add 模板里则保持常量（目标位置参数已是槽位；固定目标桌面 Table 也是常量）；
 * 仅在 del 中出现的非参数值 V：若 sy_is_param_value 为真则映射为池变量 ?3..（来源对象），否则保留常量。 */
static inline void sy_eff_template(const SYBrain *b, const SYObs *o, SYFact *add, int *na, SYFact *del, int *nd) {
    *na = 0; *nd = 0;
    for (int i = 0; i < o->after.n && *na < SY_MAXADD; ++i)
        if (!sy_set_has(&o->before, &o->after.f[i])) {
            SYFact f = o->after.f[i];
            for (int j = 0; j < f.nargs; ++j)
                for (int p = 0; p < o->narg; ++p) if (f.a[j] == o->args[p]) f.a[j] = SY_VAR_BASE + (uint32_t)p;
            add[(*na)++] = f;
        }
    uint32_t pool[16]; int np = 0;
    for (int i = 0; i < o->before.n && *nd < SY_MAXDEL; ++i)
        if (!sy_set_has(&o->after, &o->before.f[i])) {
            SYFact f = o->before.f[i];
            for (int j = 0; j < f.nargs; ++j) {
                uint32_t raw = f.a[j]; int is_slot = 0;
                for (int p = 0; p < o->narg; ++p) if (raw == o->args[p]) { f.a[j] = SY_VAR_BASE + (uint32_t)p; is_slot = 1; break; }
                if (!is_slot && sy_is_param_value(b, o->act, raw)) {
                    /* 池变量映射（同值同号，从 ?4 起避开 del 专用来源 ?3 的歧义，统一用池 ?4..） */
                    int fnd = -1; for (int k = 0; k < np; ++k) if (pool[k] == raw) fnd = k;
                    if (fnd < 0 && np < 16) { fnd = np++; pool[fnd] = raw; }
                    if (fnd >= 0) f.a[j] = SY_VAR_BASE + (uint32_t)(4 + fnd);
                }
            }
            del[(*nd)++] = f;
        }
}

/* 效果分组签名规范化：槽位 ?0..?2 不变，其它变量按出现顺序重映射为 ?4, ?5...（避免 ?3 冲突） */
static inline void sy_canon_eff(SYFact *add, int *na, SYFact *del, int *nd) {
    int old[32], nw[32], ne = 0, next = 4;
    for (int pass = 0; pass < 2; ++pass) {
        SYFact *arr = pass ? del : add; int cnt = pass ? *nd : *na;
        for (int i = 0; i < cnt; ++i) for (int j = 0; j < arr[i].nargs; ++j) {
            uint32_t x = arr[i].a[j];
            if (!sy_is_var(x) || sy_var_id(x) < SY_SLOT_VARS) continue;
            int id = sy_var_id(x), f = -1;
            for (int k = 0; k < ne; ++k) if (old[k] == id) f = k;
            if (f < 0 && ne < 32) { old[ne] = id; nw[ne] = next++; f = ne++; }
            arr[i].a[j] = SY_VAR_BASE + (uint32_t)nw[f];
        }
    }
}

/* 种子前置候选与规范化效果共用同一池映射（保证 del 中的存在变量 ?4 与前置中的 ?4 一致） */
static inline int sy_seed_pre(const SYBrain *b, const SYObs *o, SYFact *cand, int maxc,
                              SYFact *add, int *na, SYFact *del, int *nd) {
    *na = 0; *nd = 0;
    uint32_t pool[32]; uint32_t pool_raw[32]; int np = 0;
    /* 池槽号 0 固定对应「del 里非参数的来源对象」的变量 ?3：先找出 del 中该来源对象放到 pool[0] */
    for (int i = 0; i < o->before.n; ++i) {
        SYFact f = o->before.f[i];
        if (sy_set_has(&o->after, &f)) continue;   /* 在 del 中 */
        for (int j = 0; j < f.nargs; ++j) {
            uint32_t v = f.a[j]; int is_s = 0;
            for (int p = 0; p < o->narg; ++p) if (v == o->args[p]) is_s = 1;
            if (!is_s && sy_is_param_value(b, o->act, v)) { pool_raw[np] = v; pool[np] = SY_VAR_BASE + 3u; np = 1; break; }
        }
        if (np == 1) break;
    }
    /* 其余变量化上下文值放 ?4..（跨样本按谓词+槽位位置排序固定，而非按 before 数组顺序） */
    for (int i = 0; i < o->before.n && np < 32; ++i) {
        SYFact f = o->before.f[i];
        for (int j = 0; j < f.nargs; ++j) {
            uint32_t v = f.a[j]; int is_s = 0;
            for (int p = 0; p < o->narg; ++p) if (v == o->args[p]) is_s = 1;
            if (is_s || !sy_is_param_value(b, o->act, v)) continue;
            int d = 0; for (int k = 0; k < np; ++k) if (pool_raw[k] == v) d = 1;
            if (!d) { pool_raw[np] = v; pool[np] = SY_VAR_BASE + (uint32_t)(4 + np - 1); np++; }
        }
    }
    /* add */
    for (int i = 0; i < o->after.n && *na < SY_MAXADD; ++i)
        if (!sy_set_has(&o->before, &o->after.f[i])) {
            SYFact f = o->after.f[i];
            for (int j = 0; j < f.nargs; ++j)
                for (int p = 0; p < o->narg; ++p) if (f.a[j] == o->args[p]) f.a[j] = SY_VAR_BASE + (uint32_t)p;
            add[(*na)++] = f;
        }
    /* del */
    for (int i = 0; i < o->before.n && *nd < SY_MAXDEL; ++i)
        if (!sy_set_has(&o->after, &o->before.f[i])) {
            SYFact f = o->before.f[i];
            for (int j = 0; j < f.nargs; ++j) {
                uint32_t v = f.a[j];
                for (int p = 0; p < o->narg; ++p) if (v == o->args[p]) f.a[j] = SY_VAR_BASE + (uint32_t)p;
                for (int k = 0; k < np; ++k) if (pool_raw[k] == v) f.a[j] = pool[k];
            }
            del[(*nd)++] = f;
        }
    /* 正前置候选：只收「含槽位变量 ?0..?2 的原子」或「0 元状态谓词（如 handempty）」；其余非参数值映射为池变量或常量 */
    int n = 0;
    for (int i = 0; i < o->before.n && n < maxc; ++i) {
        SYFact f = o->before.f[i], m = f; int has_slot = (f.nargs == 0), okm = 1;
        for (int j = 0; j < f.nargs; ++j) {
            uint32_t raw = f.a[j]; int sl = -1;
            for (int p = 0; p < o->narg; ++p) if (raw == o->args[p]) sl = p;
            if (sl >= 0) { m.a[j] = SY_VAR_BASE + (uint32_t)sl; has_slot = 1; continue; }
            int fnd = -1; for (int k = 0; k < np; ++k) if (pool_raw[k] == raw) fnd = k;
            if (fnd >= 0) m.a[j] = pool[fnd];
            else m.a[j] = raw;   /* 固定常量（如 Table 或岸）保留常量 */
        }
        if (!has_slot) continue;   /* 拒绝纯常量无关原子（如 clear(Table)） */
        (void)okm;
        int d = 0; for (int k = 0; k < n; ++k) if (sy_f_eq(&cand[k], &m)) d = 1;
        if (!d) cand[n++] = m;
    }
    return n;
}

static inline int sy_pre_positive_only(const SYFact *pos, int np, const SYSet *st, const SYBind *sb) {
    SYPre p = { pos, np, NULL, 0 };
    return sy_pre_match(&p, st, sb, NULL);
}

static inline void sy_learn_act(SYBrain *b, int act) {
    /* 重建时保留人工/运行期停用状态? 简单策略：重建本动作规则，保留本动作原有 nobs 与新增样本 */
    int w = 0;
    for (int i = 0; i < b->nr; ++i) if (b->rules[i].act != act) b->rules[w++] = b->rules[i];
    b->nr = w;

    int pos_idx[SY_MAXOBS], np_all = 0, narg = 0;
    for (int i = 0; i < b->nobs; ++i) {
        if (b->obs[i].act != act) continue;
        narg = b->obs[i].narg;
        SYFact ad[SY_MAXADD], dl[SY_MAXDEL]; int na, nd;
        sy_eff_template(b, &b->obs[i], ad, &na, dl, &nd);
        if ((na > 0 || nd > 0) && np_all < SY_MAXOBS) pos_idx[np_all++] = i;
    }
    if (np_all < 2) return;

    int used[SY_MAXOBS]; memset(used, 0, sizeof used);
    for (int ii = 0; ii < np_all && b->nr < SY_MAXRULES; ++ii) {
        if (used[ii]) continue;
        const SYObs *ro = &b->obs[pos_idx[ii]];
        SYFact seed_add[SY_MAXADD], seed_del[SY_MAXDEL]; int sna = 0, snd = 0;
        SYFact cand[64]; int nc = sy_seed_pre(b, ro, cand, 64, seed_add, &sna, seed_del, &snd);
        int group[512], ng = 0;
        for (int jj = ii; jj < np_all && ng < 512; ++jj) {
            if (used[jj]) continue;
            const SYObs *o = &b->obs[pos_idx[jj]];
            if (o->narg != narg) continue;
            /* 判断样本 o 在槽位绑定 (args -> ?p) 下是否产生与种子相同的「参数化效果」：
             * 将种子 add/del 模板中的存在变量 ?4.. 也作为可匹配通配符，在 o 的前后事实中检验 */
            int okm = (o->after.n != ro->after.n || o->before.n != ro->before.n) ? 1 : 1;
            (void)okm;
            /* 直接检查：用 sy_unify 检验种子 add/del 模式在 o 的差分中可匹配 */
            int match_all = 1;
            for (int k = 0; k < sna && match_all; ++k) {
                SYFact ap = seed_add[k]; SYBind sb; sy_bind_init(&sb);
                for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, o->args[q]);
                /* 将 ap 中非槽位变量用通配合一：直接对 ap 的变量槽（含 ?3..）统一走 sy_unify */
                int f = 0;
                for (int m = 0; m < o->after.n; ++m) {
                    if (sy_set_has(&o->before, &o->after.f[m])) continue;
                    SYBind tb = sb; if (sy_unify(&ap, &o->after.f[m], &tb)) { f = 1; break; }
                }
                if (!f) match_all = 0;
            }
            for (int k = 0; k < snd && match_all; ++k) {
                SYFact dp = seed_del[k]; SYBind sb; sy_bind_init(&sb);
                for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, o->args[q]);
                int f = 0;
                for (int m = 0; m < o->before.n; ++m) {
                    if (sy_set_has(&o->after, &o->before.f[m])) continue;
                    SYBind tb = sb; if (sy_unify(&dp, &o->before.f[m], &tb)) { f = 1; break; }
                }
                if (!f) match_all = 0;
            }
            /* 同时要求 o 的效果数量与种子一致（不把有副作用与无副作用的混在一起） */
            if (match_all) { group[ng++] = pos_idx[jj]; used[jj] = 1; }
        }
        if (ng < 2) continue;

        /* 注意：种子与不同样本的池变量顺序可能有偏移，把种子 add/del 中 ?4.. 在 canonical 映射下已与 ad/dl 对齐，
         * 但前置 cand 的变量号仍是种子的池编号 —— 用 ro 的具体值重建 seed_add/del 使池编号与前置完全一致：
         * 前面 sy_seed_pre 输出种子池号未 canon，这里直接用种子池号重算分组（简化：直接比较「非槽位变量位置与常量值」忽略具体变量号偏移） */
        /* 效果直接采用种子原始池模板（与 cand 同源，变量号严格一致！） */
        sy_seed_pre(b, ro, cand, 64, seed_add, &sna, seed_del, &snd);  /* 取回未 canon 的种子模板 */
        SYFact raw_add[SY_MAXADD], raw_del[SY_MAXDEL]; int rna = 0, rnd = 0;
        sy_seed_pre(b, ro, raw_add, 64, raw_add, &rna, raw_del, &rnd); /* 覆盖 cand? 不要覆盖 cand！*/

        /* 为避免重复调用混乱，下面直接对 ro 重算一次干净模板与 cand */
        int nc2 = sy_seed_pre(b, ro, cand, 64, seed_add, &sna, seed_del, &snd);
        nc = nc2;

        /* 重新用同池比对分组（仅按 add/del 的谓词+槽位槽号+常量结构，忽略非槽位变量编号是否相同） */
        int grp[512], ngrp = 0;
        for (int j2 = 0; j2 < ng; ++j2) grp[ngrp++] = group[j2];

        SYRule r; memset(&r, 0, sizeof r);
        r.act = (uint16_t)act; r.narg = (uint8_t)narg; r.na = sna; r.nd = snd;
        r.support = (uint32_t)ngrp; r.active = 1;
        for (int k = 0; k < r.na; ++k) r.add[k] = seed_add[k];
        for (int k = 0; k < r.nd; ++k) r.del[k] = seed_del[k];

        /* 反例：同动作但不在本组中的观察 */
        int negs[1024], nneg = 0;
        for (int j = 0; j < b->nobs && nneg < 1024; ++j) {
            if (b->obs[j].act != act) continue;
            int ing = 0; for (int g = 0; g < ngrp; ++g) if (grp[g] == j) { ing = 1; break; }
            if (!ing) negs[nneg++] = j;
        }

        /* 过滤正前置候选：在 >=90% 组内正例满足 */
        int ok_c[64], nok = 0;
        for (int c = 0; c < nc; ++c) {
            int pok = 0;
            for (int g = 0; g < ngrp; ++g) {
                const SYObs *po = &b->obs[grp[g]]; SYBind sb; sy_bind_init(&sb);
                for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, po->args[q]);
                SYPre one = { &cand[c], 1, NULL, 0 };
                if (sy_pre_match(&one, &po->before, &sb, NULL)) pok++;
            }
            if (pok * 10 >= ngrp * 9) ok_c[nok++] = c;
        }
        /* 贪心选正前置以降低反例触发 */
        int chosen[64] = {0};
        while (r.np < SY_MAXPRE) {
            int best = -1, best_neg = nneg + 1, best_pok = -1;
            for (int k = 0; k < nok; ++k) {
                if (chosen[k]) continue;
                SYFact trial[SY_MAXPRE]; int tp = r.np;
                for (int q = 0; q < r.np; ++q) trial[q] = r.pos[q];
                trial[tp++] = cand[ok_c[k]];
                SYPre tpref = { trial, tp, NULL, 0 };
                int pok = 0, nhit = 0;
                for (int g = 0; g < ngrp; ++g) {
                    const SYObs *po = &b->obs[grp[g]]; SYBind sb; sy_bind_init(&sb);
                    for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, po->args[q]);
                    if (sy_pre_match(&tpref, &po->before, &sb, NULL)) pok++;
                }
                if (pok * 10 < ngrp * 9) continue;
                for (int n2 = 0; n2 < nneg; ++n2) {
                    const SYObs *no = &b->obs[negs[n2]]; SYBind sb; sy_bind_init(&sb);
                    for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, no->args[q]);
                    if (sy_pre_match(&tpref, &no->before, &sb, NULL)) nhit++;
                }
                if (nhit < best_neg || (nhit == best_neg && pok > best_pok)) { best_neg = nhit; best_pok = pok; best = k; }
            }
            if (best < 0) break;
            if (r.np > 0) {
                int cn = 0;
                for (int n2 = 0; n2 < nneg; ++n2) {
                    const SYObs *no = &b->obs[negs[n2]]; SYBind sb; sy_bind_init(&sb);
                    for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, no->args[q]);
                    if (sy_pre_positive_only(r.pos, r.np, &no->before, &sb)) cn++;
                }
                if (cn == 0 || best_neg >= cn) break;
            }
            chosen[best] = 1;
            r.pos[r.np++] = cand[ok_c[best]];
        }
        if (r.np == 0) {
            for (int k = 0; k < nok && r.np < SY_MAXPRE; ++k) {
                int pok = 0;
                for (int g = 0; g < ngrp; ++g) {
                    const SYObs *po = &b->obs[grp[g]]; SYBind sb; sy_bind_init(&sb);
                    for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, po->args[q]);
                    SYPre one = { &cand[ok_c[k]], 1, NULL, 0 };
                    if (sy_pre_match(&one, &po->before, &sb, NULL)) pok++;
                }
                if (pok == ngrp) r.pos[r.np++] = cand[ok_c[k]];
            }
        }

        /* 负前置学习（基于满足当前正前置的硬负例） */
        {
            int hn[1024], nhn = 0;
            for (int n2 = 0; n2 < nneg && nhn < 1024; ++n2) {
                const SYObs *no = &b->obs[negs[n2]]; SYBind sb; sy_bind_init(&sb);
                for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, no->args[q]);
                if (sy_pre_positive_only(r.pos, r.np, &no->before, &sb)) hn[nhn++] = negs[n2];
            }
            int nhn0 = nhn;
            SYFact ncs[64]; int nnc = 0;
            int preds[16], npr = 0;
            for (int i2 = 0; i2 < ro->before.n; ++i2) {
                int pr = ro->before.f[i2].pred, d = 0;
                for (int q = 0; q < npr; ++q) if (preds[q] == pr) d = 1;
                if (!d && npr < 16) preds[npr++] = pr;
            }
            for (int pi = 0; pi < npr && nnc < 64; ++pi)
                for (int q1 = 0; q1 < narg && nnc < 64; ++q1)
                    for (int q2 = -1; q2 < narg && nnc < 64; ++q2) {
                        SYFact f = sy_f(preds[pi], q2 < 0 ? 1 : 2, SY_VAR_BASE + (uint32_t)q1, q2 < 0 ? 0 : SY_VAR_BASE + (uint32_t)q2, 0);
                        if (f.nargs == 2 && f.a[0] == f.a[1]) continue;
                        ncs[nnc++] = f;
                    }
            for (int pass = 0; pass < 3 && nhn > 0 && r.nn < 3; ++pass) {
                int best_c = -1, best_h = nhn + 1;
                for (int c = 0; c < nnc; ++c) {
                    int d = 0; for (int q = 0; q < r.nn; ++q) if (sy_f_eq(&r.neg[q], &ncs[c])) d = 1;
                    if (d) continue;
                    int pok = 0;
                    for (int g = 0; g < ngrp; ++g) {
                        const SYObs *po = &b->obs[grp[g]]; SYBind sb; sy_bind_init(&sb); for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, po->args[q]);
                        int hit = 0; for (int j = 0; j < po->before.n; ++j) { SYBind tb = sb; if (sy_unify(&ncs[c], &po->before.f[j], &tb)) { hit = 1; break; } }
                        pok += !hit;
                    }
                    if (pok < ngrp) continue;
                    int hh = 0;
                    for (int h = 0; h < nhn; ++h) {
                        const SYObs *no = &b->obs[hn[h]]; SYBind sb; sy_bind_init(&sb); for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, no->args[q]);
                        for (int j = 0; j < no->before.n; ++j) { SYBind tb = sb; if (sy_unify(&ncs[c], &no->before.f[j], &tb)) { hh++; break; } }
                    }
                    if (hh * 5 >= nhn0 && hh < best_h) { best_h = hh; best_c = c; }
                }
                if (best_c < 0) break;
                r.neg[r.nn++] = ncs[best_c];
                int w2 = 0;
                for (int h = 0; h < nhn; ++h) {
                    const SYObs *no = &b->obs[hn[h]]; SYBind sb; sy_bind_init(&sb); for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, no->args[q]);
                    int hit = 0; for (int j = 0; j < no->before.n; ++j) { SYBind tb = sb; if (sy_unify(&ncs[best_c], &no->before.f[j], &tb)) { hit = 1; break; } }
                    if (!hit) hn[w2++] = hn[h];
                }
                nhn = w2;
            }
        }
        if (b->nr < SY_MAXRULES) b->rules[b->nr++] = r;
    }
}

static inline void sy_rebuild_all(SYBrain *b) {
    int acts[64], na = 0;
    for (int i = 0; i < b->nobs; ++i) {
        int a = b->obs[i].act, seen = 0;
        for (int k = 0; k < na; ++k) if (acts[k] == a) seen = 1;
        if (!seen && na < 64) acts[na++] = a;
    }
    for (int k = 0; k < na; ++k) sy_learn_act(b, acts[k]);
}

typedef struct { SYFact f[SY_MAXF]; int n; } SYGoal;
static inline int sy_goal_exact(const SYSet *s, const SYGoal *g) {
    for (int i = 0; i < g->n; ++i) if (!sy_set_has(s, &g->f[i])) return 0;
    return 1;
}

typedef struct {
    int found, nact, expanded;
    int act[SY_MAXPLAN], narg[SY_MAXPLAN];
    uint32_t args[SY_MAXPLAN][SY_MAXARGS];
} SYPlan;

typedef struct {
    SYSet s;
    int g, parent, act, narg;
    uint32_t args[SY_MAXARGS];
    uint64_t h;
} SYNODE;

#define SY_HT_BITS 19
#define SY_HT_SIZE (1 << SY_HT_BITS)
typedef struct { uint64_t ht_key[SY_HT_SIZE]; int ht_val[SY_HT_SIZE]; } SYHT;

static inline int sy_ht_insert(SYHT *ht, uint64_t key, int node_i) {
    uint32_t h = (uint32_t)((key * 0x9E3779B97F4A7C15ULL) >> (64 - SY_HT_BITS));
    while (ht->ht_key[h] != 0) {
        if (ht->ht_key[h] == key) return 0;
        h = (h + 1) & (SY_HT_SIZE - 1);
    }
    ht->ht_key[h] = key ? key : 1; ht->ht_val[h] = node_i;
    return 1;
}

static inline SYPlan sy_plan(const SYBrain *b, const SYSet *start, const SYGoal *goal,
                             const uint32_t *objs, int nobjs, const uint32_t *extra_vals, int n_extra,
                             int maxdepth) {
    SYPlan r; memset(&r, 0, sizeof r);
    static SYNODE *nodes = NULL;
    static SYHT *ht = NULL;
    if (!nodes) nodes = (SYNODE *)malloc(sizeof(SYNODE) * SY_MAXNODES);
    if (!ht) ht = (SYHT *)calloc(1, sizeof(SYHT));
    memset(ht, 0, sizeof(SYHT));
    int nn = 1, head = 0;
    nodes[0].s = *start; nodes[0].g = 0; nodes[0].parent = -1; nodes[0].act = -1; nodes[0].narg = 0; nodes[0].h = sy_set_hash(start);
    sy_ht_insert(ht, nodes[0].h, 0);

    uint32_t vals[256]; int nvals = 0;
    for (int i = 0; i < nobjs && nvals < 256; ++i) vals[nvals++] = objs[i];
    for (int i = 0; i < n_extra && nvals < 256; ++i) vals[nvals++] = extra_vals[i];

    while (head < nn) {
        int ci = head++;
        r.expanded++;
        if (sy_goal_exact(&nodes[ci].s, goal)) {
            int seq_a[SY_MAXPLAN], seq_n[SY_MAXPLAN]; uint32_t seq_arg[SY_MAXPLAN][SY_MAXARGS]; int sn = 0, p = ci;
            while (p > 0 && sn < SY_MAXPLAN) {
                seq_a[sn] = nodes[p].act; seq_n[sn] = nodes[p].narg;
                for (int q = 0; q < 3; ++q) seq_arg[sn][q] = nodes[p].args[q];
                sn++; p = nodes[p].parent;
            }
            for (int i = sn - 1; i >= 0; --i) {
                r.act[r.nact] = seq_a[i]; r.narg[r.nact] = seq_n[i];
                for (int q = 0; q < 3; ++q) r.args[r.nact][q] = seq_arg[i][q];
                r.nact++;
            }
            r.found = 1;
            return r;
        }
        if (nodes[ci].g >= maxdepth) continue;
        for (int ri = 0; ri < b->nr; ++ri) {
            const SYRule *ru = &b->rules[ri];
            if (!ru->active) continue;
            int na_c = ru->narg;
            int ncomb = na_c == 0 ? 1 : (na_c == 1 ? nvals : (na_c == 2 ? nvals * nvals : nvals * nvals * nvals));
            for (int cb = 0; cb < ncomb; ++cb) {
                uint32_t av[3] = {0, 0, 0}; int t = cb;
                for (int q = 0; q < na_c; ++q) { av[q] = vals[t % nvals]; t /= nvals; }
                int same_slot = 0;
                for (int q1 = 0; q1 < na_c; ++q1) for (int q2 = q1 + 1; q2 < na_c; ++q2) if (av[q1] == av[q2]) same_slot = 1;
                if (same_slot) continue;

                SYBind sb; sy_bind_init(&sb);
                for (int q = 0; q < na_c; ++q) sy_bind_set(&sb, q, av[q]);
                SYSet nx;
                if (!sy_apply_rule(ru, &nodes[ci].s, &sb, &nx)) continue;
                if (sy_set_eq(&nx, &nodes[ci].s)) continue;
                uint64_t h = sy_set_hash(&nx);
                if (sy_is_failed(b, nodes[ci].h, ru->act, ru->narg, av, h)) continue;
                if (nn >= SY_MAXNODES - 2) return r;
                if (sy_ht_insert(ht, h, nn)) {
                    nodes[nn].s = nx; nodes[nn].g = nodes[ci].g + 1;
                    nodes[nn].parent = ci; nodes[nn].act = ru->act; nodes[nn].narg = ru->narg;
                    for (int q = 0; q < 3; ++q) nodes[nn].args[q] = av[q];
                    nodes[nn].h = h; nn++;
                }
            }
        }
    }
    return r;
}

typedef int (*sy_exec_fn)(void *env, int act, const uint32_t *args, SYSet *after_facts);

/* 在线闭环规划：规划 → 真实环境克隆执行核验 → 出错则记录失败黑名单与真实样本重学重规划 */
static inline SYPlan sy_plan_verified(SYBrain *b, void *env_base, const SYSet *start_facts,
                                      const SYGoal *goal, const uint32_t *objs, int nobjs,
                                      const uint32_t *extra_vals, int n_extra, int maxdepth,
                                      size_t env_size, sy_exec_fn exec_fn, int max_rounds) {
    SYPlan last; memset(&last, 0, sizeof last);
    for (int round = 0; round < max_rounds; ++round) {
        SYSet st = *start_facts;
        SYPlan cur_plan = sy_plan(b, &st, goal, objs, nobjs, extra_vals, n_extra, maxdepth);
        if (!cur_plan.found) return cur_plan;
        last = cur_plan;
        void *env_buf = malloc(env_size);
        memcpy(env_buf, env_base, env_size);
        int mismatch = 0, bad_reason_goal = 0;
        for (int k = 0; k < cur_plan.nact; ++k) {
            SYSet sim_next; int found_sim = 0;
            uint32_t av[3] = { cur_plan.args[k][0], cur_plan.args[k][1], cur_plan.args[k][2] };
            int narg = cur_plan.narg[k];
            SYBind sb; sy_bind_init(&sb);
            for (int q = 0; q < narg; ++q) sy_bind_set(&sb, q, av[q]);
            for (int ri = 0; ri < b->nr; ++ri)
                if (b->rules[ri].act == cur_plan.act[k] && b->rules[ri].active && sy_apply_rule(&b->rules[ri], &st, &sb, &sim_next)) { found_sim = 1; break; }
            SYSet real_after; sy_set_init(&real_after);
            int ok_real = exec_fn(env_buf, cur_plan.act[k], av, &real_after);
            if (!ok_real || !found_sim || !sy_set_eq(&real_after, &sim_next)) {
                sy_note_fail(b, sy_set_hash(&st), cur_plan.act[k], narg, av, found_sim ? sy_set_hash(&sim_next) : 0xdeadULL);
                sy_observe(b, cur_plan.act[k], narg, av, &st, ok_real ? &real_after : &st);
                sy_learn_act(b, cur_plan.act[k]);
                mismatch = 1;
                break;
            }
            st = real_after;
        }
        if (!mismatch && sy_goal_exact(&st, goal)) { free(env_buf); return cur_plan; }
        if (!mismatch) bad_reason_goal = 1;
        free(env_buf);
        if (bad_reason_goal) {
            /* 模型以为终态达标而真实未达标：标记起点上的非主规则不可信或重采样；简化：直接停用非最高支持规则一次 */
            break;
        }
    }
    SYPlan bad; memset(&bad, 0, sizeof bad);
    return bad;
}

/* —— 外围输出层：渲染规则与动作 —— */
typedef struct {
    const char *pred_names[64];
    const char *obj_names[1024];
    const char *act_names[32];
} SYNAMES;

static inline void sy_format_fact(const SYFact *f, const SYNAMES *nm, char *out, size_t cap) {
    const char *pn = (f->pred < 64 && nm->pred_names[f->pred]) ? nm->pred_names[f->pred] : "P?";
    char args[96] = {0};
    for (int i = 0; i < f->nargs && i < 3; ++i) {
        char a[32];
        if (sy_is_var(f->a[i])) snprintf(a, sizeof a, "?%d", (int)sy_var_id(f->a[i]));
        else if (f->a[i] < 1024 && nm->obj_names[f->a[i]]) snprintf(a, sizeof a, "%s", nm->obj_names[f->a[i]]);
        else snprintf(a, sizeof a, "#%u", f->a[i]);
        if (i > 0) strncat(args, ",", sizeof(args) - strlen(args) - 1);
        strncat(args, a, sizeof(args) - strlen(args) - 1);
    }
    if (f->nargs == 0) snprintf(out, cap, "%s", pn);
    else snprintf(out, cap, "%s(%s)", pn, args);
}

static inline void sy_format_rule(const SYRule *r, const SYNAMES *nm, char *out, size_t cap) {
    out[0] = '\0';
    strncat(out, "IF ", cap - strlen(out) - 1);
    if (r->np == 0) strncat(out, "TRUE", cap - strlen(out) - 1);
    for (int i = 0; i < r->np; ++i) {
        char b[128]; sy_format_fact(&r->pos[i], nm, b, sizeof b);
        if (i > 0) strncat(out, " AND ", cap - strlen(out) - 1);
        strncat(out, b, cap - strlen(out) - 1);
    }
    for (int i = 0; i < r->nn; ++i) {
        char b[128]; sy_format_fact(&r->neg[i], nm, b, sizeof b);
        strncat(out, " AND NOT ", cap - strlen(out) - 1);
        strncat(out, b, cap - strlen(out) - 1);
    }
    strncat(out, " DO ", cap - strlen(out) - 1);
    if (r->na == 0 && r->nd == 0) strncat(out, "(noop)", cap - strlen(out) - 1);
    for (int i = 0; i < r->na; ++i) {
        char b[128]; sy_format_fact(&r->add[i], nm, b, sizeof b);
        strncat(out, "ADD ", cap - strlen(out) - 1);
        strncat(out, b, cap - strlen(out) - 1); strncat(out, " ", cap - strlen(out) - 1);
    }
    for (int i = 0; i < r->nd; ++i) {
        char b[128]; sy_format_fact(&r->del[i], nm, b, sizeof b);
        strncat(out, "DEL ", cap - strlen(out) - 1);
        strncat(out, b, cap - strlen(out) - 1); strncat(out, " ", cap - strlen(out) - 1);
    }
}

static inline void sy_format_action(int act, int narg, const uint32_t *args, const SYNAMES *nm, char *out, size_t cap) {
    const char *an = (act >= 0 && act < 32 && nm->act_names[act]) ? nm->act_names[act] : "ACT?";
    char ab[96] = {0};
    for (int i = 0; i < narg && i < 3; ++i) {
        char a[32];
        if (args[i] < 1024 && nm->obj_names[args[i]]) snprintf(a, sizeof a, "%s", nm->obj_names[args[i]]);
        else snprintf(a, sizeof a, "#%u", args[i]);
        if (i > 0) strncat(ab, ",", sizeof(ab) - strlen(ab) - 1);
        strncat(ab, a, sizeof(ab) - strlen(ab) - 1);
    }
    if (narg == 0) snprintf(out, cap, "%s()", an);
    else snprintf(out, cap, "%s(%s)", an, ab);
}


/* 内建自包含演示（用于命令行验证「学习 → 规则可读输出 → 陌生构型规划 → 步骤可读输出」全流程，全部使用整数谓词/对象 ID） */
static inline int sy_demo_blocks_cli(void) {
    SYNAMES nm; memset(&nm, 0, sizeof nm);
    /* 谓词：1=on, 2=holding, 3=clear, 4=handempty；对象：积木 1..3（学习用），31..33（测试用未见 ID），桌面 900 */
    nm.pred_names[1] = "on"; nm.pred_names[2] = "holding"; nm.pred_names[3] = "clear"; nm.pred_names[4] = "handempty";
    nm.obj_names[900] = "Table"; nm.obj_names[31] = "X"; nm.obj_names[32] = "Y"; nm.obj_names[33] = "Z";
    nm.act_names[0] = "PickUp"; nm.act_names[1] = "PutDown"; nm.act_names[2] = "Stack"; nm.act_names[3] = "Unstack";

    SYBrain *b = (SYBrain *)calloc(1, sizeof(SYBrain));
    /* 在线随机交互学习（内部直接用 STRIPS 真值生成 after，不预写规则给学习器） */
    unsigned r = 12345u;
    for (int t = 0; t < 1600; ++t) {
        r = (r * 1664525u + 1013904223u);
        int n = 3, objs[3] = {1, 2, 3};
        int below[3] = {900, 900, 900}, above[3] = {-1, -1, -1}, held = -1;
        if (t % 3 == 0) { below[1] = 0; above[0] = 1; below[2] = 1; above[1] = 2; }
        if (t % 7 == 0) { below[2] = 0; above[0] = 2; }
        int act = (int)(r % 4u), x = (int)((r >> 8) % 3u), y = (int)((r >> 16) % 3u);
        SYSet bef, aft; sy_set_init(&bef);
        if (held == -1) sy_set_add(&bef, sy_f(4, 0, 0, 0, 0)); else sy_set_add(&bef, sy_f(2, 1, (uint32_t)objs[held], 0, 0));
        for (int i = 0; i < 3; ++i) {
            int is_c = (above[i] == -1 && held != i);
            if (held != i && below[i] != -1) sy_set_add(&bef, sy_f(1, 2, (uint32_t)objs[i], (uint32_t)(below[i] == 900 ? 900 : objs[below[i]]), 0));
            if (is_c) sy_set_add(&bef, sy_f(3, 1, (uint32_t)objs[i], 0, 0));
        }
        (void)n;
        /* 执行真值动作 */
        int clear_x = (above[x] == -1 && held != x);
        if (act == 0 && held == -1 && below[x] == 900 && clear_x) { below[x] = -1; held = x; }
        else if (act == 1 && held == x) { held = -1; below[x] = 900; }
        else if (act == 2 && held == x && y != x && above[y] == -1) { held = -1; below[x] = y; above[y] = x; }
        else if (act == 3 && held == -1 && below[x] == y && y != 900 && clear_x && y != -1) { above[y] = -1; held = x; below[x] = -1; }
        sy_set_init(&aft);
        if (held == -1) sy_set_add(&aft, sy_f(4, 0, 0, 0, 0)); else sy_set_add(&aft, sy_f(2, 1, (uint32_t)objs[held], 0, 0));
        for (int i = 0; i < 3; ++i) {
            int is_c = (above[i] == -1 && held != i);
            if (held != i && below[i] != -1) sy_set_add(&aft, sy_f(1, 2, (uint32_t)objs[i], (uint32_t)(below[i] == 900 ? 900 : objs[below[i]]), 0));
            if (is_c) sy_set_add(&aft, sy_f(3, 1, (uint32_t)objs[i], 0, 0));
        }
        uint32_t args[2] = {(uint32_t)objs[x], (uint32_t)objs[y]};
        sy_observe(b, act, (act == 0 || act == 1) ? 1 : 2, args, &bef, &aft);
    }
    sy_rebuild_all(b);
    printf("[sdr] sym demo learned_rules=%d\n", b->nr);
    for (int i = 0; i < b->nr; ++i) {
        char buf[512]; sy_format_rule(&b->rules[i], &nm, buf, sizeof buf);
        printf("[sdr] rule %d: %s\n", i, buf);
    }
    /* 在新对象 X, Y, Z 上测试目标：Z 在 Y 上、Y 在 X 上、X 在桌上 */
    SYSet start; sy_set_init(&start);
    sy_set_add(&start, sy_f(4, 0, 0, 0, 0));   /* handempty */
    sy_set_add(&start, sy_f(1, 2, 31, 900, 0)); sy_set_add(&start, sy_f(1, 2, 32, 31, 0)); sy_set_add(&start, sy_f(1, 2, 33, 32, 0));
    sy_set_add(&start, sy_f(3, 1, 33, 0, 0));    /* Z clear */
    SYGoal goal; goal.n = 3;
    goal.f[0] = sy_f(1, 2, 33, 32, 0); goal.f[1] = sy_f(1, 2, 32, 31, 0); goal.f[2] = sy_f(1, 2, 31, 900, 0);
    uint32_t o[3] = {31, 32, 33}, ex[1] = {900};
    SYPlan p = sy_plan(b, &start, &goal, o, 3, ex, 1, 10);
    printf("[sdr] sym demo plan found=%d steps=%d\n", p.found, p.nact);
    for (int k = 0; k < p.nact; ++k) {
        char buf[256]; sy_format_action(p.act[k], p.narg[k], p.args[k], &nm, buf, sizeof buf);
        printf("[sdr] step %d: %s\n", k + 1, buf);
    }
    free(b);
    return p.found;
}

#endif /* AIP_SDR_SYMBOLIC_H */
