/* learnbridge.h — v0.16c：把主动学习的结果接回 C11 推理内核。
 *
 * 学习器只认识"布尔位"。这里把一个已识别的任务翻译成：
 *   - Horn 事实与规则（可被 ::ghorn 的前向链使用）
 *   - ugraph 节点与边（可被 ::gunify 的来源查询使用）
 *
 * 约束：
 *   - 只导出已唯一识别的任务，不导出冲突或临时假设。
 *   - 事实来自用户的观察标签，不是模型的猜测。
 *   - 导出是幂等的：同一任务重复导出不产生重复节点。
 *   - 不改主模型格式，不写盘。
 */
#ifndef AIP_LEARNBRIDGE_H
#define AIP_LEARNBRIDGE_H

#include "horn.h"
#include "learn.h"
#include "ugraph.h"

#define ILB_MAX_FACT 64
#define ILB_MAX_RULE 32

/* 一条学到的合取：若干带符号的位。位 i 为 f_i，符号表示取反。 */
typedef struct {
    int nbits;
    unsigned char neg[IL_MAX_F];
} IlbConj;

/* 把一个位翻译成事实名。f3 表示第 3 位为真，~f3 表示为假。 */
static inline void ilb_bit_name(int bit, int neg, char *out, size_t cap) {
    snprintf(out, cap, "%sf%d", neg ? "~" : "", bit);
}

/* 领域位名：优先用任务里给特征起的名字。 */
static inline void ilb_feature_name(const IlSession *s, int bit, int neg, char *out, size_t cap) {
    if (s->fname[bit][0]) snprintf(out, cap, "%s%s", neg ? "~" : "", s->fname[bit]);
    else snprintf(out, cap, "%sf%d", neg ? "~" : "", bit);
}

/* 任务的已识别规则：单个合取，或两个合取的析取。 */
static inline int ilb_rule_of(const IlSession *s, IlbConj *out, int *is_or) {
    if (!s || s->count != 1) return 0;
    *is_or = s->paired;
    int used = 0;
    IlHyp h[2];
    if (s->paired) {
        h[0] = s->live[s->pairs[0].a];
        h[1] = s->live[s->pairs[0].b];
        used = 2;
    } else {
        h[0] = s->live[0];
        used = 1;
    }
    for (int t = 0; t < used; ++t) {
        out[t].nbits = 0;
        for (int i = 0; i < s->nf; ++i) {
            unsigned bit = 1u << i;
            if (!(h[t].mask & bit)) continue;
            out[t].neg[out[t].nbits] = (h[t].value & bit) ? 0 : 1;
            out[t].nbits++;
        }
        /* 一位合取里 mask 有两位时，第二位必须取反才能构成真值。 */
        if (out[t].nbits < 1) return 0;
    }
    return used;
}

/* 用户给过的观察作为事实；只导出正例，负例是"不是"，不是事实。
 * 每个正例还拆成一组无参位事实 bit_f<i>_<v>，供 Horn 规则的前提匹配。 */
static inline int ilb_collect_facts(const IlSession *s, const char *task, char ids[][32],
                                    char labels[][64], unsigned *masks, int *n) {
    *n = 0;
    for (unsigned x = 0; x < (1u << s->nf) && *n < ILB_MAX_FACT; ++x) {
        if (s->label[x] <= 0) continue;
        char bits[64]; size_t p = 0;
        for (int i = 0; i < s->nf && p + 8 < sizeof bits; ++i)
            p += (size_t)snprintf(bits + p, sizeof bits - p, "%sf%d", (x >> i) & 1 ? "" : "~", i);
        snprintf(ids[*n], 32, "lf_%s_%u", task, x);
        snprintf(labels[*n], 64, "%.63s", bits);
        masks[*n] = x;
        (*n)++;
    }
    return *n;
}

/* 位事实名：bit_f0_1 表示第 0 位为真。 */
static inline void ilb_bit_fact(const IlSession *s, int bit, int value, char *out, size_t cap) {
    if (s && s->fname[bit][0]) snprintf(out, cap, "%s_%d", s->fname[bit], value ? 1 : 0);
    else snprintf(out, cap, "bit_f%d_%d", bit, value ? 1 : 0);
}

