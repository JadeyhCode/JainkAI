/* sdr_object.h — v0.17pre 持久对象与参数化动作图式（STRIPS 式关系事实，无神经网络、无语言）。
 *
 * 状态 = 事实集合 F(pred, a0, a1)（一元事实约定 a1=0）。对象/房间/颜色等值均为整数 ID，
 * 调用方保证不同命名空间不重叠（如物品 1..39，门 100..139，房间 200..219，属性值 300..399）。
 * 动作 = 参数化模式 act(narg 个槽位参数，槽位变量为 ?0 与 ?1)。
 * 规则 = 前置原子合取 + del 原子模式（未绑定变量通配删除）+ add 原子模式。
 *
 * 学习（纯在线局部计数与集合匹配）：
 *   1. 每次转移以共享对象池做模板化：参数对象 -> ?0/?1，效果 add/del 中出现的非参数常量保留常量；
 *      其它出现在 before 中的非参数值按「与槽位原子共现顺序」映射为存在变量 ?2, ?3...；
 *   2. 候选前置 = 含槽位变量的原子 + 与池变量共享的存在变量原子（1 跳连通，如 玩家位置 与 物品位置 共享房间变量）；
 *   3. 用「联合合取覆盖」筛选前置：候选原子只有在加入当前合取后，仍能在 >=85% 正例真实状态上
 *      联合匹配成功的才保留（避免独立筛选导致的合取悖论与偶然背景混入）；
 *   4. add/del 中的存在变量引用直接复用池映射（例如移动动作的 del 位置变量与玩家位置前置变量一致；
 *      若未在前置中出现则转为通配变量以清除旧位置事实）。
 */
#ifndef AIP_SDR_OBJECT_H
#define AIP_SDR_OBJECT_H

#include <stdint.h>
#include <string.h>

#define SO_MAXFACTS   256
#define SO_MAXPRE     12
#define SO_MAXADD     4
#define SO_MAXDEL     4
#define SO_MAXRULES   96
#define SO_MAXOBS     2048
#define SO_MAXARGS    2
#define SO_MAXPLAN    16
#define SO_MAXNODES   8192
#define SO_MAXOBJ     512
#define SO_VAR_BASE   0x40000000u
#define SO_WILD_VAR   (SO_VAR_BASE + 31u)

typedef struct { uint32_t val[32]; uint32_t bound; } SOBind;
typedef struct { uint16_t pred; uint8_t nargs; uint32_t a0, a1; } SOFact;

static inline SOFact so_fact(int pred, int nargs, uint32_t a0, uint32_t a1) {
    SOFact f;
    f.pred = (uint16_t)pred; f.nargs = (uint8_t)nargs;
    f.a0 = a0; f.a1 = nargs >= 2 ? a1 : 0u;
    return f;
}
static inline int so_fact_eq(const SOFact *a, const SOFact *b) {
    uint32_t b1 = a->nargs >= 2 ? a->a1 : 0u, b2 = b->nargs >= 2 ? b->a1 : 0u;
    return a->pred == b->pred && a->nargs == b->nargs && a->a0 == b->a0 && b1 == b2;
}
static inline int so_is_var(uint32_t x) { return x >= SO_VAR_BASE && x < SO_VAR_BASE + 64u; }
static inline int so_var_id(uint32_t x) { return (int)(x - SO_VAR_BASE); }

typedef struct { SOFact f[SO_MAXFACTS]; int n; } SOSet;
static inline void so_set_init(SOSet *s) { s->n = 0; }
static inline int so_set_has(const SOSet *s, const SOFact *f) {
    for (int i = 0; i < s->n; ++i) if (so_fact_eq(&s->f[i], f)) return 1;
    return 0;
}
static inline int so_set_add(SOSet *s, SOFact f) {
    f.a1 = f.nargs >= 2 ? f.a1 : 0u;
    if (so_set_has(s, &f)) return 0;
    if (s->n >= SO_MAXFACTS) return -1;
    s->f[s->n++] = f; return 1;
}

static inline void so_bind_init(SOBind *b) { memset(b, 0, sizeof *b); }
static inline int so_bind_get(const SOBind *b, int slot, uint32_t *out) {
    if (slot < 0 || slot >= 32 || !(b->bound & (1u << slot))) return 0;
    *out = b->val[slot]; return 1;
}
static inline int so_bind_set(SOBind *b, int slot, uint32_t val) {
    if (slot < 0 || slot >= 32) return 0;
    if (b->bound & (1u << slot)) return b->val[slot] == val;
    b->val[slot] = val; b->bound |= (1u << slot); return 1;
}

static inline int so_unify(const SOFact *pat, const SOFact *obj, SOBind *b) {
    if (pat->pred != obj->pred || pat->nargs != obj->nargs) return 0;
    uint32_t pv[2] = { pat->a0, pat->nargs >= 2 ? pat->a1 : 0u };
    uint32_t ov[2] = { obj->a0, obj->nargs >= 2 ? obj->a1 : 0u };
    for (int i = 0; i < obj->nargs && i < 2; ++i) {
        if (so_is_var(pv[i])) { if (!so_bind_set(b, so_var_id(pv[i]), ov[i])) return 0; }
        else if (pv[i] != ov[i]) return 0;
    }
    return 1;
}

