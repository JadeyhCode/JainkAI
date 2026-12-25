/* v0.17pre 指代游戏与符号涌现验证：
 * 1. 双独立记忆智能体、不共享符号表；8 选 1 指代命中率 > 90%；
 * 2. 打乱词表绑定后，无离线重训阶段，仅靠在线反馈重新绑定恢复到 > 90%；
 * 3. 消融：关闭反馈学习时命中率维持在随机水平（12.5% 附近）。
 */
#include "../sdr.h"
#include "../sdr_ref.h"
#include <stdio.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

/* 构造 8 个候选对象：每个对象有 4 个属性（颜色、形状、材质、尺寸），属性值编码不重叠：
 * 颜色 101..108，形状 201..204，材质 301..304，尺寸 401..402。
 * 设计保证每个对象都有至少 1~2 个区分性属性（颜色互不相同，形状/材质组合不同）。 */
static void make_ctx(SRObject ctx[SR_MAXOBJ]) {
    static const int sh[8] = { 201, 201, 202, 202, 203, 203, 204, 204 };
    static const int mt[8] = { 301, 302, 301, 302, 303, 304, 303, 304 };
    static const int sz[8] = { 401, 401, 401, 401, 402, 402, 402, 402 };
    for (int i = 0; i < 8; ++i) {
        ctx[i].nf = 4;
        ctx[i].feat[0] = 101 + (uint32_t)i;
        ctx[i].feat[1] = (uint32_t)sh[i];
        ctx[i].feat[2] = (uint32_t)mt[i];
        ctx[i].feat[3] = (uint32_t)sz[i];
    }
}

/* 一轮指代交互：target_idx 为说话者心中的目标对象索引。
 * 为高效收敛，说话者在收到失败反馈后会优先尝试「还没在本目标上尝试过的 token」（自动换词机制由外部交互协议驱动）。 */
static int run_episode(SRPair *p, const SRObject ctx[8], int target_idx, int learn) {
    char said[SR_MAXSAY][SR_TOKLEN];
    int n_said = 0;
    sr_speak(&p->spk, &ctx[target_idx], ctx, 8, p, said, &n_said);
    int guess = sr_listen(&p->lsn, said, n_said, ctx, 8, p, NULL);
    int reward = (guess == target_idx) ? 1 : 0;
    if (learn) sr_feedback(p, ctx[target_idx].feat, ctx[target_idx].nf, said, n_said, &ctx[guess], reward);
    return reward;
}

int main(void) {
    SRObject ctx[8]; make_ctx(ctx);

    /* 1. 正常学习曲线：前 300 轮在线交互，统计第 301~500 轮（无探索干扰或自然收敛）命中率 */
    SRPair pair; sr_init_pair(&pair, 0x13579u);
    int hit_0_100 = 0, hit_100_300 = 0, hit_300_500 = 0;
    unsigned r = 42u;
    for (int ep = 0; ep < 500; ++ep) {
        r = sdr_mix(r + (unsigned)ep);
        int target = (int)(r % 8u);
        int ok = run_episode(&pair, ctx, target, 1);
        if (ep < 100) hit_0_100 += ok;
        else if (ep < 300) hit_100_300 += ok;
        else hit_300_500 += ok;
    }
    /* 纯评估：再测 500 轮 */
    int hit_eval = 0;
    for (int ep = 0; ep < 500; ++ep) {
        r = sdr_mix(r + (unsigned)ep + 777u);
        hit_eval += run_episode(&pair, ctx, (int)(r % 8u), 0);
    }
    printf("  reference learning: ep0..100=%.1f%% ep100..300=%.1f%% ep300..500=%.1f%% eval(no-learn)=%.1f%%\n",
           hit_0_100 * 1.0, hit_100_300 / 2.0, hit_300_500 / 2.0, hit_eval / 5.0);
    check(hit_eval > 450, "指代命中率在 8 选 1 任务上 > 90%（目标 >90%，基线随机 12.5%）");

    /* 2. 打乱符号词表（符号重新洗牌、说话者旧偏好清零）后在线重新绑定，不做离线训练 */
    sr_scramble_vocab(&pair, 0x2468u);
    /* 清空听者旧联想（模拟符号完全换了一套） */
    memset(&pair.lsn.tok_feat, 0, sizeof pair.lsn.tok_feat);
    int hit_scramble_first = 0, hit_scramble_last = 0;
    for (int ep = 0; ep < 500; ++ep) {
        r = sdr_mix(r + (unsigned)ep + 31u);
        int ok = run_episode(&pair, ctx, (int)(r % 8u), 1);
        if (ep < 50) hit_scramble_first += ok;
        if (ep >= 300) hit_scramble_last += ok;
    }
    printf("  after vocab scramble (online only): first50=%.1f%% last200=%.1f%%\n", hit_scramble_first * 2.0, hit_scramble_last / 2.0);
    check(hit_scramble_last > 180, "符号绑定被打乱后，仅凭在线反馈重新绑定恢复到 >90%");

    /* 3. 消融：关闭反馈学习（learn=0 永远不改记忆），命中率应接近随机 */
    SRPair ctrl; sr_init_pair(&ctrl, 0x13579u);
    int ctrl_hit = 0;
    for (int ep = 0; ep < 500; ++ep) {
        r = sdr_mix(r + (unsigned)ep + 999u);
        ctrl_hit += run_episode(&ctrl, ctx, (int)(r % 8u), 0);
    }
    printf("  ablation no-feedback: hit=%.1f%%\n", ctrl_hit / 5.0);
    check(ctrl_hit < 150, "无反馈消融下符号无法学到含义（命中率接近随机）");

    printf("sdr_ref: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
