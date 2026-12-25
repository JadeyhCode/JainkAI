/* v0.17pre 第二轮对照：新主体用自己的规则版本空间选样，不再借用 il_query。
 *
 * 任务集与预算与第一轮完全一致：active_learn_test.c 的 32 个 4 位布尔真值表，
 * 预算 N = 1..16 次带标签查询。
 *
 * learn.h：IlSession + il_query（它自己的 minimax 选样）+ il_rebuild + il_votes。
 * 新主体：自己的规则版本空间 VS（由 sd_build 从无标签窗口归纳，
 *         筛出与已观察样本自洽且不遗漏已观察正/负例的规则）。
 *         - 选样：对每个未查询输入 x，统计 VS 中覆盖 x 的规则预测为正的票数，
 *           选正负票最均衡（分歧最大）的 x；若 VS 为空则按确定性顺序选。
 *         - 预测：VS 中覆盖 x 的规则多数表决（纯确定性合一 rule_fires）。
 *
 * 不借用 learn.h 的 il_query 选样；两侧预算严格相同。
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

/* 新主体的版本空间状态（跨查询维护，无需每步重新反合一全部窗口） */
typedef struct {
    LRule vs[512];
    int nvs;
} VSState;

static void bit_facts(unsigned x, LAtom *pre, int *np) {
    *np = 0;
    for (int b = 0; b < 4; ++b) {
        char t[32]; snprintf(t, sizeof t, "%sb%d(o%u)", (x >> b) & 1 ? "" : "~", b, x);
        lr_parse_atom(t, &pre[(*np)++]);
    }
}

/* 用新观察到的标签更新版本空间：
 *  1. 若是首批样本（VS 为空），由 sd_build 生成初始假设集；
 *  2. 否则直接在现有 VS 上剪枝（删除与观测矛盾的规则），
 *     若现有 VS 为空（假设空间被反例击穿），再从累计观察窗口重新 sd_build 扩展。
 */
static void vs_update(VSState *st, unsigned truth, unsigned observed) {
    for (int v = 0; v < st->nvs; ) {
        int ok = 1;
        for (unsigned x = 0; x < 16 && ok; ++x) {
            if (!(observed & (1u << x))) continue;
            LAtom pre[LR_MAXP]; int np; bit_facts(x, pre, &np);
            int fires = rule_fires(&st->vs[v], pre, np);
            int pos_rule = st->vs[v].con.neg ? 0 : 1;
            if (fires && pos_rule != (int)((truth >> x) & 1)) ok = 0;
        }
        if (!ok) st->vs[v] = st->vs[st->nvs - 1], st->nvs--;
        else v++;
    }
    /* 覆盖检查：若现有 VS 无法解释所有正例（或负例），从观察窗口重新归纳补全 */
    int need_expand = st->nvs == 0;
    if (!need_expand) {
        int cover_pos = 0, cover_neg = 0, have_pos = 0, have_neg = 0;
        for (unsigned x = 0; x < 16; ++x) {
            if (!(observed & (1u << x))) continue;
            LAtom pre[LR_MAXP]; int np; bit_facts(x, pre, &np);
            int fires = 0;
            for (int v = 0; v < st->nvs; ++v) if (rule_fires(&st->vs[v], pre, np)) { fires = 1; break; }
            if ((truth >> x) & 1) { have_pos++; cover_pos += fires; }
            else { have_neg++; cover_neg += fires; }
        }
        if ((have_pos && !cover_pos) || (have_neg && !cover_neg)) need_expand = 1;
    }
    if (need_expand) {
        SDStore *d = (SDStore *)calloc(1, sizeof(SDStore));
        if (!d) return;
        sd_init(d);
        for (unsigned x = 0; x < 16; ++x) {
            if (!(observed & (1u << x))) continue;
            char win[512]; size_t off = 0;
            for (int b = 0; b < 4; ++b) {
                char t[32]; snprintf(t, sizeof t, "%sb%d(o%u)", (x >> b) & 1 ? "" : "~", b, x);
                off += (size_t)snprintf(win + off, sizeof win - off, "%s%s", off ? " " : "", t);
            }
            snprintf(win + off, sizeof win - off, " %sout(o%u)", (truth >> x) & 1 ? "" : "~", x);
            sd_observe(d, win);
        }
        sd_build(d);
        for (int h = 0; h < d->nh && st->nvs < 512; ++h) {
            const LRule *r = &d->h[h].lr;
            if (strcmp(r->con.pred, "out") || strcmp(r->con.arg[0], "?g0")) continue;
            int allbits = 1;
            for (int j = 0; j < r->np; ++j) if (r->pre[j].pred[0] != 'b') allbits = 0;
            if (!allbits || r->np == 0) continue;
            char rt[512]; size_t ro = 0;
            for (int j = 0; j < r->np; ++j) {
                char t[160]; lr_atom_text(&r->pre[j], t, sizeof t);
                ro += (size_t)snprintf(rt + ro, sizeof rt - ro, "%s%s", j ? " & " : "", t);
            }
            snprintf(rt + ro, sizeof rt - ro, " => %sout(?g0)", r->con.neg ? "~" : "");
            LrStore tmp; memset(&tmp, 0, sizeof tmp);
            if (lr_learn(&tmp, rt) < 0) continue;
            int ok = 1;
            for (unsigned x = 0; x < 16 && ok; ++x) {
                if (!(observed & (1u << x))) continue;
                LAtom pre[LR_MAXP]; int np; bit_facts(x, pre, &np);
                if (rule_fires(&tmp.r[0], pre, np)) {
                    int py = tmp.r[0].con.neg ? 0 : 1;
                    if (py != (int)((truth >> x) & 1)) ok = 0;
                }
            }
            if (ok) st->vs[st->nvs++] = tmp.r[0];
        }
        free(d);
    }
}

