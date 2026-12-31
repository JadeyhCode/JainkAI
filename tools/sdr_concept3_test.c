/* 第五层：自主概念形成（匿名可控世界，不预写规则）。
 * 世界：A 激活对象、B 取消对象；T(x) 成功当且仅当 x 处于激活状态；Other(x) 复用同一状态。
 */
#include "../sdr.h"
#include "../sdr_symbolic.h"
#include "../sdr_concept3.h"
#include <stdio.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}

enum { P_F = 1, P_G = 2, P_H = 3 };
enum { A_SET = 0, A_CLR = 1, A_T = 2, A_NOISE = 3, A_OTHER = 4 };

typedef struct {
    unsigned char flag[10], g[10], h[10];
    int noise_only;      /* 1=纯随机世界：T 的结果与 flag 无关 */
    unsigned r;
} CWorld;

static void cw_init(CWorld *w, unsigned seed, int noise_only) {
    memset(w, 0, sizeof *w);
    w->noise_only = noise_only;
    w->r = seed;
}

static void cw_facts(const CWorld *w, int obj, SYSet *out) {
    sy_set_init(out);
    sy_set_add(out, sy_f(P_F, 1, (uint32_t)obj, 0, 0));
    if (w->g[obj]) sy_set_add(out, sy_f(P_G, 1, (uint32_t)obj, 0, 0));
    if (w->h[obj]) sy_set_add(out, sy_f(P_H, 1, (uint32_t)obj, 0, 0));
}

static int cw_step(CWorld *w, int act, int obj, SYSet *bef, SYSet *aft) {
    cw_facts(w, obj, bef);
    int effect = 0;
    if (act == A_SET) { w->flag[obj] = 1; effect = 1; }
    else if (act == A_CLR) { w->flag[obj] = 0; effect = 1; }
    else if (act == A_T) {
        w->r = (unsigned)sdr_mix(w->r + 1u);
        int ok = w->noise_only ? ((w->r >> 5) & 1) : w->flag[obj];
        if (ok) { w->g[obj] = (unsigned char)!w->g[obj]; effect = 1; }
    } else if (act == A_OTHER) {
        if (w->flag[obj]) { w->h[obj] = (unsigned char)!w->h[obj]; effect = 1; }
    } else {
        w->r = (unsigned)sdr_mix(w->r + 1u);   /* 无关动作：随机扰动 */
    }
    cw_facts(w, obj, aft);
    return effect;
}

/* 生成一段连续交互流并喂给概念存储 */
static void cw_run(CCStore *s, CWorld *w, int steps, unsigned seed) {
    unsigned r = seed;
    for (int t = 0; t < steps; ++t) {
        r = (unsigned)sdr_mix(r + 1u);
        int obj = 1 + (int)(r % 6u);
        int act = (int)((r >> 8) % 5u);
        SYSet bef, aft;
        cw_step(w, act, obj, &bef, &aft);
        uint32_t args[1] = { (uint32_t)obj };
        cc_observe(s, act, 1, args, &bef, &aft);
    }
}