/* 规则文本：结论 :- 前提。前提是事实名，结论带 f 位。 */
static inline void ilb_conj_text(const IlSession *s, const IlbConj *c, const char *task,
                                char *out, size_t cap) {
    size_t p = 0;
    for (int i = 0; i < c->nbits && p + 40 < cap; ++i) {
        char name[24]; ilb_feature_name(s, i, c->neg[i], name, sizeof name);
        p += (size_t)snprintf(out + p, cap - p, "%s%s", p ? "," : "", name);
    }
    snprintf(out + p, cap - p, "->%s", s->hname[0] ? s->hname : task);
}

/* 导出到 Horn 存储与图存储。返回导出的事实数，负数表示拒绝。 */
static inline int ilb_export(const char *task, const IlSession *s) {
    if (!task || !s || !s->nf) return -1;
    if (s->count != 1) return -2;            /* 尚未唯一识别 */
    IlbConj conj[2]; int is_or = 0;
    if (!ilb_rule_of(s, conj, &is_or)) return -3;
    char ids[ILB_MAX_FACT][32], labels[ILB_MAX_FACT][64];
    unsigned masks[ILB_MAX_FACT];
    int nf = 0;
    ilb_collect_facts(s, task, ids, labels, masks, &nf);
    if (!nf) return -4;                      /* 没有正例观察 */

    int added_fact = 0, added_rule = 0;
    char bits_fact[IL_MAX_F][24];
    int nbits_fact = 0;
    for (int i = 0; i < nf; ++i) {
        HnAtom a; memset(&a, 0, sizeof a);
        snprintf(a.pred, HN_LEN, "state");
        snprintf(a.arg[0], HN_LEN, "%.63s", labels[i]);
        a.nargs = 1;
        if (hn_add_fact(&a)) added_fact++;
        if (!ug_add_node(ids[i], "learned_fact", labels[i])) continue;
        unsigned xv = masks[i];
        for (int b = 0; b < s->nf; ++b) {
            char name[24]; ilb_bit_fact(s, b, xv >> b & 1u, name, sizeof name);
            int seen = 0;
            for (int k = 0; k < nbits_fact; ++k) if (!strcmp(bits_fact[k], name)) seen = 1;
            if (seen) continue;
            HnAtom ba; memset(&ba, 0, sizeof ba);
            snprintf(ba.pred, HN_LEN, "%s", name);
            ba.nargs = 0;
            if (hn_add_fact(&ba)) added_fact++;
            if (nbits_fact < IL_MAX_F) snprintf(bits_fact[nbits_fact++], 24, "%s", name);
        }
    }
    for (int t = 0; t < (is_or ? 2 : 1); ++t) {
        char body[192]; ilb_conj_text(s, &conj[t], task, body, sizeof body);
        /* Horn 只接受前件里已有事实的形式，这里用位事实作前提。 */
        const char *hname = s->hname[0] ? s->hname : task;
        char branch[64];
        if (is_or) snprintf(branch, sizeof branch, "holds_part_%s_%d", hname, t);
        else snprintf(branch, sizeof branch, "holds(%s)", hname);
        HnAtom head; memset(&head, 0, sizeof head);
        snprintf(head.pred, HN_LEN, "holds");
        snprintf(head.arg[0], HN_LEN, "%.23s", s->hname[0] ? s->hname : task);
        head.nargs = 1;
        HnRule r; memset(&r, 0, sizeof r);
        r.head = head;
        for (int i = 0; i < conj[t].nbits && r.nb < HN_ARGS; ++i) {
            char name[24]; ilb_bit_fact(s, i, !conj[t].neg[i], name, sizeof name);
            HnAtom b; memset(&b, 0, sizeof b);
            snprintf(b.pred, HN_LEN, "%s", name);
            r.body[r.nb++] = b;
        }
        if (r.nb) {
            int exists = 0;
            for (int k = 0; k < g_hn.nr; ++k) {
                HnRule *o = &g_hn.rules[k];
                if (!hn_same(&o->head, &r.head) || o->nb != r.nb) continue;
                int same = 1;
                for (int b = 0; b < r.nb; ++b)
                    if (!hn_same(&o->body[b], &r.body[b])) { same = 0; break; }
                if (same) { exists = 1; break; }
            }
            if (!exists && g_hn.nr < 32) { g_hn.rules[g_hn.nr++] = r; added_rule++; }
        }
    }
    if (is_or) {
        /* 析取：任一分支成立即成立。 */
        for (int t = 0; t < 2 && g_hn.nr < 32; ++t) {
            char branch[64]; snprintf(branch, sizeof branch, "holds_part_%s_%d", s->hname[0] ? s->hname : task, t);
            HnAtom head; memset(&head, 0, sizeof head);
            snprintf(head.pred, HN_LEN, "holds");
            HnRule r; memset(&r, 0, sizeof r);
            r.head = head;
            HnAtom b; memset(&b, 0, sizeof b);
            snprintf(b.pred, HN_LEN, "%s", branch);
            r.body[r.nb++] = b;
            int exists = 0;
            for (int k = 0; k < g_hn.nr; ++k)
                if (hn_same(&g_hn.rules[k].head, &r.head) && g_hn.rules[k].nb == 1 &&
                    hn_same(&g_hn.rules[k].body[0], &r.body[0])) { exists = 1; break; }
            if (!exists && g_hn.nr < 32) { g_hn.rules[g_hn.nr++] = r; added_rule++; }
        }
    }
    /* 图：任务节点 + 规则节点 + 使用位节点 + 边 */
    char task_id[32]; snprintf(task_id, sizeof task_id, "lt_%s", task);
    char label[64]; snprintf(label, sizeof label, "%.23s", task);
    ug_add_node(task_id, "learned_task", label);
    for (int t = 0; t < (is_or ? 2 : 1); ++t) {
        char body[192]; ilb_conj_text(s, &conj[t], task, body, sizeof body);
        char rid[40]; snprintf(rid, sizeof rid, "lr_%s_%d", task, t);
        ug_add_node(rid, "learned_rule", body);
        ug_add_edge(task_id, rid, "has_rule");
        for (int i = 0; i < conj[t].nbits; ++i) {
            char name[24], nid[40];
            ilb_feature_name(s, i, conj[t].neg[i], name, sizeof name);
            snprintf(nid, sizeof nid, "lb_%s", name);
            ug_add_node(nid, "learned_bit", name);
            ug_add_edge(rid, nid, "uses_bit");
        }
    }
    for (int i = 0; i < nf; ++i) ug_add_edge(task_id, ids[i], "supported_by");
    /* Run the forward chain so the conclusion is actually derived, not merely
     * asserted. The Horn store is shared and may be reset by ::ghorn later;
     * the graph keeps the durable record. */
    hn_run();
    HnAtom goal; memset(&goal, 0, sizeof goal);
    snprintf(goal.pred, HN_LEN, "holds");
    snprintf(goal.arg[0], HN_LEN, "%.23s", s->hname[0] ? s->hname : task);
    goal.nargs = 1;
    int proved = 0;
    for (int i = 0; i < g_hn.nf; ++i) if (hn_same(&g_hn.facts[i], &goal)) proved = 1;
    if (!proved) return -5;
    return added_fact + added_rule;
}

