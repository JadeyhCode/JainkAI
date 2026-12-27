/* sdr_config.h — v0.17pre：自主发现智能体的启动参数（纯 C11）。
 *
 * 把此前写死在模块里的容量/预算改为启动时可配：命令行 `--sdr-*` 写入全局配置，
 * 各模块初始化时读取并夹到编译期数组容量内。`::sdr config` 可查看生效值。
 *
 * 默认值保持原行为：实验搜索深度 2、状态上限 256、竞争假设上限 12 等。
 * 不引入神经网络、不改变推理语义，只改变搜索/记忆预算。
 */
#ifndef AIP_SDR_CONFIG_H
#define AIP_SDR_CONFIG_H

#include <string.h>

/* 编译期容量上限（模块数组大小，也是启动参数的硬上限） */
#define SDR_CFG_EXP_H_MAX        12
#define SDR_CFG_EXP_STATE_MAX    256
#define SDR_CFG_EXP_DEPTH_MAX    4
#define SDR_CFG_EXP_ACT_MAX      16
#define SDR_CFG_EXP_LOG_MAX      32
#define SDR_CFG_EXP_SAMPLE_MAX   256
#define SDR_CFG_EXP_POOL_MAX     64
#define SDR_CFG_EXP_CAND_MAX     64
#define SDR_CFG_OC_VER_MAX       16
#define SDR_CFG_OC_BELIEF_MAX    64
#define SDR_CFG_OC_RECENT_MAX    64
#define SDR_CFG_OC_LOG_MAX       64
#define SDR_CFG_OC_THRESHOLD_MAX 64
#define SDR_CFG_TR_SKILL_MAX     32
#define SDR_CFG_TR_PRED_MAX      16

typedef struct {
    int exp_depth;          /* 实验可达搜索深度，默认 2 */
    int exp_states;         /* 实验可达状态/节点上限，默认 256 */
    int exp_hypotheses;     /* 竞争假设上限，默认 12 */
    int exp_actions;        /* 参与实验的动作数上限，默认 16 */
    int exp_log;            /* 实验日志条数上限，默认 32 */
    int exp_samples;        /* 正/负观测样本上限，默认 256 */
    int exp_pool;           /* 候选前置池上限，默认 64 */
    int exp_candidates;     /* 参与合取枚举的前置数，默认 12 */
    int ongoing_versions;   /* 规则版本上限，默认 16 */
    int ongoing_belief;     /* 隐藏状态信念上限，默认 64 */
    int ongoing_recent;     /* 最近完整观测上限，默认 64 */
    int ongoing_log;        /* 部分可观测日志上限，默认 64 */
    int ongoing_threshold;  /* 连续矛盾分裂阈值，默认 2 */
    int transfer_skills;    /* 关系结构技能库上限，默认 32 */
    int transfer_preds;     /* 谓词角色上限，默认 16 */
} SdrConfig;

static inline int sdr_clamp_int(int v, int lo, int hi) {
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    return v;
}

static inline void sdr_config_defaults(SdrConfig *c) {
    c->exp_depth = 2;
    c->exp_states = 256;
    c->exp_hypotheses = 12;
    c->exp_actions = 16;
    c->exp_log = 32;
    c->exp_samples = 256;
    c->exp_pool = 64;
    c->exp_candidates = 12;
    c->ongoing_versions = 16;
    c->ongoing_belief = 64;
    c->ongoing_recent = 64;
    c->ongoing_log = 64;
    c->ongoing_threshold = 2;
    c->transfer_skills = 32;
    c->transfer_preds = 16;
}

/* 解析 `--sdr-<key> <value>`：合法则夹到 [1, 容量上限] 并返回 1；未知返回 0。 */
static inline int sdr_config_set(SdrConfig *c, const char *key, int value) {
    if (!c || !key) return 0;
    if (!strcmp(key, "exp-depth")) c->exp_depth = sdr_clamp_int(value, 1, SDR_CFG_EXP_DEPTH_MAX);
    else if (!strcmp(key, "exp-states")) c->exp_states = sdr_clamp_int(value, 1, SDR_CFG_EXP_STATE_MAX);
    else if (!strcmp(key, "exp-hypotheses")) c->exp_hypotheses = sdr_clamp_int(value, 1, SDR_CFG_EXP_H_MAX);
    else if (!strcmp(key, "exp-actions")) c->exp_actions = sdr_clamp_int(value, 1, SDR_CFG_EXP_ACT_MAX);
    else if (!strcmp(key, "exp-log")) c->exp_log = sdr_clamp_int(value, 1, SDR_CFG_EXP_LOG_MAX);
    else if (!strcmp(key, "exp-samples")) c->exp_samples = sdr_clamp_int(value, 1, SDR_CFG_EXP_SAMPLE_MAX);
    else if (!strcmp(key, "exp-pool")) c->exp_pool = sdr_clamp_int(value, 1, SDR_CFG_EXP_POOL_MAX);
    else if (!strcmp(key, "exp-candidates")) c->exp_candidates = sdr_clamp_int(value, 1, SDR_CFG_EXP_CAND_MAX);
    else if (!strcmp(key, "ongoing-versions")) c->ongoing_versions = sdr_clamp_int(value, 1, SDR_CFG_OC_VER_MAX);
    else if (!strcmp(key, "ongoing-belief")) c->ongoing_belief = sdr_clamp_int(value, 1, SDR_CFG_OC_BELIEF_MAX);
    else if (!strcmp(key, "ongoing-recent")) c->ongoing_recent = sdr_clamp_int(value, 2, SDR_CFG_OC_RECENT_MAX);
    else if (!strcmp(key, "ongoing-log")) c->ongoing_log = sdr_clamp_int(value, 1, SDR_CFG_OC_LOG_MAX);
    else if (!strcmp(key, "ongoing-threshold")) c->ongoing_threshold = sdr_clamp_int(value, 1, SDR_CFG_OC_THRESHOLD_MAX);
    else if (!strcmp(key, "transfer-skills")) c->transfer_skills = sdr_clamp_int(value, 1, SDR_CFG_TR_SKILL_MAX);
    else if (!strcmp(key, "transfer-preds")) c->transfer_preds = sdr_clamp_int(value, 1, SDR_CFG_TR_PRED_MAX);
    else return 0;
    return 1;
}

/* 解析完整 flag（`--sdr-exp-depth`）与值；返回 1 成功、0 未知、-1 值非法。 */
static inline int sdr_config_parse_flag(SdrConfig *c, const char *flag, const char *val) {
    if (!c || !flag || strncmp(flag, "--sdr-", 6) != 0 || !val || !*val) return 0;
    char *end = NULL;
    long v = strtol(val, &end, 10);
    if (!end || *end != '\0') return -1;
    return sdr_config_set(c, flag + 6, (int)v) ? 1 : 0;
}

/* 全局启动配置：首次访问时填默认值，main 在解析 argv 后覆盖。 */
static SdrConfig g_sdr_config;
static int g_sdr_config_ready;

static inline SdrConfig *sdr_config(void) {
    if (!g_sdr_config_ready) {
        sdr_config_defaults(&g_sdr_config);
        g_sdr_config_ready = 1;
    }
    return &g_sdr_config;
}

#endif /* AIP_SDR_CONFIG_H */
