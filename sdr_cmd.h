/* sdr_cmd.h — v0.17pre：把 SDR + 联想记忆 + 概念层暴露为 ::sdr 命令。
 * 与 learn.h 的规则搜索并存，互不依赖；不修改主模型格式。 */
#ifndef AIP_SDR_CMD_H
#define AIP_SDR_CMD_H

#include "sdr.h"
#include "am.h"
#include "concepts.h"
#include "am2.h"
#include "sdr_logic.h"
#include "sdr_lang.h"
#include "sdr_entail.h"
#include "sdr_discover.h"
#include "sdr_concept2.h"
#include "sdr_dynamics.h"
#include "sdr_causal.h"
#include "sdr_plan.h"
#include "sdr_macro.h"
#include "sdr_mediate.h"
#include "sdr_macro2.h"
#include "sdr_object.h"
#include "sdr_drive.h"
#include "sdr_social.h"
#include "sdr_ref.h"
#include "sdr_symbolic.h"
#include "sdr_concept3.h"
#include "sdr_metalearn.h"
#include "sdr_knowledge.h"
#include "sdr_experiment.h"
#include "sdr_transfer.h"
#include "sdr_ongoing.h"
#include "sdr_autonomous.h"

typedef struct {
    Am mem;
    Am2 mem2;
    int use_am2;
    ConceptStore cs;
    LrStore logic;
    LFactSet facts;
    SLang lang;
    LEntail entail;
    SDStore disc;
    SConceptStore concepts2;
    SDyStore dyn;
    CAStore causal;
    PLMem plan;
    MacroStore macro;
    MDStore mediate;
    Macro2Store macro2;
    int mediate_ready, macro2_ready;
    SOBrain *objbrain;
    SODrive drive;
    SOSocial social;
    SRPair refpair;
    int obj_ready, drive_ready, social_ready, ref_ready;
    AUAgent *autoag;
    int auto_ready;
    int causal_ready, plan_ready;
    int ready;
} SdrCtx;

static SdrCtx g_sdr;

static inline void sdr_ctx_ready(void) {
    if (g_sdr.ready) return;
    if (am_init(&g_sdr.mem, SDR_DIM)) {
        cn_init(&g_sdr.cs);
        sl_init(&g_sdr.lang);
        le_init(&g_sdr.entail);
        sd_init(&g_sdr.disc);
        sc_init(&g_sdr.concepts2);
        sdy_init(&g_sdr.dyn);
        g_sdr.ready = 1;
    }
}

/* 供 learn.h 的 active 接口调用：sdrteach <a> <b> / sdrpredict <a>。 */
static inline void sdr_active_hook(const char *arg) {
    char op[16] = {0}, a[64] = {0}, b[64] = {0};
    if (sscanf(arg ? arg : "", "%15s %63s %63s", op, a, b) < 2) {
        printf("[glearn] sdr 用法：sdrteach <上下文> <下一项> | sdrpredict <上下文>\n"); return;
    }
    sdr_ctx_ready();
    if (!g_sdr.ready) { puts("[glearn] sdr status=error"); return; }
    if (!strcmp(op, "sdrteach")) {
        Sdr x, y; sdr_encode_comp(a, &x); sdr_encode_comp(b, &y);
        am_learn(&g_sdr.mem, &x, &y);
        cn_observe(&g_sdr.cs, &y);
        printf("[glearn] sdrteach=%s->%s updates=%llu concepts=%d\n", a, b,
               (unsigned long long)g_sdr.mem.updates, cn_live(&g_sdr.cs));
    } else if (!strcmp(op, "sdrpredict")) {
        Sdr x, out; sdr_encode_comp(a, &x); am_predict(&g_sdr.mem, &x, &out);
        printf("[glearn] sdrpredict=%s active=%d\n", a, sdr_count(&out));
    } else {
        puts("[glearn] sdr 用法：sdrteach <上下文> <下一项> | sdrpredict <上下文>");
    }
}

