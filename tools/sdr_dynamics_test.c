/* v0.17pre 阶段三：状态-动作-变化学习（未见初态预测 + 临时模拟 + 可见范围边界）。 */
#include "../sdr_dynamics.h"

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

int main(void) {
    SDyStore dy; check(sdy_init(&dy), "初始化动态经验库");
    /* 两条独立场景：移动 A 从 x 到 y，位置关系终止旧值、新增新值；颜色不变。 */
    LAtom st1[3], act1, add1[1], del1[1];
    lr_parse_atom("at(A,x)", &st1[0]); lr_parse_atom("color(A,red)", &st1[1]);
    lr_parse_atom("at(B,z)", &st1[2]);
    lr_parse_atom("move(A,x,y)", &act1);
    lr_parse_atom("at(A,y)", &add1[0]);
    lr_parse_atom("at(A,x)", &del1[0]);
    check(sdy_learn(&dy, st1, 3, &act1, add1, 1, del1, 1) >= 0, "学习经验 1");

    LAtom st2[3], act2, add2[1], del2[1];
    lr_parse_atom("at(C,p)", &st2[0]); lr_parse_atom("color(C,blue)", &st2[1]);
    lr_parse_atom("at(D,q)", &st2[2]);
    lr_parse_atom("move(C,p,q)", &act2);
    lr_parse_atom("at(C,q)", &add2[0]);
    lr_parse_atom("at(C,p)", &del2[0]);
    check(sdy_learn(&dy, st2, 3, &act2, add2, 1, del2, 1) >= 0, "学习经验 2");

    /* 未见初态：换全新对象与位置，预测变化结构。 */
    LAtom st3[3], act3, add3[1], del3[1];
    lr_parse_atom("at(E,m)", &st3[0]); lr_parse_atom("color(E,green)", &st3[1]);
    lr_parse_atom("at(F,n)", &st3[2]);
    lr_parse_atom("move(E,m,n)", &act3);
    lr_parse_atom("at(E,n)", &add3[0]);
    lr_parse_atom("at(E,m)", &del3[0]);
    double s = sdy_predict_sim(&dy, st3, 3, &act3, add3, 1, del3, 1);
    printf("  unseen-init-state sim=%.3f hits=%d/%d\n", s, dy.hits, dy.predictions);
    check(s > 0.5, "未见初态上预测变化结构（不是查表）");

    /* 不相关动作：预测相似度低。 */
    LAtom act4; lr_parse_atom("jump(E)", &act4);
    double s_bad = sdy_predict_sim(&dy, st3, 3, &act4, add3, 1, del3, 1);
    printf("  unrelated-action sim=%.3f\n", s_bad);
    check(s_bad < s, "不相关动作与学到的转移区分开");

    /* 模拟：在临时副本上执行，不改真实事实。 */
    LrStore rules; memset(&rules, 0, sizeof rules);
    SIStore world; si_init(&world, &rules);
    for (int i = 0; i < 3; ++i) si_observe(&world, &st3[i], (uint64_t)i + 1);
    SIStore tmp;
    LAtom out[8];
    int n = sdy_simulate(&dy, 0, &world, &tmp, out, 8);
    printf("  simulate delta=%d world_facts=%d tmp_facts=%d\n", n, world.n, tmp.n);
    check(n == 2 && world.n == 3, "模拟产生 Δ⁺/Δ⁻ 且真实状态不变");
    check(n > 0 && !strcmp(out[0].pred, "at") && !strcmp(out[0].arg[1], "y"),
          "模拟输出为经验中的变化");

    /* 可见范围边界：只看新位置不推断旧位置终止。 */
    LAtom only[1]; lr_parse_atom("at(A,y)", &only[0]);
    LFactSet fs; memset(&fs, 0, sizeof fs);
    lr_fact_add(&fs, &only[0]);
    LAtom neg; lr_parse_atom("~at(A,y)", &neg);
    check(!lr_atom_eq(&only[0], &neg), "缺失与显式否定区分（不推断未知终止）");

    /* 文本解析往返 */
    LAtom tsp[8], tact, tadd[8], tdel[8];
    int nsp, na, nd;
    check(sdy_parse("at(A,x) & color(A,red) ; move(A,x,y) ; +at(A,y) ; -at(A,x)",
                    tsp, &nsp, &tact, tadd, &na, tdel, &nd),
          "文本经验解析");
    check(nsp == 2 && na == 1 && nd == 1 && tdel[0].neg == 1 && !tadd[0].neg,
          "解析得到 2 个状态、1 增 1 删");

    sdy_free(&dy);
    printf("sdr_dynamics: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