static inline SOFact so_inst(const SOFact *pat, const SOBind *b) {
    SOFact r = *pat;
    uint32_t sv[2] = { pat->a0, pat->nargs >= 2 ? pat->a1 : 0u }, *dv[2] = { &r.a0, &r.a1 };
    for (int i = 0; i < pat->nargs && i < 2; ++i) {
        if (so_is_var(sv[i])) { uint32_t v = 0; so_bind_get(b, so_var_id(sv[i]), &v); *dv[i] = v; }
    }
    if (r.nargs < 2) r.a1 = 0;
    return r;
}

/* 合取匹配（回溯合一，共享绑定必须一致） */
static inline int so_conj_rec(const SOFact *pre, int np, const SOSet *st, int k, SOBind b, SOBind *out) {
    if (k == np) { *out = b; return 1; }
    for (int i = 0; i < st->n; ++i) {
        SOBind nb = b;
        if (!so_unify(&pre[k], &st->f[i], &nb)) continue;
        if (so_conj_rec(pre, np, st, k + 1, nb, out)) return 1;
    }
    return 0;
}
static inline int so_pre_match(const SOFact *pre, int np, const SOSet *st, const SOBind *argb, SOBind *out) {
    return so_conj_rec(pre, np, st, 0, *argb, out);
}

typedef struct {
    uint16_t act;
    int narg, np, na, nd;
    SOFact pre[SO_MAXPRE], add[SO_MAXADD], del[SO_MAXDEL];
    uint32_t support;
    int active;
} SORule;

static inline int so_apply_rule(const SORule *r, const SOSet *cur, const SOBind *argb, SOSet *out) {
    SOBind full;
    if (!so_pre_match(r->pre, r->np, cur, argb, &full)) return 0;
    *out = *cur;
    for (int i = 0; i < r->nd; ++i) {
        SOFact p = r->del[i];
        /* 删除所有能合一的事实（支持通配未绑定变量） */
        for (int j = 0; j < out->n; ) {
            SOBind tmp = full;
            if (so_unify(&p, &out->f[j], &tmp)) { out->f[j] = out->f[out->n - 1]; out->n--; }
            else j++;
        }
    }
    for (int i = 0; i < r->na; ++i) so_set_add(out, so_inst(&r->add[i], &full));
    return 1;
}

typedef struct {
    uint16_t act;
    int narg;
    uint32_t args[2];
    SOSet before, after;
    int na, nd;
    SOFact add[SO_MAXADD], del[SO_MAXDEL];   /* 仅参数槽位变量化的效果模板 */
} SOObs;

typedef struct {
    SORule r[SO_MAXRULES];
    int nr;
    SOObs obs[SO_MAXOBS];
    int nobs, obs_head;
    uint32_t total_obs;
    uint32_t role_count[16][SO_MAXARGS][SO_MAXOBJ];
} SOBrain;

static inline void so_brain_init(SOBrain *b) { memset(b, 0, sizeof *b); }

static inline SOFact so_abs_slot(const SOFact *f, int narg, const uint32_t *args) {
    SOFact r = so_fact(f->pred, f->nargs, f->a0, f->a1);
    if (r.nargs >= 1) for (int p = 0; p < narg; ++p) if (r.a0 == args[p]) r.a0 = SO_VAR_BASE + (uint32_t)p;
    if (r.nargs >= 2) for (int p = 0; p < narg; ++p) if (r.a1 == args[p]) r.a1 = SO_VAR_BASE + (uint32_t)p;
    return r;
}

typedef struct { uint32_t obj[32]; int n; } SOPool;

static inline uint32_t so_pool_vid(uint32_t raw, const SOObs *o, SOPool *pool) {
    for (int p = 0; p < o->narg; ++p) if (raw == o->args[p]) return SO_VAR_BASE + (uint32_t)p;
    for (int i = 0; i < o->na; ++i) {
        if (o->add[i].a0 == raw) return raw;   /* 效果常量保持常量 */
        if (o->add[i].nargs >= 2 && o->add[i].a1 == raw) return raw;
    }
    for (int k = 0; k < pool->n; ++k) if (pool->obj[k] == raw) return SO_VAR_BASE + (uint32_t)(2 + k);
    if (pool->n < 30) { int k = pool->n++; pool->obj[k] = raw; return SO_VAR_BASE + (uint32_t)(2 + k); }
    return raw;
}

/* 候选前置原子的确定模板化：
 * 槽位参数对象 -> ?0 / ?1；
 * 非槽位位置参数按「与动作参数的关系类型」确定共享存在变量号（保证跨样本一致且能互相绑定）：
 *   - 二元关系的非槽位参数：若它与槽位 0 的参数共享同一对象值（例如 at(key, room) 与 at_player(room)
 *     里的 room），存在变量号统一为 ?3 + (谓词组索引)。
 * 更通用且严格的办法：只保留「非槽位参数在该观察里等于某个固定共享槽位语义值」的原子——
 * 这里采用极简规则：非槽位值统一映射到 ?2（共享单一关系连接变量）或按其是否出现在多个原子中区分：
 *   若某非槽位值 V 出现在 ≥2 个候选原子中（例如房间值同时出现在 at(item,room) 与 at_player(room)），
 *   给它分配连接变量 ?2；颜色值只出现在颜色谓词对中，给颜色变量分配 ?3（同一非槽位值多次出现复用同一变量号）。 */