/* 新主体自己的分歧度选样：在 VS 覆盖的未查询输入中，选预测最分歧（正票占比最接近 1/2）者 */
static int sdr_query(const VSState *st, unsigned observed) {
    int best = -1, best_diff = -1;
    for (unsigned x = 0; x < 16; ++x) {
        if (observed & (1u << x)) continue;
        LAtom pre[LR_MAXP]; int np; bit_facts(x, pre, &np);
        int yes = 0, no = 0;
        for (int v = 0; v < st->nvs; ++v) {
            if (!rule_fires(&st->vs[v], pre, np)) continue;
            if (st->vs[v].con.neg) no++; else yes++;
        }
        int diff = yes < no ? yes : no;
        /* 优先有候选规则覆盖且分歧大的点；全未覆盖时按序 */
        if (diff > best_diff) { best_diff = diff; best = (int)x; }
    }
    return best < 0 ? 0 : best;
}

static int sdr_predict(const VSState *st, unsigned x) {
    LAtom pre[LR_MAXP]; int np; bit_facts(x, pre, &np);
    int yes = 0, active = 0;
    for (int v = 0; v < st->nvs; ++v) {
        if (!rule_fires(&st->vs[v], pre, np)) continue;
        active++;
        if (!st->vs[v].con.neg) yes++;
    }
    return active ? (yes * 2 >= active ? 1 : 0) : 0;
}

int main(void) {
    unsigned truths[32];
    make_truths(truths);
    printf("== 第二轮直接对照：新主体使用自己的版本空间选样（不借 il_query） ==\n");
    printf("  N  | learn.h(active) | sdr(active, own-query) | sdr active 全对任务数\n");
    for (int n = 1; n <= 16; ++n) {
        double la = 0, sa = 0;
        int full = 0;
        for (int i = 0; i < 32; ++i) {
            /* learn.h active */
            IlSession s = {.nf = 4}; il_rebuild(&s);
            int used = 0;
            while (used < n) {
                int x = il_query(&s);
                if (x < 0 || s.label[x]) {
                    for (int y = 0; y < 16; ++y) if (!s.label[y]) { x = y; break; }
                }
                s.label[x] = (truths[i] >> x) & 1 ? 1 : -1;
                il_rebuild(&s); used++;
            }
            int ok = 0;
            for (unsigned x = 0; x < 16; ++x)
                ok += (il_votes(&s, x) == (int)((truths[i] >> x) & 1));
            la += ok;

            /* 新主体 active（自己的选样） */
            VSState st; memset(&st, 0, sizeof st);
            unsigned obs = 0;
            for (int q = 0; q < n; ++q) {
                int x = sdr_query(&st, obs);
                obs |= (1u << x);
                vs_update(&st, truths[i], obs);
            }
            int sok = 0;
            for (unsigned x = 0; x < 16; ++x) sok += (sdr_predict(&st, x) == (int)((truths[i] >> x) & 1));
            sa += sok;
            full += (sok == 16);
        }
        printf("  %2d | %15.2f | %22.2f | %21d\n", n, la / 32.0, sa / 32.0, full);
    }
    return 0;
}
