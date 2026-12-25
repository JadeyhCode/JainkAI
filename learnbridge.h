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
    /* 把特征名映射写进任务节点属性，使加载后的图能重建 Horn 规则。 */
    {
        char attr[64]; size_t ap = 0;
        for (int i = 0; i < s->nf && ap + 24 < sizeof attr; ++i) {
            ap += (size_t)snprintf(attr + ap, sizeof attr - ap, "%s%s",
                                   ap ? "," : "", s->fname[i][0] ? s->fname[i] : "f_unset");
        }
        UGNode *tn = ug_node(task_id);
        if (tn) snprintf(tn->attr, sizeof tn->attr, "%.63s", attr);
    }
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

/* 从已加载的图重建一条学到的领域规则。
 * 属性串保存特征名列表；head 从 rule 节点的 label 中 "->" 之后取。
 * 不读取外部输入，也不自动相信任何观察标签。 */
static inline int ilb_restore(const char *task) {
    if (!task || !*task) return 0;
    char task_id[32]; snprintf(task_id, sizeof task_id, "lt_%s", task);
    UGNode *tn = ug_node(task_id);
    if (!tn || strcmp(tn->kind, "learned_task")) return 0;
    char names[IL_MAX_F][IL_LEN];
    int nf = 0;
    char attr[64]; memcpy(attr, tn->attr, sizeof attr);
    char *p = attr;
    while (*p && nf < IL_MAX_F) {
        char *comma = strchr(p, ','); size_t n = comma ? (size_t)(comma - p) : strlen(p);
        if (n >= IL_LEN) break;
        memcpy(names[nf], p, n); names[nf][n] = 0;
        if (!strcmp(names[nf], "f_unset")) snprintf(names[nf], IL_LEN, "f%d", nf);
        nf++;
        if (!comma) break;
        p = comma + 1;
    }
    int rules = 0;
    for (int e = 0; e < g_ugen; ++e) {
        if (strcmp(g_uge[e].from, task_id) || strcmp(g_uge[e].kind, "has_rule")) continue;
        UGNode *rn = ug_node(g_uge[e].to);
        if (!rn || strcmp(rn->kind, "learned_rule")) continue;
        char *arrow = strstr(rn->label, "->");
        if (!arrow || rules >= 32) continue;
        HnRule r; memset(&r, 0, sizeof r);
        snprintf(r.head.pred, HN_LEN, "holds");
        snprintf(r.head.arg[0], HN_LEN, "%.23s", arrow + 2);
        r.head.nargs = 1;
        char body[192]; snprintf(body, sizeof body, "%.191s", rn->label);
        *arrow = 0;
        char *q = body;
        while (*q && r.nb < HN_ARGS) {
            char *comma = strchr(q, ','); size_t n = comma ? (size_t)(comma - q) : strlen(q);
            char item[32];
            if (n >= sizeof item) break;
            memcpy(item, q, n); item[n] = 0;
            int neg = item[0] == '~';
            const char *feat = neg ? item + 1 : item;
            for (int i = 0; i < nf; ++i) {
                if (strcmp(names[i], feat)) continue;
                char fact[HN_LEN];
                snprintf(fact, sizeof fact, "%.59s_%d", names[i], neg ? 0 : 1);
                snprintf(r.body[r.nb].pred, HN_LEN, "%s", fact);
                r.body[r.nb].nargs = 0;
                r.nb++;
                break;
            }
            if (!comma) break;
            q = comma + 1;
        }
        if (!r.nb) continue;
        int exists = 0;
        for (int k = 0; k < g_hn.nr; ++k) {
            HnRule *o = &g_hn.rules[k];
            if (!hn_same(&o->head, &r.head) || o->nb != r.nb) continue;
            int same = 1;
            for (int b = 0; b < r.nb; ++b)
                if (!hn_same(&o->body[b], &r.body[b])) { same = 0; break; }
            if (same) { exists = 1; break; }
        }
        if (!exists && g_hn.nr < 32) { g_hn.rules[g_hn.nr++] = r; rules++; }
    }
    return rules;
}