static inline uint64_t so_value_role_sig(uint32_t v, const SOObs *o) {
    uint64_t sig = 0;
    for (int i = 0; i < o->before.n; ++i) {
        SOFact f = o->before.f[i];
        uint32_t av[2] = { f.a0, f.nargs >= 2 ? f.a1 : 0u };
        int contains_v = 0, has_slot = 0;
        int slot_here[2] = {-1, -1};
        for (int j = 0; j < f.nargs && j < 2; ++j) {
            for (int p = 0; p < o->narg; ++p) if (av[j] == o->args[p]) { slot_here[j] = p; has_slot = 1; }
            if (av[j] == v) contains_v = 1;
        }
        if (!contains_v || !has_slot) continue;
        for (int j = 0; j < f.nargs && j < 2; ++j) {
            if (av[j] != v) continue;
            int oj = j == 0 ? 1 : 0;
            int other_s = (oj < f.nargs && slot_here[oj] >= 0) ? slot_here[oj] : 2;
            uint64_t feat = (uint64_t)(f.pred * 16 + j * 4 + other_s + 1);
            uint64_t h = feat * 0x9E3779B97F4A7C15ULL;
            h ^= h >> 29;
            sig += h;
        }
    }
    return sig;
}

static inline int so_cand_atoms(const SOObs *o, SOFact *out, int maxn) {
    uint32_t vals[32]; uint64_t sigs[32]; int nv = 0;
    for (int i = 0; i < o->before.n && nv < 32; ++i) {
        SOFact f = o->before.f[i];
        uint32_t av[2] = { f.a0, f.nargs >= 2 ? f.a1 : 0u };
        int has_slot = 0;
        for (int j = 0; j < f.nargs && j < 2; ++j)
            for (int p = 0; p < o->narg; ++p) if (av[j] == o->args[p]) has_slot = 1;
        if (!has_slot) continue;
        for (int j = 0; j < f.nargs && j < 2; ++j) {
            uint32_t v = av[j];
            int is_s = 0;
            for (int p = 0; p < o->narg; ++p) if (v == o->args[p]) is_s = 1;
            if (is_s) continue;
            int dup = 0;
            for (int k = 0; k < nv; ++k) if (vals[k] == v) dup = 1;
            if (!dup && nv < 32) { vals[nv] = v; sigs[nv] = so_value_role_sig(v, o); nv++; }
        }
    }
    for (int i = 1; i < nv; ++i) {
        uint64_t ks = sigs[i]; uint32_t kv = vals[i]; int j = i - 1;
        while (j >= 0 && (sigs[j] > ks || (sigs[j] == ks && vals[j] > kv))) {
            sigs[j + 1] = sigs[j]; vals[j + 1] = vals[j]; j--;
        }
        sigs[j + 1] = ks; vals[j + 1] = kv;
    }
    int var_idx[32], next_var = 2;
    for (int i = 0; i < nv; ++i) {
        if (i > 0 && sigs[i] == sigs[i - 1]) var_idx[i] = var_idx[i - 1];
        else var_idx[i] = next_var++;
    }
    int n = 0;
    for (int i = 0; i < o->before.n && n < maxn; ++i) {
        SOFact f = o->before.f[i];
        uint32_t av[2] = { f.a0, f.nargs >= 2 ? f.a1 : 0u };
        int mapped[2] = {0, 0}, any_var = 0;
        for (int j = 0; j < f.nargs && j < 2; ++j) {
            int is_s = -1;
            for (int p = 0; p < o->narg; ++p) if (av[j] == o->args[p]) is_s = p;
            if (is_s >= 0) { av[j] = SO_VAR_BASE + (uint32_t)is_s; mapped[j] = 1; any_var = 1; continue; }
            int found = -1;
            for (int k = 0; k < nv; ++k) if (vals[k] == av[j]) found = k;
            if (found < 0) { mapped[j] = -1; break; }
            av[j] = SO_VAR_BASE + (uint32_t)var_idx[found]; mapped[j] = 1; any_var = 1;
        }
        if (any_var && mapped[0] != -1 && (f.nargs < 2 || mapped[1] != -1)) {
            SOFact r = so_fact(f.pred, f.nargs, av[0], f.nargs >= 2 ? av[1] : 0u);
            int dup = 0;
            for (int k = 0; k < n; ++k) if (so_fact_eq(&out[k], &r)) dup = 1;
            if (!dup) out[n++] = r;
        }
    }
    return n;
}

static inline int so_eff_same(const SOObs *a, const SOObs *b) {
    if (a->narg != b->narg || a->na != b->na || a->nd != b->nd) return 0;
    for (int pass = 0; pass < 2; ++pass) {
        const SOFact *x = pass ? a->del : a->add, *y = pass ? b->del : b->add;
        int nx = pass ? a->nd : a->na;
        for (int i = 0; i < nx; ++i) {
            int found = 0;
            for (int j = 0; j < nx; ++j) if (so_fact_eq(&x[i], &y[j])) found = 1;
            if (!found) return 0;
        }
    }
    return 1;
}

/* 简单鲁棒的 STRIPS 归纳：
 * 每个动作 act 把观察按「效果签名（add/del 模板的谓词与槽位引用模式）」分组；
 * 组内学习效果 del/add 的「存在变量绑定表」：
 *   - 构造正例样本的「绑定模式」（把 before 中具体对象 ID 映射为变量：参数->?0/?1，其它值->?2..按槽位原子顺序），
 *   - 对组内每个样本求一个「代表性绑定」与前置合取集合 P0（从该样本的池原子中选 100% 组内满足的最大公共合取），
 *   - 不做全量反例删除（避免全匹配空规则），只做「正例联合 100% 覆盖下的最小包含子集」贪心：
 *     从全候选池 P_all（在 >=95% 正例中存在的原子模板）开始，只要删掉某原子后仍能在所有正例中匹配
 *     且剩余前置数量更少（保持合取非空且**不删除效果对应的原子状态模板**）——简化为：
 *     保留「在所有正例中都存在（100%）的池原子」+ 「del 中与效果对应的前置原子」。
 * 关键改进：成功组样本数必须充足，因此对空效果不建规则；同时规划器在规则应用时检查真实状态。 */
