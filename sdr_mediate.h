/* sdr_mediate.h — v0.17pre 多跳中介因果分解（无神经网络、无梯度、无语言）。
 *
 * 输入：对一对或一组源变量 X 做受控干预（do(X=x)），观察两个层级的结果：
 *   - 中介变量向量 M[0..nm-1]
 *   - 终点结果向量 Y[0..ny-1]
 * 推断三类因果量（均用干预与分层干预计数，不用线性回归或梯度）：
 *   1. 总效应（Total Effect, TE）：do(X=1) 对 Y 的直接+经中介传导的全部效应差；
 *   2. 经某中介 M_k 的间接效应（Indirect Effect / Mediation）：
 *      先测 X 对 M_k 的干预效应 I_XM = P(M_k|do(X=1)) - P(M_k|do(X=0))；
 *      再测在**固定 X** 的前提下干预 M_k 对 Y 的效应 I_MY = P(Y|do(X), do(M_k=1)) - P(Y|do(X), do(M_k=0))；
 *      乘积法（分层样本下的乘积近似）间接效应 Ind_k ≈ I_XM * I_MY；
 *   3. 直接效应（Direct Effect, DE）：在中介上做多重干预（同时把中介固定为 0 和固定为 1），
 *      测 X 到 Y 的残余直接效应，即嵌套 do 干预 do(X=1, M=0) vs do(X=0, M=0)
 *      与 do(X=1, M=1) vs do(X=0, M=1)。
 * 闭环判定：
 *   - 若某条 X→Y 总效应显著，而固定全部候选中介后残余直接效应消失（≈0），
 *     且存在某个中介 M 的「X→M 效应」与「do(M)→Y 效应」均显著 → 认定为**纯中介传导（完全中介）**；
 *   - 若残余直接效应仍显著 → 认定为**部分中介**（同时存在直接与间接通路）。
 */
#ifndef AIP_SDR_MEDIATE_H
#define AIP_SDR_MEDIATE_H

#include "sdr.h"

#define MD_MAXM   8
#define MD_MAXY   8
#define MD_MIN_N  6
#define MD_THRESH 0.30

typedef struct {
    uint32_t x1_y1, x1_n;      /* do(X=1) 下该目标为 1 的次数/总次数 */
    uint32_t x0_y1, x0_n;      /* do(X=0) 下该目标为 1 的次数/总次数 */
} MDStat;

typedef struct {
    int nm;                    /* 中介变量数 */
    int ny;                    /* 终点结果数 */
    MDStat m_stat[MD_MAXM];    /* X 对中介 M_k 的干预统计 */
    MDStat y_stat[MD_MAXY];    /* X 对终点 Y_j 的总效应统计 */
    /* 嵌套干预：固定 X=val_x 且固定中介 m_fix=val_m 时 Y_j 的统计 */
    MDStat nested[MD_MAXM][2][2][MD_MAXY];  /* [m][val_x][val_m][y] */
    int nested_used[MD_MAXM];
    uint32_t total_records;
    uint32_t total_nested;
} MDStore;

static inline void md_init(MDStore *s, int nm, int ny) {
    memset(s, 0, sizeof *s);
    s->nm = nm > MD_MAXM ? MD_MAXM : nm;
    s->ny = ny > MD_MAXY ? MD_MAXY : ny;
}

/* 基础干预观察：do(X=x)，不给中介指定值（中介按其自然机制响应 X）。 */
static inline void md_record(MDStore *s, int x, const int *m_vals, const int *y_vals) {
    if (!s || !m_vals || !y_vals) return;
    s->total_records++;
    for (int k = 0; k < s->nm; ++k) {
        if (x) { s->m_stat[k].x1_n++; if (m_vals[k]) s->m_stat[k].x1_y1++; }
        else { s->m_stat[k].x0_n++; if (m_vals[k]) s->m_stat[k].x0_y1++; }
    }
    for (int j = 0; j < s->ny; ++j) {
        if (x) { s->y_stat[j].x1_n++; if (y_vals[j]) s->y_stat[j].x1_y1++; }
        else { s->y_stat[j].x0_n++; if (y_vals[j]) s->y_stat[j].x0_y1++; }
    }
}

/* 嵌套干预观察：do(X=x, M_m=m_val)，其余中介自然响应。 */
static inline void md_record_nested(MDStore *s, int m, int x, int m_val, const int *y_vals) {
    if (!s || m < 0 || m >= s->nm || !y_vals) return;
    s->total_nested++;
    s->nested_used[m]++;
    for (int j = 0; j < s->ny; ++j) {
        MDStat *st = &s->nested[m][x ? 1 : 0][m_val ? 1 : 0][j];
        if (x) { st->x1_n++; if (y_vals[j]) st->x1_y1++; }
        else { st->x0_n++; if (y_vals[j]) st->x0_y1++; }
    }
}

static inline double md_diff(MDStat st) {
    return (st.x1_n && st.x0_n) ? (double)st.x1_y1 / st.x1_n - (double)st.x0_y1 / st.x0_n : 0.0;
}

static inline int md_enough(MDStat st) {
    return st.x1_n >= MD_MIN_N && st.x0_n >= MD_MIN_N;
}

/* 总效应 TE_j = P(Y_j | do(X=1)) - P(Y_j | do(X=0)) */
static inline double md_total_effect(const MDStore *s, int j) {
    if (!s || j < 0 || j >= s->ny) return 0.0;
    return md_diff(s->y_stat[j]);
}

