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

typedef struct {
    Am mem;
    Am2 mem2;
    int use_am2;
    ConceptStore cs;
    LrStore logic;
    LFactSet facts;
    SLang lang;
    LEntail entail;
    int ready;
} SdrCtx;

static SdrCtx g_sdr;

static inline void sdr_ctx_ready(void) {
    if (g_sdr.ready) return;
    if (am_init(&g_sdr.mem, SDR_DIM)) {
        cn_init(&g_sdr.cs);
        sl_init(&g_sdr.lang);
        le_init(&g_sdr.entail);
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
    if (!arg) { printf("[sdr] 用法：encode <词> | bind <a> <b> | learn <a> <b> | teach <上下文> <下一项> | predict <上下文> | recall <a> | concepts | concept <i> | backend am|am2 | save|load <文件> | seq <词...> | logic <rule|fact|derive|findall|induce|check|list|stats|save|load> | lang <teach|list|say> | entail <learn|derive|list|stats> | decay | stats\n"); return; }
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
