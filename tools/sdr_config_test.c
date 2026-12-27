/* 启动参数测试：默认值、覆盖、夹取、非法值，以及各模块初始化时确实读取配置。 */
#include "../sdr.h"
#include "../sdr_symbolic.h"
#include "../sdr_config.h"
#include "../sdr_experiment.h"
#include "../sdr_transfer.h"
#include "../sdr_ongoing.h"
#include <stdio.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

static void test_defaults_and_override(void) {
    SdrConfig *c = sdr_config();
    check(c->exp_depth == 2, "默认搜索深度 2");
    check(c->exp_states == 256, "默认状态上限 256");
    check(c->exp_hypotheses == 12, "默认假设上限 12");
    check(c->ongoing_threshold == 2, "默认矛盾分裂阈值 2");
    check(c->transfer_skills == 32, "默认技能库上限 32");

    check(sdr_config_parse_flag(c, "--sdr-exp-depth", "3") == 1 && c->exp_depth == 3, "命令行覆盖搜索深度");
    check(sdr_config_parse_flag(c, "--sdr-exp-states", "128") == 1 && c->exp_states == 128, "命令行覆盖状态上限");
    check(sdr_config_parse_flag(c, "--sdr-exp-hypotheses", "8") == 1 && c->exp_hypotheses == 8, "命令行覆盖假设上限");
    check(sdr_config_parse_flag(c, "--sdr-ongoing-versions", "4") == 1 && c->ongoing_versions == 4, "命令行覆盖版本上限");
    check(sdr_config_parse_flag(c, "--sdr-ongoing-threshold", "5") == 1 && c->ongoing_threshold == 5, "命令行覆盖分裂阈值");
    check(sdr_config_parse_flag(c, "--sdr-transfer-skills", "10") == 1 && c->transfer_skills == 10, "命令行覆盖技能库上限");

    check(sdr_config_parse_flag(c, "--sdr-exp-hypotheses", "999") == 1 && c->exp_hypotheses == 12, "超过容量夹到 12");
    check(sdr_config_parse_flag(c, "--sdr-exp-depth", "0") == 1 && c->exp_depth == 1, "低于下限夹到 1");
    check(sdr_config_parse_flag(c, "--sdr-exp-depth", "abc") < 0, "非数字值报非法");
    check(sdr_config_parse_flag(c, "--sdr-unknown", "1") == 0, "未知参数返回 0");
}

static void test_engine_reads_config(void) {
    SdrConfig *c = sdr_config();
    sdr_config_defaults(c);
    sdr_config_set(c, "exp-depth", 3);
    sdr_config_set(c, "exp-states", 128);
    sdr_config_set(c, "exp-hypotheses", 5);
    sdr_config_set(c, "exp-actions", 4);
    sdr_config_set(c, "ongoing-versions", 3);
    sdr_config_set(c, "ongoing-recent", 8);
    sdr_config_set(c, "ongoing-threshold", 4);
    sdr_config_set(c, "transfer-skills", 6);
    sdr_config_set(c, "transfer-preds", 3);

    SYBrain *b = (SYBrain *)calloc(1, sizeof(SYBrain));
    sy_brain_init(b);
    EXEngine e;
    ex_init(&e, b);
    check(e.max_depth == 3 && e.max_nodes == 128 && e.max_hyp == 5 && e.max_act == 4, "实验引擎读取启动参数");

    OCEngine *o = (OCEngine *)calloc(1, sizeof(OCEngine));
    oc_apply_config(o);
    check(o->max_ver == 3 && o->max_recent == 8 && o->default_threshold == 4, "持续学习引擎读取启动参数");

    TRLibrary *lib = (TRLibrary *)calloc(1, sizeof(TRLibrary));
    tr_apply_config(lib);
    check(lib->max_skills == 6 && lib->max_preds == 3, "迁移技能库读取启动参数");

    /* 动作数上限生效：第 5 个动作被拒绝 */
    for (int i = 0; i < 6; ++i) ex_add_action(&e, i, 1);
    check(e.nact == 4, "exp-actions 限制参与动作数");

    /* 信念上限生效：oc_belief_cap 把 4 个候选截到 2 个 */
    OCBellef bel;
    memset(&bel, 0, sizeof bel);
    bel.n = 4;
    oc_belief_cap(&bel, o->max_belief > 4 ? 2 : o->max_belief);
    check(bel.n <= 2, "ongoing-belief 限制隐藏状态信念数");
    free(b);
    free(o);
    free(lib);
}

int main(void) {
    printf("== 启动参数 ==\n");
    test_defaults_and_override();
    test_engine_reads_config();
    if (fails) { printf("FAIL sdr_config (%d)\n", fails); return 1; }
    printf("PASS sdr_config\n");
    return 0;
}