static inline void sdr_cmd(const char *arg) {
    if (!arg) { printf("[sdr] 用法：encode <词> | bind <a> <b> | learn <a> <b> | teach <上下文> <下一项> | predict <上下文> | recall <a> | concepts | concept <i> | backend am|am2 | save|load <文件> | seq <词...> | logic <rule|fact|derive|findall|induce|check|list|stats|save|load> | lang <teach|list|say> | entail <learn|derive|list|stats> | decay | stats | config\n"); return; }
    while (*arg == ' ') arg++;
    sdr_ctx_ready();
    if (!g_sdr.ready) { printf("[sdr] init=error\n"); return; }
    char op[16] = {0}, a[64] = {0}, b[64] = {0};
    int n = sscanf(arg, "%15s %63s %63s", op, a, b);
    if (n < 1) { printf("[sdr] empty\n"); return; }
    if (!strcmp(op, "encode")) {
        if (n < 2) { printf("[sdr] encode 用法：encode <词>\n"); return; }
        Sdr x; sdr_encode_comp(a, &x);
        printf("[sdr] encode=%s active=%d hash=%llx\n", a, sdr_count(&x),
               (unsigned long long)sdr_hash(a, 0));
        return;
    }
    if (!strcmp(op, "bind")) {
        if (n < 3) { printf("[sdr] bind 用法：bind <a> <b>\n"); return; }
        Sdr x, y, z; sdr_encode_comp(a, &x); sdr_encode_comp(b, &y); sdr_bind(&x, &y, &z);
        printf("[sdr] bind=%s+%s active=%d\n", a, b, sdr_count(&z));
        return;
    }
    if (!strcmp(op, "learn")) {
        if (n < 3) { printf("[sdr] learn 用法：learn <a> <b>\n"); return; }
        Sdr x, y; sdr_encode_comp(a, &x); sdr_encode_comp(b, &y);
        if (g_sdr.use_am2) am2_learn(&g_sdr.mem2, &x, &y);
        else am_learn(&g_sdr.mem, &x, &y);
        printf("[sdr] learn=%s->%s updates=%llu\n", a, b,
               (unsigned long long)(g_sdr.use_am2 ? g_sdr.mem2.updates : g_sdr.mem.updates));
        return;
    }
    if (!strcmp(op, "recall")) {
        if (n < 2) { printf("[sdr] recall 用法：recall <a>\n"); return; }
        Sdr x, out; sdr_encode_comp(a, &x);
        if (g_sdr.use_am2) am2_predict(&g_sdr.mem2, &x, &out);
        else am_predict(&g_sdr.mem, &x, &out);
        printf("[sdr] recall=%s active=%d\n", a, sdr_count(&out));
        return;
    }
    if (!strcmp(op, "concept")) {
        if (n >= 2) {
            int i = atoi(a);
            const Sdr *r = cn_rep(&g_sdr.cs, i);
            printf("[sdr] concept=%d %s\n", i, r ? "alive" : "missing");
            return;
        }
        printf("[sdr] concept 用法：concept <i>\n");
        return;
    }
    if (!strcmp(op, "concepts")) {
        int live = cn_live(&g_sdr.cs);
        printf("[sdr] concepts=%d created=%d merged=%d evicted=%d\n", live,
               g_sdr.cs.created, g_sdr.cs.merged, g_sdr.cs.evicted);
        for (int i = 0; i < CN_MAX; ++i)
            if (g_sdr.cs.c[i].alive)
                printf("[sdr] concept %d name=%s uses=%u\n", i, g_sdr.cs.c[i].name,
                       g_sdr.cs.c[i].uses);
        return;
    }
    if (!strcmp(op, "save") || !strcmp(op, "load")) {
        if (n < 2) { printf("[sdr] %s 用法：%s <文件>\n", op, op); return; }
        const char *path = a;
        if (!strcmp(op, "save")) {
            if (g_sdr.use_am2) {
                printf("[sdr] save=%s %s\n", path, am2_save(&g_sdr.mem2, path) ? "ok" : "error");
                return;
            }
            FILE *f = fopen(path, "wb");
            if (!f) { printf("[sdr] save=%s error=open\n", path); return; }
            fwrite("SDRAM1", 1, 6, f);
            fwrite(&g_sdr.mem.updates, sizeof g_sdr.mem.updates, 1, f);
            fwrite(&g_sdr.cs, sizeof g_sdr.cs, 1, f);
            /* 只存有内容的行，避免写出 8192 行全零。 */
            uint32_t nz = 0;
            for (int i = 0; i < SDR_DIM; ++i) if (g_sdr.mem.row[i].n) nz++;
            fwrite(&nz, sizeof nz, 1, f);
            for (int i = 0; i < SDR_DIM; ++i)
                if (g_sdr.mem.row[i].n) { fwrite(&i, sizeof i, 1, f); fwrite(&g_sdr.mem.row[i], sizeof(AmRow), 1, f); }
            fclose(f);
            printf("[sdr] save=%s rows=%u concepts=%d\n", path, nz, cn_live(&g_sdr.cs));
            return;
        }
        if (g_sdr.use_am2) {
            if (!g_sdr.mem2.e && !am2_init(&g_sdr.mem2, 4096)) {
                printf("[sdr] load=%s error=init\n", path); return;
            }
            printf("[sdr] load=%s %s\n", path, am2_load(&g_sdr.mem2, path) ? "ok" : "error");
            return;
        }
        FILE *f = fopen(path, "rb");
        if (!f) { printf("[sdr] load=%s error=missing\n", path); return; }
        char magic[6]; uint32_t nz = 0;
        if (fread(magic, 1, 6, f) != 6 || memcmp(magic, "SDRAM1", 6) != 0) {
            fclose(f); printf("[sdr] load=%s error=bad\n", path); return;
        }
        memset(g_sdr.mem.row, 0, (size_t)SDR_DIM * sizeof(AmRow));
        if (fread(&g_sdr.mem.updates, sizeof g_sdr.mem.updates, 1, f) != 1 ||
            fread(&g_sdr.cs, sizeof g_sdr.cs, 1, f) != 1 ||
            fread(&nz, sizeof nz, 1, f) != 1 || nz > SDR_DIM) {
            fclose(f); printf("[sdr] load=%s error=bad\n", path); return;
        }
        for (uint32_t k = 0; k < nz; ++k) {
            uint32_t i;
            if (fread(&i, sizeof i, 1, f) != 1 || i >= SDR_DIM ||
                fread(&g_sdr.mem.row[i], sizeof(AmRow), 1, f) != 1) {
                fclose(f); printf("[sdr] load=%s error=truncated\n", path); return;
            }
        }
        fclose(f);
        printf("[sdr] load=%s rows=%u concepts=%d updates=%llu\n", path, nz,
               cn_live(&g_sdr.cs), (unsigned long long)g_sdr.mem.updates);
        return;
    }
    if (!strcmp(op, "teach")) {
        if (n < 3) { printf("[sdr] teach 用法：teach <上下文> <下一项>\n"); return; }
        Sdr x, y; sdr_encode_comp(a, &x); sdr_encode_comp(b, &y);
        if (g_sdr.use_am2) am2_learn(&g_sdr.mem2, &x, &y);
        else am_learn(&g_sdr.mem, &x, &y);
        cn_observe(&g_sdr.cs, &y);
        printf("[sdr] teach=%s->%s updates=%llu concepts=%d\n", a, b,
               (unsigned long long)(g_sdr.use_am2 ? g_sdr.mem2.updates : g_sdr.mem.updates),
               cn_live(&g_sdr.cs));
        return;
    }
    if (!strcmp(op, "predict")) {
        if (n < 2) { printf("[sdr] predict 用法：predict <上下文>\n"); return; }
        Sdr x, out; sdr_encode_comp(a, &x);
        if (g_sdr.use_am2) am2_predict(&g_sdr.mem2, &x, &out);
        else am_predict(&g_sdr.mem, &x, &out);
        printf("[sdr] predict=%s active=%d\n", a, sdr_count(&out));
        return;
    }
    if (!strcmp(op, "seq")) {
        /* seq <词...>：流式喂入词序列，每步先预测再学习，返回准确率。 */
        char buf[512]; snprintf(buf, sizeof buf, "%s", arg);
        char *tok = strtok(buf, " \t");
        if (!tok) { puts("[sdr] seq 用法：seq <词...>"); return; }
        tok = strtok(NULL, " \t");  /* 跳过 "seq" */
        Sdr hist[4], cur, ctx, pred;
        int have = 0, total = 0, hit = 0;
        for (; tok; tok = strtok(NULL, " \t")) {
            sdr_encode_comp(tok, &cur);
            if (have >= 4) {
                sdr_context(hist, 4, &ctx);
                if (g_sdr.use_am2) am2_predict(&g_sdr.mem2, &ctx, &pred);
                else am_predict(&g_sdr.mem, &ctx, &pred);
                hit += sdr_sim(&pred, &cur) > 0.5;
                total++;
                if (g_sdr.use_am2) am2_learn(&g_sdr.mem2, &ctx, &cur);
                else am_learn(&g_sdr.mem, &ctx, &cur);
            }
            for (int i = 0; i < 3; ++i) hist[i] = hist[i + 1];
            hist[3] = cur; have++;
        }
        printf("[sdr] seq tokens=%d accuracy=%.3f updates=%llu\n", total,
               total ? (double)hit / total : 0,
               (unsigned long long)(g_sdr.use_am2 ? g_sdr.mem2.updates : g_sdr.mem.updates));
        return;
    }
    if (!strcmp(op, "decay")) { am_decay(&g_sdr.mem); cn_decay(&g_sdr.cs); printf("[sdr] decay=ok\n"); return; }
    if (!strcmp(op, "logicsave")) {
        if (n < 2) { printf("[sdr] logicsave 用法：logicsave <文件>\n"); return; }
        printf("[sdr] logicsave=%s %s rules=%d facts=%d\n", a,
               lr_save(&g_sdr.logic, &g_sdr.facts, a) ? "ok" : "error",
               g_sdr.logic.n, g_sdr.facts.n);
        return;
    }
    if (!strcmp(op, "logicload")) {
        if (n < 2) { printf("[sdr] logicload 用法：logicload <文件>\n"); return; }
        printf("[sdr] logicload=%s %s\n", a,
               lr_load(&g_sdr.logic, &g_sdr.facts, a) ? "ok" : "error");
        return;
    }
    if (!strcmp(op, "entail")) {
        const char *rest = arg;
        while (*rest && *rest != ' ' && *rest != '\t') rest++;
        while (*rest == ' ' || *rest == '\t') rest++;
        le_cmd(&g_sdr.entail, rest);
        return;
    }
    if (!strcmp(op, "discover")) {
        const char *rest = arg;
        while (*rest && *rest != ' ' && *rest != '\t') rest++;
        while (*rest == ' ' || *rest == '\t') rest++;
        char sub[16] = {0};
        if (sscanf(rest, "%15s", sub) < 1) { puts("[sdr] discover 用法：observe <无标签窗口> | build | verify | list | concepts | stats"); return; }
        if (!strcmp(sub, "observe")) {
            const char *w = rest;
            while (*w && *w != ' ' && *w != '\t') w++;
            while (*w == ' ' || *w == '\t') w++;
            int id = sd_observe(&g_sdr.disc, w);
            printf("[sdr] discover observe=%s id=%d windows=%d\n", id >= 0 ? "ok" : "error", id, g_sdr.disc.nw);
            return;
        }
        if (!strcmp(sub, "build")) {
            int c = sd_build(&g_sdr.disc);
            printf("[sdr] discover build created=%d hypotheses=%d\n", c, g_sdr.disc.nh);
            return;
        }
        if (!strcmp(sub, "verify")) {
            uint64_t from = 0;
            if (sscanf(rest, "%*s %llu", (unsigned long long *)&from) < 1) from = 0;
            int c = sd_verify(&g_sdr.disc, from);
            printf("[sdr] discover verify changed=%d\n", c);
            return;
        }
        if (!strcmp(sub, "list")) {
            for (int i = 0; i < g_sdr.disc.nh; ++i) {
                SDHyp *h = &g_sdr.disc.h[i];
                printf("[sdr] discover hyp %d %s sup=%u con=%u conf=%.3f\n",
                       i, h->rule, h->support, h->contradiction, sd_confidence(h));
            }
            printf("[sdr] discover hypotheses=%d\n", g_sdr.disc.nh);
            return;
        }
        if (!strcmp(sub, "concepts")) {
            int promoted = 0;
            for (int i = 0; i < g_sdr.disc.nh; ++i)
                if (g_sdr.disc.h[i].support >= 1)
                    if (sc_promote(&g_sdr.concepts2, &g_sdr.disc.h[i], 1) >= 0) promoted++;
            printf("[sdr] discover concepts promoted=%d total=%d\n", promoted, g_sdr.concepts2.n);
            for (int i = 0; i < g_sdr.concepts2.n; ++i)
                printf("[sdr] discover concept %s active=%d sup=%u con=%u reuse=%u\n",
                       g_sdr.concepts2.c[i].name, g_sdr.concepts2.c[i].active,
                       g_sdr.concepts2.c[i].support, g_sdr.concepts2.c[i].contradiction,
                       g_sdr.concepts2.c[i].reuse);
            return;
        }
        if (!strcmp(sub, "stats")) {
            printf("[sdr] discover windows=%d hypotheses=%d built=%d scanned=%d concepts=%d\n",
                   g_sdr.disc.nw, g_sdr.disc.nh, g_sdr.disc.hypotheses_built,
                   g_sdr.disc.windows_scanned, g_sdr.concepts2.n);
            return;
        }
        printf("[sdr] discover 未知子命令：%s\n", sub);
        return;
    }
    if (!strcmp(op, "dynamics")) {
        const char *rest = arg;
        while (*rest && *rest != ' ' && *rest != '\t') rest++;
        while (*rest == ' ' || *rest == '\t') rest++;
        char sub[16] = {0};
        if (sscanf(rest, "%15s", sub) < 1) { puts("[sdr] dynamics 用法：learn <状态 ; 动作 ; +新增 ; -终止> | predict <...> | stats"); return; }
        if (!strcmp(sub, "learn")) {
            const char *t = rest;
            while (*t && *t != ' ' && *t != '\t') t++;
            while (*t == ' ' || *t == '\t') t++;
            LAtom st[SDY_MAXA], act, add[SDY_MAXA], del[SDY_MAXA];
            int ns = 0, na = 0, nd = 0;
            int ok = sdy_parse(t, st, &ns, &act, add, &na, del, &nd);
            int id = ok ? sdy_learn(&g_sdr.dyn, st, ns, &act, add, na, del, nd) : -1;
            printf("[sdr] dynamics learn=%s id=%d events=%d\n", id >= 0 ? "ok" : "error", id, g_sdr.dyn.n);
            return;
        }
        if (!strcmp(sub, "predict")) {
            const char *t = rest;
            while (*t && *t != ' ' && *t != '\t') t++;
            while (*t == ' ' || *t == '\t') t++;
            LAtom st[SDY_MAXA], act, add[SDY_MAXA], del[SDY_MAXA];
            int ns = 0, na = 0, nd = 0;
            int ok = sdy_parse(t, st, &ns, &act, add, &na, del, &nd);
            double sim = ok ? sdy_predict_sim(&g_sdr.dyn, st, ns, &act, add, na, del, nd) : 0.0;
            printf("[sdr] dynamics predict=%.3f hits=%d/%d\n", sim, g_sdr.dyn.hits, g_sdr.dyn.predictions);
            return;
        }
        if (!strcmp(sub, "stats")) {
            printf("[sdr] dynamics events=%d entries=%d predictions=%d hits=%d\n",
                   g_sdr.dyn.n, g_sdr.dyn.mem.n, g_sdr.dyn.predictions, g_sdr.dyn.hits);
            return;
        }
        printf("[sdr] dynamics 未知子命令：%s\n", sub);
        return;
    }

    if (!strcmp(op, "causal")) {
        const char *rest = arg;
        while (*rest && *rest != ' ' && *rest != '\t') rest++;
        while (*rest == ' ' || *rest == '\t') rest++;
        char sub[16] = {0};
        if (sscanf(rest, "%15s", sub) < 1) { puts("[sdr] causal 用法：init <nvar> <nact> | observe <位向量> | do <act> <val> <位向量> | next | check <from> <act0/1> <to> | stats"); return; }
        if (!strcmp(sub, "init")) {
            int nv = 4, na = 3; sscanf(rest, "%*s %d %d", &nv, &na);
            ca_init(&g_sdr.causal, nv, na);
            g_sdr.causal_ready = 1;
            printf("[sdr] causal init nvar=%d nact=%d\n", g_sdr.causal.nvar, g_sdr.causal.nact);
            return;
        }
        if (!g_sdr.causal_ready) { puts("[sdr] causal not_init"); return; }
        if (!strcmp(sub, "observe")) {
            const char *w = rest; while (*w && *w != ' ' && *w != '\t') w++; while (*w == ' ' || *w == '\t') w++;
            int st[CA_MAXVAR] = {0}, v = 0;
            for (const char *p = w; *p && v < CA_MAXVAR; ) {
                if (*p >= '0' && *p <= '1') { st[v++] = *p - '0'; p++; }
                else if (!strncmp(p, "0b", 2)) { p += 2; int b = 0; while (*p == '0' || *p == '1') { b = (b << 1) | (*p - '0'); p++; } st[v++] = b & 1; }
                else p++;
            }
            (void)v;
            /* 支持两种格式：二进制串 0101 或空格分隔 0 1 0 1 */
            if (strchr(w, ' ')) {
                v = 0; int num = 0;
                for (const char *p = w; *p; ++p) if (*p == ' ' || *p == '\t') { st[v++] = num; num = 0; } else num = (*p == '1');
                st[v++] = num;
            }
            ca_observe(&g_sdr.causal, st);
            printf("[sdr] causal observe count=%d\n", g_sdr.causal.passive_obs);
            return;
        }
        if (!strcmp(sub, "do")) {
            int target, val; char bits[64] = {0};
            if (sscanf(rest, "%*s %d %d %63s", &target, &val, bits) < 3) { puts("[sdr] causal do 用法：do <target> <0|1> <位串如1010>"); return; }
            int st[CA_MAXVAR] = {0}, v = 0;
            for (const char *p = bits; *p && v < CA_MAXVAR; ++p) if (*p == '0' || *p == '1') st[v++] = *p - '0';
            ca_record_do(&g_sdr.causal, target, 1, val, st, -1, 0);
            printf("[sdr] causal do recorded trials=%d\n", g_sdr.causal.trials);
            return;
        }
        if (!strcmp(sub, "next")) {
            int a, v; ca_next_probe(&g_sdr.causal, &a, &v);
            printf("[sdr] causal next probe_act=%d val=%d\n", a, v);
            return;
        }
        if (!strcmp(sub, "check")) {
            int from = 0, fa = 1, to = 0; sscanf(rest, "%*s %d %d %d", &from, &fa, &to);
            double eff = ca_do_effect(&g_sdr.causal, from, fa, to, 1);
            int c = ca_is_causal(&g_sdr.causal, from, fa, to, 1);
            printf("[sdr] causal check from=%d to=%d effect=%.3f causal=%d\n", from, to, eff, c);
            return;
        }
        if (!strcmp(sub, "stats")) {
            printf("[sdr] causal nvar=%d nact=%d interventions=%d passive=%d\n",
                   g_sdr.causal.nvar, g_sdr.causal.nact, g_sdr.causal.interventions_done, g_sdr.causal.passive_obs);
            return;
        }
        return;
    }
    if (!strcmp(op, "plan")) {
        const char *rest = arg;
        while (*rest && *rest != ' ' && *rest != '\t') rest++;
        while (*rest == ' ' || *rest == '\t') rest++;
        char sub[16] = {0};
        if (sscanf(rest, "%15s", sub) < 1) { puts("[sdr] plan 用法：init <nbits> <nact> | learn <before_hex> <act> <after_hex> | goal <start_hex> <gm_hex> <gv_hex> <km_hex> <kv_hex> [greedy] | stats"); return; }
        if (!strcmp(sub, "init")) {
            int nb = 8, na = 5; sscanf(rest, "%*s %d %d", &nb, &na);
            plm_init(&g_sdr.plan, nb, na); mc_init(&g_sdr.macro);
            g_sdr.plan_ready = 1;
            printf("[sdr] plan init nbits=%d nact=%d\n", nb, na);
            return;
        }
        if (!g_sdr.plan_ready) { puts("[sdr] plan not_init"); return; }
        if (!strcmp(sub, "learn")) {
            unsigned bf = 0, af = 0; int a = 0;
            if (sscanf(rest, "%*s %x %d %x", &bf, &a, &af) != 3) { puts("[sdr] plan learn parse error"); return; }
            plm_observe(&g_sdr.plan, (uint32_t)bf, a, (uint32_t)af);
            printf("[sdr] plan learn obs=%d rules=%d\n", g_sdr.plan.online_obs, g_sdr.plan.nrules);
            return;
        }
        if (!strcmp(sub, "goal")) {
            unsigned st = 0, gm = 0, gv = 0, km = 0, kv = 0; char mode[16] = "model";
            int k = sscanf(rest, "%*s %x %x %x %x %x %15s", &st, &gm, &gv, &km, &kv, mode);
            if (k < 5) { puts("[sdr] plan goal parse error"); return; }
            PLResult r = (!strcmp(mode, "greedy"))
                ? pl_run_greedy(&g_sdr.plan, st, gm, gv, km, kv, 8)
                : pl_run_model(&g_sdr.plan, st, gm, gv, km, kv, 8, PL_DEFBUDGET);
            printf("[sdr] plan result found=%d mode=%s steps=%d expanded=%d plan=", r.found, r.mode == PL_MODEL ? "model" : "greedy", r.nact, r.expanded);
            for (int i = 0; i < r.nact; ++i) printf("%s%d", i ? "," : "", r.plan[i]);
            printf("\n");
            return;
        }
        if (!strcmp(sub, "stats")) {
            printf("[sdr] plan obs=%d rules=%d\n", g_sdr.plan.online_obs, g_sdr.plan.nrules);
            return;
        }
        return;
    }


    if (!strcmp(op, "mediate")) {
        const char *rest = arg;
        while (*rest && *rest != ' ' && *rest != '\t') rest++;
        while (*rest == ' ' || *rest == '\t') rest++;
        char sub[16] = {0};
        if (sscanf(rest, "%15s", sub) < 1) { puts("[sdr] mediate 用法：init <nm> <ny> | learn <x> <m串> <y串> | nested <m> <x> <mv> <y串> | decomp <y> | stats"); return; }
        if (!strcmp(sub, "init")) {
            int nm = 1, ny = 1; sscanf(rest, "%*s %d %d", &nm, &ny);
            md_init(&g_sdr.mediate, nm, ny); g_sdr.mediate_ready = 1;
            printf("[sdr] mediate init nm=%d ny=%d\n", g_sdr.mediate.nm, g_sdr.mediate.ny);
            return;
        }
        if (!g_sdr.mediate_ready) { puts("[sdr] mediate not_init"); return; }
        if (!strcmp(sub, "learn")) {
            int x = 0; char ms[32] = {0}, ys[32] = {0};
            if (sscanf(rest, "%*s %d %31s %31s", &x, ms, ys) < 3) { puts("[sdr] mediate learn parse error"); return; }
            int mv[MD_MAXM] = {0}, yv[MD_MAXY] = {0};
            for (int i = 0; ms[i] && i < MD_MAXM; ++i) mv[i] = ms[i] == '1';
            for (int i = 0; ys[i] && i < MD_MAXY; ++i) yv[i] = ys[i] == '1';
            md_record(&g_sdr.mediate, x, mv, yv);
            printf("[sdr] mediate learn records=%u\n", g_sdr.mediate.total_records);
            return;
        }
        if (!strcmp(sub, "nested")) {
            int m, x, mv, pos = 0; char ys[32] = {0};
            if (sscanf(rest, "%*s %d %d %d %31s", &m, &x, &mv, ys) < 4) { puts("[sdr] mediate nested parse error"); return; }
            (void)pos;
            int yv[MD_MAXY] = {0};
            for (int i = 0; ys[i] && i < MD_MAXY; ++i) yv[i] = ys[i] == '1';
            md_record_nested(&g_sdr.mediate, m, x, mv, yv);
            printf("[sdr] mediate nested records=%u\n", g_sdr.mediate.total_nested);
            return;
        }
        if (!strcmp(sub, "decomp")) {
            int y = 0; sscanf(rest, "%*s %d", &y);
            MDDecomp d = md_decompose(&g_sdr.mediate, y);
            printf("[sdr] mediate decomp type=%d best_m=%d TE=%.3f DE=%.3f IE=%.3f\n",
                   (int)d.type, d.best_m, d.te, d.de, d.ie);
            return;
        }
        if (!strcmp(sub, "stats")) {
            printf("[sdr] mediate records=%u nested=%u\n", g_sdr.mediate.total_records, g_sdr.mediate.total_nested);
            return;
        }
        return;
    }
    if (!strcmp(op, "macro2")) {
        const char *rest = arg;
        while (*rest && *rest != ' ' && *rest != '\t') rest++;
        while (*rest == ' ' || *rest == '\t') rest++;
        char sub[16] = {0};
        if (sscanf(rest, "%15s", sub) < 1) { puts("[sdr] macro2 用法：init <min_len> <min_freq> | traj <act1,act2,...> | prune <min_util> | goal <start_hex> <gm> <gv> <depth> | stats"); return; }
        if (!strcmp(sub, "init")) {
            int ml = 3, mf = 3; sscanf(rest, "%*s %d %d", &ml, &mf);
            m2_init(&g_sdr.macro2, ml, (uint32_t)mf); g_sdr.macro2_ready = 1;
            printf("[sdr] macro2 init min_len=%d min_freq=%d\n", g_sdr.macro2.min_len, (int)g_sdr.macro2.min_freq);
            return;
        }
        if (!g_sdr.macro2_ready) { puts("[sdr] macro2 not_init"); return; }
        if (!strcmp(sub, "traj")) {
            const char *t = rest; while (*t && *t != ' ' && *t != '\t') t++; while (*t == ' ' || *t == '\t') t++;
            int seq[512], n = 0;
            for (const char *p = t; *p && n < 512; ) {
                if (*p >= '0' && *p <= '9') { int v = 0; while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; } seq[n++] = v; }
                else p++;
            }
            int added = m2_learn_traj(&g_sdr.macro2, seq, n);
            int act = 0; for (int i = 0; i < g_sdr.macro2.nm; ++i) if (g_sdr.macro2.m[i].active) act++;
            printf("[sdr] macro2 traj n=%d added=%d active=%d total=%d\n", n, added, act, g_sdr.macro2.nm);
            return;
        }
        if (!strcmp(sub, "prune")) {
            double mu = 2.0; sscanf(rest, "%*s %lf", &mu);
            int pr = m2_prune(&g_sdr.macro2, mu);
            printf("[sdr] macro2 prune removed=%d total_pruned=%d\n", pr, g_sdr.macro2.pruned_total);
            return;
        }
        if (!strcmp(sub, "goal")) {
            unsigned st = 0, gm = 0, gv = 0; int depth = 3, usem = 1;
            sscanf(rest, "%*s %x %x %x %d %d", &st, &gm, &gv, &depth, &usem);
            if (!g_sdr.plan_ready) { puts("[sdr] macro2 goal needs ::sdr plan init/learn first"); return; }
            Macro2Result r = m2_plan(&g_sdr.macro2, &g_sdr.plan, st, gm, gv, 0, 0, depth, 12000, usem);
            printf("[sdr] macro2 goal found=%d steps=%d macros_used=%d sim=%d\n",
                   r.found, r.nact, r.macros_used, r.simulated);
            return;
        }
        if (!strcmp(sub, "stats")) {
            int act = 0; for (int i = 0; i < g_sdr.macro2.nm; ++i) if (g_sdr.macro2.m[i].active) act++;
            printf("[sdr] macro2 total=%d active=%d pruned=%d\n", g_sdr.macro2.nm, act, g_sdr.macro2.pruned_total);
            return;
        }
        return;
    }


    if (!strcmp(op, "obj")) {
        const char *rest = arg;
        while (*rest && *rest != ' ' && *rest != '\t') rest++;
        while (*rest == ' ' || *rest == '\t') rest++;
        char sub[16] = {0};
        if (sscanf(rest, "%15s", sub) < 1) { puts("[sdr] obj 用法：init | learn <act> <narg> <a0> <a1> <pred:a0:a1,pred:a0:a1|...> <后事实同格式> | finalize | plan <gm> <gv> <g0>"); return; }
        if (!strcmp(sub, "init")) {
            if (!g_sdr.objbrain) g_sdr.objbrain = (SOBrain *)calloc(1, sizeof(SOBrain));
            so_brain_init(g_sdr.objbrain); g_sdr.obj_ready = 1;
            puts("[sdr] obj init ok"); return;
        }
        if (!g_sdr.obj_ready || !g_sdr.objbrain) { puts("[sdr] obj not_init"); return; }
        if (!strcmp(sub, "finalize")) { so_finalize(g_sdr.objbrain); printf("[sdr] obj finalize total_obs=%u rules=%d\n", g_sdr.objbrain->total_obs, g_sdr.objbrain->nr); return; }
        if (!strcmp(sub, "stats")) { printf("[sdr] obj total_obs=%u nobs=%d rules=%d\n", g_sdr.objbrain->total_obs, g_sdr.objbrain->nobs, g_sdr.objbrain->nr); return; }
        return;
    }
    if (!strcmp(op, "drive")) {
        const char *rest = arg;
        while (*rest && *rest != ' ' && *rest != '\t') rest++;
        while (*rest == ' ' || *rest == '\t') rest++;
        char sub[16] = {0};
        if (sscanf(rest, "%15s", sub) < 1) { puts("[sdr] drive 用法：init <phys_mask> <safe> <crit> <recover> <quota_comp> | step <state_hex> <gm> <gv> | stats"); return; }
        if (!strcmp(sub, "init")) {
            unsigned pm=0x7, sv=3, cv=1, rv=7; int qc=40;
            sscanf(rest, "%*s %x %x %x %x %d", &pm, &sv, &cv, &rv, &qc);
            dr_init(&g_sdr.drive, pm, sv, cv, rv, qc); g_sdr.drive_ready = 1;
            printf("[sdr] drive init phys_mask=0x%x safe=%u recover=%u\n", pm, sv, rv); return;
        }
        if (!g_sdr.drive_ready) { puts("[sdr] drive not_init"); return; }
        if (!strcmp(sub, "step")) {
            unsigned st=0, gm=0, gv=0, ogm=0, ogv=0;
            sscanf(rest, "%*s %x %x %x", &st, &gm, &gv);
            DRMode m = dr_arbitrate(&g_sdr.drive, st, gm, gv, &ogm, &ogv);
            printf("[sdr] drive step mode=%d goal_mask=0x%x goal_val=0x%x overrides=%u\n", (int)m, ogm, ogv, g_sdr.drive.homeostatic_overrides); return;
        }
        if (!strcmp(sub, "stats")) {
            printf("[sdr] drive steps=%u overrides=%u comp=%u cur=%u\n", g_sdr.drive.step_count, g_sdr.drive.homeostatic_overrides, g_sdr.drive.competence_steps, g_sdr.drive.curiosity_steps); return;
        }
        return;
    }
    if (!strcmp(op, "social")) {
        const char *rest = arg;
        while (*rest && *rest != ' ' && *rest != '\t') rest++;
        while (*rest == ' ' || *rest == '\t') rest++;
        char sub[16] = {0};
        if (sscanf(rest, "%15s", sub) < 1) { puts("[sdr] social 用法：init <nbits> <nact> | self <b> <act> <a> | other <b> <act> <a> | joint <my> <ot> <b> <a> | jplan <gm> <gv> | stats"); return; }
        if (!strcmp(sub, "init")) {
            int nb=12, na=8; sscanf(rest, "%*s %d %d", &nb, &na);
            social_init(&g_sdr.social, nb, na); g_sdr.social_ready = 1;
            printf("[sdr] social init nbits=%d nact=%d\n", nb, na); return;
        }
        if (!g_sdr.social_ready) { puts("[sdr] social not_init"); return; }
        if (!strcmp(sub, "self") || !strcmp(sub, "other")) {
            unsigned b=0, a=0, act=0;
            if (sscanf(rest, "%*s %x %u %x", &b, &act, &a) < 3) { puts("[sdr] social parse error"); return; }
            if (strcmp(sub, "self") == 0) social_observe_self(&g_sdr.social, b, (int)act, a);
            else social_observe_other_step(&g_sdr.social, b, (int)act, a);
            uint32_t ps=0, po=0;
            int os = plm_predict(&g_sdr.social.self_model, b, (int)act, &ps, NULL);
            int oo = plm_predict(&g_sdr.social.other_model, b, (int)act, &po, NULL);
            printf("[sdr] social obs self_ok=%d self_pred=0x%x other_ok=%d other_pred=0x%x self_obs=%u other_obs=%u\n",
                   os, ps, oo, po, g_sdr.social.self_model.tot_obs[act], g_sdr.social.other_model.tot_obs[act]); return;
        }
        if (!strcmp(sub, "stats")) {
            printf("[sdr] social stats self_obs=%u other_obs=%u n_joint=%d\n", g_sdr.social.self_model.online_obs, g_sdr.social.other_model.online_obs, g_sdr.social.n_joint); return;
        }
        if (!strcmp(sub, "joint")) {
            unsigned my=0, ot=0, b=0, a=0;
            sscanf(rest, "%*s %u %u %x %x", &my, &ot, &b, &a);
            social_observe_joint(&g_sdr.social, (int)my, (int)ot, b, a);
            printf("[sdr] social joint n_joint=%d\n", g_sdr.social.n_joint); return;
        }
        if (!strcmp(sub, "jplan")) {
            unsigned gm=0, gv=0; sscanf(rest, "%*s %x %x", &gm, &gv);
            SOJointPlan jp = social_plan_joint(&g_sdr.social, 0, gm, gv, 4);
            printf("[sdr] social jplan found=%d n=%d\n", jp.found, jp.n); return;
        }
        return;
    }
    if (!strcmp(op, "ref")) {
        const char *rest = arg;
        while (*rest && *rest != ' ' && *rest != '\t') rest++;
        while (*rest == ' ' || *rest == '\t') rest++;
        char sub[16] = {0};
        if (sscanf(rest, "%15s", sub) < 1) { puts("[sdr] ref 用法：init | stats | scramble"); return; }
        if (!strcmp(sub, "init")) { sr_init_pair(&g_sdr.refpair, 12345u); g_sdr.ref_ready = 1; puts("[sdr] ref init ok"); return; }
        if (!g_sdr.ref_ready) { puts("[sdr] ref not_init"); return; }
        if (!strcmp(sub, "scramble")) { sr_scramble_vocab(&g_sdr.refpair, 999u); puts("[sdr] ref scramble ok"); return; }
        if (!strcmp(sub, "stats")) { printf("[sdr] ref spk=%u/%u lsn=%u/%u\n", g_sdr.refpair.spk.successes, g_sdr.refpair.spk.attempts, g_sdr.refpair.lsn.successes, g_sdr.refpair.lsn.attempts); return; }
        return;
    }


    if (!strcmp(op, "auto")) {
        const char *rest = arg;
        while (*rest && *rest != ' ' && *rest != '\t') rest++;
        while (*rest == ' ' || *rest == '\t') rest++;
        char sub[16] = {0};
        if (sscanf(rest, "%15s", sub) < 1) { puts("[sdr] auto 用法：init <seed> | run <steps> | ablate <homeo> <cur> <imit> <lang> | stats"); return; }
        if (!strcmp(sub, "init")) {
            unsigned sd = 17; sscanf(rest, "%*s %u", &sd);
            if (g_sdr.autoag) { au_free(g_sdr.autoag); free(g_sdr.autoag); }
            g_sdr.autoag = (AUAgent *)calloc(1, sizeof(AUAgent));
            au_init(g_sdr.autoag, sd); g_sdr.auto_ready = 1;
            puts("[sdr] auto init ok"); return;
        }
        if (!g_sdr.auto_ready || !g_sdr.autoag) { puts("[sdr] auto not_init"); return; }
        if (!strcmp(sub, "ablate")) {
            int h=0,c=0,im=0,la=0; sscanf(rest, "%*s %d %d %d %d", &h, &c, &im, &la);
            g_sdr.autoag->ablate_no_homeo = h; g_sdr.autoag->ablate_no_curiosity = c;
            g_sdr.autoag->ablate_no_imitation = im; g_sdr.autoag->ablate_no_language = la;
            printf("[sdr] auto ablate homeo=%d cur=%d imit=%d lang=%d\n", h, c, im, la); return;
        }
        if (!strcmp(sub, "run")) {
            int steps = 500; sscanf(rest, "%*s %d", &steps);
            for (int i = 0; i < steps && !g_sdr.autoag->w.shutdown; ++i) au_tick(g_sdr.autoag);
            AUAgent *a = g_sdr.autoag;
            printf("[sdr] auto run done shutdown=%u energy=%u steps=%u rooms=%x doors=%u chest=%d(step=%u) coop=%d(step=%u) sym=%u/%u\n",
                   a->shutdowns, a->w.energy, a->step_count, a->rooms_visited_mask, a->doors_opened_count,
                   a->w.chest_open, a->chest_open_step, a->coop_success > 0, a->coop_open_step, a->sym_requests, a->sym_correct);
            return;
        }
        if (!strcmp(sub, "stats")) {
            AUAgent *a = g_sdr.autoag;
            printf("[sdr] auto stats steps=%u charge_overrides=%u self_obs=%u sym=%u ok=%u wrong=%u\n",
                   a->step_count, a->homeo_overrides, a->self_model_obs, a->sym_requests, a->sym_correct, a->sym_wrong);
            return;
        }
        return;
    }


    if (!strcmp(op, "drift")) {
        const char *rest = arg;
        while (*rest && *rest != ' ' && *rest != '\t') rest++;
        while (*rest == ' ' || *rest == '\t') rest++;
        char sub[16] = {0};
        if (sscanf(rest, "%15s", sub) < 1) { puts("[sdr] drift 用法：run [seed] | ablate [seed]"); return; }
        int ab = (!strcmp(sub, "ablate")) ? 1 : 0;
        unsigned sd = 17; sscanf(rest, "%*s %u", &sd);
        AUAgent *a = (AUAgent *)calloc(1, sizeof(AUAgent));
        au_init(a, sd); a->ablate_no_drift_adapt = ab;
        uint32_t charge_ok = 0, doors_re = 0;
        int doors_before = 0, coop2 = 0;
        for (int s = 0; s < 6000; ++s) {
            if (s == 900) a->w.charger_room = (sd & 1u) ? 202u : 203u;
            if (s == 2400) {
                doors_before = (int)a->total_door_open_events;
                AUWorld *w = &a->w;
                for (int k = 1; k <= 6; ++k) { int c = w->item_col[k] - 301; w->item_col[k] = 301 + ((c + 3) % 6); w->item_room[k] = (k % 2 == 0) ? 202 : 201; }
                w->door_room[101] = 202; w->door_room[103] = 201; w->door_room[102] = 202; w->door_room[100] = 201;
                for (int d = 100; d < 104; ++d) { w->door_open[d] = 0; int c = w->door_col[d] - 301; w->door_col[d] = 301 + ((c + 3) % 6); }
                a->rule_drifted = 1;
            }
            if (s == 4000) {
                au_drift_vocab(a, sd ^ 0x5a5au);
                AUWorld *w = &a->w; AUPeer *p = &a->peer;
                w->coop_open = 0;
                if (w->held_key >= 1 && w->held_key <= 8) { w->item_room[w->held_key] = (int)w->plr_room; w->held_key = 0; }
                p->held_key = 0; p->fetch_active = 0; p->release_timer = 0;
                for (int k = 1; k <= 8; ++k) { if (w->item_col[k] == AU_KEY_MAIN_COLOR) w->item_room[k] = 201; if (w->item_col[k] == AU_KEY_PEER_COLOR) w->item_room[k] = 202; }
                p->room = 203; a->sym_waiting = 0; a->sym_timer = 0;
            }
            uint32_t pe = a->w.energy;
            au_tick(a);
            if (s >= 900 && s < 2400 && pe < 7u && a->w.energy == 7u) charge_ok++;
            if (s >= 2400 && (int)a->total_door_open_events > doors_before) { doors_before = (int)a->total_door_open_events; doors_re++; }
            if (s >= 4000 && a->w.coop_open) coop2 = 1;
            if (a->w.shutdown) break;
        }
        printf("[sdr] drift %s done alive=%d steps=%u charge_recover=%u doors_reopen=%u coop_rebind=%d\n",
               ab ? "ablate" : "run", !a->w.shutdown, a->step_count, charge_ok, doors_re, coop2);
        au_free(a); free(a);
        return;
    }


    if (!strcmp(op, "config")) {
        SdrConfig *c = sdr_config();
        printf("[sdr] config exp_depth=%d exp_states=%d exp_hypotheses=%d exp_actions=%d exp_log=%d exp_samples=%d exp_pool=%d exp_candidates=%d\n",
               c->exp_depth, c->exp_states, c->exp_hypotheses, c->exp_actions, c->exp_log,
               c->exp_samples, c->exp_pool, c->exp_candidates);
        printf("[sdr] config ongoing_versions=%d ongoing_belief=%d ongoing_recent=%d ongoing_log=%d ongoing_threshold=%d transfer_skills=%d transfer_preds=%d\n",
               c->ongoing_versions, c->ongoing_belief, c->ongoing_recent, c->ongoing_log,
               c->ongoing_threshold, c->transfer_skills, c->transfer_preds);
        return;
    }

    if (!strcmp(op, "sym")) {
        const char *rest = arg;
        while (*rest && *rest != ' ' && *rest != '\t') rest++;
        while (*rest == ' ' || *rest == '\t') rest++;
        char sub[16] = {0};
        if (sscanf(rest, "%15s", sub) < 1 || (strcmp(sub, "demo") != 0 && strcmp(sub, "exp") != 0 &&
                                              strcmp(sub, "xfer") != 0 && strcmp(sub, "ongoing") != 0 &&
                                              strcmp(sub, "concept") != 0 && strcmp(sub, "meta") != 0 &&
                                              strcmp(sub, "knowledge") != 0)) {
            puts("[sdr] sym 用法：demo（未见对象归纳与规划）| exp（自主辨别实验）| xfer（关系结构迁移）| ongoing（部分可观测与变化环境）| concept（自主概念形成）| meta（自主改进学习方法）| knowledge（知识体系）");
            return;
        }
        if (!strcmp(sub, "exp")) {
            int ok = sy_demo_experiment_cli();
            printf("[sdr] sym exp done ok=%d\n", ok);
            return;
        }
        if (!strcmp(sub, "xfer")) {
            int ok = sy_demo_transfer_cli();
            printf("[sdr] sym xfer done ok=%d\n", ok);
            return;
        }
        if (!strcmp(sub, "ongoing")) {
            int ok = sy_demo_ongoing_cli();
            printf("[sdr] sym ongoing done ok=%d\n", ok);
            return;
        }
        if (!strcmp(sub, "concept")) {
            int ok = sy_demo_concept_cli();
            printf("[sdr] sym concept done ok=%d\n", ok);
            return;
        }
        if (!strcmp(sub, "meta")) {
            int ok = sy_demo_metalearn_cli();
            printf("[sdr] sym meta done ok=%d\n", ok);
            return;
        }
        if (!strcmp(sub, "knowledge")) {
            int ok = sy_demo_knowledge_cli();
            printf("[sdr] sym knowledge done ok=%d\n", ok);
            return;
        }
        int ok = sy_demo_blocks_cli();
        printf("[sdr] sym demo done ok=%d\n", ok);
        return;
    }

    if (!strcmp(op, "lang")) {
        const char *rest = arg;
        while (*rest && *rest != ' ' && *rest != '\t') rest++;
        while (*rest == ' ' || *rest == '\t') rest++;
        sl_cmd(&g_sdr.lang, rest);
        return;
    }
    if (!strcmp(op, "logic")) {
        const char *rest = arg;
        while (*rest && *rest != ' ' && *rest != '\t') rest++;
        while (*rest == ' ' || *rest == '\t') rest++;
        lr_cmd(rest, &g_sdr.logic, &g_sdr.facts);
        return;
    }
    if (!strcmp(op, "backend")) {
        if (n < 2) { printf("[sdr] backend 用法：backend am|am2\n"); return; }
        if (!strcmp(a, "am2")) {
            if (!g_sdr.mem2.e && !am2_init(&g_sdr.mem2, 4096)) {
                puts("[sdr] backend=am2 error=init"); return;
            }
            g_sdr.use_am2 = 1;
            printf("[sdr] backend=am2 entries=%d\n", g_sdr.mem2.n);
        } else {
            g_sdr.use_am2 = 0;
            puts("[sdr] backend=am");
        }
        return;
    }
    if (!strcmp(op, "stats")) {
        printf("[sdr] dim=%d active=%d updates=%llu concepts=%d\n",
               SDR_DIM, SDR_ACTIVE, (unsigned long long)g_sdr.mem.updates, cn_live(&g_sdr.cs));
        return;
    }
    printf("[sdr] 未知子命令：%s\n", op);
}

#endif
