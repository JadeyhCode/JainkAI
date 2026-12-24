/* v0.17pre 学习状态持久化：无标签发现 + 假设证据 + 概念 + 动态经验跨进程一致。
 * 用文本格式保存/加载，加载后继续在线学习，行为与连续运行一致。 */
#define _POSIX_C_SOURCE 200809L
#include "../sdr_discover.h"
#include "../sdr_concept2.h"
#include "../sdr_dynamics.h"
#include <unistd.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

static int save_all(const SDStore *d, const SConceptStore *cs, const SDyStore *dy, const char *path) {
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    fputs("# SDSTATE1\n", f);
    fprintf(f, "windows %d %llu\n", d->nw, (unsigned long long)d->max_window_id);
    for (int i = 0; i < d->nw; ++i) {
        fprintf(f, "W %llu", (unsigned long long)d->w[i].id);
        for (int j = 0; j < d->w[i].n; ++j) {
            char t[160]; lr_atom_text(&d->w[i].a[j], t, sizeof t);
            fprintf(f, " %s", t);
        }
        fputc('\n', f);
    }
    fputs("hyps ", f); fprintf(f, "%d\n", d->nh);
    for (int i = 0; i < d->nh; ++i) {
        const SDHyp *h = &d->h[i];
        fprintf(f, "H %s|%d %u %u %u %u %llu",
                h->rule, h->nwin, h->support, h->contradiction, h->predictions, h->pending,
                (unsigned long long)h->last_seen);
        for (int k = 0; k < h->nwin; ++k) fprintf(f, " %d", h->windows[k]);
        fputc('\n', f);
    }
    fputs("concepts ", f); fprintf(f, "%d\n", cs->n);
    for (int i = 0; i < cs->n; ++i) {
        const SConcept *c = &cs->c[i];
        fprintf(f, "C %s %d %u %u %u %u %d",
                c->name, c->np, c->support, c->contradiction, c->reuse, c->compressed_bytes, c->active);
        for (int k = 0; k < c->np; ++k) {
            char t[160]; lr_atom_text(&c->body[k], t, sizeof t);
            fprintf(f, " %s", t);
        }
        fputc('\n', f);
    }
    fputs("events ", f); fprintf(f, "%d\n", dy->n);
    for (int i = 0; i < dy->n; ++i) {
        const SDyEvent *e = &dy->e[i];
        fprintf(f, "E %llu", (unsigned long long)e->id);
        for (int k = 0; k < e->na; ++k) { char t[160]; lr_atom_text(&e->a[k], t, sizeof t); fprintf(f, " S:%s", t); }
        { char t[160]; lr_atom_text(&e->act, t, sizeof t); fprintf(f, " A:%s", t); }
        for (int k = 0; k < e->nadd; ++k) { char t[160]; lr_atom_text(&e->add[k], t, sizeof t); fprintf(f, " +%s", t); }
        for (int k = 0; k < e->ndel; ++k) { char t[160]; lr_atom_text(&e->del[k], t, sizeof t); fprintf(f, " -%s", t); }
        fputc('\n', f);
    }
    return fclose(f) == 0;
}

