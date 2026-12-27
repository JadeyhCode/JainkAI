/* sdr_transfer.h — v0.17pre 阶段 B：从复用对象变量到复用关系结构（纯 C11、无神经网络）。
 *
 * 从已学到的参数化规则中抽取「关系结构技能」：保留谓词元数、变量共享结构、角色方向、
 * 必要条件和副作用，去掉具体对象编号。新世界用不同谓词/动作编号时：
 *   1. 用观测差分的结构签名（SDR）从技能库召回相似技能；
 *   2. 枚举「旧谓词角色 → 新世界谓词」的单射映射与候选动作；
 *   3. 用新世界的少量真实观测校验映射，只接受零矛盾且确实触发的映射；
 *   4. 把验证通过的技能实例化为新世界规则供规划器使用；无一致映射时不安装错误规则，
 *      旧世界技能库保持原样。
 *
 * 无梯度、无反向传播；谓词/动作编号只是整数 ID，语言不在推理路径中。
 */
#ifndef AIP_SDR_TRANSFER_H
#define AIP_SDR_TRANSFER_H

#include "sdr.h"
#include "sdr_symbolic.h"
#include "sdr_config.h"

#define TR_MAXSKILL   32
#define TR_MAXPRED    16
#define TR_MAXOBS     512
#define TR_MAXMAP     4096

typedef struct {
    int npred;
    uint16_t preds[TR_MAXPRED];   /* 角色号 -> 旧世界谓词 ID */
    int npos, nneg, nadd, ndel;
    SYFact pos[SY_MAXPRE], neg[SY_MAXPRE], add[SY_MAXADD], del[SY_MAXDEL];
    uint16_t act;
    int narg;
    Sdr eff_sig;
    Sdr full_sig;
} TRSkill;

typedef struct {
    TRSkill sk[TR_MAXSKILL];
    int nsk;
    int source_world;
    int ablate_recall;        /* 消融：0=用 SDR 召回筛选；1=不做 SDR 筛选，穷举全部技能 */
    int ablate_substructure;  /* 消融：1=关闭部分效果/子结构迁移回退 */
    int recall_candidates;    /* 诊断：被 SDR 召回命中的技能-动作候选数 */
    int validated_maps;       /* 诊断：通过零矛盾校验的映射数 */
    int last_installed;       /* 诊断：上次迁移安装的规则数 */
    int last_sim_calls;       /* 诊断：上次迁移的 SDR 相似度计算次数 */
    int effect_transfers;     /* 诊断：效果模板迁移（前置重学）安装数 */
    int substructure_transfers; /* 诊断：部分效果匹配/子结构迁移安装数 */
    int max_skills;           /* 启动参数：技能库上限 */
    int max_preds;            /* 启动参数：谓词角色上限 */
    int cfg_ready;
} TRLibrary;

static inline void tr_apply_config(TRLibrary *lib) {
    if (!lib || lib->cfg_ready) return;
    const SdrConfig *cfg = sdr_config();
    lib->max_skills = sdr_clamp_int(cfg->transfer_skills, 1, TR_MAXSKILL);
    lib->max_preds = sdr_clamp_int(cfg->transfer_preds, 1, TR_MAXPRED);
    lib->cfg_ready = 1;
}

typedef struct {
    int act, narg;
    uint32_t map[TR_MAXPRED];     /* 角色号 -> 新谓词 ID（0 表示未映射） */
    int nfire, ncons, nobs;
} TRMapCand;

typedef struct {
    int installed;
    int act;
    int narg;
    uint32_t map[TR_MAXPRED];
    int npred;
    int nfire;
    int ncons;
    int nobs;
} TRTransfer;

/* —— 结构签名：忽略具体谓词 ID，只保留效果/前置的元数与变量共享形状 —— */
static inline int tr_token(char *buf, size_t cap, char kind, int nargs, const uint32_t *a) {
    int n = snprintf(buf, cap, "%c|%d|", kind, nargs);
    for (int i = 0; i < nargs; ++i) {
        char t[24];
        if (sy_is_var(a[i]) && sy_var_id(a[i]) < SY_SLOT_VARS)
            snprintf(t, sizeof t, "s%d,", sy_var_id(a[i]));
        else if (sy_is_var(a[i]))
            snprintf(t, sizeof t, "e,");
        else
            snprintf(t, sizeof t, "c,");
        n += snprintf(buf + n, cap - (size_t)n, "%s", t);
        if (n >= (int)cap - 1) break;
    }
    return n;
}

/* 把原子按「变量首次出现顺序」规范化为结构 token，排序后编码为 SDR。
 * 使用组合编码（字符共享给出部分相似），使元数与变量共享形状不同的结构得到不同签名。 */
static inline void tr_atom_sig(const SYFact *f, int nf, char kind, Sdr *out) {
    char toks[TR_MAXPRED][64];
    int nt = 0;
    int var_map[64];
    for (int i = 0; i < 64; ++i) var_map[i] = -1;
    int next_var = 0;
    for (int i = 0; i < nf && nt < TR_MAXPRED; ++i) {
        uint32_t a[3] = { 0, 0, 0 };
        for (int q = 0; q < f[i].nargs; ++q) {
            uint32_t v = f[i].a[q];
            if (sy_is_var(v) && sy_var_id(v) < SY_SLOT_VARS) { a[q] = v; continue; }
            if (sy_is_var(v)) {
                int id = sy_var_id(v);
                if (id >= 0 && id < 64) {
                    if (var_map[id] < 0) var_map[id] = next_var++;
                    a[q] = SY_VAR_BASE + (uint32_t)(SY_SLOT_VARS + var_map[id]);
                } else a[q] = SY_VAR_BASE + (uint32_t)SY_SLOT_VARS;
            } else a[q] = 0;
        }
        tr_token(toks[nt], sizeof toks[nt], kind, f[i].nargs, a);
        nt++;
    }
    for (int i = 0; i < nt; ++i)
        for (int j = i + 1; j < nt; ++j)
            if (strcmp(toks[j], toks[i]) < 0) {
                char tmp[64]; memcpy(tmp, toks[i], sizeof tmp);
                memcpy(toks[i], toks[j], sizeof tmp);
                memcpy(toks[j], tmp, sizeof tmp);
            }
    char joined[TR_MAXPRED * 68];
    joined[0] = 0;
    for (int i = 0; i < nt; ++i) {
        if (i > 0) strncat(joined, ";", sizeof joined - strlen(joined) - 1);
        strncat(joined, toks[i], sizeof joined - strlen(joined) - 1);
    }
    if (nt == 0) sdr_clear(out);
    else sdr_encode_comp(joined, out);
}