static inline int so_pre_holds(const SOFact *pre, int np, const SOSet *st, const SOBind *argb) {
    SOBind out; return so_pre_match(pre, np, st, argb, &out);
}

static inline void so_rebuild_act(SOBrain *b, int act) {
    int w = 0;
    for (int i = 0; i < b->nr; ++i) if (b->r[i].act != act) b->r[w++] = b->r[i];
    b->nr = w;

    int idx[SO_MAXOBS], ni = 0;
    for (int i = 0; i < b->nobs; ++i) if (b->obs[i].act == act && (b->obs[i].na > 0 || b->obs[i].nd > 0)) idx[ni++] = i;

    /* 每个非空观察各产出一个候选规则（不合并不同模板），再用「正例保持覆盖、反例抑制」合并与筛选前置：
     * 先按精确 add/del 模板分组（规范化后） */
    int used[SO_MAXOBS]; memset(used, 0, sizeof used);
    for (int ii = 0; ii < ni && b->nr < SO_MAXRULES; ++ii) {
        if (used[ii]) continue;
        SOObs *ro = &b->obs[idx[ii]];
        int pos[256], npos = 0;
        for (int jj = ii; jj < ni && npos < 256; ++jj)
            if (!used[jj] && so_eff_same(ro, &b->obs[idx[jj]])) { pos[npos++] = idx[jj]; used[jj] = 1; }
        if (npos < 3) continue;   /* 至少 3 次独立成功才形成可靠规则，过滤偶然噪声 */

        /* 对 ro 的 before 用共享对象池生成规范化原子列表（同时输出 具体值 -> 变量 的映射） */
        /* 候选原子模板集合：取所有正例原子的交集（按 100% 正例联合满足做贪心裁剪） */
        SOFact pool[256]; int npool = 0;
        for (int p = 0; p < npos; ++p) {
            SOFact ca[64];
            int nc = so_cand_atoms(&b->obs[idx[pos[p]]], ca, 64);
            for (int k = 0; k < nc && npool < 256; ++k) {
                int dup = 0;
                for (int q = 0; q < npool; ++q) if (so_fact_eq(&pool[q], &ca[k])) { dup = 1; break; }
                if (!dup) pool[npool++] = ca[k];
            }
        }
        SORule ru; memset(&ru, 0, sizeof ru);
        ru.act = ro->act; ru.narg = ro->narg; ru.na = ro->na; ru.nd = ro->nd;
        ru.support = (uint32_t)npos; ru.active = 1;
        for (int k = 0; k < ru.na; ++k) ru.add[k] = ro->add[k];
        for (int k = 0; k < ru.nd; ++k) ru.del[k] = ro->del[k];

        /* 初始候选：在 >=90% 正例中可匹配的原子（含所有必需条件） */
        SOFact cand[256]; int ncand = 0;
        for (int c = 0; c < npool && ncand < 256; ++c) {
            int ok = 0;
            for (int p = 0; p < npos; ++p) {
                SOObs *po = &b->obs[idx[pos[p]]];
                SOBind ab; so_bind_init(&ab);
                for (int q = 0; q < po->narg; ++q) so_bind_set(&ab, q, po->args[q]);
                if (so_pre_holds(&pool[c], 1, &po->before, &ab)) ok++;
            }
            if (ok * 10 >= npos * 9) cand[ncand++] = pool[c];
        }
        /* 反例统计用（对候选合取在反例中的触发判定，抽最多 200 个反例） */
        int nneg_total = 0, neg_pick[256], nsel = 0;
        for (int j = 0; j < b->nobs && nsel < 200; ++j) {
            if (b->obs[j].act != act) continue;
            int isp = 0;
            for (int p = 0; p < npos; ++p) if (pos[p] == j) { isp = 1; break; }
            if (!isp) { neg_pick[nsel++] = j; nneg_total = nsel; }
        }
        /* 贪心：优先加入「能把反例过滤得最狠」的原子，直到剩余反例误报接近 0 或加不进为止（每次保持正例覆盖 >=90%） */
        int cur_cov = 0;
        {
            SOBind ab, o;
            int full_ok = 1;
            (void)full_ok;
            (void)cur_cov; (void)ab; (void)o;
        }
        /* 迭代加入候选：每轮选一个使（剩余反例数最少、正例覆盖 >=90%）的原子，最多 SO_MAXPRE 个 */
        int in_sel[256]; memset(in_sel, 0, sizeof in_sel);
        while (ru.np < SO_MAXPRE) {
            int best_c = -1, best_neg_after = nneg_total + 1;
            for (int c = 0; c < ncand; ++c) {
                if (in_sel[c]) continue;
                SOFact trial[SO_MAXPRE];
                for (int k = 0; k < ru.np; ++k) trial[k] = ru.pre[k];
                trial[ru.np] = cand[c];
                int pos_ok = 0;
                for (int p = 0; p < npos; ++p) {
                    SOObs *po = &b->obs[idx[pos[p]]];
                    SOBind ab, o; so_bind_init(&ab); so_bind_init(&o);
                    for (int q = 0; q < po->narg; ++q) so_bind_set(&ab, q, po->args[q]);
                    if (so_pre_match(trial, ru.np + 1, &po->before, &ab, &o)) pos_ok++;
                }
                if (pos_ok * 10 < npos * 9) continue;   /* 正例覆盖跌破 90% 不选 */
                int neg_hit = 0;
                for (int k = 0; k < nsel; ++k) {
                    SOObs *no = &b->obs[neg_pick[k]];
                    SOBind ab, o; so_bind_init(&ab); so_bind_init(&o);
                    for (int q = 0; q < no->narg; ++q) so_bind_set(&ab, q, no->args[q]);
                    if (so_pre_match(trial, ru.np + 1, &no->before, &ab, &o)) neg_hit++;
                }
                if (neg_hit < best_neg_after) { best_neg_after = neg_hit; best_c = c; }
            }
            if (best_c < 0) break;
            /* 若已选前置本身反例误报已为 0 且新候选不能继续降低误报，则停止，避免堆叠无关条件 */
            if (ru.np > 0) {
                int cur_neg = 0;
                for (int k = 0; k < nsel; ++k) {
                    SOObs *no = &b->obs[neg_pick[k]];
                    SOBind ab, o; so_bind_init(&ab); so_bind_init(&o);
                    for (int q = 0; q < no->narg; ++q) so_bind_set(&ab, q, no->args[q]);
                    if (so_pre_match(ru.pre, ru.np, &no->before, &ab, &o)) cur_neg++;
                }
                if (best_neg_after >= cur_neg) break;
            }
            in_sel[best_c] = 1;
            ru.pre[ru.np++] = cand[best_c];
        }

        /* del 中未绑定常量处理：把 ro->before 中效果删除对应的位置事实找出来，若其变量值与前置变量值一致则映射 */
        SOBind ab, outb; so_bind_init(&ab); so_bind_init(&outb);
        for (int q = 0; q < ro->narg; ++q) so_bind_set(&ab, q, ro->args[q]);
        int has_m = so_pre_match(ru.pre, ru.np, &ro->before, &ab, &outb);
        for (int i = 0; i < ru.nd; ++i) {
            uint32_t dv[2] = { ru.del[i].a0, ru.del[i].a1 };
            for (int j = 0; j < ru.del[i].nargs && j < 2; ++j) {
                uint32_t v = dv[j];
                if (so_is_var(v)) continue;
                uint32_t mapped = SO_WILD_VAR;
                if (has_m) {
                    for (int slot = 2; slot < 32; ++slot) {
                        uint32_t bv;
                        if (so_bind_get(&outb, slot, &bv) && bv == v) { mapped = SO_VAR_BASE + (uint32_t)slot; break; }
                    }
                }
                dv[j] = mapped;
            }
            ru.del[i].a0 = dv[0]; if (ru.del[i].nargs >= 2) ru.del[i].a1 = dv[1];
        }
        (void)nneg_total;
        b->r[b->nr++] = ru;
    }
}