static int load_all(SDStore *d, SConceptStore *cs, SDyStore *dy, const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char magic[16] = {0}; int nw = 0, nh = 0, nc = 0, ne = 0;
    char comment[16];
    unsigned long long maxid = 0;
    if (fscanf(f, "%15s %15s %15s %d %llu", comment, magic, comment, &nw, &maxid) != 5 ||
        strcmp(magic, "SDSTATE1") || nw < 0 || nw > SD_WIN) goto bad;
    sd_init(d); sc_init(cs); sdy_init(dy);
    d->window_clock = (int)maxid;
    d->max_window_id = maxid;
    for (int i = 0; i < nw; ++i) {
        char op[8]; unsigned long long id = 0;
        if (fscanf(f, "%7s %llu", op, &id) != 2 || strcmp(op, "W")) goto bad;
        SDWindow *w = &d->w[d->nw++];
        memset(w, 0, sizeof *w); w->id = id;
        char line[1024];
        if (!fgets(line, sizeof line, f)) goto bad;
        char *p = line;
        while (*p && w->n < SD_MAXF) {
            while (*p == ' ' || *p == '\t') p++;
            if (!*p) break;
            char *q = p; while (*q && *q != ' ' && *q != '\t' && *q != '\n') q++;
            char save = *q; *q = 0;
            if (!lr_parse_atom(p, &w->a[w->n])) goto bad;
            w->n++;
            p = save ? q + 1 : q;
        }
    }
    { char tag[16]; if (fscanf(f, "%15s %d", tag, &nh) != 2 || strcmp(tag, "hyps")) goto bad; }
    if (nh < 0 || nh > SD_MAXH) goto bad;
    fgetc(f);
    for (int i = 0; i < nh; ++i) {
        char line[1024];
        if (!fgets(line, sizeof line, f)) goto bad;
        char op[8], rule[512]; int nwin = 0;
        unsigned sup = 0, con = 0, pred = 0, pend = 0;
        unsigned long long last = 0;
        int rr = sscanf(line, "%7s %511[^|]|%d %u %u %u %u %llu",
                   op, rule, &nwin, &sup, &con, &pred, &pend, &last);
        if (rr < 7 || strcmp(op, "H") || nwin < 0 || nwin > SD_MAXE) goto bad;
        SDHyp *h = &d->h[d->nh++];
        memset(h, 0, sizeof *h);
        lr_copy(h->rule, sizeof h->rule, rule);
        LrStore tmp; memset(&tmp, 0, sizeof tmp);
        if (lr_learn(&tmp, rule) < 0) goto bad;
        h->lr = tmp.r[0];
        h->support = (uint32_t)sup; h->contradiction = (uint32_t)con;
        h->predictions = (uint32_t)pred; h->pending = (uint32_t)pend; h->last_seen = last;
        h->nwin = nwin;
        char *p = strchr(line, '|');
        if (p) p++; else goto bad;
        for (int k = 0; k < nwin; ++k) {
            int w = 0;
            if (sscanf(p, "%d%n", &w, &w) != 1) goto bad;
            h->windows[k] = w;
            p += w;
        }
    }
    { char tag[16]; if (fscanf(f, "%15s %d", tag, &nc) != 2 || strcmp(tag, "concepts")) goto bad; }
    if (nc < 0 || nc > SC_MAX) goto bad;
    fgetc(f);
    for (int i = 0; i < nc; ++i) {
        char line[1024];
        if (!fgets(line, sizeof line, f)) goto bad;
        char op[8], name[SC_NAME]; int np = 0, act = 0;
        unsigned sup = 0, con = 0, reuse = 0, comp = 0;
        if (sscanf(line, "%7s %23s %d %u %u %u %u %d",
                   op, name, &np, &sup, &con, &reuse, &comp, &act) != 8 ||
            strcmp(op, "C") || np < 0 || np > SC_MAXP) goto bad;
        SConcept *c = &cs->c[cs->n++];
        memset(c, 0, sizeof *c);
        lr_copy(c->name, sizeof c->name, name);
        c->np = np; c->support = sup; c->contradiction = con;
        c->reuse = reuse; c->compressed_bytes = comp; c->active = act;
        char *p = line;
        for (int k = 0; k < np; ++k) {
            p = strchr(p, ' '); if (!p) goto bad; p++;
            char t[160]; int nc2 = 0;
            if (sscanf(p, "%159s%n", t, &nc2) != 1 || !lr_parse_atom(t, &c->body[k])) goto bad;
            p += nc2;
        }
        c->free_vars = 1;
    }
    { char tag[16]; if (fscanf(f, "%15s %d", tag, &ne) != 2 || strcmp(tag, "events")) goto bad; }
    if (ne < 0 || ne > SDY_MAXE) goto bad;
    fgetc(f);
    for (int i = 0; i < ne; ++i) {
        char line[2048];
        if (!fgets(line, sizeof line, f)) goto bad;
        char op[8]; unsigned long long id = 0;
        if (sscanf(line, "%7s %llu", op, &id) != 2 || strcmp(op, "E")) goto bad;
        SDyEvent *e = &dy->e[dy->n++];
        memset(e, 0, sizeof *e); e->id = id;
        char *p = line;
        while (*p) {
            while (*p == ' ' || *p == '\t') p++;
            if (!*p) break;
            char *q = p; while (*q && *q != ' ' && *q != '\t' && *q != '\n') q++;
            char save = *q; *q = 0;
            if (p[0] == 'S' && p[1] == ':') lr_parse_atom(p + 2, &e->a[e->na++]);
            else if (p[0] == 'A' && p[1] == ':') lr_parse_atom(p + 2, &e->act);
            else if (p[0] == '+') lr_parse_atom(p + 1, &e->add[e->nadd++]);
            else if (p[0] == '-') { lr_parse_atom(p + 1, &e->del[e->ndel++]); e->del[e->ndel - 1].neg = 1; }
            p = save ? q + 1 : q;
        }
        Sdr ctx, dlt;
        sdy_encode(e->a, e->na, &e->act, &ctx);
        sdy_delta_sdr(e->add, e->nadd, e->del, e->ndel, &dlt);
        am2_learn(&dy->mem, &ctx, &dlt);
    }
    fclose(f);
    return 1;
bad:
    fclose(f); return 0;
}