/* 由 add/del（以及可选的正/负前置）构造结构签名 */
static inline void tr_combine_sig(const SYFact *a, int na, const SYFact *d, int nd,
                                  const SYFact *p, int np, const SYFact *n, int nn, Sdr *out) {
    char joined[TR_MAXPRED * 4 * 68];
    joined[0] = 0;
    const SYFact *arrs[4] = { p, n, a, d };
    int cnts[4] = { np, nn, na, nd };
    char kinds[4] = { 'P', 'N', 'A', 'D' };
    char toks[TR_MAXPRED * 4][64];
    int nt = 0;
    for (int pass = 0; pass < 4; ++pass) {
        for (int i = 0; i < cnts[pass] && nt < TR_MAXPRED * 4; ++i) {
            tr_token(toks[nt], sizeof toks[nt], kinds[pass], arrs[pass][i].nargs, arrs[pass][i].a);
            nt++;
        }
    }
    for (int i = 0; i < nt; ++i)
        for (int j = i + 1; j < nt; ++j)
            if (strcmp(toks[j], toks[i]) < 0) {
                char tmp[64]; memcpy(tmp, toks[i], sizeof tmp);
                memcpy(toks[i], toks[j], sizeof tmp);
                memcpy(toks[j], tmp, sizeof tmp);
            }
    for (int i = 0; i < nt; ++i) {
        if (i > 0) strncat(joined, ";", sizeof joined - strlen(joined) - 1);
        strncat(joined, toks[i], sizeof joined - strlen(joined) - 1);
    }
    if (nt == 0) sdr_clear(out);
    else sdr_encode_comp(joined, out);
}

static inline void tr_skill_sigs(TRSkill *sk) {
    tr_combine_sig(sk->add, sk->nadd, sk->del, sk->ndel, NULL, 0, NULL, 0, &sk->eff_sig);
    tr_combine_sig(sk->add, sk->nadd, sk->del, sk->ndel, sk->pos, sk->npos, sk->neg, sk->nneg, &sk->full_sig);
}

static inline int tr_skill_add_rule(TRLibrary *lib, const SYRule *r) {
    if (!lib) return -1;
    tr_apply_config(lib);
    if (!r || lib->nsk >= lib->max_skills) return -1;
    TRSkill *sk = &lib->sk[lib->nsk];
    memset(sk, 0, sizeof *sk);
    sk->act = r->act;
    sk->narg = r->narg;
    sk->npos = r->np > SY_MAXPRE ? SY_MAXPRE : r->np;
    sk->nneg = r->nn > SY_MAXPRE ? SY_MAXPRE : r->nn;
    sk->nadd = r->na > SY_MAXADD ? SY_MAXADD : r->na;
    sk->ndel = r->nd > SY_MAXDEL ? SY_MAXDEL : r->nd;
    for (int i = 0; i < sk->npos; ++i) sk->pos[i] = r->pos[i];
    for (int i = 0; i < sk->nneg; ++i) sk->neg[i] = r->neg[i];
    for (int i = 0; i < sk->nadd; ++i) sk->add[i] = r->add[i];
    for (int i = 0; i < sk->ndel; ++i) sk->del[i] = r->del[i];
    /* 谓词角色：按正前置、负前置、效果中首次出现顺序编号 */
    int np = 0;
    for (int pass = 0; pass < 4; ++pass) {
        const SYFact *arr = pass == 0 ? sk->pos : (pass == 1 ? sk->neg : (pass == 2 ? sk->add : sk->del));
        int cnt = pass == 0 ? sk->npos : (pass == 1 ? sk->nneg : (pass == 2 ? sk->nadd : sk->ndel));
        for (int i = 0; i < cnt; ++i) {
            int found = 0;
            for (int k = 0; k < np; ++k) if (sk->preds[k] == arr[i].pred) found = 1;
            if (!found && np < lib->max_preds) sk->preds[np++] = arr[i].pred;
        }
    }
    sk->npred = np;
    tr_skill_sigs(sk);
    lib->nsk++;
    return lib->nsk - 1;
}

static inline int tr_skill_role(const TRSkill *sk, int pred) {
    for (int i = 0; i < sk->npred; ++i) if (sk->preds[i] == pred) return i;
    return -1;
}

/* 从新世界观测中取某动作一个非空效果样本，生成结构签名（用于 SDR 召回） */
static inline int tr_obs_effect_sig(const SYBrain *b, int act, int narg, Sdr *out) {
    for (int i = 0; i < b->nobs; ++i) {
        const SYObs *o = &b->obs[i];
        if (o->act != act || o->narg != narg) continue;
        SYFact ad[SY_MAXADD], dl[SY_MAXDEL];
        int na = 0, nd = 0;
        sy_eff_template(b, o, ad, &na, dl, &nd);
        if (na == 0 && nd == 0) continue;
        sy_canon_eff(ad, &na, dl, &nd);
        Sdr sa, sd, u;
        tr_atom_sig(ad, na, 'A', &sa);
        tr_atom_sig(dl, nd, 'D', &sd);
        sdr_union(&sa, &sd, &u);
        sdr_thin(&u, out);
        return 1;
    }
    sdr_clear(out);
    return 0;
}