static inline void so_observe(SOBrain *b, int act, int narg, const uint32_t *args,
                              const SOSet *before, const SOSet *after) {
    if (!b || !before || !after || narg > SO_MAXARGS) return;
    if (act >= 0 && act < 16)
        for (int p = 0; p < narg; ++p)
            if (args[p] < SO_MAXOBJ) b->role_count[act][p][args[p]]++;
    SOObs *o;
    if (b->nobs < SO_MAXOBS) o = &b->obs[b->nobs++];
    else { o = &b->obs[b->obs_head % SO_MAXOBS]; b->obs_head = (b->obs_head + 1) % SO_MAXOBS; }
    memset(o, 0, sizeof *o);
    o->act = (uint16_t)act; o->narg = narg;
    for (int p = 0; p < narg; ++p) o->args[p] = args[p];
    o->before = *before; o->after = *after;
    for (int i = 0; i < after->n && o->na < SO_MAXADD; ++i)
        if (!so_set_has(before, &after->f[i])) o->add[o->na++] = so_abs_slot(&after->f[i], narg, args);
    for (int i = 0; i < before->n && o->nd < SO_MAXDEL; ++i)
        if (!so_set_has(after, &before->f[i])) o->del[o->nd++] = so_abs_slot(&before->f[i], narg, args);
    b->total_obs++;
    /* 每隔 16 次观察重建一次该动作规则，避免每次全量归纳开销；首次少量样本立即建 */
    if (b->total_obs <= 24 || (b->total_obs % 16) == 0 || (b->total_obs < 128 && (b->total_obs % 4) == 0))
        so_rebuild_act(b, act);
}

/* 强制立即重建全部动作规则（训练/学习批次结束时调用） */
static inline void so_finalize(SOBrain *b) {
    int acts[16], na = 0;
    for (int i = 0; i < b->nobs; ++i) {
        int a = b->obs[i].act, seen = 0;
        for (int k = 0; k < na; ++k) if (acts[k] == a) seen = 1;
        if (!seen && na < 16) acts[na++] = a;
    }
    for (int k = 0; k < na; ++k) so_rebuild_act(b, acts[k]);
}