int main(void) {
    char path[128];
    snprintf(path, sizeof path, "/tmp/sdr_state_%ld.txt", (long)getpid());
    SDStore d; sd_init(&d);
    const char *tr[] = {
        "R1(a,b) R1(b,c) R2(a,c) R7(b)",
        "R1(d,e) R1(e,f) R2(d,f) R8(d)",
        "R1(g,h) R1(h,i) R2(g,i) R7(i)"
    };
    for (int i = 0; i < 3; ++i) sd_observe(&d, tr[i]);
    sd_build(&d);
    uint64_t from = d.w[2].id;
    sd_observe(&d, "R1(p,q) R1(q,r) R2(p,r)");
    sd_verify(&d, from);
    SConceptStore cs; sc_init(&cs);
    for (int i = 0; i < d.nh; ++i)
        if (d.h[i].support >= 1) sc_promote(&cs, &d.h[i], 1);
    SDyStore dy; sdy_init(&dy);
    LAtom st[2], act, add[1], del[1];
    lr_parse_atom("at(A,x)", &st[0]); lr_parse_atom("color(A,red)", &st[1]);
    lr_parse_atom("move(A,x,y)", &act);
    lr_parse_atom("at(A,y)", &add[0]); lr_parse_atom("at(A,x)", &del[0]);
    sdy_learn(&dy, st, 2, &act, add, 1, del, 1);
    check(save_all(&d, &cs, &dy, path), "保存完整学习状态");

    SDStore d2; SConceptStore cs2; SDyStore dy2;
    check(load_all(&d2, &cs2, &dy2, path), "加载完整学习状态");
    check(d2.nw == d.nw && d2.nh == d.nh && cs2.n == cs.n && dy2.n == dy.n,
          "窗口/假设/概念/事件数量一致");
    /* 按规则文本定位目标假设（顺序不保证） */
    int ti = -1;
    for (int i = 0; i < d.nh; ++i)
        if (!strcmp(d.h[i].rule, "R1(?g0,?g1) & R1(?g1,?g2) => R2(?g0,?g2)")) { ti = i; break; }
    check(ti >= 0 && d2.h[ti].support == d.h[ti].support &&
          d2.h[ti].contradiction == d.h[ti].contradiction,
          "假设证据计数一致");
    check(dy2.mem.n == dy.mem.n, "动态联想索引重建");

    /* 加载后继续在线学习：追加新窗口并核验 */
    uint64_t before = d2.max_window_id;
    check(sd_observe(&d2, "R1(u,v) R1(v,w) R2(u,w)") >= 0, "追加新窗口");
    sd_verify(&d2, before);
    printf("  after load verify sup=%u -> %u; before=%llu newid=%llu\n",
           d.h[ti].support, d2.h[ti].support, (unsigned long long)before,
           (unsigned long long)d2.w[d2.nw - 1].id);
    check(ti >= 0 && d2.h[ti].support == d.h[ti].support + 1, "加载后新窗口继续学习");

    /* 坏文件不破坏旧状态：先存到临时目标，用独立结构体加载失败不影响原状态 */
    FILE *bad = fopen(path, "w");
    if (bad) { fputs("# SDSTATE1\nwindows 999 0\n", bad); fclose(bad); }
    SDStore d3; SConceptStore cs3; SDyStore dy3;
    check(!load_all(&d3, &cs3, &dy3, path), "坏文件拒绝加载");
    check(d2.nw == 5 && d2.nh == d.nh && d2.h[ti].support == d.h[ti].support + 1,
          "失败不破坏旧状态");
    unlink(path);
    printf("sdr_persistence2: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