/* SDR 召回：返回与查询效果签名最相似的技能下标（无候选时 -1） */
static inline int tr_recall(const TRLibrary *lib, const Sdr *query, double *best_sim) {
    int best = -1;
    double bs = 0.0;
    for (int i = 0; i < lib->nsk; ++i) {
        double s = sdr_sim(query, &lib->sk[i].eff_sig);
        if (s > bs) { bs = s; best = i; }
    }
    if (best_sim) *best_sim = bs;
    return best;
}

/* 收集新世界观测中出现的谓词（按元数分组） */
static inline int tr_collect_preds(const SYBrain *b, int nargs, uint32_t *out, int max) {
    int n = 0;
    for (int i = 0; i < b->nobs; ++i) {
        const SYObs *o = &b->obs[i];
        for (int pass = 0; pass < 2; ++pass) {
            const SYSet *s = pass ? &o->after : &o->before;
            for (int j = 0; j < s->n; ++j) {
                if (s->f[j].nargs != nargs) continue;
                int found = 0;
                for (int k = 0; k < n; ++k) if (out[k] == s->f[j].pred) found = 1;
                if (!found && n < max) out[n++] = s->f[j].pred;
            }
        }
    }
    return n;
}

static inline int tr_collect_acts(const SYBrain *b, int narg, int *out, int max) {
    int n = 0;
    for (int i = 0; i < b->nobs; ++i) {
        if (b->obs[i].narg != narg) continue;
        int found = 0;
        for (int k = 0; k < n; ++k) if (out[k] == b->obs[i].act) found = 1;
        if (!found && n < max) out[n++] = b->obs[i].act;
    }
    return n;
}

/* 用映射实例化技能为规则；映射不完整时返回 0 */
static inline int tr_instantiate(const TRSkill *sk, const uint32_t *map, SYRule *out) {
    memset(out, 0, sizeof *out);
    out->act = sk->act;
    out->narg = (uint8_t)sk->narg;
    out->np = sk->npos;
    out->nn = sk->nneg;
    out->na = sk->nadd;
    out->nd = sk->ndel;
    out->support = 1;
    out->active = 1;
    for (int pass = 0; pass < 4; ++pass) {
        const SYFact *arr = pass == 0 ? sk->pos : (pass == 1 ? sk->neg : (pass == 2 ? sk->add : sk->del));
        int cnt = pass == 0 ? sk->npos : (pass == 1 ? sk->nneg : (pass == 2 ? sk->nadd : sk->ndel));
        SYFact *dst = pass == 0 ? out->pos : (pass == 1 ? out->neg : (pass == 2 ? out->add : out->del));
        for (int i = 0; i < cnt; ++i) {
            int role = tr_skill_role(sk, arr[i].pred);
            if (role < 0 || map[role] == 0) return 0;
            dst[i] = arr[i];
            dst[i].pred = (uint16_t)map[role];
        }
    }
    return 1;
}

/* 校验一条具体规则：在动作 act 的全部观测上预测与真实结果零矛盾且至少触发一次 */
static inline int tr_validate_rule(const SYRule *rule, const SYBrain *b, int act,
                                   int *out_nfire, int *out_ncons, int *out_nobs) {
    SYRule r = *rule;
    r.act = (uint16_t)act;
    int nfire = 0, ncons = 0, nobs = 0;
    for (int i = 0; i < b->nobs; ++i) {
        const SYObs *o = &b->obs[i];
        if (o->act != act || o->narg != r.narg) continue;
        nobs++;
        SYBind sb;
        sy_bind_init(&sb);
        for (int q = 0; q < o->narg; ++q) sy_bind_set(&sb, q, o->args[q]);
        SYPre pre = { r.pos, r.np, r.neg, r.nn };
        SYSet pred;
        sy_set_init(&pred);
        if (sy_pre_match(&pre, &o->before, &sb, NULL)) {
            nfire++;
            sy_apply_rule(&r, &o->before, &sb, &pred);
        } else {
            pred = o->before;
        }
        if (sy_set_eq(&pred, &o->after)) ncons++;
    }
    if (out_nfire) *out_nfire = nfire;
    if (out_ncons) *out_ncons = ncons;
    if (out_nobs) *out_nobs = nobs;
    return nobs > 0 && ncons == nobs && nfire > 0;
}

/* 校验映射：把技能实例化为规则后校验 */
static inline int tr_validate(const TRSkill *sk, const uint32_t *map, const SYBrain *b,
                              int act, int *out_nfire, int *out_ncons, int *out_nobs) {
    SYRule r;
    if (!tr_instantiate(sk, map, &r)) return 0;
    return tr_validate_rule(&r, b, act, out_nfire, out_ncons, out_nobs);
}

typedef struct {
    TRSkill *sk;
    uint32_t map[TR_MAXPRED];
    int n;
    int act;
    int narg;
    int used[TR_MAXPRED];
    uint32_t cand[TR_MAXPRED][TR_MAXPRED];
    int ncand[TR_MAXPRED];
    TRMapCand *out;
    int nout;
    int maxout;
} TRSearch;