typedef struct { SOFact want[8]; int n; } SOGoal;
static inline int so_goal_met(const SOSet *s, const SOGoal *g) {
    for (int i = 0; i < g->n; ++i) if (!so_set_has(s, &g->want[i])) return 0;
    return 1;
}
static inline int so_set_eq(const SOSet *a, const SOSet *b) {
    if (a->n != b->n) return 0;
    for (int i = 0; i < a->n; ++i) if (!so_set_has(b, &a->f[i])) return 0;
    return 1;
}

typedef struct {
    int found, nact, expanded;
    int act[SO_MAXPLAN], narg[SO_MAXPLAN];
    uint32_t arg0[SO_MAXPLAN], arg1[SO_MAXPLAN];
} SOPlan;

typedef struct { SOSet s; int g, parent, act, narg; uint32_t a0, a1; } SONode;


/* —— 参数化经验重绑定（基于真实案例的结构对齐模拟，杜绝归纳出的假规则） —— */
typedef struct { uint32_t map[SO_MAXOBJ]; uint32_t used_target[SO_MAXOBJ]; int used; } SOMap;

/* 寻找把经验状态 eb 中的对象映射到当前状态 cur 中对象的双射，使得映射后的 eb 是 cur 的子集，
 * 且动作参数 arg_old[p] -> arg_new[p] 固定。找到后输出该映射并生成 add/del。 */
typedef struct {
    const SOObs *ob;
    const SOSet *cur;
    const uint32_t *na;
    uint32_t allv[32];          /* 案例上下文中需要映射的变量值（如房间、颜色等） */
    uint32_t tbl[SO_MAXOBJ];    /* allv -> 当前状态对应值（0 表示尚未映射） */
    uint32_t dst_cand[64];      /* 可映射到的候选值 */
    int nv, ndst, budget;
} SOCaseCtx;

/* 值是否为案例参数槽位 */
static inline int so_case_slot_of(const SOCaseCtx *c, uint32_t raw) {
    for (int p = 0; p < c->ob->narg; ++p)
        if (raw == c->ob->args[p] || (so_is_var(raw) && so_var_id(raw) == p)) return p;
    return -1;
}

static inline int so_case_partial_ok(const SOCaseCtx *c) {
    for (int i = 0; i < c->ob->before.n; ++i) {
        SOFact f = c->ob->before.f[i];
        uint32_t av[2] = { f.a0, f.nargs >= 2 ? f.a1 : 0u };
        int has_slot = 0, ready = 1;
        for (int j = 0; j < f.nargs && j < 2; ++j) {
            int sp = so_case_slot_of(c, av[j]);
            if (sp >= 0) { av[j] = c->na[sp]; has_slot = 1; continue; }
            uint32_t tv = av[j] < SO_MAXOBJ ? c->tbl[av[j]] : 0;
            if (tv != 0) { av[j] = tv; }
            else {
                /* 未映射的变量（在 allv 中）：该事实暂不检查 */
                for (int k = 0; k < c->nv; ++k) if (c->allv[k] == av[j]) { ready = 0; break; }
                /* 不在 allv 中的纯背景对象：整原子忽略（不限制匹配） */
                ready = 0;
            }
        }
        (void)has_slot;
        if (!ready) continue;
        SOFact nf = so_fact(f.pred, f.nargs, av[0], f.nargs >= 2 ? av[1] : 0u);
        if (!so_set_has(c->cur, &nf)) return 0;
    }
    return 1;
}

static inline int so_case_rec(SOCaseCtx *c, int depth) {
    if (--c->budget <= 0) return 0;
    if (depth == c->nv) return so_case_partial_ok(c);
    uint32_t sv = c->allv[depth];
    for (int j = 0; j < c->ndst; ++j) {
        uint32_t dv = c->dst_cand[j];
        int used = 0;
        for (int p = 0; p < c->ob->narg; ++p) if (dv == c->na[p]) used = 1;
        for (int k = 0; k < depth; ++k) if (c->tbl[c->allv[k]] == dv) used = 1;
        if (used) continue;
        c->tbl[sv] = dv;
        if (so_case_partial_ok(c) && so_case_rec(c, depth + 1)) return 1;
        c->tbl[sv] = 0;
    }
    return 0;
}

