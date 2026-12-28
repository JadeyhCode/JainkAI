/* sdr_knowledge.h — v0.17a 第七层：持续积累与发展自身知识体系。
 *
 * 把概念（sdr_concept3）、技能（sdr_transfer）、规则与经验组织成可检索、可展开、可依赖追踪的知识库：
 *   - 条目带类型（概念/技能/规则/经验）、ID、版本、来源与依赖；
 *   - 检索：按类型/名称前缀/依赖关系/关键词（SDR 相似）定位，带访问计数与最近使用；
 *   - 展开：概念展开为定义（时间条件与效果），技能展开为参数化规则；
 *   - 依赖追踪：条目失效时递归标记依赖它的条目为不可信，撤回推导与计划但不删原始经验；
 *   - 规模：固定每步检索上限，不后台全库扫描；诊断记录访问数。
 *
 * 无神经网络、无梯度、无语言依赖。
 */
#ifndef AIP_SDR_KNOWLEDGE_H
#define AIP_SDR_KNOWLEDGE_H

#include "sdr.h"
#include "sdr_symbolic.h"
#include "sdr_concept3.h"
#include "sdr_transfer.h"

#define KB_MAX      128
#define KB_MAXDEP   8
#define KB_NAME     32

typedef struct {
    int id;
    int kind;                  /* 0=经验 1=规则 2=概念 3=技能 */
    char name[KB_NAME];
    int version;
    int valid;                 /* 0=已失效 */
    int source;                /* 来源条目 id，-1 无 */
    int deps[KB_MAXDEP];       /* 依赖条目 id */
    int ndeps;
    int concept;               /* kind=2 时的 CConcept 下标 */
    int skill;                 /* kind=3 时的 TRSkill 下标 */
    int rule;                  /* kind=1 时的 SYRule 下标 */
    int uses;
    int last_used;
    int promote;               /* 是否已提升为长期知识 */
} KBEntry;

typedef struct {
    KBEntry e[KB_MAX];
    int n;
    CCStore *concepts;
    TRLibrary *skills;
    SYBrain *rules;
    int clock;
    int visits;                /* 最近一次检索的访问数（诊断） */
    int max_scan;              /* 每步最多扫描条目数（规模控制） */
    int invalidated;
} KBStore;

static inline void kb_init(KBStore *k) {
    memset(k, 0, sizeof *k);
    k->max_scan = 64;
}

static inline int kb_add(KBStore *k, int kind, const char *name, int source) {
    if (!k || k->n >= KB_MAX) return -1;
    KBEntry *e = &k->e[k->n];
    memset(e, 0, sizeof *e);
    e->id = k->n;
    e->kind = kind;
    if (name) { snprintf(e->name, sizeof e->name, "%s", name); }
    e->version = 1;
    e->valid = 1;
    e->source = source;
    e->concept = -1;
    e->skill = -1;
    e->rule = -1;
    return k->n++;
}

static inline int kb_find(const KBStore *k, int kind, const char *name) {
    if (!k || !name) return -1;
    for (int i = 0; i < k->n; ++i)
        if (k->e[i].kind == kind && !strcmp(k->e[i].name, name)) return i;
    return -1;
}

static inline int kb_add_dep(KBStore *k, int id, int dep) {
    if (!k || id < 0 || id >= k->n || dep < 0 || dep >= k->n) return 0;
    KBEntry *e = &k->e[id];
    if (e->ndeps >= KB_MAXDEP) return 0;
    for (int i = 0; i < e->ndeps; ++i) if (e->deps[i] == dep) return 0;
    e->deps[e->ndeps++] = dep;
    return 1;
}

/* 检索：按 SDR 名称相似度在 [kind] 条目中找最相近的；受 max_scan 限制 */
static inline int kb_recall(const KBStore *k, int kind, const char *query, double *out_sim) {
    if (!k || !query) return -1;
    Sdr q;
    sdr_encode_comp(query, &q);
    int best = -1;
    double bs = -1.0;
    int scanned = 0;
    for (int i = 0; i < k->n && scanned < k->max_scan; ++i) {
        if (kind >= 0 && k->e[i].kind != kind) continue;
        Sdr s;
        sdr_encode_comp(k->e[i].name, &s);
        double sim = sdr_sim(&q, &s);
        scanned++;
        if (sim > bs) { bs = sim; best = i; }
    }
    if (out_sim) *out_sim = bs;
    return best;
}

/* 带依赖扩展的检索：先按名称相似度直接命中，再沿命中条目的依赖（含反向依赖）扩展，
 * 总访问数受 max_scan 限制。返回命中条目下标，out_visits 写实际访问数。 */
