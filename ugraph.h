/* ugraph.h — v0.16a：统一 typed graph store。
 * node: id/kind/label；edge: from/to/kind。稳定 ID；save/load；audit。
 * 只提供存储与查询契约，不含领域分支。 */
#ifndef UGRAPH_H
#define UGRAPH_H

typedef struct { char id[32]; char kind[24]; char label[64]; char attr[64]; } UGNode;
typedef struct { char from[32]; char to[32]; char kind[24]; } UGEdge;
static UGNode g_ug[128]; static int g_ugn = 0;
static UGEdge g_uge[256]; static int g_ugen = 0;
static int g_ugruns = 0;
typedef struct { char name[32]; UGNode n[128]; int nn; UGEdge e[256]; int en; } UGSnap;
static UGSnap g_ugs[4]; static int g_ugsn = 0;

static inline UGNode *ug_node(const char *id) {
    for (int i = 0; i < g_ugn; ++i) if (strcmp(g_ug[i].id, id) == 0) return &g_ug[i];
    return NULL;
}
static inline int ug_add_node(const char *id, const char *kind, const char *label) {
    if (!id || !*id || !kind || !*kind || g_ugn >= 128) return 0;
    UGNode *n = ug_node(id);
    if (n) { snprintf(n->kind, sizeof n->kind, "%.23s", kind); snprintf(n->label, sizeof n->label, "%.63s", label ? label : ""); return 1; }
    snprintf(g_ug[g_ugn].id, sizeof g_ug[g_ugn].id, "%.31s", id);
    snprintf(g_ug[g_ugn].kind, sizeof g_ug[g_ugn].kind, "%.23s", kind);
    snprintf(g_ug[g_ugn].label, sizeof g_ug[g_ugn].label, "%.63s", label ? label : "");
    g_ugn++; return 1;
}
static inline int ug_add_edge(const char *from, const char *to, const char *kind) {
    if (!ug_node(from) || !ug_node(to) || !kind || !*kind || g_ugen >= 256) return 0;
    for (int i = 0; i < g_ugen; ++i)
        if (strcmp(g_uge[i].from, from) == 0 && strcmp(g_uge[i].to, to) == 0 && strcmp(g_uge[i].kind, kind) == 0) return 1;
    snprintf(g_uge[g_ugen].from, sizeof g_uge[g_ugen].from, "%.31s", from);
    snprintf(g_uge[g_ugen].to, sizeof g_uge[g_ugen].to, "%.31s", to);
    snprintf(g_uge[g_ugen].kind, sizeof g_uge[g_ugen].kind, "%.23s", kind);
    g_ugen++; return 1;
}
static inline void ug_clause_label(const RsClause *c, char *out, size_t cap) {
    size_t off = 0; if (!cap) return; out[0] = 0;
    for (int i = 0; i < c->n && off < cap; ++i) {
        if (i) off += (size_t)snprintf(out + off, cap - off, " v ");
        if (c->l[i].neg) off += (size_t)snprintf(out + off, cap - off, "~");
        off += (size_t)snprintf(out + off, cap - off, "%s", c->l[i].a.pred);
        if (c->l[i].a.nargs) {
            off += (size_t)snprintf(out + off, cap - off, "(");
            for (int k = 0; k < c->l[i].a.nargs; ++k)
                off += (size_t)snprintf(out + off, cap - off, "%s%s", k ? "," : "", c->l[i].a.arg[k]);
            off += (size_t)snprintf(out + off, cap - off, ")");
        }
    }
}