/* 1. 概念形成、验证、提升与复用 */
static void test_concept_formation(void) {
    CCStore *s = (CCStore *)calloc(1, sizeof(CCStore));
    cc_init(s);
    CWorld w;
    cw_init(&w, 0x1234u, 0);
    cw_run(s, &w, 600, 0x1234u);
    int train_end = s->nev * 3 / 4;
    int ci = cc_generate(s, A_T, 1, 0, train_end);
    check(ci >= 0, "从连续事件流自主生成概念候选");
    if (ci >= 0) {
        CConcept *c = &s->c[ci];
        int found_set = 0, found_clr = 0;
        for (int k = 0; k < c->non; ++k) if (c->on_act[k] == A_SET) found_set = 1;
        for (int k = 0; k < c->noff; ++k) if (c->off_act[k] == A_CLR) found_clr = 1;
        printf("  [info] generated on=%d off=%d mode=%d\n",
               c->non ? c->on_act[0] : -1, c->noff ? c->off_act[0] : -1, c->mode);
        check(found_set, "概念自己找到激活动作 A（未告知）");
        check(found_clr, "概念自己找到取消动作 B（未告知）");
        int h = 0, m = 0;
        int ok = cc_validate(s, ci, train_end, s->nev, &h, &m);
        check(ok, "概念在后续事件上验证零遗漏");
        int prom = cc_promote(s, ci, train_end, s->nev);
        check(prom && c->promoted, "验证优于多数类基线后提升为长期概念");
        int rh = 0, rm = 0;
        int reuse = cc_reuse(s, ci, A_OTHER, 1, 0, train_end, s->nev, &rh, &rm);
        check(reuse && rh > 0, "同一状态条件复用于另一动作并验证成功");
        check(c->reuse >= 1, "复用计数增加");
        check(cc_predict(s, ci, s->nev, 1) >= 0, "可用概念对未来对象状态做预测");
    }
    free(s);
}

/* 2. 主动证伪：打乱动作/对象后概念失效 */
static void test_falsification(void) {
    CCStore *s = (CCStore *)calloc(1, sizeof(CCStore));
    cc_init(s);
    CWorld w;
    cw_init(&w, 0x1234u, 0);
    cw_run(s, &w, 600, 0x1234u);
    int train_end = s->nev * 3 / 4;
    int ci = cc_generate(s, A_T, 1, 0, train_end);
    check(ci >= 0, "生成概念候选");
    if (ci >= 0) {
        int h = 0, m = 0;
        cc_validate(s, ci, train_end, s->nev, &h, &m);
        check(m == 0, "原始世界验证无遗漏");
        /* 反转世界：T 的结果与 flag 无关（纯随机），概念应被证伪 */
        CCStore *s2 = (CCStore *)calloc(1, sizeof(CCStore));
        cc_init(s2);
        CWorld w2;
        cw_init(&w2, 0x99u, 1);
        cw_run(s2, &w2, 600, 0x99u);
        int ci2 = cc_generate(s2, A_T, 1, 0, s2->nev * 3 / 4);
        check(ci2 < 0, "纯随机世界不应生成能完全区分的概念");
        free(s2);
    }
    free(s);
}

/* 3. 概念撤回：后续观测与概念矛盾超过支持则撤回，保留定义 */
static void test_retraction(void) {
    CCStore *s = (CCStore *)calloc(1, sizeof(CCStore));
    cc_init(s);
    CWorld w;
    cw_init(&w, 0x1234u, 0);
    cw_run(s, &w, 400, 0x1234u);
    int train_end = s->nev * 3 / 4;
    int ci = cc_generate(s, A_T, 1, 0, train_end);
    check(ci >= 0, "生成概念");
    if (ci >= 0) {
        cc_promote(s, ci, train_end, s->nev);
        /* 切换世界：T 不再依赖 flag；进入新情境时清空证据重新累计 */
        cc_reset_evidence(s, ci);
        w.noise_only = 1;
        cw_run(s, &w, 400, 0x5678u);
        check(!s->c[ci].active, "矛盾累积后概念被撤回");
        check(s->retractions >= 1, "撤回计数增加");
        check(s->c[ci].on_act[0] == A_SET, "撤回后定义仍保留");
        check(s->c[ci].contradiction > 0, "保留反驳证据");
    }
    free(s);
}

/* 4. 多数类基线：概念必须优于“总是猜多数类” */
static void test_baseline(void) {
    CCStore *s = (CCStore *)calloc(1, sizeof(CCStore));
    cc_init(s);
    CWorld w;
    cw_init(&w, 0x1234u, 0);
    cw_run(s, &w, 600, 0x1234u);
    int train_end = s->nev * 3 / 4;
    int ci = cc_generate(s, A_T, 1, 0, train_end);
    if (ci >= 0) {
        int h = 0, m = 0;
        cc_validate(s, ci, train_end, s->nev, &h, &m);
        int base = cc_baseline(s, A_T, 1, train_end, s->nev);
        printf("  [info] concept hits=%d baseline=%d misses=%d\n", h, base, m);
        check(h > base, "概念命中数优于多数类基线");
    }
    free(s);
}

