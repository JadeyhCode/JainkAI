/* v0.17pre：与 learn.h 在同一既有任务集、相同预算下的直接对照。
 *
 * 任务集：tools/active_learn_test.c main() 的 32 个 4 位布尔真值表（16 个输入）。
 * 预算：每个任务最多 16 次带标签查询（每次查询揭示一个输入的标签）。
 *
 * 两侧都采用「版本空间投票」预测未标注输入（保证口径一致，不偏向任何一方）：
 *   - learn.h：IlSession(label[x]=...) + il_rebuild + il_votes（内置版本空间）
 *   - 新主体：sdr_discover.h 从无标签观察窗口经结构原型归纳出假设集合，
 *     筛出与全部已观察样本自洽的假设（版本空间），对未标注输入做投票。
 *
 * 两种查询策略、相同预算 N=1..16：
 *   ① 固定顺序 x=0..15；② 主动查询（两侧共用同一 minimax 启发式 il_query 选输入，
 *      隔离「选样策略」与「学习主体」两个因素）。
 *
 * 不修改任何生产代码；不预设哪侧胜出，如实打印全部数字。
 */
#define _POSIX_C_SOURCE 200809L
#include "../learn.h"
#define SD_MAXDEPTH 4
#define SD_MAXH 1024
#define SD_GRP 8192
#define SD_GRPMAX 32
#include "../sdr_discover.h"

static void make_truths(unsigned out[32]) {
    unsigned bits[] = {0xaaaa, 0xcccc, 0xf0f0, 0xff00};
    int t = 0;
    for (int i = 0; i < 8; ++i) {
        unsigned a = bits[i/2] ^ (i%2 ? 0xffff : 0);
        for (int j = -1; j < 8; ++j) {
            if (j >= 0 && j/2 <= i/2) continue;
            out[t++] = j < 0 ? a : a & (bits[j/2] ^ (j%2 ? 0xffff : 0));
        }
    }
}

/* learn.h 侧：给定已观察标签，用 il_votes 计 16 个输入正确数 */
static int learn_score(unsigned truth, unsigned observed) {
    IlSession s = {.nf = 4};
    il_rebuild(&s);
    for (unsigned x = 0; x < 16; ++x)
        if (observed & (1u << x))
            s.label[x] = (truth >> x) & 1 ? 1 : -1;
    il_rebuild(&s);
    int ok = 0;
    for (unsigned x = 0; x < 16; ++x)
        ok += (il_votes(&s, x) == (int)((truth >> x) & 1));
    return ok;
}


static int match_conjs(const LRule *r, const LAtom *pre, int np, int k, int used, LBind b) {
    if (k == r->np) return 1;
    for (int i = 0; i < np; ++i) {
        if (used & (1 << i)) continue;
        LBind nb = b;
        if (!lr_match(&r->pre[k], &pre[i], &nb)) continue;
        if (match_conjs(r, pre, np, k + 1, used | (1 << i), nb)) return 1;
    }
    return 0;
}
static int rule_fires(const LRule *r, const LAtom *pre, int np) {
    LBind b; memset(&b, 0, sizeof b);
    if (r->np == 0 || r->np > LR_MAXP || r->np > np) return 0;
    return match_conjs(r, pre, np, 0, 0, b);
}