static inline void tr_search_rec(TRSearch *s, int role, const SYBrain *b) {
    if (s->nout >= s->maxout) return;
    if (role == s->sk->npred) {
        if (!tr_validate(s->sk, s->map, b, s->act, &s->out[s->nout].nfire,
                         &s->out[s->nout].ncons, &s->out[s->nout].nobs)) return;
        TRMapCand *c = &s->out[s->nout++];
        c->act = s->act;
        c->narg = s->narg;
        for (int i = 0; i < s->sk->npred; ++i) c->map[i] = s->map[i];
        return;
    }
    /* 角色 role 的旧谓词元数 */
    int arity = -1;
    for (int pass = 0; pass < 4 && arity < 0; ++pass) {
        const SYFact *arr = pass == 0 ? s->sk->pos : (pass == 1 ? s->sk->neg : (pass == 2 ? s->sk->add : s->sk->del));
        int cnt = pass == 0 ? s->sk->npos : (pass == 1 ? s->sk->nneg : (pass == 2 ? s->sk->nadd : s->sk->ndel));
        for (int i = 0; i < cnt; ++i)
            if (arr[i].pred == s->sk->preds[role]) { arity = arr[i].nargs; break; }
    }
    if (arity < 0) return;
    for (int k = 0; k < s->ncand[role]; ++k) {
        uint32_t p = s->cand[role][k];
        int used = 0;
        for (int r2 = 0; r2 < role; ++r2) if (s->map[r2] == p) used = 1;
        if (used) continue;
        s->map[role] = p;
        tr_search_rec(s, role + 1, b);
        s->map[role] = 0;
    }
}

/* 尝试把技能库中的技能迁移到新世界的某个动作；成功则安装规则并返回 1 */
static inline int tr_transfer_one(TRLibrary *lib, int skill_idx, SYBrain *nb,
                                  int act, TRTransfer *res) {
    if (!lib || skill_idx < 0 || skill_idx >= lib->nsk || !nb) return 0;
    TRSkill *sk = &lib->sk[skill_idx];
    TRMapCand cands[64];
    TRSearch s;
    memset(&s, 0, sizeof s);
    s.sk = sk;
    s.act = act;
    s.narg = sk->narg;
    s.out = cands;
    s.maxout = 64;
    /* 每个角色可映射到的新谓词（按元数） */
    for (int r = 0; r < sk->npred; ++r) {
        int arity = -1;
        for (int pass = 0; pass < 4 && arity < 0; ++pass) {
            const SYFact *arr = pass == 0 ? sk->pos : (pass == 1 ? sk->neg : (pass == 2 ? sk->add : sk->del));
            int cnt = pass == 0 ? sk->npos : (pass == 1 ? sk->nneg : (pass == 2 ? sk->nadd : sk->ndel));
            for (int i = 0; i < cnt; ++i)
                if (arr[i].pred == sk->preds[r]) { arity = arr[i].nargs; break; }
        }
        if (arity < 0) return 0;
        int max_preds = lib->max_preds > 0 ? lib->max_preds : TR_MAXPRED;
        if (max_preds > TR_MAXPRED) max_preds = TR_MAXPRED;
        s.ncand[r] = tr_collect_preds(nb, arity, s.cand[r], max_preds);
        if (s.ncand[r] == 0) return 0;
    }
    /* 用一张新谓词候选表做单射递归（每个角色有自己的候选集） */
    tr_search_rec(&s, 0, nb);
    if (s.nout == 0) return 0;
    /* 选触发次数最多、映射最简（按角色顺序首个）的候选 */
    int best = 0;
    for (int i = 1; i < s.nout; ++i)
        if (cands[i].nfire > cands[best].nfire) best = i;
    SYRule r;
    if (!tr_instantiate(sk, cands[best].map, &r)) return 0;
    r.act = (uint16_t)act;
    if (nb->nr >= SY_MAXRULES) return 0;
    /* 避免重复安装同一动作的相同规则 */
    for (int i = 0; i < nb->nr; ++i) {
        if (nb->rules[i].act == r.act && nb->rules[i].np == r.np && nb->rules[i].nn == r.nn &&
            nb->rules[i].na == r.na && nb->rules[i].nd == r.nd) {
            int same = 1;
            for (int k = 0; k < r.np && same; ++k) if (!sy_f_eq(&nb->rules[i].pos[k], &r.pos[k])) same = 0;
            for (int k = 0; k < r.na && same; ++k) if (!sy_f_eq(&nb->rules[i].add[k], &r.add[k])) same = 0;
            for (int k = 0; k < r.nd && same; ++k) if (!sy_f_eq(&nb->rules[i].del[k], &r.del[k])) same = 0;
            if (same) return 0;
        }
    }
    nb->rules[nb->nr++] = r;
    if (res) {
        memset(res, 0, sizeof *res);
        res->installed = 1;
        res->act = act;
        res->narg = sk->narg;
        res->npred = sk->npred;
        res->nfire = cands[best].nfire;
        res->ncons = cands[best].ncons;
        res->nobs = cands[best].nobs;
        for (int i = 0; i < sk->npred; ++i) res->map[i] = cands[best].map[i];
    }
    return 1;
}

/* —— 缓解「效果结构相同但前置结构不同」：只迁移效果模板，前置在新世界观测上重学 —— */
typedef struct {
    TRSkill *sk;
    uint32_t map[TR_MAXPRED];
    int role[TR_MAXPRED];
    int nrole;
    uint32_t cand[TR_MAXPRED][TR_MAXPRED];
    int ncand[TR_MAXPRED];
    int act, narg;
    SYBrain *nb;
    TRMapCand *out;
    int nout, maxout;
    int done;
} TREffSearch;