/* 5. 多动作合取：T(x) 需要两个激活动作都发生（A 置 P、C 置 Q），B 清空 */
static void test_conjunction(void) {
    CCStore *s = (CCStore *)calloc(1, sizeof(CCStore));
    cc_init(s);
    unsigned char f1[10], f2[10];
    memset(f1, 0, sizeof f1);
    memset(f2, 0, sizeof f2);
    unsigned r = 0x4321u;
    for (int t = 0; t < 800; ++t) {
        r = (unsigned)sdr_mix(r + 1u);
        int o = 1 + (int)(r % 6u);
        int act = (int)((r >> 8) % 5u);
        SYSet bef, aft;
        sy_set_init(&bef);
        if (f1[o]) sy_set_add(&bef, sy_f(P_F, 1, (uint32_t)o, 0, 0));
        sy_set_add(&bef, sy_f(2, 1, (uint32_t)o, 0, 0));   /* 可见的 Q 标记，恒在 */
        if (act == 0) f1[o] = 1;       /* A 置 P */
        else if (act == 2) f2[o] = 1;  /* C 置 Q */
        else if (act == 1) { f1[o] = 0; f2[o] = 0; }  /* B 清空 */
        else if (act == 4) { /* 目标动作 T，仅当 P 与 Q 都在时翻转可见 G */ }
        sy_set_init(&aft);
        if (f1[o]) sy_set_add(&aft, sy_f(P_F, 1, (uint32_t)o, 0, 0));
        sy_set_add(&aft, sy_f(2, 1, (uint32_t)o, 0, 0));
        if (act == 4 && f1[o] && f2[o]) {
            /* 效果：加可见 G */
            sy_set_add(&aft, sy_f(3, 1, (uint32_t)o, 0, 0));
        }
        uint32_t args[1] = { (uint32_t)o };
        cc_observe(s, act, 1, args, &bef, &aft);
    }
    int te = s->nev * 3 / 4;
    int ci = cc_generate(s, 4, 1, 0, te);
    check(ci >= 0, "多动作合取：生成合取概念候选");
    if (ci >= 0) {
        CConcept *c = &s->c[ci];
        printf("  [info] conjunction kind=%d on=%d,%d off=%d\n",
               c->kind, c->on_act[0], c->non > 1 ? c->on_act[1] : -1,
               c->noff ? c->off_act[0] : -1);
        check(c->kind == 1 && c->non == 2, "识别出两个激活动作合取");
        int h = 0, m = 0;
        int ok = cc_validate(s, ci, te, s->nev, &h, &m);
        check(ok, "合取概念在后续事件验证无遗漏");
    }
    free(s);
}

/* 6. 动作序列：A 之后 C 才激活（顺序敏感），B 重置 */
static void test_sequence(void) {
    CCStore *s = (CCStore *)calloc(1, sizeof(CCStore));
    cc_init(s);
    unsigned char f1[10], f2[10];
    memset(f1, 0, sizeof f1);
    memset(f2, 0, sizeof f2);
    unsigned r = 0x8765u;
    for (int t = 0; t < 800; ++t) {
        r = (unsigned)sdr_mix(r + 1u);
        int o = 1 + (int)(r % 6u);
        int act = (int)((r >> 8) % 5u);
        SYSet bef, aft;
        sy_set_init(&bef);
        sy_set_add(&bef, sy_f(2, 1, (uint32_t)o, 0, 0));
        if (act == 0) { f1[o] = 1; f2[o] = 0; }        /* A */
        else if (act == 2) { if (f1[o]) f2[o] = 1; }   /* C：仅 A 之后才置位 */
        else if (act == 1) { f1[o] = 0; f2[o] = 0; }   /* B 重置 */
        sy_set_init(&aft);
        sy_set_add(&aft, sy_f(2, 1, (uint32_t)o, 0, 0));
        if (act == 4 && f2[o]) sy_set_add(&aft, sy_f(3, 1, (uint32_t)o, 0, 0));  /* T 加 G */
        uint32_t args[1] = { (uint32_t)o };
        cc_observe(s, act, 1, args, &bef, &aft);
    }
    int te = s->nev * 3 / 4;
    int ci = cc_generate(s, 4, 1, 0, te);
    check(ci >= 0, "动作序列：生成序列概念候选");
    if (ci >= 0) {
        CConcept *c = &s->c[ci];
        printf("  [info] sequence kind=%d seq=%d,%d off=%d\n",
               c->kind, c->seq_act[0], c->seq_len > 1 ? c->seq_act[1] : -1,
               c->noff ? c->off_act[0] : -1);
        check(c->kind == 2 && c->seq_len == 2, "识别出顺序敏感的动作序列");
        int h = 0, m = 0;
        int ok = cc_validate(s, ci, te, s->nev, &h, &m);
        check(ok, "序列概念在后续事件验证无遗漏");
    }
    free(s);
}