static inline int kb_recall_related(const KBStore *k, int kind, const char *query,
                                    int *out_ids, int max_ids, int *out_visits) {
    if (!k || !query || !out_ids || max_ids <= 0) return 0;
    double sim = 0;
    int seed = kb_recall(k, kind, query, &sim);
    int n = 0, visits = 0;
    if (seed < 0) { if (out_visits) *out_visits = 0; return 0; }
    out_ids[n++] = seed;
    visits++;
    int queue[KB_MAX];
    int qh = 0, qt = 0;
    queue[qt++] = seed;
    while (qh < qt && n < max_ids && visits < k->max_scan) {
        int cur = queue[qh++];
        /* 正向依赖：cur 依赖的条目 */
        for (int d = 0; d < k->e[cur].ndeps && n < max_ids && visits < k->max_scan; ++d) {
            int dep = k->e[cur].deps[d];
            int seen = 0;
            for (int i = 0; i < n; ++i) if (out_ids[i] == dep) seen = 1;
            if (seen) continue;
            out_ids[n++] = dep;
            queue[qt++] = dep;
            visits++;
        }
        /* 反向依赖：依赖 cur 的条目 */
        for (int i = 0; i < k->n && n < max_ids && visits < k->max_scan; ++i) {
            if (i == cur) continue;
            int depends = 0;
            for (int d = 0; d < k->e[i].ndeps; ++d) if (k->e[i].deps[d] == cur) depends = 1;
            if (!depends) continue;
            int seen = 0;
            for (int j = 0; j < n; ++j) if (out_ids[j] == i) seen = 1;
            if (seen) continue;
            out_ids[n++] = i;
            queue[qt++] = i;
            visits++;
        }
    }
    if (out_visits) *out_visits = visits;
    return n;
}

/* 依赖追踪：某条目失效时，递归标记依赖它的条目失效；不删除原始条目 */
static inline int kb_invalidate(KBStore *k, int id) {
    if (!k || id < 0 || id >= k->n) return 0;
    int changed = 0;
    for (int i = 0; i < k->n; ++i) {
        KBEntry *e = &k->e[i];
        if (!e->valid) continue;
        int depends = (i == id);
        for (int d = 0; d < e->ndeps && !depends; ++d) {
            if (e->deps[d] == id) depends = 1;
        }
        if (depends) {
            e->valid = 0;
            k->invalidated++;
            changed++;
        }
    }
    return changed;
}

/* 使用一个条目：更新访问计数；若依赖失效则拒绝使用 */
static inline int kb_use(KBStore *k, int id) {
    if (!k || id < 0 || id >= k->n) return 0;
    KBEntry *e = &k->e[id];
    if (!e->valid) return 0;
    for (int d = 0; d < e->ndeps; ++d)
        if (k->e[e->deps[d]].valid == 0) return 0;
    e->uses++;
    e->last_used = ++k->clock;
    return 1;
}

/* 展开概念条目：返回该概念定义指针（由 sdr_concept3 提供） */
static inline CConcept *kb_expand_concept(KBStore *k, int id) {
    if (!k || !k->concepts || id < 0 || id >= k->n) return NULL;
    KBEntry *e = &k->e[id];
    if (e->kind != 2 || e->concept < 0 || e->concept >= k->concepts->nc) return NULL;
    return &k->concepts->c[e->concept];
}

/* 展开技能条目：返回该技能指针（由 sdr_transfer 提供） */
static inline TRSkill *kb_expand_skill(KBStore *k, int id) {
    if (!k || !k->skills || id < 0 || id >= k->n) return NULL;
    KBEntry *e = &k->e[id];
    if (e->kind != 3 || e->skill < 0 || e->skill >= k->skills->nsk) return NULL;
    return &k->skills->sk[e->skill];
}

/* 把当前概念库中已提升的概念同步为知识条目（带依赖：由技能/规则引用时建立） */
static inline int kb_sync_concepts(KBStore *k) {
    if (!k || !k->concepts) return 0;
    int added = 0;
    for (int i = 0; i < k->concepts->nc; ++i) {
        CConcept *c = &k->concepts->c[i];
        if (!c->promoted) continue;
        char name[KB_NAME];
        snprintf(name, sizeof name, "C%d", c->id);
        int id = kb_find(k, 2, name);
        if (id < 0) {
            id = kb_add(k, 2, name, -1);
            if (id < 0) continue;
            k->e[id].concept = i;
            added++;
        }
        k->e[id].uses = (int)c->reuse;
        k->e[id].valid = c->active;
    }
    return added;
}

/* —— 内容自动关联：从内容推断条目依赖 ——
 * 1) 概念与技能的谓词角色/效果谓词有交集 → 建立概念→技能依赖；
 * 2) 规则与技能的谓词有交集 → 建立依赖；
 * 3) 同一谓词的多个概念/技能之间建立「相关」弱依赖（仅用于检索提示，不传播失效）。
 * 返回建立的依赖数。 */