/* 在效果角色映射下，把技能的效果模板实例化为新世界谓词 */
static inline int tr_effect_from_skill(const TRSkill *sk, const uint32_t *map,
                                       SYFact *add, int *na, SYFact *del, int *nd) {
    *na = 0; *nd = 0;
    for (int i = 0; i < sk->nadd && *na < SY_MAXADD; ++i) {
        int role = tr_skill_role(sk, sk->add[i].pred);
        if (role < 0 || map[role] == 0) return 0;
        add[*na] = sk->add[i];
        add[(*na)++].pred = (uint16_t)map[role];
    }
    for (int i = 0; i < sk->ndel && *nd < SY_MAXDEL; ++i) {
        int role = tr_skill_role(sk, sk->del[i].pred);
        if (role < 0 || map[role] == 0) return 0;
        del[*nd] = sk->del[i];
        del[(*nd)++].pred = (uint16_t)map[role];
    }
    return (*na > 0 || *nd > 0);
}

/* 用效果模板 + 新世界观测重学前置，返回通过零矛盾校验的规则数 */
static inline int tr_relearn_pre(const TRSkill *sk, const uint32_t *map, SYBrain *nb,
                                 int act, int narg, SYRule *out_rule,
                                 int *out_nfire, int *out_ncons, int *out_nobs) {
    SYFact add[SY_MAXADD], del[SY_MAXDEL];
    int na = 0, nd = 0;
    if (!tr_effect_from_skill(sk, map, add, &na, del, &nd)) return 0;
    SYBrain *tmp = (SYBrain *)calloc(1, sizeof(SYBrain));
    if (!tmp) return 0;
    sy_brain_init(tmp);
    for (int i = 0; i < nb->nobs && tmp->nobs < SY_MAXOBS; ++i)
        if (nb->obs[i].act == act && nb->obs[i].narg == narg) tmp->obs[tmp->nobs++] = nb->obs[i];
    sy_learn_act(tmp, act);
    int best = -1, best_fire = -1, best_cons = -1, best_obs = -1;
    for (int i = 0; i < tmp->nr; ++i) {
        SYRule r = tmp->rules[i];
        if (r.act != act || r.narg != narg) continue;
        r.na = (uint8_t)na; r.nd = (uint8_t)nd;
        for (int k = 0; k < na; ++k) r.add[k] = add[k];
        for (int k = 0; k < nd; ++k) r.del[k] = del[k];
        int nf = 0, nc = 0, no = 0;
        if (!tr_validate_rule(&r, nb, act, &nf, &nc, &no)) continue;
        if (nf > best_fire) { best = i; best_fire = nf; best_cons = nc; best_obs = no; *out_rule = r; }
    }
    free(tmp);
    if (best < 0) return 0;
    if (out_nfire) *out_nfire = best_fire;
    if (out_ncons) *out_ncons = best_cons;
    if (out_nobs) *out_nobs = best_obs;
    return 1;
}

static inline void tr_eff_rec(TREffSearch *s, int k) {
    if (s->done || s->nout >= s->maxout) return;
    if (k == s->nrole) {
        SYRule r;
        int nf = 0, nc = 0, no = 0;
        if (!tr_relearn_pre(s->sk, s->map, s->nb, s->act, s->narg, &r, &nf, &nc, &no)) return;
        TRMapCand *c = &s->out[s->nout++];
        c->act = s->act;
        c->narg = s->narg;
        c->nfire = nf; c->ncons = nc; c->nobs = no;
        for (int i = 0; i < s->sk->npred; ++i) c->map[i] = s->map[i];
        return;
    }
    int role = s->role[k];
    for (int j = 0; j < s->ncand[k]; ++j) {
        uint32_t p = s->cand[k][j];
        int used = 0;
        for (int r2 = 0; r2 < k; ++r2) if (s->map[s->role[r2]] == p) used = 1;
        if (used) continue;
        s->map[role] = p;
        tr_eff_rec(s, k + 1);
        s->map[role] = 0;
    }
}