/* X 对中介 M_k 的效应 */
static inline double md_x_to_m(const MDStore *s, int k) {
    if (!s || k < 0 || k >= s->nm) return 0.0;
    return md_diff(s->m_stat[k]);
}

/* 在固定 X=x 且固定中介 m=0/1 时的 Y_j 差（用于估计「固定 X 下 M→Y」的效应） */
static inline double md_m_to_y_given_x(const MDStore *s, int m, int x_val, int j) {
    if (!s || m < 0 || m >= s->nm || j < 0 || j >= s->ny) return 0.0;
    MDStat s1 = s->nested[m][x_val ? 1 : 0][1][j];
    MDStat s0 = s->nested[m][x_val ? 1 : 0][0][j];
    uint32_t n1 = x_val ? s1.x1_n : s1.x0_n, y1 = x_val ? s1.x1_y1 : s1.x0_y1;
    uint32_t n0 = x_val ? s0.x1_n : s0.x0_n, y0 = x_val ? s0.x1_y1 : s0.x0_y1;
    return (n1 >= 2 && n0 >= 2) ? (double)y1 / n1 - (double)y0 / n0 : 0.0;
}

/* 固定中介 m 时 X 对 Y_j 的残余直接效应（在 m 固定为 m_val 的条件下 do(X=1) vs do(X=0)） */
static inline double md_direct_given_m(const MDStore *s, int m, int m_val, int j) {
    if (!s || m < 0 || m >= s->nm || j < 0 || j >= s->ny) return 0.0;
    MDStat a = s->nested[m][1][m_val ? 1 : 0][j];
    MDStat b = s->nested[m][0][m_val ? 1 : 0][j];
    /* do(X=1, M=m_val) 时看 a 的 x1 列；do(X=0, M=m_val) 时看 b 的 x0 列 */
    uint32_t n1 = a.x1_n, y1 = a.x1_y1;
    uint32_t n0 = b.x0_n, y0 = b.x0_y1;
    return (n1 >= MD_MIN_N && n0 >= MD_MIN_N) ? (double)y1 / n1 - (double)y0 / n0 : 0.0;
}

/* 间接效应（乘积近似）：I_XM * I_MY（取 X=1 与 X=0 两侧估计的平均） */
static inline double md_indirect_effect(const MDStore *s, int m, int j) {
    double ixm = md_x_to_m(s, m);
    double imy1 = md_m_to_y_given_x(s, m, 1, j);
    double imy0 = md_m_to_y_given_x(s, m, 0, j);
    double imy = (imy1 + imy0) * 0.5;
    return ixm * imy;
}

typedef enum { MD_NONE = 0, MD_DIRECT_ONLY = 1, MD_FULL_MEDIATION = 2, MD_PARTIAL_MEDIATION = 3 } MDType;

typedef struct {
    MDType type;
    int best_m;                 /* 主要中介索引（无中介为 -1） */
    double te;                  /* 总效应 */
    double de;                  /* 直接效应（对主要中介固定时，取 m=0 与 m=1 的保守绝对值较小者） */
    double ie;                  /* 间接效应 */
} MDDecomp;

static inline MDDecomp md_decompose(const MDStore *s, int j) {
    MDDecomp d;
    memset(&d, 0, sizeof d);
    d.best_m = -1;
    d.te = md_total_effect(s, j);
    if (s->y_stat[j].x1_n < MD_MIN_N || s->y_stat[j].x0_n < MD_MIN_N) { d.type = MD_NONE; return d; }
    if (d.te > -MD_THRESH && d.te < MD_THRESH) { d.type = MD_NONE; return d; }

    /* 找最强且可解释的间接中介：I_XM 与 I_MY 同号且间接效应最大 */
    double best_ie_abs = 0.0, best_ie = 0.0;
    for (int m = 0; m < s->nm; ++m) {
        if (!s->nested_used[m]) continue;
        double ixm = md_x_to_m(s, m);
        double imy = (md_m_to_y_given_x(s, m, 1, j) + md_m_to_y_given_x(s, m, 0, j)) * 0.5;
        /* 传导方向一致性：X→M 与 M→Y 同向（同正或同负）才是正向中介链 */
        if (ixm * imy <= 0) continue;
        double ie = ixm * imy;
        double a = ie > 0 ? ie : -ie;
        if (a > best_ie_abs) { best_ie_abs = a; best_ie = ie; d.best_m = m; }
    }
    if (d.best_m < 0) { d.type = MD_DIRECT_ONLY; d.de = d.te; d.ie = 0.0; return d; }

    /* 固定最佳中介 m* 时的残余直接效应：取 m*=0 与 m*=1 两个条件下平均 */
    double de0 = md_direct_given_m(s, d.best_m, 0, j);
    double de1 = md_direct_given_m(s, d.best_m, 1, j);
    /* 两方向合并：若两者绝对值都小则直接效应视为 0 */
    double de_abs0 = de0 > 0 ? de0 : -de0, de_abs1 = de1 > 0 ? de1 : -de1;
    d.ie = best_ie;
    d.de = (de_abs0 < MD_THRESH && de_abs1 < MD_THRESH) ? 0.0 : (de0 + de1) * 0.5;
    /* 类型判定：中介链显著且固定中介后残余消失 → 完全中介 */
    if (best_ie_abs >= MD_THRESH * 0.5 && d.de == 0.0) d.type = MD_FULL_MEDIATION;
    else d.type = MD_PARTIAL_MEDIATION;
    return d;
}

#endif /* AIP_SDR_MEDIATE_H */