static inline int so_case_sim(const SOObs *ob, const SOSet *cur, const uint32_t *new_args, SOSet *out) {
    SOCaseCtx c; memset(&c, 0, sizeof c);
    c.ob = ob; c.cur = cur; c.na = new_args; c.budget = 12000;
    /* 收集上下文值：只收「与槽位参数共享原子的非参数值」，以及「玩家当前位置值」这类一元关系中的参数（通过共享房间自动关联） */
    for (int pass = 0; pass < 2 && c.nv < 24; ++pass) {
        for (int i = 0; i < ob->before.n && c.nv < 24; ++i) {
            SOFact f = ob->before.f[i];
            int has_arg = 0;
            for (int p = 0; p < ob->narg; ++p)
                if (f.a0 == ob->args[p] || (f.nargs >= 2 && f.a1 == ob->args[p])) has_arg = 1;
            if ((pass == 0 && !has_arg) || (pass == 1 && has_arg)) continue;
            uint32_t v[2] = { f.a0, f.a1 };
            for (int j = 0; j < f.nargs && j < 2; ++j) {
                uint32_t x = v[j];
                int is_arg = 0, dup = 0;
                for (int p = 0; p < ob->narg; ++p) if (x == ob->args[p]) is_arg = 1;
                if (is_arg) continue;
                if (pass == 1) {
                    /* pass 1 只收已经在 allv 里共享的变量的所在原子的另一个值（如 at_player(room) 里的 room 已在 allv） */
                    continue;
                }
                for (int k = 0; k < c.nv; ++k) if (c.allv[k] == x) dup = 1;
                if (!dup) c.allv[c.nv++] = x;
            }
        }
    }
    /* 确保玩家位置原子 (at_player(room)) 中的 room 若与槽位原子的位置共享值已在 allv 中——上面已包含。
     * 补充：把 before 中所有「已知已在 allv 中值所在的同值原子」里的其它值也纳入（房间统一） */
    /* 预固定参数对象的属性值（如颜色）：color(slot, V) 中 V 预固定为 cur 中 color(new_arg, V_cur) */
    uint32_t premap_k[24], premap_v[24]; int npremap = 0;
    for (int i = 0; i < ob->before.n; ++i) {
        SOFact f = ob->before.f[i];
        if (f.nargs != 2) continue;
        for (int p = 0; p < ob->narg; ++p) {
            uint32_t other = 0; int which_pos = 0;
            if (f.a0 == ob->args[p]) { other = f.a1; which_pos = 1; }
            else if (f.a1 == ob->args[p]) { other = f.a0; which_pos = 2; }
            else continue;
            int is_arg = 0;
            for (int q = 0; q < ob->narg; ++q) if (other == ob->args[q]) is_arg = 1;
            if (is_arg) continue;
            /* 排除位置关系（P_AT 或 P_DIN，即其中位置参数本身也是一元 at_player 的参数的情况）：
             * 判定方式：若 other 同时出现在某个不含参数对象的一元原子（如 at_player(room)）或作为位置参数出现，则不当作纯属性预固定 */
            int also_pos = 0;
            for (int q = 0; q < ob->before.n; ++q) {
                SOFact g = ob->before.f[q];
                if (g.pred != f.pred && (g.a0 == other || (g.nargs >= 2 && g.a1 == other))) {
                    /* 若 g 是位置/房间相关（其值在别的原子也作位置），保守不预固定房间 */
                    if (g.nargs == 1 || g.nargs >= 2) {
                        /* 检查 other 是否作为至少两个不同谓词的参数出现（颜色只出现在 color 谓词；房间出现在 at 和 at_player 或 door_in） */
                    }
                }
            }
            int other_pred_cnt = 0;
            for (int q = 0; q < ob->before.n; ++q) {
                SOFact g = ob->before.f[q];
                if (g.a0 == other || (g.nargs >= 2 && g.a1 == other)) {
                    /* 检查是否为另一个不同的谓词 */
                    int diff_pred = (g.pred != f.pred);
                    if (diff_pred) { other_pred_cnt = 1; break; }
                }
            }
            if (other_pred_cnt) also_pos = 1;
            if (also_pos) continue;
            for (int k = 0; k < cur->n; ++k) {
                SOFact cf = cur->f[k];
                if (cf.pred != f.pred || cf.nargs != 2) continue;
                uint32_t vcur = 0;
                if (which_pos == 1 && cf.a0 == new_args[p]) vcur = cf.a1;
                else if (which_pos == 2 && cf.a1 == new_args[p]) vcur = cf.a0;
                if (vcur) { premap_k[npremap] = other; premap_v[npremap++] = vcur; break; }
            }
        }
    }
    /* 从 allv 中移除已预固定值并写入 tbl，同时把一元位置共享变量（如 at_player 的 room）保证在 allv */
    for (int m = 0; m < npremap; ++m) c.tbl[premap_k[m]] = premap_v[m];
    /* 把一元原子参数值若与 allv 中已有值相同则自然共享；把 at_player 型一元房间参数补进 allv */
    for (int i = 0; i < ob->before.n && c.nv < 20; ++i) {
        SOFact f = ob->before.f[i];
        if (f.nargs != 1) continue;
        uint32_t x = f.a0;
        if (so_case_slot_of(&c, x) >= 0 || c.tbl[x] != 0) continue;
        int dup = 0; for (int k = 0; k < c.nv; ++k) if (c.allv[k] == x) dup = 1;
        if (!dup) c.allv[c.nv++] = x;
    }
    int w = 0;
    for (int k = 0; k < c.nv; ++k) if (c.tbl[c.allv[k]] == 0) c.allv[w++] = c.allv[k];
    c.nv = w;

    for (int i = 0; i < cur->n && c.ndst < 64; ++i) {
        uint32_t v[2] = { cur->f[i].a0, cur->f[i].a1 };
        for (int j = 0; j < cur->f[i].nargs && j < 2 && c.ndst < 64; ++j) {
            uint32_t x = v[j], dummy = 0; (void)dummy;
            int is_arg = 0, dup = 0;
            for (int p = 0; p < ob->narg; ++p) if (x == new_args[p]) is_arg = 1;
            if (is_arg) continue;
            for (int k = 0; k < c.ndst; ++k) if (c.dst_cand[k] == x) dup = 1;
            if (!dup) c.dst_cand[c.ndst++] = x;
        }
    }
    if (c.nv > 6 || c.nv > c.ndst) return 0;
    if (!so_case_rec(&c, 0)) return 0;

    *out = *cur;
    for (int i = 0; i < ob->nd; ++i) {
        SOFact d = ob->del[i];
        SOBind tmp_full; so_bind_init(&tmp_full);
        for (int j = 0; j < ob->narg && j < 2; ++j) so_bind_set(&tmp_full, j, new_args[j]);
        /* 直接用槽位绑定加 tbl 映射删除 */
        for (int j = 0; j < out->n; ) {
            SOFact f = out->f[j];
            int match = f.pred == d.pred && f.nargs == d.nargs;
            if (match) {
                uint32_t da[2] = { d.a0, d.nargs >= 2 ? d.a1 : 0u };
                for (int q = 0; q < d.nargs && q < 2; ++q) {
                    int sp = so_case_slot_of(&c, da[q]);
                    uint32_t val = f.a0; uint32_t actual = q == 0 ? f.a0 : f.a1;
                    (void)val;
                    if (sp >= 0) { if (actual != new_args[sp]) match = 0; }
                    else {
                        uint32_t mapped = da[q] < SO_MAXOBJ ? c.tbl[da[q]] : da[q];
                        if (mapped == 0) {
                            /* 未绑定上下文值（如 del 的旧房间）：匹配任意值 */
                        } else if (actual != mapped) match = 0;
                    }
                }
            }
            if (match) { out->f[j] = out->f[out->n - 1]; out->n--; } else j++;
        }
    }
    for (int i = 0; i < ob->na; ++i) {
        SOFact a = ob->add[i];
        uint32_t av[2] = { a.a0, a.nargs >= 2 ? a.a1 : 0u };
        int okv = 1;
        for (int q = 0; q < a.nargs && q < 2; ++q) {
            int sp = so_case_slot_of(&c, av[q]);
            if (sp >= 0) av[q] = new_args[sp];
            else {
                uint32_t mapped = av[q] < SO_MAXOBJ ? c.tbl[av[q]] : av[q];
                if (mapped == 0) okv = 0; else av[q] = mapped;
            }
        }
        if (okv) so_set_add(out, so_fact(a.pred, a.nargs, av[0], a.nargs >= 2 ? av[1] : 0u));
    }
    return 1;
}