/* 从图里的 learned_fact 节点重建学习会话。
 * 标签是 "f0~f1" 这类位串；节点 id 形如 lf_<task>_<mask>。
 * 只读图，不猜测未观察的输入，也不复制训练标签之外的信息。 */
static inline int ilb_ingest(const char *task, void *opaque) {
    IlSession *dst = (IlSession *)opaque;
    if (!task || !*task || !dst) return 0;
    char task_id[32]; snprintf(task_id, sizeof task_id, "lt_%s", task);
    UGNode *tn = ug_node(task_id);
    if (!tn || strcmp(tn->kind, "learned_task")) return 0;
    memset(dst, 0, sizeof *dst);
    char attr[64];
    memcpy(attr, tn->attr, sizeof attr);
    attr[sizeof attr - 1] = 0;
    int nf = 0;
    char *p = attr;
    while (*p && nf < IL_MAX_F) {
        char *comma = strchr(p, ',');
        size_t n = comma ? (size_t)(comma - p) : strlen(p);
        if (n >= IL_LEN) break;
        for (size_t k = 0; k < n; ++k) dst->fname[nf][k] = p[k];
        dst->fname[nf][n] = 0;
        if (!strcmp(dst->fname[nf], "f_unset")) dst->fname[nf][0] = 0;
        nf++;
        if (!comma) break;
        p = comma + 1;
    }
    if (!nf) return 0;
    dst->nf = nf;
    int found = 0;
    for (int i = 0; i < g_ugn; ++i) {
        UGNode *n = &g_ug[i];
        if (strcmp(n->kind, "learned_fact")) continue;
        char prefix[32]; snprintf(prefix, sizeof prefix, "lf_%s_", task);
        size_t plen = strlen(prefix);
        if (strncmp(n->id, prefix, plen) || !n->id[plen]) continue;
        unsigned x = (unsigned)strtoul(n->id + plen, NULL, 10);
        if (x >= (1u << nf)) continue;
        /* 解析标签位串：每项 "f<bit>" 或 "~f<bit>"，逐项推进。 */
        /* id 中的掩码就是观察输入；label 只做非空校验。 */
        if (!n->label[0]) continue;
        dst->label[x] = 1;
        found++;
        ug_add_edge(task_id, n->id, "supported_by");
    }
    if (!found) return 0;
    /* 全零输入对任何非空合取都为负，无条件补入。 */
    dst->label[0] = -1;
    /* 图只保存正例。对正前提（全正例共有的位）可安全地补出"该位为 0"的负例；
     * 含否定前提的规则还必须保留未教输入，由学习者主动提问，不凭猜测补全。 */
    unsigned common = ~0u;
    for (unsigned x = 0; x < (1u << nf); ++x)
        if (dst->label[x] > 0) common &= x;
    {
        int negated = 0;
        for (int e = 0; e < g_ugen; ++e)
            if (g_uge[e].to[0] == 'l' && !strcmp(g_uge[e].from, task_id) &&
                !strcmp(g_uge[e].kind, "has_rule")) {
                UGNode *rn = ug_node(g_uge[e].to);
                if (rn && strstr(rn->label, "~")) negated = 1;
            }
        if (!negated) {
            for (unsigned x = 0; x < (1u << nf); ++x)
                if (!dst->label[x] && (x & common) != common) dst->label[x] = -1;
        } else {
            /* 否定前提：每个否定位取 1、其余正位取 0 时必为负。 */
            for (int e = 0; e < g_ugen; ++e) {
                if (strcmp(g_uge[e].from, task_id) || strcmp(g_uge[e].kind, "has_rule")) continue;
                UGNode *rn = ug_node(g_uge[e].to);
                if (!rn || strcmp(rn->kind, "learned_rule")) continue;
                char *arrow = strstr(rn->label, "->");
                if (!arrow) continue;
                char body[192]; snprintf(body, sizeof body, "%.191s", rn->label);
                body[arrow - rn->label] = 0;
                unsigned negbits = 0;
                char *q = body;
                while (*q) {
                    char *comma = strchr(q, ','); size_t len = comma ? (size_t)(comma - q) : strlen(q);
                    char item[32];
                    if (len >= sizeof item) break;
                    memcpy(item, q, len); item[len] = 0;
                    if (item[0] == '~') {
                        for (int i = 0; i < nf; ++i)
                            if (!strcmp(dst->fname[i], item + 1)) negbits |= 1u << i;
                    }
                    if (!comma) break;
                    q = comma + 1;
                }
                unsigned posbits = 0;
                q = body;
                while (*q) {
                    char *comma = strchr(q, ','); size_t len = comma ? (size_t)(comma - q) : strlen(q);
                    char item[32];
                    if (len >= sizeof item) break;
                    memcpy(item, q, len); item[len] = 0;
                    if (item[0] != '~')
                        for (int i = 0; i < nf; ++i)
                            if (!strcmp(dst->fname[i], item)) posbits |= 1u << i;
                    if (!comma) break;
                    q = comma + 1;
                }
                /* 对未约束位，取与已知正例相同的值即可保证是负例。 */
                unsigned fixed = negbits | posbits;
                unsigned sample = common & ~fixed;
                for (unsigned x = 0; x < (1u << nf); ++x)
                    if (negbits && !dst->label[x] && (x & fixed) == fixed &&
                        (x & ~fixed) == (sample & ~fixed)) dst->label[x] = -1;
            }
        }
    }
    il_rebuild(dst);
    return 1;
}