/* 效果模板迁移：只映射效果谓词，前置由新世界观测重学；成功返回 1 */
static inline int tr_transfer_effect_only(TRLibrary *lib, int skill_idx, SYBrain *nb,
                                          int act, TRTransfer *res) {
    if (!lib || skill_idx < 0 || skill_idx >= lib->nsk || !nb) return 0;
    TRSkill *sk = &lib->sk[skill_idx];
    if (sk->nadd == 0 && sk->ndel == 0) return 0;
    TREffSearch s;
    memset(&s, 0, sizeof s);
    s.sk = sk;
    s.act = act;
    s.narg = sk->narg;
    s.nb = nb;
    s.maxout = 16;
    TRMapCand cands[16];
    s.out = cands;
    /* 收集效果中出现的谓词角色 */
    for (int pass = 0; pass < 2; ++pass) {
        const SYFact *arr = pass == 0 ? sk->add : sk->del;
        int cnt = pass == 0 ? sk->nadd : sk->ndel;
        for (int i = 0; i < cnt; ++i) {
            int role = tr_skill_role(sk, arr[i].pred);
            if (role < 0) continue;
            int found = 0;
            for (int k = 0; k < s.nrole; ++k) if (s.role[k] == role) found = 1;
            if (!found && s.nrole < TR_MAXPRED) s.role[s.nrole++] = role;
        }
    }
    if (s.nrole == 0) return 0;
    for (int k = 0; k < s.nrole; ++k) {
        int role = s.role[k];
        int arity = -1;
        for (int pass = 0; pass < 4 && arity < 0; ++pass) {
            const SYFact *arr = pass == 0 ? sk->pos : (pass == 1 ? sk->neg : (pass == 2 ? sk->add : sk->del));
            int cnt = pass == 0 ? sk->npos : (pass == 1 ? sk->nneg : (pass == 2 ? sk->nadd : sk->ndel));
            for (int i = 0; i < cnt; ++i)
                if (arr[i].pred == sk->preds[role]) { arity = arr[i].nargs; break; }
        }
        if (arity < 0) return 0;
        int max_preds = lib->max_preds > 0 ? lib->max_preds : TR_MAXPRED;
        if (max_preds > TR_MAXPRED) max_preds = TR_MAXPRED;
        s.ncand[k] = tr_collect_preds(nb, arity, s.cand[k], max_preds);
        if (s.ncand[k] == 0) return 0;
    }
    tr_eff_rec(&s, 0);
    if (s.nout == 0) return 0;
    int best = 0;
    for (int i = 1; i < s.nout; ++i) if (cands[i].nfire > cands[best].nfire) best = i;
    SYRule r;
    int nf = 0, nc = 0, no = 0;
    if (!tr_relearn_pre(sk, cands[best].map, nb, act, sk->narg, &r, &nf, &nc, &no)) return 0;
    r.act = (uint16_t)act;
    if (nb->nr >= SY_MAXRULES) return 0;
    for (int i = 0; i < nb->nr; ++i) {
        if (nb->rules[i].act == r.act && nb->rules[i].np == r.np && nb->rules[i].nn == r.nn &&
            nb->rules[i].na == r.na && nb->rules[i].nd == r.nd) {
            int same = 1;
            for (int k = 0; k < r.np && same; ++k) if (!sy_f_eq(&nb->rules[i].pos[k], &r.pos[k])) same = 0;
            for (int k = 0; k < r.na && same; ++k) if (!sy_f_eq(&nb->rules[i].add[k], &r.add[k])) same = 0;
            for (int k = 0; k < r.nd && same; ++k) if (!sy_f_eq(&nb->rules[i].del[k], &r.del[k])) same = 0;
            if (same) return 0;
        }
    }
    nb->rules[nb->nr++] = r;
    if (res) {
        memset(res, 0, sizeof *res);
        res->installed = 1;
        res->act = act;
        res->narg = sk->narg;
        res->npred = sk->npred;
        res->nfire = nf;
        res->ncons = nc;
        res->nobs = no;
        for (int i = 0; i < sk->npred; ++i) res->map[i] = cands[best].map[i];
    }
    return 1;
}

/* —— 跨结构缓解：部分效果匹配召回 ——
 * 当整规则映射与效果模板迁移都失败（效果结构不完全一致）时，用「效果原子的部分重叠」
 * 在技能库里找子结构最相似的技能，再尝试在新世界观测上重学效果与前缀；只有校验通过才安装。 */
static inline int tr_effect_overlap(const TRSkill *sk, const SYBrain *nb, int act, int narg) {
    /* 旧技能效果里出现的槽位变量（?0..?2） */
    uint32_t old_slots = 0;
    for (int pass = 0; pass < 2; ++pass) {
        const SYFact *arr = pass == 0 ? sk->add : sk->del;
        int cnt = pass == 0 ? sk->nadd : sk->ndel;
        for (int i = 0; i < cnt; ++i)
            for (int q = 0; q < arr[i].nargs; ++q)
                if (sy_is_var(arr[i].a[q]) && sy_var_id(arr[i].a[q]) < SY_SLOT_VARS)
                    old_slots |= 1u << (unsigned)sy_var_id(arr[i].a[q]);
    }
    int best = 0;
    for (int i = 0; i < nb->nobs; ++i) {
        const SYObs *o = &nb->obs[i];
        if (o->act != act || o->narg != narg) continue;
        SYFact ad[SY_MAXADD], dl[SY_MAXDEL];
        int na = 0, nd = 0;
        sy_eff_template(nb, o, ad, &na, dl, &nd);
        int score = 0;
        /* 部分效果匹配 1：任意效果原子的元数相同即视为可复用的子结构片段 */
        for (int k = 0; k < na; ++k) {
            int hit = 0;
            for (int j = 0; j < sk->nadd && !hit; ++j) if (ad[k].nargs == sk->add[j].nargs) hit = 1;
            for (int j = 0; j < sk->ndel && !hit; ++j) if (ad[k].nargs == sk->del[j].nargs) hit = 1;
            score += hit;
        }
        for (int k = 0; k < nd; ++k) {
            int hit = 0;
            for (int j = 0; j < sk->nadd && !hit; ++j) if (dl[k].nargs == sk->add[j].nargs) hit = 1;
            for (int j = 0; j < sk->ndel && !hit; ++j) if (dl[k].nargs == sk->del[j].nargs) hit = 1;
            score += hit;
        }
        /* 部分效果匹配 2：跨元数时按槽位变量共享（角色方向）判断结构可复用 */
        uint32_t new_slots = 0;
        for (int pass = 0; pass < 2; ++pass) {
            const SYFact *arr = pass == 0 ? ad : dl;
            int cnt = pass == 0 ? na : nd;
            for (int k = 0; k < cnt; ++k)
                for (int q = 0; q < arr[k].nargs; ++q)
                    if (sy_is_var(arr[k].a[q]) && sy_var_id(arr[k].a[q]) < SY_SLOT_VARS)
                        new_slots |= 1u << (unsigned)sy_var_id(arr[k].a[q]);
        }
        uint32_t shared = old_slots & new_slots;
        while (shared) {
            if (shared & 1u) score++;
            shared >>= 1;
        }
        if (score > best) best = score;
    }
    return best;
}

/* 子结构迁移：不做整规则映射，直接从新世界观测重学该动作的规则，只要求效果原子部分重叠。
 * 不预写领域规则；只有重学出的规则在新世界观测上零矛盾且确实触发才安装。 */