static inline SOPlan so_plan(const SOBrain *b, const SOSet *start,
                             const uint32_t *objs, int nobjs, const SOGoal *goal,
                             int maxdepth, int budget) {
    SOPlan r; memset(&r, 0, sizeof r);
    static SONode nodes[SO_MAXNODES];
    int nn = 1, head = 0, sims = 0;
    nodes[0].s = *start; nodes[0].g = 0; nodes[0].parent = -1; nodes[0].act = -1; nodes[0].narg = 0;
    while (head < nn) {
        int ci = head++;
        r.expanded++;
        if (so_goal_met(&nodes[ci].s, goal)) {
            int seq[SO_MAXPLAN], s0[SO_MAXPLAN], s1[SO_MAXPLAN], ng[SO_MAXPLAN], sn = 0, p = ci;
            while (p > 0 && sn < SO_MAXPLAN) {
                seq[sn] = nodes[p].act; s0[sn] = nodes[p].a0; s1[sn] = nodes[p].a1;
                ng[sn] = nodes[p].narg; sn++; p = nodes[p].parent;
            }
            for (int i = sn - 1; i >= 0; --i) {
                r.act[r.nact] = seq[i]; r.arg0[r.nact] = (uint32_t)s0[i];
                r.arg1[r.nact] = (uint32_t)s1[i]; r.narg[r.nact] = ng[i]; r.nact++;
            }
            r.found = 1;
            return r;
        }
        if (nodes[ci].g >= maxdepth) continue;
        /* 遍历代表案例（按 act + add/del 谓词与变量签名去重，避免重复案例耗尽预算） */
        for (int oi = 0; oi < b->nobs; ++oi) {
            const SOObs *ob = &b->obs[oi];
            if (ob->na == 0 && ob->nd == 0) continue;
            int dup_case = 0, same_cnt = 0;
            for (int pj = 0; pj < oi; ++pj) {
                const SOObs *pr = &b->obs[pj];
                if (pr->na == 0 && pr->nd == 0) continue;
                if (so_eff_same(ob, pr)) {
                    if (pr->args[0] == ob->args[0] && pr->args[1] == ob->args[1]) { dup_case = 1; break; }
                    same_cnt++;
                    if (same_cnt >= 32) { dup_case = 1; break; }
                }
            }
            if (dup_case) continue;
            int ncomb = ob->narg == 0 ? 1 : (ob->narg == 1 ? nobjs : nobjs * nobjs);
            for (int cb = 0; cb < ncomb; ++cb) {
                if (sims > budget) return r;
                uint32_t a0 = 0, a1 = 0, na[2];
                if (ob->narg == 1) { a0 = objs[cb]; na[0] = a0; }
                else if (ob->narg == 2) { a0 = objs[cb / nobjs]; a1 = objs[cb % nobjs]; na[0] = a0; na[1] = a1; }
                SOSet nx;
                sims++;
                if (!so_case_sim(ob, &nodes[ci].s, na, &nx)) continue;
                if (so_set_eq(&nx, &nodes[ci].s)) continue;
                int dup = 0;
                for (int k = 0; k < nn; ++k) if (so_set_eq(&nodes[k].s, &nx)) { dup = 1; break; }
                if (dup || nn >= SO_MAXNODES) continue;
                nodes[nn].s = nx; nodes[nn].g = nodes[ci].g + 1;
                nodes[nn].parent = ci; nodes[nn].act = ob->act; nodes[nn].narg = ob->narg;
                nodes[nn].a0 = a0; nodes[nn].a1 = a1;
                nn++;
            }
        }
    }
    return r;
}

#endif /* AIP_SDR_OBJECT_H */