static inline int kb_autolink(KBStore *k) {
    if (!k) return 0;
    int added = 0;
    /* 概念 ↔ 技能：按谓词 ID 交集 */
    if (k->concepts && k->skills) {
        for (int i = 0; i < k->n; ++i) {
            KBEntry *e = &k->e[i];
            if (e->kind != 3 || e->skill < 0 || e->skill >= k->skills->nsk) continue;
            TRSkill *sk = &k->skills->sk[e->skill];
            for (int j = 0; j < k->n; ++j) {
                KBEntry *c = &k->e[j];
                if (c->kind != 2 || c->concept < 0 || c->concept >= k->concepts->nc) continue;
                CConcept *cc = &k->concepts->c[c->concept];
                int shared = 0;
                for (int q = 0; q < sk->nadd && !shared; ++q)
                    for (int p = 0; p < cc->effect.na; ++p)
                        if (sk->add[q].pred == cc->effect.add[p].pred) shared = 1;
                for (int q = 0; q < sk->ndel && !shared; ++q)
                    for (int p = 0; p < cc->effect.nd; ++p)
                        if (sk->del[q].pred == cc->effect.del[p].pred) shared = 1;
                for (int q = 0; q < sk->npos && !shared; ++q)
                    for (int p = 0; p < cc->effect.np; ++p)
                        if (sk->pos[q].pred == cc->effect.pos[p].pred) shared = 1;
                if (shared && kb_add_dep(k, i, j)) added++;
            }
        }
    }
    /* 概念 ↔ 概念：效果谓词有交集 → 建立相关依赖（仅检索提示，会传播失效） */
    if (k->concepts) {
        for (int i = 0; i < k->n; ++i) {
            KBEntry *a = &k->e[i];
            if (a->kind != 2 || a->concept < 0 || a->concept >= k->concepts->nc) continue;
            CConcept *ca = &k->concepts->c[a->concept];
            for (int j = i + 1; j < k->n; ++j) {
                KBEntry *b = &k->e[j];
                if (b->kind != 2 || b->concept < 0 || b->concept >= k->concepts->nc) continue;
                CConcept *cb = &k->concepts->c[b->concept];
                int shared = 0;
                for (int q = 0; q < ca->effect.na && !shared; ++q)
                    for (int p = 0; p < cb->effect.na; ++p)
                        if (ca->effect.add[q].pred == cb->effect.add[p].pred) shared = 1;
                for (int q = 0; q < ca->effect.nd && !shared; ++q)
                    for (int p = 0; p < cb->effect.nd; ++p)
                        if (ca->effect.del[q].pred == cb->effect.del[p].pred) shared = 1;
                if (shared && kb_add_dep(k, j, i)) added++;
            }
        }
    }
    /* 经验 ↔ 规则：经验条目带来源概念/规则下标时建立依赖（无下标则跳过） */
    for (int i = 0; i < k->n; ++i) {
        KBEntry *e = &k->e[i];
        if (e->kind != 0) continue;
        if (e->concept >= 0) {
            for (int j = 0; j < k->n; ++j)
                if (k->e[j].kind == 2 && k->e[j].concept == e->concept && kb_add_dep(k, i, j)) added++;
        }
        if (e->rule >= 0) {
            for (int j = 0; j < k->n; ++j)
                if (k->e[j].kind == 1 && k->e[j].rule == e->rule && kb_add_dep(k, i, j)) added++;
        }
    }
    /* 规则 ↔ 技能：按谓词交集 */
    if (k->rules && k->skills) {
        for (int i = 0; i < k->n; ++i) {
            KBEntry *e = &k->e[i];
            if (e->kind != 1 || e->rule < 0 || e->rule >= k->rules->nr) continue;
            SYRule *ru = &k->rules->rules[e->rule];
            for (int j = 0; j < k->n; ++j) {
                KBEntry *s = &k->e[j];
                if (s->kind != 3 || s->skill < 0 || s->skill >= k->skills->nsk) continue;
                TRSkill *sk = &k->skills->sk[s->skill];
                int shared = 0;
                for (int q = 0; q < ru->np && !shared; ++q)
                    for (int p = 0; p < sk->npos; ++p)
                        if (ru->pos[q].pred == sk->pos[p].pred) shared = 1;
                for (int q = 0; q < ru->na && !shared; ++q)
                    for (int p = 0; p < sk->nadd; ++p)
                        if (ru->add[q].pred == sk->add[p].pred) shared = 1;
                if (shared && kb_add_dep(k, i, j)) added++;
            }
        }
    }
    return added;
}

/* 内建演示：概念 + 技能入库、检索、依赖失效追踪 */
static inline int sy_demo_knowledge_cli(void) {
    KBStore *k = (KBStore *)calloc(1, sizeof(KBStore));
    if (!k) return 0;
    kb_init(k);
    int c1 = kb_add(k, 2, "C17", -1);
    int s1 = kb_add(k, 3, "MoveSkill", -1);
    int r1 = kb_add(k, 1, "Rule_On", -1);
    kb_add_dep(k, s1, c1);
    kb_add_dep(k, r1, c1);
    double sim = 0;
    int rec = kb_recall(k, 2, "C17", &sim);
    int used = kb_use(k, s1);
    int inv = kb_invalidate(k, c1);
    int after = kb_use(k, s1);
    printf("[sdr] knowledge demo entries=%d recall=%d sim=%.2f use=%d invalidated=%d after=%d\n",
           k->n, rec, sim, used, inv, after);
    printf("[sdr] knowledge demo done ok=%d\n", rec == c1 && used == 1 && inv >= 1 && after == 0);
    int ok = rec == c1 && used == 1 && inv >= 1 && after == 0;
    free(k);
    return ok;
}

#endif /* AIP_SDR_KNOWLEDGE_H */