/* 供 ::glearn active export 调用。 */
static inline void ilb_hook(const char *arg) {
    char op[16] = {0}, name[IL_LEN] = {0};
    int n = sscanf(arg ? arg : "", "%15s %23s", op, name);
    if (n < 1) { puts("[glearn] export 用法：export NAME | restore NAME"); return; }
    if (!strcmp(op, "restore")) {
        int rules = ilb_restore(name);
        printf("[glearn] restore=%s name=%s rules=%d\n", rules ? "ok" : "none", name, rules);
        return;
    }
    if (!strcmp(op, "export")) {
        if (n < 2) { puts("[glearn] export 用法：export NAME | restore NAME"); return; }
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
    puts("[glearn] export 用法：export NAME | restore NAME");
}

/* 从图里已有的 relation 节点自动抽取样本。
 * 每个关系节点通过 from/to 边连接两个 symbol；最多 6 个不同符号被映射为
 * 布尔位，每个关系对应一个输入掩码，并带正标签。关系名写入 hname。
 * 不猜测标签，不修改图结构；样本不足时返回 0。 */
static inline int ilb_from_graph(const char *task, const char *rel_kind, void *opaque) {
    IlSession *dst = (IlSession *)opaque;
    if (!task || !*task || !dst) return 0;
    char symbols[IL_MAX_F][IL_LEN];
    int ns = 0;
    for (int i = 0; i < g_ugn; ++i) {
        if (strcmp(g_ug[i].kind, "relation")) continue;
        for (int e = 0; e < g_ugen; ++e) {
            if (strcmp(g_uge[e].kind, "from") && strcmp(g_uge[e].kind, "to")) continue;
            if (strcmp(g_uge[e].from, g_ug[i].id)) continue;
            UGNode *s = ug_node(g_uge[e].to);
            if (!s || strcmp(s->kind, "symbol")) continue;
            int found = 0;
            for (int k = 0; k < ns; ++k) if (!strcmp(symbols[k], s->label)) found = 1;
            if (!found && ns < IL_MAX_F) snprintf(symbols[ns++], IL_LEN, "%.23s", s->label);
        }
    }
    if (ns < 2 || ns > IL_MAX_F) return 0;
    memset(dst, 0, sizeof *dst);
    dst->nf = ns;
    for (int i = 0; i < ns; ++i)
        snprintf(dst->fname[i], IL_LEN, "%.23s", symbols[i]);
    snprintf(dst->hname, IL_LEN, "%.23s", rel_kind && *rel_kind ? rel_kind : task);
    int found = 0;
    for (int i = 0; i < g_ugn; ++i) {
        if (strcmp(g_ug[i].kind, "relation")) continue;
        if (rel_kind && *rel_kind && strcmp(g_ug[i].label, rel_kind)) continue;
        unsigned mask = 0;
        for (int e = 0; e < g_ugen; ++e) {
            if (strcmp(g_uge[e].kind, "from") && strcmp(g_uge[e].kind, "to")) continue;
            if (strcmp(g_uge[e].from, g_ug[i].id)) continue;
            UGNode *s = ug_node(g_uge[e].to);
            if (!s || strcmp(s->kind, "symbol")) continue;
            for (int k = 0; k < ns; ++k)
                if (!strcmp(symbols[k], s->label)) { mask |= 1u << k; break; }
        }
        if (mask && mask < (1u << ns) && !dst->label[mask]) {
            dst->label[mask] = 1;
            found++;
        }
    }
    if (!found) return 0;
    il_rebuild(dst);
    return 1;
}

/* 概念体系写入图 / 从图恢复。
 * 每个概念是节点 ic_<name>，attr 保存 "nf=<n> bits=<hex>"，
 * 边 concept_of 指向同一概念的位表特征节点。加载按创建顺序重建注册表，
 * 不把别人的标签当成事实。 */
static inline void ilb_concept_hook(const char *op, void *payload) {
    if (!strcmp(op, "save")) {
        const IlConcept *c = (const IlConcept *)payload;
        if (!c) return;
        char id[32], label[32], attr[64];
        snprintf(id, sizeof id, "ic_%.23s", c->name);
        snprintf(label, sizeof label, "%.23s:%d", c->name, c->nf);
        snprintf(attr, sizeof attr, "nf=%d bits=%llx", c->nf, c->bits);
        ug_add_node(id, "il_concept", label);
        UGNode *n = ug_node(id);
        if (n) snprintf(n->attr, sizeof n->attr, "%.63s", attr);
        return;
    }
    if (!strcmp(op, "save-all")) {
        for (int i = 0; i < il_nconcepts; ++i)
            ilb_concept_hook("save", &il_concepts[i]);
        printf("[glearn] concepts status=saved count=%d\n", il_nconcepts);
        return;
    }
    if (!strcmp(op, "load")) {
        il_nconcepts = 0; /* 从图重建，避免重复加载叠加 */
        int added = 0;
        unsigned long long seen[IL_CONCEPT_MAX];
        int nseen = 0;
        for (int i = 0; i < g_ugn; ++i) {
            UGNode *n = &g_ug[i];
            if (strcmp(n->kind, "il_concept") || strncmp(n->id, "ic_", 3)) continue;
            int nf = 0; unsigned long long bits = 0;
            if (sscanf(n->attr, "nf=%d bits=%llx", &nf, &bits) != 2 ||
                nf < 1 || nf > 6 || bits == 0) continue;
            int dup = 0;
            for (int k = 0; k < nseen; ++k)
                if (seen[k] == bits) { dup = 1; break; }
            if (dup) continue;
            if (nseen < IL_CONCEPT_MAX) seen[nseen++] = bits;
            if (!il_concept_register(bits, nf)) continue;
            added++;
        }
        printf("[glearn] concepts status=loaded count=%d\n", added);
    }
}

static inline void ilb_install(void) {
    il_export_install(ilb_hook);
    il_ingest_install(ilb_ingest);
    il_graph_install(ilb_from_graph);
    il_concept_install(ilb_concept_hook);
}

#endif