/* 供 ::glearn active export 调用。 */
static inline void ilb_hook(const char *arg) {
    char op[16] = {0}, name[IL_LEN] = {0};
    int n = sscanf(arg ? arg : "", "%15s %23s", op, name);
    if (n < 1) { puts("[glearn] export 用法：export NAME"); return; }
    if (!strcmp(op, "export")) {
        if (n < 2) { puts("[glearn] export 用法：export NAME"); return; }
        const IlSession *s = NULL;
        for (size_t i = 0; i < sizeof il_tasks / sizeof il_tasks[0]; ++i)
            if (il_tasks[i].nf && !strcmp(il_tasks[i].name, name)) s = &il_tasks[i];
        if (!s) { puts("[glearn] export status=missing"); return; }
        int r = ilb_export(name, s);
        if (r < 0) {
            const char *why = r == -2 ? "not_identified" : r == -3 ? "no_rule" :
                              r == -4 ? "no_evidence" : r == -5 ? "not_proved" : "invalid";
            printf("[glearn] export status=%s reason=%s\n", "rejected", why);
            return;
        }
        printf("[glearn] export status=ok name=%s items=%d\n", name, r);
        return;
    }
    puts("[glearn] export 用法：export NAME");
}

static inline void ilb_install(void) {
    il_export_install(ilb_hook);
}

#endif