static inline int tr_transfer_substructure(TRLibrary *lib, int skill_idx, SYBrain *nb,
                                           int act, int narg, TRTransfer *res) {
    if (!lib || skill_idx < 0 || skill_idx >= lib->nsk || !nb) return 0;
    TRSkill *sk = &lib->sk[skill_idx];
    if (tr_effect_overlap(sk, nb, act, narg) <= 0) return 0;
    SYBrain *tmp = (SYBrain *)calloc(1, sizeof(SYBrain));
    if (!tmp) return 0;
    sy_brain_init(tmp);
    for (int i = 0; i < nb->nobs && tmp->nobs < SY_MAXOBS; ++i)
        if (nb->obs[i].act == act && nb->obs[i].narg == narg) tmp->obs[tmp->nobs++] = nb->obs[i];
    sy_learn_act(tmp, act);
    int best = -1, best_fire = -1, best_cons = -1, best_obs = -1;
    SYRule chosen;
    memset(&chosen, 0, sizeof chosen);
    for (int i = 0; i < tmp->nr; ++i) {
        SYRule r = tmp->rules[i];
        if (r.act != act || r.narg != narg) continue;
        int nf = 0, nc = 0, no = 0;
        if (!tr_validate_rule(&r, nb, act, &nf, &nc, &no)) continue;
        if (nf > best_fire) { best = i; best_fire = nf; best_cons = nc; best_obs = no; chosen = r; }
    }
    free(tmp);
    if (best < 0) return 0;
    if (nb->nr >= SY_MAXRULES) return 0;
    for (int i = 0; i < nb->nr; ++i) {
        if (nb->rules[i].act == chosen.act && nb->rules[i].np == chosen.np && nb->rules[i].nn == chosen.nn &&
            nb->rules[i].na == chosen.na && nb->rules[i].nd == chosen.nd) {
            int same = 1;
            for (int k = 0; k < chosen.np && same; ++k) if (!sy_f_eq(&nb->rules[i].pos[k], &chosen.pos[k])) same = 0;
            for (int k = 0; k < chosen.na && same; ++k) if (!sy_f_eq(&nb->rules[i].add[k], &chosen.add[k])) same = 0;
            for (int k = 0; k < chosen.nd && same; ++k) if (!sy_f_eq(&nb->rules[i].del[k], &chosen.del[k])) same = 0;
            if (same) return 0;
        }
    }
    nb->rules[nb->nr++] = chosen;
    if (res) {
        memset(res, 0, sizeof *res);
        res->installed = 1;
        res->act = act;
        res->narg = sk->narg;
        res->npred = sk->npred;
        res->nfire = best_fire;
        res->ncons = best_cons;
        res->nobs = best_obs;
    }
    return 1;
}

/* 迁移入口：对技能库每个技能，用新世界观测召回并尝试迁移到匹配动作。
 * 返回安装的规则数；lib 与 nb 均不被破坏（nb 只追加通过校验的规则）。 */
static inline int tr_transfer(TRLibrary *lib, SYBrain *nb, TRTransfer *out, int maxout, int *out_n) {
    if (out_n) *out_n = 0;
    if (!lib || !nb) return 0;
    tr_apply_config(lib);
    int installed = 0;
    lib->recall_candidates = 0;
    lib->validated_maps = 0;
    lib->effect_transfers = 0;
    lib->substructure_transfers = 0;
    lib->last_sim_calls = 0;
    for (int si = 0; si < lib->nsk; ++si) {
        TRSkill *sk = &lib->sk[si];
        /* 收集所有动作（含不同元数）：同元数走整规则/效果模板，跨元数走子结构回退 */
        int acts[64], act_narg[64];
        int na = 0;
        for (int i = 0; i < nb->nobs && na < 64; ++i) {
            int found = 0;
            for (int k = 0; k < na; ++k)
                if (acts[k] == nb->obs[i].act && act_narg[k] == nb->obs[i].narg) found = 1;
            if (!found) { acts[na] = nb->obs[i].act; act_narg[na] = nb->obs[i].narg; na++; }
        }
        for (int ai = 0; ai < na; ++ai) {
            int act = acts[ai], narg = act_narg[ai];
            int same_arity = (narg == sk->narg);
            if (!same_arity && lib->ablate_substructure) continue;
            Sdr q;
            if (!tr_obs_effect_sig(nb, act, narg, &q)) continue;
            lib->last_sim_calls += lib->nsk;    /* tr_recall 对每个技能算一次相似度 */
            if (!lib->ablate_recall) {
                double sim = 0.0;
                int recalled = tr_recall(lib, &q, &sim);
                if (recalled != si) continue;   /* 只迁移被 SDR 召回的技能 */
                if (sim <= 0.0) continue;
                lib->recall_candidates++;
            } else {
                lib->recall_candidates++;       /* 消融：不按 SDR 筛选，所有技能都进入校验 */
            }
            TRTransfer tr;
            if (same_arity && tr_transfer_one(lib, si, nb, act, &tr)) {
                installed++;
                lib->validated_maps++;
                if (out && out_n && *out_n < maxout) out[(*out_n)++] = tr;
            } else if (same_arity && tr_transfer_effect_only(lib, si, nb, act, &tr)) {
                installed++;
                lib->effect_transfers++;
                if (out && out_n && *out_n < maxout) out[(*out_n)++] = tr;
            } else if (!lib->ablate_substructure && tr_transfer_substructure(lib, si, nb, act, narg, &tr)) {
                installed++;
                lib->substructure_transfers++;
                if (out && out_n && *out_n < maxout) out[(*out_n)++] = tr;
            }
        }
    }
    lib->last_installed = installed;
    return installed;
}