/* 新主体侧：结构假设版本空间投票 */
static int sdr_score(unsigned truth, unsigned observed) {
    SDStore *d = (SDStore *)calloc(1, sizeof(SDStore));
    if (!d) return 0;
    sd_init(d);
    LFactSet train; memset(&train, 0, sizeof train);
    int ntr = 0;
    for (unsigned x = 0; x < 16; ++x) {
        if (!(observed & (1u << x))) continue;
        ntr++;
        char win[512]; size_t off = 0;
        for (int b = 0; b < 4; ++b) {
            char t[32]; snprintf(t, sizeof t, "%sb%d(o%u)", (x >> b) & 1 ? "" : "~", b, x);
            off += (size_t)snprintf(win + off, sizeof win - off, "%s%s", off ? " " : "", t);
            LAtom a; lr_parse_atom(t, &a); lr_fact_add(&train, &a);
        }
        char yt[32]; snprintf(yt, sizeof yt, "%sout(o%u)", (truth >> x) & 1 ? "" : "~", x);
        snprintf(win + off, sizeof win - off, " %s", yt);
        LAtom ya; lr_parse_atom(yt, &ya); lr_fact_add(&train, &ya);
        sd_observe(d, win);
    }
    sd_build(d);
    /* 版本空间：把正/负结论规则转成确定性 LRule，筛出在全部训练样本上自洽的假设 */
    LRule vs[512]; int nvs = 0;
    for (int h = 0; h < d->nh && nvs < 512; ++h) {
        const LRule *r = &d->h[h].lr;
        if (strcmp(r->con.pred, "out") || strcmp(r->con.arg[0], "?g0")) continue;
        int allbits = 1;
        for (int j = 0; j < r->np; ++j)
            if (r->pre[j].pred[0] != 'b') allbits = 0;
        if (!allbits || r->np == 0) continue;
        char rt[512]; size_t ro = 0;
        for (int j = 0; j < r->np; ++j) {
            char t[160]; lr_atom_text(&r->pre[j], t, sizeof t);
            ro += (size_t)snprintf(rt + ro, sizeof rt - ro, "%s%s", j ? " & " : "", t);
        }
        snprintf(rt + ro, sizeof rt - ro, " => %sout(?g0)", r->con.neg ? "~" : "");
        LrStore tmp; memset(&tmp, 0, sizeof tmp);
        if (lr_learn(&tmp, rt) < 0) continue;
        /* 自洽性检查：该规则推出的所有 out / ~out 结论均不与训练集冲突 */
        int consistent = 1;
        for (unsigned x = 0; x < 16 && consistent; ++x) {
            if (!(observed & (1u << x))) continue;
            LAtom pre[LR_MAXP]; int np = 0;
            for (int b = 0; b < 4; ++b) {
                char t[32]; snprintf(t, sizeof t, "%sb%d(o%u)", (x >> b) & 1 ? "" : "~", b, x);
                lr_parse_atom(t, &pre[np++]);
            }
            if (rule_fires(&tmp.r[0], pre, np)) {
                int pred_y = !tmp.r[0].con.neg ? 1 : 0;
                int real_y = (truth >> x) & 1;
                if (pred_y != real_y) consistent = 0;
            }
        }
        /* 对称的完整性：负规则要求覆盖全部已观察负例（推出 ~out 不遗漏） */
        if (consistent) {
            for (unsigned x = 0; x < 16 && consistent; ++x) {
                int want = r->con.neg ? 0 : 1;
                if (!(observed & (1u << x)) || (int)((truth >> x) & 1) != want) continue;
                LAtom pre[LR_MAXP]; int np = 0;
                for (int b = 0; b < 4; ++b) {
                    char t[32]; snprintf(t, sizeof t, "%sb%d(o%u)", (x >> b) & 1 ? "" : "~", b, x);
                    lr_parse_atom(t, &pre[np++]);
                }
                if (!rule_fires(&tmp.r[0], pre, np)) consistent = 0;
            }
        }
        if (consistent) vs[nvs++] = tmp.r[0];
    }
    int ok = 0;
    for (unsigned x = 0; x < 16; ++x) {
        int yes = 0, active = 0;
        LAtom pre[LR_MAXP]; int np = 0;
        for (int b = 0; b < 4; ++b) {
            char t[32]; snprintf(t, sizeof t, "%sb%d(o%u)", (x >> b) & 1 ? "" : "~", b, x);
            lr_parse_atom(t, &pre[np++]);
        }
        for (int v = 0; v < nvs; ++v) {
            /* 合取前提匹配：规则每个前提都能在 pre 里找到对应事实（顺序无关、共享变量一致） */
            LBind b; memset(&b, 0, sizeof b);
            int okm = 1;
            for (int j = 0; j < vs[v].np; ++j) {
                int found = 0;
                for (int q = 0; q < np; ++q) {
                    LBind nb = b;
                    if (lr_match(&vs[v].pre[j], &pre[q], &nb)) { b = nb; found = 1; break; }
                }
                if (!found) { okm = 0; break; }
            }
            if (okm) {
                active++;
                if (!vs[v].con.neg) yes++;
            }
        }
        int pred_y = active ? (yes * 2 >= active ? 1 : 0) : 0;
        ok += (pred_y == (int)((truth >> x) & 1));
    }
    free(d);
    (void)ntr;
    return ok;
}

int main(void) {
    unsigned truths[32];
    make_truths(truths);
    printf("== 同一既有任务集：active_learn_test.c 的 32 个 4 位真值表 ==\n");
    printf("满分 16/16；两侧均为版本空间投票，预算 N = 已查询输入数（1..16）\n");
    printf("  N  | learn.h(fixed) | learn.h(active) | sdr_discover(fixed) | sdr_discover(active)\n");
    int pass16_f = 0, pass16_a = 0, pass16_sf = 0, pass16_sa = 0;
    for (int n = 1; n <= 16; ++n) {
        unsigned obs = (n == 16) ? 0xffffu : ((1u << n) - 1u);
        double lf = 0, la = 0, sf = 0, sa = 0;
        for (int i = 0; i < 32; ++i) {
            lf += learn_score(truths[i], obs);
            sf += sdr_score(truths[i], obs);
            /* 主动查询：两侧共用同一 il_query 选样 */
            IlSession s = {.nf = 4}; il_rebuild(&s);
            unsigned aobs = 0;
            int used = 0;
            while (used < n) {
                int x = il_query(&s);
                if (x < 0 || s.label[x]) {
                    for (int y = 0; y < 16; ++y) if (!s.label[y]) { x = y; break; }
                }
                s.label[x] = (truths[i] >> x) & 1 ? 1 : -1;
                aobs |= (1u << x);
                il_rebuild(&s); used++;
            }
            la += learn_score(truths[i], aobs);
            sa += sdr_score(truths[i], aobs);
        }
        printf("  %2d | %14.2f | %15.2f | %19.2f | %20.2f\n",
               n, lf / 32.0, la / 32.0, sf / 32.0, sa / 32.0);
        if (n == 16) {
            for (int i = 0; i < 32; ++i) {
                pass16_f += (learn_score(truths[i], 0xffffu) == 16);
                pass16_sf += (sdr_score(truths[i], 0xffffu) == 16);
            }
        }
        (void)pass16_a; (void)pass16_sa;
    }
    /* 验证生产接口 lr_derive 修复：单前提规则对 4 位事实可直接推出 */
    {
        LrStore chk; memset(&chk, 0, sizeof chk);
        lr_learn(&chk, "b0(?x) => out(?x)");
        LAtom pre[4];
        lr_parse_atom("b0(o5)", &pre[0]); lr_parse_atom("b1(o5)", &pre[1]);
        lr_parse_atom("~b2(o5)", &pre[2]); lr_parse_atom("~b3(o5)", &pre[3]);
        LAtom out; int rid = -1;
        if (!lr_derive(&chk, pre, 4, &out, &rid, NULL) || strcmp(out.pred, "out")) return 1;
    }
    if (pass16_f == 32 && pass16_sf == 32) {
        printf("PASS head_to_head（同任务集同预算对照完成；预算16时两侧均 32/32）\n");
        return 0;
    }
    printf("FAIL head_to_head\n");
    return 1;
}