static inline void ug_cmd(const char *arg) {
    if (!arg) { printf("[ugraph] 用法：add node|edge ... | show | audit | stats | save|load <file>\n"); return; }
    /* v0.17n：答案→来源图证明链。从结论节点沿 derived_from 反向遍历，
     * 输出所有 input=1 事实（支撑结论的最小来源集合）。不改命令表：::gunify provenance <id>。 */
    if (strncmp(arg, "provenance ", 11) == 0) {
        const char *cid = arg + 11; while (*cid == ' ') cid++;
        UGNode *concl = ug_node(cid);
        if (!concl) { printf("[ugraph] provenance=%s status=missing\n", cid); return; }
        int seen[128]; for (int i = 0; i < 128; ++i) seen[i] = 0;
        int facts = 0, visited = 0;
        /* 迭代式后向遍历，避免递归；用固定栈 */
        char stack[128][32]; int sn = 0;
        snprintf(stack[sn++], sizeof stack[0], "%.31s", concl->id);
        while (sn > 0 && visited < 128) {
            char cur[32]; snprintf(cur, sizeof cur, "%.31s", stack[--sn]);
            UGNode *n = ug_node(cur);
            if (!n) continue;
            int idx = (int)(n - g_ug);
            if (seen[idx]) continue;
            seen[idx] = 1; visited++;
            if (strstr(n->attr, "input=1")) { facts++; continue; }
            for (int i = 0; i < g_ugen; ++i)
                if (strcmp(g_uge[i].from, cur) == 0 && strcmp(g_uge[i].kind, "derived_from") == 0 && sn < 128)
                    snprintf(stack[sn++], sizeof stack[0], "%.31s", g_uge[i].to);
        }
        printf("[ugraph] provenance=%s visited=%d facts=%d status=%s\n",
               cid, visited, facts, facts ? "ok" : "no_facts");
        return;
    }
    if (strncmp(arg, "rule ", 5) == 0) {
        const char *text = arg + 5; while (*text == ' ') text++;
        if (!*text) { printf("[ugraph] rule=bad\n"); return; }
        int n = g_ugruns++;
        char rid[32]; snprintf(rid, sizeof rid, "rule%d", n);
        ug_add_node(rid, "rule", text);
        char head[64]; snprintf(head, sizeof head, "%.63s", text);
        char *colon = strstr(head, ":-"); if (colon) *colon = 0;
        char *lp = strchr(head, '('); if (lp) *lp = 0;
        char hp[40]; snprintf(hp, sizeof hp, "pred_%.31s", head);
        ug_add_node(hp, "predicate", head); ug_add_edge(rid, hp, "defines");
        char *body = (char *)strstr(text, ":-");
        if (body) {
            body += 2;
            char tmp[128]; snprintf(tmp, sizeof tmp, "%.127s", body);
            char *save = tmp;
            while (save && *save) {
                int dep = 0; char *comma = NULL;
                for (char *p = save; *p; ++p) {
                    if (*p == '(') dep++;
                    else if (*p == ')') { if (dep) dep--; }
                    else if (*p == ',' && dep == 0) { comma = p; break; }
                }
                char item[64];
                size_t len = comma ? (size_t)(comma - save) : strlen(save); if (len >= sizeof item) break;
                memcpy(item, save, len); item[len] = 0;
                char *q = item; while (*q == ' ') q++;
                if (*q == '~') q++;
                char *lp2 = strchr(q, '('); if (lp2) *lp2 = 0;
                if (*q) { char bp[40]; snprintf(bp, sizeof bp, "pred_%.31s", q); ug_add_node(bp, "predicate", q); ug_add_edge(rid, bp, "uses_pred"); }
                if (!comma) break;
                save = comma + 1;
            }
        }
        printf("[ugraph] rule=%s node=%s\n", text, rid);
        return;
    }
    if (strncmp(arg, "route ", 6) == 0) {
        const char *why = NULL; double conf = 0;
        const char *strategy = meta_route_name(arg + 6, &why, &conf);
        int n = g_ugruns++; char sid[32]; snprintf(sid, sizeof sid, "route%d", n);
        ug_add_node(sid, "strategy", strategy);
        printf("[ugraph] route=%s node=%s why=%s confidence=%.2f\n", strategy, sid, why, conf);
        return;
    }
    if (strncmp(arg, "sld ", 4) == 0) {
        const char *src = arg + 4; while (*src == ' ') src++;
        if (strncmp(src, "prove ", 6) == 0) src += 6;
        char buf[512]; snprintf(buf, sizeof buf, "%s", src);
        char *bar = strchr(buf, '|'); if (!bar) { printf("[ugraph] sld=bad\n"); return; }
        *bar = 0; char *g = buf; while (*g == ' ') g++; char *body = bar + 1;
        HnAtom goal; if (!hn_atom(g, &goal)) { printf("[ugraph] sld=bad_goal\n"); return; }
        sld_load(body);
        HnEnv env; memset(&env, 0, sizeof env); char st[8][160]; int sn = 0;
        int ok = sld_prove(&goal, &env, 8, 64, st, &sn);
        int run = g_ugruns++; char rid[32]; snprintf(rid, sizeof rid, "sld%d", run);
        ug_add_node(rid, "sld_run", g);
        for (int i = 0; i < g_sld.nf; ++i) {
            char nid[32], lab[64]; snprintf(nid, sizeof nid, "sld%d_f%d", run, i);
            up_atom_text(&g_sld.facts[i], lab, sizeof lab);
            ug_add_node(nid, "fact", lab); ug_add_edge(rid, nid, "contains_fact");
        }
        for (int i = 0; i < g_sld.nr; ++i) {
            char nid[32], lab[64]; snprintf(nid, sizeof nid, "sld%d_r%d", run, i);
            up_atom_text(&g_sld.rules[i].head, lab, sizeof lab);
            ug_add_node(nid, "sld_rule", lab); ug_add_edge(rid, nid, "contains_rule");
        }
        printf("[ugraph] sld_run=%d status=%s facts=%d rules=%d\n", run, ok ? "proved" : "unknown", g_sld.nf, g_sld.nr);
        return;
    }
    if (strncmp(arg, "proof ", 6) == 0) {
        int run = g_ugruns++;
        res_cmd(arg + 6);
        char rid[32]; snprintf(rid, sizeof rid, "run%d", run);
        ug_add_node(rid, "proof_run", "resolution");
        for (int i = 0; i < g_res.n; ++i) {
            char nid[32]; snprintf(nid, sizeof nid, "c%d_%d", run, i);
            char lab[64]; ug_clause_label(&g_res.c[i], lab, sizeof lab);
            if (!lab[0]) snprintf(lab, sizeof lab, "C%d", i);
            ug_add_node(nid, "clause", lab);
            if (g_res.c[i].p1 < 0 && g_res.c[i].p2 < 0) { UGNode *nn = ug_node(nid); if (nn) snprintf(nn->attr, sizeof nn->attr, "input=1"); }
            ug_add_edge(rid, nid, "contains");
            for (int k = 0; k < g_res.c[i].n; ++k) {
                char pid[48]; snprintf(pid, sizeof pid, "pred_%.31s", g_res.c[i].l[k].a.pred);
                ug_add_node(pid, "predicate", g_res.c[i].l[k].a.pred);
                ug_add_edge(nid, pid, "contains_pred");
            }
            if (g_res.c[i].p1 >= 0) {
                char p[32]; snprintf(p, sizeof p, "c%d_%d", run, g_res.c[i].p1);
                ug_add_edge(nid, p, "derived_from");
            }
            if (g_res.c[i].p2 >= 0) {
                char p[32]; snprintf(p, sizeof p, "c%d_%d", run, g_res.c[i].p2);
                ug_add_edge(nid, p, "derived_from");
            }
        }
        if (g_res.empty_p1 >= 0) {
            char eid[32]; snprintf(eid, sizeof eid, "e%d", run);
            ug_add_node(eid, "empty_clause", "[]");
            ug_add_edge(rid, eid, "contains");
            char p[32]; snprintf(p, sizeof p, "c%d_%d", run, g_res.empty_p1); ug_add_edge(eid, p, "derived_from");
            if (g_res.empty_p2 >= 0) { snprintf(p, sizeof p, "c%d_%d", run, g_res.empty_p2); ug_add_edge(eid, p, "derived_from"); }
        }
        printf("[ugraph] proof_run=%d clauses=%d encoded=1\n", run, g_res.n);
        return;
    }
    if (strncmp(arg, "proof-replay ", 13) == 0) {
        char rid[32]; snprintf(rid, sizeof rid, "%.31s", arg + 13);
        if (!ug_node(rid)) { printf("[ugraph] replay=%s status=missing\n", rid); return; }
        int clauses = 0, linked = 0;
        for (int i = 0; i < g_ugen; ++i) if (strcmp(g_uge[i].from, rid) == 0 && strcmp(g_uge[i].kind, "contains") == 0) clauses++;
        for (int i = 0; i < g_ugen; ++i) if (strcmp(g_uge[i].kind, "derived_from") == 0) linked++;
        int orphans = 0;
        for (int i = 0; i < g_ugn; ++i) {
            if (strcmp(g_ug[i].kind, "clause") != 0 || strncmp(g_ug[i].id, "c", 1) != 0) continue;
            if (strstr(g_ug[i].attr, "input=1")) continue;
            int has = 0;
            for (int j = 0; j < g_ugen; ++j)
                if (strcmp(g_uge[j].from, g_ug[i].id) == 0 && strcmp(g_uge[j].kind, "derived_from") == 0) has = 1;
            if (!has) orphans++;
        }
        printf("[ugraph] replay=%s clauses=%d derived_edges=%d orphans=%d status=%s\n", rid, clauses, linked, orphans, orphans ? "incomplete" : "ok");
        return;
    }
    if (strncmp(arg, "term ", 5) == 0) {
        const char *t = arg + 5; while (*t == ' ') t++;
        int valid = 0; const char *type = "other";
        if (strcmp(t,"nil")==0 || strncmp(t,"cons(",5)==0) { type="list"; valid=ut_tc_list(t); }
        else if (strcmp(t,"zero")==0 || strncmp(t,"succ(",5)==0) { type="nat"; valid=ut_tc_nat(t); }
        else if (strncmp(t,"grammar(",8)==0) { type="grammar"; valid=ut_tc_rules(t,"grammar"); }
        else if (strncmp(t,"graph(",6)==0) { type="graph"; valid=ut_tc_graph(t); }
        else if (strncmp(t,"program(",8)==0) { type="program"; valid=ut_tc_rules(t,"program"); }
        char tid[32], tyid[32]; int n=g_ugruns++;
        snprintf(tid, sizeof tid, "term%d", n); snprintf(tyid, sizeof tyid, "type_%s", type);
        ug_add_node(tid, "term", t);
        ug_add_node(tyid, "type", type);
        ug_add_edge(tid, tyid, "has_type");
        printf("[ugraph] term=%s type=%s valid=%d node=%s\n", t, type, valid, tid);
        return;
    }
    if (strncmp(arg, "load-emerge ", 12) == 0) {
        const char *p = arg + 12; while (*p == ' ') p++;
        char sub[512]; snprintf(sub, sizeof sub, "load %s", p);
        emerge_cmd(sub);
        int imported = 0;
        for (int i = 0; i < g_egn; ++i) {
            char rid[40], a[32], b[32];
            snprintf(rid, sizeof rid, "rel_%.31s", g_eg[i].name);
            snprintf(a, sizeof a, "sym_%.27s", g_eg[i].a); snprintf(b, sizeof b, "sym_%.27s", g_eg[i].b);
            ug_add_node(rid, "relation", g_eg[i].name);
            ug_add_node(a, "symbol", g_eg[i].a); ug_add_node(b, "symbol", g_eg[i].b);
            ug_add_edge(rid, a, "from"); ug_add_edge(rid, b, "to");
            imported++;
        }
        printf("[ugraph] legacy_imported=%d candidates=%d\n", imported, g_egn);
        return;
    }
    if (strcmp(arg, "strategies") == 0) {
        int n = 0;
        for (int i = 0; i < g_egn; ++i) {
            if (!g_eg[i].promoted || !g_eg[i].validated) continue;
            char rid[40], sid[40], kind[24];
            snprintf(rid, sizeof rid, "rel_%.31s", g_eg[i].name);
            snprintf(sid, sizeof sid, "strat_%.31s", g_eg[i].name);
            snprintf(kind, sizeof kind, "%s", strchr(g_eg[i].name, '*') ? "exact" : "path");
            ug_add_node(rid, "relation", g_eg[i].name);
            ug_add_node(sid, "strategy", kind);
            ug_add_edge(rid, sid, "has_strategy");
            n++;
        }
        printf("[ugraph] strategies=%d\n", n);
        return;
    }
    if (strcmp(arg, "emerge") == 0) {
        int imported = 0;
        for (int i = 0; i < g_egn; ++i) {
            char rid[40], a[32], b[32];
            snprintf(rid, sizeof rid, "rel_%.31s", g_eg[i].name);
            snprintf(a, sizeof a, "sym_%.27s", g_eg[i].a); snprintf(b, sizeof b, "sym_%.27s", g_eg[i].b);
            ug_add_node(rid, "relation", g_eg[i].name);
            ug_add_node(a, "symbol", g_eg[i].a); ug_add_node(b, "symbol", g_eg[i].b);
            ug_add_edge(rid, a, "from"); ug_add_edge(rid, b, "to");
            imported++;
        }
        printf("[ugraph] emerge_imported=%d candidates=%d\n", imported, g_egn);
        return;
    }
    if (strncmp(arg, "task ", 5) == 0) {
        const char *name = arg + 5; while (*name == ' ') name++;
        int n = g_ugruns++; char tid[32]; snprintf(tid, sizeof tid, "task%d", n);
        ug_add_node(tid, "task", name); printf("[ugraph] task=%s node=%s\n", name, tid); return;
    }
    if (strncmp(arg, "step ", 5) == 0) {
        char task[32], tool[24];
        if (sscanf(arg + 5, "%31s %23s", task, tool) != 2) { printf("[ugraph] step=bad\n"); return; }
        if (!ug_node(task)) { printf("[ugraph] step=%s status=missing_task\n", task); return; }
        int n = g_ugruns++; char sid[32], tid[32]; snprintf(sid, sizeof sid, "step%d", n);
        snprintf(tid, sizeof tid, "tool_%.23s", tool);
        ug_add_node(sid, "step", tool); ug_add_node(tid, "tool", tool);
        ug_add_edge(task, sid, "contains"); ug_add_edge(sid, tid, "uses");
        printf("[ugraph] step=%s tool=%s task=%s\n", sid, tool, task); return;
    }
    if (strncmp(arg, "task-replay ", 12) == 0) {
        const char *id = arg + 12; while (*id == ' ') id++;
        if (!ug_node(id)) { printf("[ugraph] replay=%s status=missing\n", id); return; }
        int steps = 0, tools = 0;
        for (int i = 0; i < g_ugen; ++i) {
            if (strcmp(g_uge[i].from, id) == 0 && strcmp(g_uge[i].kind, "contains") == 0) steps++;
            if (strcmp(g_uge[i].kind, "uses") == 0) tools++;
        }
        printf("[ugraph] replay=%s steps=%d tools=%d status=ok\n", id, steps, tools); return;
    }
    if (strncmp(arg, "plan ", 5) == 0) {
        int run = g_ugruns++;
        char chain[512]; snprintf(chain, sizeof chain, "%s", arg + 5);
        char call[600]; snprintf(call, sizeof call, "run %s", chain);
        gplan_cmd(call);
        char rid[32]; snprintf(rid, sizeof rid, "plan%d", run);
        ug_add_node(rid, "task", "plan");
        char *p = chain; int step = 0; char prev[32] = "";
        while (p && *p && step < 8) {
            char *bar = strchr(p, '|'); char item[128];
            size_t n = bar ? (size_t)(bar - p) : strlen(p); if (n >= sizeof item) break;
            memcpy(item, p, n); item[n] = 0;
            char tool[24] = "", a[32] = "", b[32] = "";
            int k = sscanf(item, "%23s %31s %31s", tool, a, b);
            if (k >= 2) {
                char sid[32], tid[32], label[80];
                snprintf(sid, sizeof sid, "p%d_s%d", run, step + 1);
                snprintf(label, sizeof label, "%s %s %s", tool, a, b);
                ug_add_node(sid, "step", label);
                ug_add_edge(rid, sid, "contains");
                snprintf(tid, sizeof tid, "tool_%s", tool);
                ug_add_node(tid, "tool", tool);
                ug_add_edge(sid, tid, "uses");
                if (prev[0]) ug_add_edge(prev, sid, "next");
                snprintf(prev, sizeof prev, "%s", sid);
                step++;
            }
            if (!bar) break;
            p = bar + 1;
        }
        printf("[ugraph] plan_run=%d steps=%d encoded=1\n", run, step);
        return;
    }
    if (strncmp(arg, "plan-replay ", 12) == 0) {
        char rid[32]; snprintf(rid, sizeof rid, "%.31s", arg + 12);
        if (!ug_node(rid)) { printf("[ugraph] replay=%s status=missing\n", rid); return; }
        int steps = 0, tools = 0, nexts = 0;
        for (int i = 0; i < g_ugen; ++i) {
            if (strcmp(g_uge[i].from, rid) == 0 && strcmp(g_uge[i].kind, "contains") == 0) steps++;
            if (strcmp(g_uge[i].kind, "uses") == 0) tools++;
            if (strcmp(g_uge[i].kind, "next") == 0) nexts++;
        }
        printf("[ugraph] replay=%s steps=%d tools=%d next=%d status=ok\n", rid, steps, tools, nexts);
        return;
    }
    if (strncmp(arg, "set ", 4) == 0) {
        char id[32], key[24], val[40];
        if (sscanf(arg + 4, "%31s %23s %39s", id, key, val) != 3) { printf("[ugraph] set=bad\n"); return; }
        UGNode *n = ug_node(id); if (!n) { printf("[ugraph] set=%s status=missing\n", id); return; }
        snprintf(n->attr, sizeof n->attr, "%s=%s", key, val);
        printf("[ugraph] set=%s attr=%s\n", id, n->attr); return;
    }
    if (strncmp(arg, "add node ", 9) == 0) {
        char id[32], kind[24], label[64] = ""; int k = sscanf(arg + 9, "%31s %23s %63[^\n]", id, kind, label);
        if (k < 2) { printf("[ugraph] add=bad_node\n"); return; }
        printf("[ugraph] node=%s kind=%s ok=%d\n", id, kind, ug_add_node(id, kind, label));
        return;
    }
    if (strncmp(arg, "add edge ", 9) == 0) {
        char from[32], to[32], kind[24];
        if (sscanf(arg + 9, "%31s %31s %23s", from, to, kind) != 3) { printf("[ugraph] add=bad_edge\n"); return; }
        printf("[ugraph] edge=%s->%s kind=%s ok=%d\n", from, to, kind, ug_add_edge(from, to, kind));
        return;
    }
    if (strcmp(arg, "show") == 0) {
        printf("[ugraph] nodes=%d edges=%d\n", g_ugn, g_ugen);
        for (int i = 0; i < g_ugn; ++i) printf("[ugraph] node=%s kind=%s label=%s attrs=%s\n", g_ug[i].id, g_ug[i].kind, g_ug[i].label, g_ug[i].attr);
        for (int i = 0; i < g_ugen; ++i) printf("[ugraph] edge=%s->%s kind=%s\n", g_uge[i].from, g_uge[i].to, g_uge[i].kind);
        return;
    }
    if (strncmp(arg, "snapshot ", 9) == 0) {
        const char *n = arg + 9; while (*n == ' ') n++;
        if (g_ugsn >= 4) { printf("[ugraph] snapshot=full\n"); return; }
        snprintf(g_ugs[g_ugsn].name, sizeof g_ugs[g_ugsn].name, "%.31s", n);
        memcpy(g_ugs[g_ugsn].n, g_ug, sizeof g_ug); g_ugs[g_ugsn].nn = g_ugn;
        memcpy(g_ugs[g_ugsn].e, g_uge, sizeof g_uge); g_ugs[g_ugsn].en = g_ugen;
        g_ugsn++; printf("[ugraph] snapshot=%s nodes=%d edges=%d\n", n, g_ugn, g_ugen); return;
    }
    if (strncmp(arg, "restore ", 8) == 0) {
        const char *n = arg + 8; while (*n == ' ') n++;
        for (int i = 0; i < g_ugsn; ++i) if (strcmp(g_ugs[i].name, n) == 0) {
            memcpy(g_ug, g_ugs[i].n, sizeof g_ug); g_ugn = g_ugs[i].nn;
            memcpy(g_uge, g_ugs[i].e, sizeof g_uge); g_ugen = g_ugs[i].en;
            printf("[ugraph] restore=%s nodes=%d edges=%d\n", n, g_ugn, g_ugen); return;
        }
        printf("[ugraph] restore=%s status=missing\n", n); return;
    }
    if (strcmp(arg, "snapshots") == 0) {
        printf("[ugraph] snapshots=%d\n", g_ugsn);
        for (int i = 0; i < g_ugsn; ++i) printf("[ugraph] snap=%s nodes=%d edges=%d\n", g_ugs[i].name, g_ugs[i].nn, g_ugs[i].en);
        return;
    }
    if (strcmp(arg, "clear") == 0) { g_ugn = g_ugen = 0; printf("[ugraph] clear=1 nodes=0 edges=0\n"); return; }
    if (strcmp(arg, "hash") == 0) {
        unsigned long h = 1469598103934665603UL;
        for (int i = 0; i < g_ugn; ++i) {
            const char *parts[4] = { g_ug[i].id, g_ug[i].kind, g_ug[i].label, g_ug[i].attr };
            for (int k = 0; k < 4; ++k) { const char *p = parts[k]; while (*p) { h ^= (unsigned char)*p++; h *= 1099511628211UL; } h ^= 0xff; h *= 1099511628211UL; }
        }
        for (int i = 0; i < g_ugen; ++i) {
            const char *parts[3] = { g_uge[i].from, g_uge[i].to, g_uge[i].kind };
            for (int k = 0; k < 3; ++k) { const char *p = parts[k]; while (*p) { h ^= (unsigned char)*p++; h *= 1099511628211UL; } h ^= 0xfe; h *= 1099511628211UL; }
        }
        printf("[ugraph] hash=%lx nodes=%d edges=%d\n", h, g_ugn, g_ugen); return;
    }
    if (strncmp(arg, "diff ", 5) == 0) {
        const char *p = arg + 5; while (*p == ' ') p++;
        char cur[8192]; size_t off = 0;
        for (int i = 0; i < g_ugn && off + 120 < sizeof cur; ++i) {
            off += (size_t)snprintf(cur + off, sizeof cur - off, "N %s %s %s\n", g_ug[i].id, g_ug[i].kind, g_ug[i].label);
            if (g_ug[i].attr[0]) off += (size_t)snprintf(cur + off, sizeof cur - off, "A %s %s\n", g_ug[i].id, g_ug[i].attr);
        }
        for (int i = 0; i < g_ugen && off + 100 < sizeof cur; ++i)
            off += (size_t)snprintf(cur + off, sizeof cur - off, "E %s %s %s\n", g_uge[i].from, g_uge[i].to, g_uge[i].kind);
        FILE *f = fopen(p, "r"); if (!f) { printf("[ugraph] diff=%s error=missing\n", p); return; }
        char ref[8192]; size_t rn = fread(ref, 1, sizeof ref - 1, f); ref[rn] = 0; fclose(f);
        int same = (strlen(cur) == strlen(ref) && strcmp(cur, ref) == 0);
        printf("[ugraph] diff=%s same=%d current_bytes=%zu file_bytes=%zu\n", p, same, strlen(cur), strlen(ref));
        return;
    }
    if (strncmp(arg, "match ", 6) == 0) {
        const char *k = arg + 6; while (*k == ' ') k++;
        int n = 0;
        for (int i = 0; i < g_ugn; ++i) if (strstr(g_ug[i].label, k) || strstr(g_ug[i].id, k)) { printf("[ugraph] match=%s node=%s kind=%s label=%s\n", k, g_ug[i].id, g_ug[i].kind, g_ug[i].label); n++; }
        printf("[ugraph] match=%s count=%d\n", k, n); return;
    }
    if (strncmp(arg, "find ", 5) == 0) {
        const char *k = arg + 5; while (*k == ' ') k++;
        int n = 0;
        for (int i = 0; i < g_ugn; ++i) if (strcmp(g_ug[i].kind, k) == 0) { printf("[ugraph] find=%s node=%s label=%s\n", k, g_ug[i].id, g_ug[i].label); n++; }
        printf("[ugraph] find=%s count=%d\n", k, n);
        return;
    }
    if (strncmp(arg, "neighbors ", 10) == 0) {
        const char *id = arg + 10; while (*id == ' ') id++;
        if (!ug_node(id)) { printf("[ugraph] neighbors=%s status=missing\n", id); return; }
        int n = 0;
        for (int i = 0; i < g_ugen; ++i) {
            if (strcmp(g_uge[i].from, id) == 0) { printf("[ugraph] out=%s kind=%s\n", g_uge[i].to, g_uge[i].kind); n++; }
            if (strcmp(g_uge[i].to, id) == 0) { printf("[ugraph] in=%s kind=%s\n", g_uge[i].from, g_uge[i].kind); n++; }
        }
        printf("[ugraph] neighbors=%s count=%d\n", id, n);
        return;
    }
    if (strncmp(arg, "del node ", 9) == 0) {
        const char *id = arg + 9; while (*id == ' ') id++;
        int at = -1; for (int i = 0; i < g_ugn; ++i) if (strcmp(g_ug[i].id, id) == 0) at = i;
        if (at < 0) { printf("[ugraph] del=%s status=missing\n", id); return; }
        for (int i = at; i + 1 < g_ugn; ++i) g_ug[i] = g_ug[i+1];
        g_ugn--;
        int w = 0;
        for (int i = 0; i < g_ugen; ++i)
            if (strcmp(g_uge[i].from, id) != 0 && strcmp(g_uge[i].to, id) != 0) g_uge[w++] = g_uge[i];
        g_ugen = w;
        printf("[ugraph] del=%s nodes=%d edges=%d\n", id, g_ugn, g_ugen); return;
    }
    if (strncmp(arg, "del edge ", 9) == 0) {
        char from[32], to[32], kind[24];
        if (sscanf(arg + 9, "%31s %31s %23s", from, to, kind) != 3) { printf("[ugraph] del=bad_edge\n"); return; }
        int w = 0, removed = 0;
        for (int i = 0; i < g_ugen; ++i) {
            if (strcmp(g_uge[i].from, from) == 0 && strcmp(g_uge[i].to, to) == 0 && strcmp(g_uge[i].kind, kind) == 0) removed++;
            else g_uge[w++] = g_uge[i];
        }
        g_ugen = w; printf("[ugraph] del_edge=%s->%s removed=%d edges=%d\n", from, to, removed, g_ugen); return;
    }
    if (strcmp(arg, "audit") == 0) {
        int bad = 0;
        for (int i = 0; i < g_ugen; ++i) if (!ug_node(g_uge[i].from) || !ug_node(g_uge[i].to)) bad++;
        printf("[ugraph] audit=%s nodes=%d edges=%d bad=%d\n", bad ? "fail" : "pass", g_ugn, g_ugen, bad);
        return;
    }
    if (strcmp(arg, "stats") == 0) { printf("[ugraph] nodes=%d edges=%d\n", g_ugn, g_ugen); return; }
    if (strncmp(arg, "save ", 5) == 0) {
        const char *p = arg + 5; while (*p == ' ') p++;
        FILE *f = fopen(p, "w"); if (!f) { printf("[ugraph] save=%s error=open\n", p); return; }
        for (int i = 0; i < g_ugn; ++i) {
            fprintf(f, "N %s %s %s\n", g_ug[i].id, g_ug[i].kind, g_ug[i].label);
            if (g_ug[i].attr[0]) fprintf(f, "A %s %s\n", g_ug[i].id, g_ug[i].attr);
        }
        for (int i = 0; i < g_ugen; ++i) fprintf(f, "E %s %s %s\n", g_uge[i].from, g_uge[i].to, g_uge[i].kind);
        fclose(f); printf("[ugraph] save=%s nodes=%d edges=%d\n", p, g_ugn, g_ugen); return;
    }
    if (strncmp(arg, "load ", 5) == 0) {
        const char *p = arg + 5; while (*p == ' ') p++;
        FILE *f = fopen(p, "r"); if (!f) { printf("[ugraph] load=%s error=missing\n", p); return; }
        g_ugn = g_ugen = 0; char line[512];
        while (fgets(line, sizeof line, f)) {
            char k, a[32], b[32], c[64];
            if (sscanf(line, "N %31s %23s %63[^\n]", a, b, c) == 3) ug_add_node(a, b, c);
            else if (sscanf(line, "A %31s %63[^\n]", a, c) == 2) { UGNode *n = ug_node(a); if (n) snprintf(n->attr, sizeof n->attr, "%.63s", c); }
            else if (sscanf(line, "E %31s %31s %23s", a, b, c) == 3) { if (ug_node(a) && ug_node(b)) ug_add_edge(a, b, c); }
            (void)k;
        }
        fclose(f); printf("[ugraph] load=%s nodes=%d edges=%d\n", p, g_ugn, g_ugen); return;
    }
    printf("[ugraph] 未知子命令\n");
}
#endif