/* 7. 跨窗口长期依赖：A 之后很久（超出窗口、且事件已被淘汰）执行 T 仍应成功 */
static void test_cross_window_anchor(void) {
    CCStore *s = (CCStore *)calloc(1, sizeof(CCStore));
    cc_init(s);
    unsigned char flag[10];
    memset(flag, 0, sizeof flag);
    /* 训练阶段：A 置位、B 清位、T 依赖 flag，事件流较短 */
    unsigned r = 0x1111u;
    for (int t = 0; t < 600; ++t) {
        r = (unsigned)sdr_mix(r + 1u);
        int o = 1 + (int)(r % 6u);
        int act = (int)((r >> 8) % 4u);
        SYSet bef, aft;
        sy_set_init(&bef);
        sy_set_add(&bef, sy_f(2, 1, (uint32_t)o, 0, 0));
        if (act == 0) flag[o] = 1;
        else if (act == 1) flag[o] = 0;
        sy_set_init(&aft);
        sy_set_add(&aft, sy_f(2, 1, (uint32_t)o, 0, 0));
        if (act == 2 && flag[o]) sy_set_add(&aft, sy_f(3, 1, (uint32_t)o, 0, 0));
        uint32_t args[1] = { (uint32_t)o };
        cc_observe(s, act, 1, args, &bef, &aft);
    }
    int ci = cc_generate(s, 2, 1, 0, s->nev);
    check(ci >= 0, "跨窗口：生成概念");
    if (ci >= 0) {
        cc_set_window(s, 16);   /* 训练后缩小窗口，检验窗口外的锚点推断 */
        /* 在对象 7 上激活，然后灌入超过事件缓冲容量的无关动作，把 A 挤出窗口与缓冲区 */
        SYSet bef, aft;
        sy_set_init(&bef); sy_set_init(&aft);
        sy_set_add(&aft, sy_f(2, 1, 7, 0, 0));
        uint32_t args[1] = { 7 };
        cc_observe(s, 0, 1, args, &bef, &aft);
        for (int k = 0; k < CC_MAXEV + 50; ++k) {
            SYSet b2, a2;
            sy_set_init(&b2); sy_set_init(&a2);
            sy_set_add(&b2, sy_f(2, 1, 8, 0, 0));
            sy_set_add(&a2, sy_f(2, 1, 8, 0, 0));
            uint32_t ar[1] = { 8 };
            cc_observe(s, 3, 1, ar, &b2, &a2);   /* 无关动作，对象 8 */
        }
        check(s->nev < CC_MAXEV, "事件缓冲淘汰旧事件");
        int pred = cc_predict(s, ci, s->nev, 7);
        check(pred == 1, "跨窗口：旧激活事件被淘汰后仍由锚点推断为激活");
        /* 对照：B 清位后（在新窗口内）应推断为非激活 */
        SYSet b3, a3;
        sy_set_init(&b3); sy_set_init(&a3);
        sy_set_add(&b3, sy_f(2, 1, 7, 0, 0));
        sy_set_add(&a3, sy_f(2, 1, 7, 0, 0));
        uint32_t ar[1] = { 7 };
        cc_observe(s, 1, 1, ar, &b3, &a3);
        check(cc_predict(s, ci, s->nev, 7) == 0, "跨窗口：窗口内新的取消事件覆盖旧锚点");
    }
    free(s);
}