/* 内建演示：旧世界学关系结构技能，新世界谓词/动作全部重编号，用少量观测校验映射后规划。 */
static inline int sy_demo_transfer_cli(void) {
    enum { TP_ON = 1, TP_CLEAR = 2, TA_MOVE = 0 };
    enum { NP_ON = 21, NP_CLEAR = 22, NA_MOVE = 7 };
    SYBrain *a = (SYBrain *)calloc(1, sizeof(SYBrain));
    SYBrain *nb = (SYBrain *)calloc(1, sizeof(SYBrain));
    if (!a || !nb) { free(a); free(nb); return 0; }
    sy_brain_init(a);
    sy_brain_init(nb);
    /* 旧世界：对象 1..4，初始 1 在 2 上、2 在 3 上；Move(src,dst) 成功当 On(src,dst)&&Clear(src) */
    int on[4] = { 1, 2, -1, -1 }, clr[4] = { 1, 0, 0, 1 };
    unsigned r = 0x1234u;
    for (int s = 0; s < 600; ++s) {
        r = (unsigned)sdr_mix(r + 1u);
        int src = (int)(r % 4u), dst = (int)((r >> 8) % 4u);
        SYSet bef, aft;
        sy_set_init(&bef);
        for (int i = 0; i < 4; ++i) {
            if (on[i] >= 0) sy_set_add(&bef, sy_f(TP_ON, 2, (uint32_t)(i + 1), (uint32_t)(on[i] + 1), 0));
            if (clr[i]) sy_set_add(&bef, sy_f(TP_CLEAR, 1, (uint32_t)(i + 1), 0, 0));
        }
        if (src != dst && clr[src] && on[src] == dst) { on[src] = -1; clr[dst] = 1; }
        sy_set_init(&aft);
        for (int i = 0; i < 4; ++i) {
            if (on[i] >= 0) sy_set_add(&aft, sy_f(TP_ON, 2, (uint32_t)(i + 1), (uint32_t)(on[i] + 1), 0));
            if (clr[i]) sy_set_add(&aft, sy_f(TP_CLEAR, 1, (uint32_t)(i + 1), 0, 0));
        }
        uint32_t args[2] = { (uint32_t)(src + 1), (uint32_t)(dst + 1) };
        sy_observe(a, TA_MOVE, 2, args, &bef, &aft);
        if (s % 23 == 22) { on[0] = 1; on[1] = 2; on[2] = -1; on[3] = -1; clr[0] = 1; clr[1] = 0; clr[2] = 0; clr[3] = 1; }
    }
    sy_rebuild_all(a);
    TRLibrary lib;
    memset(&lib, 0, sizeof lib);
    for (int i = 0; i < a->nr; ++i) tr_skill_add_rule(&lib, &a->rules[i]);
    printf("[sdr] transfer demo learned_rules=%d\n", a->nr);
    /* 新世界：谓词 21/22、动作 7，只给 40 条观测（不重建规则） */
    int on2[4] = { 1, 2, -1, -1 }, clr2[4] = { 1, 0, 0, 1 };
    r = 0x99u;
    for (int s = 0; s < 40; ++s) {
        r = (unsigned)sdr_mix(r + 1u);
        int src = (int)(r % 4u), dst = (int)((r >> 8) % 4u);
        SYSet bef, aft;
        sy_set_init(&bef);
        for (int i = 0; i < 4; ++i) {
            if (on2[i] >= 0) sy_set_add(&bef, sy_f(NP_ON, 2, (uint32_t)(i + 1), (uint32_t)(on2[i] + 1), 0));
            if (clr2[i]) sy_set_add(&bef, sy_f(NP_CLEAR, 1, (uint32_t)(i + 1), 0, 0));
        }
        if (src != dst && clr2[src] && on2[src] == dst) { on2[src] = -1; clr2[dst] = 1; }
        sy_set_init(&aft);
        for (int i = 0; i < 4; ++i) {
            if (on2[i] >= 0) sy_set_add(&aft, sy_f(NP_ON, 2, (uint32_t)(i + 1), (uint32_t)(on2[i] + 1), 0));
            if (clr2[i]) sy_set_add(&aft, sy_f(NP_CLEAR, 1, (uint32_t)(i + 1), 0, 0));
        }
        uint32_t args[2] = { (uint32_t)(src + 1), (uint32_t)(dst + 1) };
        sy_observe(nb, NA_MOVE, 2, args, &bef, &aft);
    }
    TRTransfer res[4];
    int nres = 0;
    int installed = tr_transfer(&lib, nb, res, 4, &nres);
    printf("[sdr] transfer demo installed=%d map_on=%u map_clear=%u\n",
           installed, nres > 0 ? res[0].map[0] : 0u, nres > 0 ? res[0].map[1] : 0u);
    SYSet st;
    sy_set_init(&st);
    for (int i = 0; i < 4; ++i) {
        if (on2[i] >= 0) sy_set_add(&st, sy_f(NP_ON, 2, (uint32_t)(i + 1), (uint32_t)(on2[i] + 1), 0));
        if (clr2[i]) sy_set_add(&st, sy_f(NP_CLEAR, 1, (uint32_t)(i + 1), 0, 0));
    }
    SYGoal goal;
    goal.n = 1;
    goal.f[0] = sy_f(NP_CLEAR, 1, 2, 0, 0);
    uint32_t objs[4] = { 1, 2, 3, 4 };
    SYPlan plan = sy_plan(nb, &st, &goal, objs, 4, NULL, 0, 4);
    printf("[sdr] transfer demo plan found=%d steps=%d\n", plan.found, plan.nact);
    printf("[sdr] transfer demo done ok=%d\n", installed >= 1 && plan.found);
    free(a);
    free(nb);
    return installed >= 1 && plan.found;
}

#endif /* AIP_SDR_TRANSFER_H */