/* 8. 三个动作合取：T(x) 需要 A、C、D 三个激活动作都发生 */
static void test_three_conjunction(void) {
    CCStore *s = (CCStore *)calloc(1, sizeof(CCStore));
    cc_init(s);
    unsigned char f1[10], f2[10], f3[10];
    memset(f1, 0, sizeof f1); memset(f2, 0, sizeof f2); memset(f3, 0, sizeof f3);
    unsigned r = 0x2468u;
    for (int t = 0; t < 1200; ++t) {
        r = (unsigned)sdr_mix(r + 1u);
        int o = 1 + (int)(r % 6u);
        int act = (int)((r >> 8) % 7u);
        SYSet bef, aft;
        sy_set_init(&bef);
        sy_set_add(&bef, sy_f(2, 1, (uint32_t)o, 0, 0));
        if (act == 0) f1[o] = 1;
        else if (act == 2) f2[o] = 1;
        else if (act == 3) f3[o] = 1;
        else if (act == 1) { f1[o] = 0; f2[o] = 0; f3[o] = 0; }
        sy_set_init(&aft);
        sy_set_add(&aft, sy_f(2, 1, (uint32_t)o, 0, 0));
        if (act == 6 && f1[o] && f2[o] && f3[o]) sy_set_add(&aft, sy_f(3, 1, (uint32_t)o, 0, 0));
        uint32_t args[1] = { (uint32_t)o };
        cc_observe(s, act, 1, args, &bef, &aft);
    }
    int te = s->nev * 3 / 4;
    int ci = cc_generate(s, 6, 1, 0, te);
    check(ci >= 0, "三动作合取：生成合取概念候选");
    if (ci >= 0) {
        CConcept *c = &s->c[ci];
        printf("  [info] three-conj kind=%d non=%d on=%d,%d,%d off=%d\n",
               c->kind, c->non, c->on_act[0], c->on_act[1], c->on_act[2],
               c->noff ? c->off_act[0] : -1);
        check(c->kind == 1 && c->non == 3, "识别出三个激活动作合取");
        int h = 0, m = 0;
        check(cc_validate(s, ci, te, s->nev, &h, &m), "三动作合取概念验证无遗漏");
    }
    free(s);
}

/* 9. 三步动作序列：A→B→C 才激活 */
static void test_three_sequence(void) {
    CCStore *s = (CCStore *)calloc(1, sizeof(CCStore));
    cc_init(s);
    unsigned char p1[10], p2[10], p3[10];
    memset(p1, 0, sizeof p1); memset(p2, 0, sizeof p2); memset(p3, 0, sizeof p3);
    unsigned r = 0x1357u;
    for (int t = 0; t < 1500; ++t) {
        r = (unsigned)sdr_mix(r + 1u);
        int o = 1 + (int)(r % 6u);
        int act = (int)((r >> 8) % 7u);
        SYSet bef, aft;
        sy_set_init(&bef);
        sy_set_add(&bef, sy_f(2, 1, (uint32_t)o, 0, 0));
        if (act == 0) { p1[o] = 1; p2[o] = 0; p3[o] = 0; }
        else if (act == 2) { if (p1[o]) p2[o] = 1; }
        else if (act == 3) { if (p2[o]) p3[o] = 1; }
        else if (act == 1) { p1[o] = 0; p2[o] = 0; p3[o] = 0; }
        sy_set_init(&aft);
        sy_set_add(&aft, sy_f(2, 1, (uint32_t)o, 0, 0));
        if (act == 6 && p3[o]) sy_set_add(&aft, sy_f(3, 1, (uint32_t)o, 0, 0));
        uint32_t args[1] = { (uint32_t)o };
        cc_observe(s, act, 1, args, &bef, &aft);
    }
    int te = s->nev * 3 / 4;
    int ci = cc_generate(s, 6, 1, 0, te);
    check(ci >= 0, "三步序列：生成序列概念候选");
    if (ci >= 0) {
        CConcept *c = &s->c[ci];
        printf("  [info] three-seq kind=%d len=%d seq=%d,%d,%d off=%d\n",
               c->kind, c->seq_len, c->seq_act[0], c->seq_act[1], c->seq_act[2],
               c->noff ? c->off_act[0] : -1);
        check(c->kind == 2 && c->seq_len == 3, "识别出三步动作序列");
        int h = 0, m = 0;
        check(cc_validate(s, ci, te, s->nev, &h, &m), "三步序列概念验证无遗漏");
    }
    free(s);
}

/* 10. 锚点越界：超出稠密表范围的对象仍能通过稀疏锚点跨窗口推断 */
static void test_anchor_overflow(void) {
    CCStore *s = (CCStore *)calloc(1, sizeof(CCStore));
    cc_init(s);
    unsigned char flag[200];
    memset(flag, 0, sizeof flag);
    unsigned r = 0x9999u;
    for (int t = 0; t < 600; ++t) {
        r = (unsigned)sdr_mix(r + 1u);
        int o = 1 + (int)(r % 6u);
        int act = (int)((r >> 8) % 4u);
        SYSet bef, aft;
        sy_set_init(&bef);
        sy_set_add(&bef, sy_f(2, 1, (uint32_t)o, 0, 0));
        if (act == 0) flag[o] = 1;
        else if (act == 1) flag[o] = 0;
        sy_set_init(&aft);
        sy_set_add(&aft, sy_f(2, 1, (uint32_t)o, 0, 0));
        if (act == 2 && flag[o]) sy_set_add(&aft, sy_f(3, 1, (uint32_t)o, 0, 0));
        uint32_t args[1] = { (uint32_t)o };
        cc_observe(s, act, 1, args, &bef, &aft);
    }
    int ci = cc_generate(s, 2, 1, 0, s->nev);
    check(ci >= 0, "锚点越界：生成概念");
    if (ci >= 0) {
        cc_set_window(s, 16);
        /* 对象 500 超出 CC_MAXOBJ=128：写入稀疏锚点 */
        SYSet bef, aft;
        sy_set_init(&bef); sy_set_init(&aft);
        sy_set_add(&aft, sy_f(2, 1, 500, 0, 0));
        uint32_t args[1] = { 500 };
        cc_observe(s, 0, 1, args, &bef, &aft);
        for (int k = 0; k < CC_MAXEV + 50; ++k) {
            SYSet b2, a2;
            sy_set_init(&b2); sy_set_init(&a2);
            sy_set_add(&b2, sy_f(2, 1, 8, 0, 0));
            sy_set_add(&a2, sy_f(2, 1, 8, 0, 0));
            uint32_t ar[1] = { 8 };
            cc_observe(s, 3, 1, ar, &b2, &a2);
        }
        check(s->n_anchor_sp >= 1, "超出稠密表的对象写入稀疏锚点");
        int pred = cc_predict(s, ci, s->nev, 500);
        check(pred == 1, "越界对象跨窗口仍由稀疏锚点推断为激活");
    }
    free(s);
}

int main(void) {
    printf("== 第五层：自主概念形成 ==\n");
    test_concept_formation();
    test_falsification();
    test_retraction();
    test_baseline();
    test_conjunction();
    test_sequence();
    test_cross_window_anchor();
    test_three_conjunction();
    test_three_sequence();
    test_anchor_overflow();
    if (fails) { printf("FAIL sdr_concept3 (%d)\n", fails); return 1; }
    printf("PASS sdr_concept3\n");
    return 0;
}
