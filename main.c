/* main.c — 入口
 *
 * 语料：原语格式，按空白切分，交给 token_lang.h 的 token_run_names 执行。
 *       [原语:对象] / [原语:连接] 等由解释器执行，不进入图作为内容节点。
 * 模型：model.bin（model_io.h）—— 完整 AI 快照，存盘 / 读盘能力。
 *
 * 用法：见 ::help（调用方式只有一张表 USAGE[]，别在这儿再抄一份；
 *       命令行参数、默认值都在那张表里，抄第二份就是让文档漂移）。
 */
#include "agent.h"
#include "calc.h"       /* §6.798 算术能力（精确有理数；不查表、不背答案） */
#include "units.h"      /* §6.800 单位换算/百分比：表可下沉到图 */
#include "dates.h"      /* §6.804 日期运算（给定明确日期才算；没有时钟就如实说） */
#include "token_lang.h"
#include "lex.h"          /* ASCII 代码词法（线 A ③；`::lex` / `::ascii`） */
#include "model_io.h"
#include "parts.h"      /* §6.569 局部加载：::parts 命令 */
#include "corpus7b.h"   /* §6.711 7B 边分片语料（.c7b）：::parts corpus */
#include "xbrain.h"     /* §6.580 跨脑知识语义：照抄 / 冲突可见 / force */
#include "pred.h"       /* §6.633 谓词（多元关系）：::pred */
#include "rule.h"       /* §6.635 规则即数据 + 有界后向链：::rule / ::prove */
#include "schema_io.h"   /* §7.119 schema 持久化（普通图事实；不改格式） */
#include "claim.h"      /* §6.636 待证：::claim */
#include "arc.h"        /* §6.779 ARC 网格归纳（变换表进图） */
#include <dirent.h>
#include "paper.h"      /* §6.638/§6.678 读论文：::paper（纯文本 + PDF） */
#include "net.h"        /* §6.680 联网检索（默认关）：::net */
#include "tool.h"       /* 外部工具（本地大模型，默认关）：::tool —— 只显示/只记账，不进图 */
#include "v12tool.h"     /* v0.12a：本地结构化工具协议（A4） */
#include "v12constraint.h" /* v0.12a：结构化约束变换（A5） */
#include "v13plan.h"     /* v0.13d：多步工具链 */
#include "web.h"        /* 网页搜索（默认关，复用 ::net 的门）：::web —— 只抽标题/链接/摘要，一律待证 */
#include "english.h"    /* 英语问 ⇒ 英语答（只做是非问；中文不碰） */
#include "symtool.h"    /* §6.988 自省/自修改：::sym */
#include "effect.h"      /* §7.074 P1 效果执行器（schema post 数据） */
#include "induce.h"      /* §7.085 P3 行为归纳（只建议 + 待证） */
#include "sdr_cmd.h"     /* v0.17a：SDR + 联想记忆 */
#include "aip_server.h"  /* v0.17a：本地 OpenAI 兼容 HTTP 服务 */
#include "cmp.h"        /* §7.088 P1 比较/时间线（::cmp） */
#include "path.h"       /* §7.090 类型化路径相似（::pathsim/::pathsig） */
#include "ir.h"         /* §7.097 P4 IR 边界（::ir，只读） */
#include "lang.h"       /* §6.639 语言包：::lang */
#include "sseg.h"       /* §6.965 滑动联想切分：::sseg */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>

/* §6.571 **多智能体在同一个进程里**：一张小表 + 当前是哪一个。
 * 每个脑是独立的 `Agent`（自己的池、自己的修改账、自己的 parts 上下文）；
 * 命令面里 `::brain new/list/use/mods` 就是这张表的操作。
 * 上限 4 个：这是"能同时开几个"，不是"能存几个模型"（存几个看磁盘）。 */
#define AI_MAX_BRAINS 4
static Agent *g_brains[AI_MAX_BRAINS];
static size_t g_nbrains;
static size_t g_curbrain;

/* §6.571/§6.581 在表里找一个位置：**优先填空槽**，都没有且没满就往后排。
 * 返回 -1 = 满了。`new` 和 `fork` 共用这一处（以前 `new` 里内联了一份）。 */
static int brain_alloc_slot(void) {
    for (size_t i = 0; i < g_nbrains; ++i) if (!g_brains[i]) return (int)i;
    if (g_nbrains >= AI_MAX_BRAINS) return -1;
    return (int)g_nbrains++;
}

#define DEFAULT_MODEL "model.bin"

/* 内存态指纹：把整张图滚成一个 FNV 哈希，用来验证 model.bin 存取是否无损。
 * 覆盖 tick、每个符号节点的元数据、每条边的全部字段与端点 id。 */
static uint64_t state_fingerprint(const AI *ai) {
    const TokenPool *p = ai->pool;
    uint64_t h = 1469598103934665603ULL;
    #define MIX(v) do { h ^= (uint64_t)(v); h *= 1099511628211ULL; } while (0)
    MIX(p->current_tick);
    MIX(p->count);
    for (size_t i = 0; i < p->count; ++i) {
        const Token *t = p->tokens[i];
        MIX(t->id);
        if (t->name) { for (const char *s = t->name; *s; ++s) MIX((unsigned char)*s); }
        MIX(t->misses); MIX(t->recent_misses);
        MIX(t->is_category); MIX(t->is_garbage); MIX(t->mem_state);
        MIX(t->birth_tick); MIX(t->last_touch_tick);
        MIX(t->parent ? t->parent->id : TOKEN_ID_NONE);
        MIX(t->next_in_time ? t->next_in_time->id : TOKEN_ID_NONE);
        MIX(t->perspective_of ? t->perspective_of->id : TOKEN_ID_NONE);
        MIX(t->count);
        for (size_t j = 0; j < t->count; ++j) {
            const AssocEntry *e = &token_assocs_ro(t)[j];
            MIX(e->main ? e->main->id : TOKEN_ID_NONE);
            MIX(e->action ? e->action->id : TOKEN_ID_NONE);
            MIX(e->hits); MIX(e->seq); MIX(e->mem_state);
            MIX(e->birth_tick); MIX(e->last_touch_tick);
        }
    }
    #undef MIX
    return h;
}

/* 分维度指纹：定位「加载后哪里不一样」时用 */
static void fingerprint_dims(const AI *ai) {
    const TokenPool *p = ai->pool;
    uint64_t hm = 1469598103934665603ULL, he = hm, hp = hm, hhv = hm;
    #define MIXH(H, v) do { (H) ^= (uint64_t)(v); (H) *= 1099511628211ULL; } while (0)
    for (size_t i = 0; i < p->count; ++i) {
        const Token *t = p->tokens[i];
        MIXH(hm, t->id); MIXH(hm, t->misses); MIXH(hm, t->recent_misses);
        MIXH(hm, t->is_category); MIXH(hm, t->is_garbage); MIXH(hm, t->mem_state);
        MIXH(hm, t->birth_tick); MIXH(hm, t->last_touch_tick);
        MIXH(hm, t->count); MIXH(hm, t->cap); MIXH(hm, t->next_seq);
        if (t->name) for (const char *s = t->name; *s; ++s) MIXH(hm, (unsigned char)*s);
        MIXH(hp, t->parent ? t->parent->id : TOKEN_ID_NONE);
        MIXH(hp, t->next_in_time ? t->next_in_time->id : TOKEN_ID_NONE);
        MIXH(hp, t->perspective_of ? t->perspective_of->id : TOKEN_ID_NONE);
        for (size_t j = 0; j < t->count; ++j) {
            const AssocEntry *e = &token_assocs_ro(t)[j];
            MIXH(he, e->main ? e->main->id : TOKEN_ID_NONE);
            MIXH(he, e->action ? e->action->id : TOKEN_ID_NONE);
            MIXH(he, e->hits); MIXH(he, e->seq); MIXH(he, e->mem_state);
            MIXH(he, e->birth_tick); MIXH(he, e->last_touch_tick);
        }
    }
    #undef MIXH
    printf("[指纹拆解] tick=%llu meta=%016llx edge=%016llx ptr=%016llx vox=%016llx\n",
           (unsigned long long)p->current_tick,
           (unsigned long long)hm, (unsigned long long)he,
           (unsigned long long)hp, (unsigned long long)hhv);
}

/* 逐符号节点 / 逐边指纹，用来 diff 出「到底哪一条不一样」 */
static void fingerprint_all(const AI *ai) {
    const TokenPool *p = ai->pool;
    for (size_t i = 0; i < p->count; ++i) {
        const Token *t = p->tokens[i];
        uint64_t hm = 1469598103934665603ULL, he = hm;
        #define MIXH(H, v) do { (H) ^= (uint64_t)(v); (H) *= 1099511628211ULL; } while (0)
        MIXH(hm, t->id); MIXH(hm, t->misses); MIXH(hm, t->recent_misses);
        MIXH(hm, t->is_category); MIXH(hm, t->is_garbage); MIXH(hm, t->mem_state);
        MIXH(hm, t->birth_tick); MIXH(hm, t->last_touch_tick);
        MIXH(hm, t->count); MIXH(hm, t->cap); MIXH(hm, t->next_seq);
        if (t->name) for (const char *s = t->name; *s; ++s) MIXH(hm, (unsigned char)*s);
        for (size_t j = 0; j < t->count; ++j) {
            const AssocEntry *e = &token_assocs_ro(t)[j];
            MIXH(he, e->main ? e->main->id : TOKEN_ID_NONE);
            MIXH(he, e->action ? e->action->id : TOKEN_ID_NONE);
            MIXH(he, e->hits); MIXH(he, e->seq); MIXH(he, e->mem_state);
            MIXH(he, e->birth_tick); MIXH(he, e->last_touch_tick);
        }
        #undef MIXH
        printf("T%zu\t%016llx\t%016llx\t%u\t%u\t%s\n", i,
               (unsigned long long)hm, (unsigned long long)he,
               (unsigned)t->cap, (unsigned)t->count, t->name ? t->name : "(无名)");
    }
}

/* 数全池的边（只读） */
static size_t ai_stats_edges(const AI *ai) {
    size_t na = 0;
    for (size_t i = 0; i < ai->pool->count; ++i)
        na += ai->pool->tokens[i]->count;
    return na;
}

/* 只读查找：按名字找符号节点，不改图 */
static const Token *find_token_const(const TokenPool *p, const char *name) {
    if (!p || !name) return NULL;
    for (size_t i = 0; i < p->count; ++i) {
        const Token *t = p->tokens[i];
        if (!t->is_garbage && t->name && strcmp(t->name, name) == 0) return t;
    }
    return NULL;
}

/* ============================ 原语层 → 符号节点行为 ============================
 *
 * 原语栈机（token_lang.h）不认识 AI、也不许直接改图；它只把「行为编号 + 操作数」
 * 交给宿主。这里就是**唯一**的宿主实现：编号 → 行为名走 `TOKEN_OPS[]`
 * （行为名只写在 micro.h 那张表里一处），再走 `token_op_run` → 安全内核。
 * 编号与行为的对应由 tools/optest.c 钉着（改了 TOKEN_OPS 的顺序那里当场变红）。 */
static int interp_op_host(void *user, InterpOpKind op, char *const *args, size_t n) {
    AI *ai = (AI *)user;
    if (!ai || (int)op < 0 || op >= IPOP_N) return -1;
    const char *name = TOKEN_OPS[op].name;
    if (!name) return -1;
    char note[240];
    int got = token_op_run(ai, name, args, n, note, sizeof note);
    if (got < 0) printf("[原语 %s 没跑成] %s\n", name, note);
    else         printf("[原语 %s] %s\n", name, note);
    return got;
}

/* 读一行原语，把它当作程序执行。
 * 例：[原语:对象] 猫 [原语:对象] 动物 [原语:连接]
 * 执行后：图里多一条 猫 → 动物 的直接边，没有中间原语节点。
 *
 * 整行交给 ai_tokenize：它把 [原语:…] 当整体、正文按「池里认识的词」最长匹配。
 * 这样语料里的词和用户输入切出来的词**必然是同一个符号节点**，不会错位。 */
static size_t g_corpus_check_bad = 0;   /* 语料行校验拦下几行（§6.80，只统计 + 只报前 5 条） */

static void learn_primitive_line(AI *ai, const char *line) {
    if (!ai || !line) return;

    size_t n = 0;
    char **words = ai_tokenize(ai, line, &n);
    if (!words || n == 0) { ai_free_words(words, n); return; }

    const char **names = (const char **)malloc(n * sizeof *names);
    if (!names) { ai_free_words(words, n); return; }
    size_t m = 0;
    for (size_t i = 0; i < n; ++i)
        if (words[i][0]) names[m++] = words[i];

    if (m > 0) {
        /* 两件事都要做：
         *  ① token_observe_names —— 把整行的 n-gram 序列（含 [对话:结束] 这类标记）
         *     记成边。解释器只会「执行」原语，不会记录它，缺了这步收句标记就没有入边。
         *  ② token_run_names —— 让原语真正生效（建 猫→动物 这种直接边）。 */
        token_observe_names(ai->pool, names, m, 5);   /* 窗口 5：让「回复内部词序」有更多可学/可打角色的转移 */
        /* **语料行的原语校验**（§6.80）：`::asm check on`（默认关）时，语料里的原语行
         * 也先干跑校验一遍 —— 认「未知原语名 / 括号不配对 / 操作数不够 / 如果-结束不配对」，
         * 没过就**这一行不执行**（但观察遍已经走过：词还是学到的）。
         * 为什么要有：语料是"写一次、跑很多遍"的东西，坏行会静默地什么都不做。 */
        if (ai->asm_check_on) {
            TokenCheck ck;
            token_check_program((const char *const *)names, m, &ck);
            if (ck.n_err) {
                g_corpus_check_bad++;
                if (g_corpus_check_bad <= 5) {
                    printf("[语料校验] 第 %zu 行有 %d 个问题，这一行**不执行**：",
                           ai->pool->current_tick + 1, ck.n_err);
                    for (size_t q = 0; q < ck.n_show && q < 2; ++q)
                        printf(" 「%s」：%s；", ck.err[q].at ? ck.err[q].at : "?",
                               ck.err[q].msg);
                    printf("\n");
                }
                ai->n_learned += m;
                ai->pool->current_tick++;
                ai_free_words(words, n);
                return;
            }
        }
        token_run_names_ctx(ai->pool, names, m, interp_op_host, ai);
        ai->n_learned += m;
        ai->pool->current_tick++;       /* 让 birth_tick 随语料推进 */

        /* 语料里的分隔符就是「输入 / 回复」的边界：把 尾词→分割 和 分割→回复首词
         * 这两条主干边顶重，让它成为从输入尾词出去时最可能被选中的一条。 */
        for (size_t i = 0; i < m; ++i) {
            if (strcmp(names[i], AI_DIALOG_SPLIT_NAME) != 0) continue;
            Token *tail = (i > 0) ? pool_token_intern(ai->pool, names[i - 1]) : NULL;
            Token *head = (i + 1 < m) ? pool_token_intern(ai->pool, names[i + 1]) : NULL;
            ai_boost_reply_bridge(ai, tail, head);
        }
    }
    free(names);
    ai_free_words(words, n);
}

/* 回复槽强化 —— 让生成的句子真的沿着学过的回复走。
 *
 * 语料里 `[原语:对象] A [原语:连接] [原语:对象] B [原语:连接]`：A 段是「输入」、
 * B 段是「回复」。只靠共现学出来的边会把「回复内部的词序」和随便什么共现同等对待，
 * 游走很快漂到「我 / 喜欢 / 不喜欢」这类高频词上（表现为答非所问）。
 * 这里把 B 段内部每一对相邻词多顶 48 次；普通共现边的 hits 是个位数，
 * 于是从回复首词出发时，「走学过的回复」的概率远高于漂移。 */
#define REPLY_SLOT_BOOST 12

/* 解析 "[话题:N]" 行。就地做，不引额外函数 —— 之前用 strncmp 的版本在
 * GCC 下把行首字面量优化成了别的东西，判定始终失败（本轮踩过的坑）。 */
static void reinforce_reply_slots(AI *ai, const char *path, size_t abstraction_interval) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[4096];
    size_t done = 0;
    uint8_t cur_topic = ASSOC_TOPIC_NONE;
    while (fgets(line, sizeof line, f)) {
        size_t len = strlen(line);
        if (len && line[len-1] == '\n') line[len-1] = 0;
        if (!line[0]) continue;

        {   /* 显式话题标注：之后的行都属于这个话题，直到下一个标注 */
            if (line[0] == '[' &&
                strncmp(line + 1, "\xe8\xaf\x9d\xe9\xa2\x98:", 7) == 0) {
                char *endp = NULL;
                long v = strtol(line + 8, &endp, 10);
                if (endp && *endp == ']' && v >= 0 && v <= 255) {
                    cur_topic = (uint8_t)v;
                    continue;
                }
            }
        }

        size_t n = 0;
        /* 语料行里只有 [原语:对象]/[对话:结束]/[话题:N] 这些已知标记；不含标记、
         * 也不含中文的行（比如空行/纯 ASCII 调试行）在 reinforce 里不会产生任何
         * 段（段必须从 [原语:对象] 开始），直接跳过 —— 省掉整份语料的重分词。
         * 这是**纯跳过**：这些行在下面循环里一个边都不会打。 */
        if (!strstr(line, "[原语:对象]") && !strstr(line, "[对话:结束]"))
            continue;
        char **words = ai_tokenize(ai, line, &n);
        if (!words || n == 0) { ai_free_words(words, n); continue; }

        /* 按「段」收集符号节点，再给段内所有 n-gram 转移打角色标签。
         * 段 = 紧跟 [原语:对象] 之后的内容词；遇到任何其他 [原语:*] 收尾。
         * 窗口和 token_observe_names 完全一致，
         * 保证「观察到的边」和「打上角色的边」是同一批。 */
        Token *seg[256];
        size_t seg_n = 0;
        int in_seg = 0;
        Token *prev_tail = NULL;    /* 上一段的最后一个内容词 */
        Token *prev_seg[AI_MAX_SENT];
        size_t prev_seg_n = 0;      /* 上一段的完整内容词序列（整句检索用） */
        int prev_was_obj = 0;       /* 上一段是不是 [原语:对象] 段 */
        int seg_is_obj = 0;         /* 当前这一段是不是 [原语:对象] 段 */

        for (size_t i = 0; i <= n; ++i) {
            int at_end = (i == n);
            int is_marker = (!at_end && words[i][0] == '[');

            if (at_end || is_marker) {
                /* 这一段是不是被 [对话:结束] 正常收尾？
                 * 必须在冲刷之前判定 —— 冲刷发生在处理这个标记之前，
                 * 等到底下再置位就已经来不及了。 */
                /* 把结尾的 [对话:结束] 摘掉：它不参与句尾模式的计数 */
                size_t plen = seg_n;
                while (plen > 0 && ai_is_reply_end(seg[plen - 1])) plen--;

                if (in_seg && plen > 0) {
                    /* ① 段内转移：窗口和 token_observe_names 一致。
                     *    每条边同时带上「离句尾还有几个词」的句尾模式，
                     *    生成时据此知道该收尾了。 */
                    for (size_t a = 0; a + 1 < plen; ++a) {
                        size_t rest = plen - 1 - a;
                        uint8_t pat = (rest == 0) ? ASSOC_PAT_TAIL0
                                    : (rest == 1) ? ASSOC_PAT_TAIL1
                                                  : ASSOC_PAT_TAIL2P;
                        size_t e2 = a + 5;
                        if (e2 > plen) e2 = plen;
                        for (size_t b = a + 1; b < e2; ++b)
                            if (seg[a] != seg[b])
                                token_tag_full(seg[a], seg[b], ASSOC_ROLE_REPLY,
                                               cur_topic, pat, REPLY_SLOT_BOOST);
                    }
                    /* ② 跨段主干：输入尾词 → 回复首词。
                     *    这是「接话」的入口 —— 从输入尾词出发时角色寄存器还是 NONE，
                     *    只有这条边也打成回复角色，游走才会一步跨进回复段，
                     *    而不是被语料别处的高频共现带走。 */
                    if (prev_tail && prev_tail != seg[0])
                        token_tag_role_topic(prev_tail, seg[0], ASSOC_ROLE_REPLY,
                                             cur_topic, REPLY_SLOT_BOOST);
                }
                {   /* 记下这一段的尾词（跳过结束标记），供下一段做跨段主干 */
                    Token *last = NULL;
                    for (size_t a = 0; a < plen; ++a)
                        if (!ai_is_reply_end(seg[a])) last = seg[a];
                    if (last) prev_tail = last;
                }
                /* 整句对：(上一段内容词, 这一段内容词)。
                 * 语料是「输入段 [对话:结束] 回复段」的线性结构，
                 * 所以相邻两段正好构成「输入 → 回复」。 */
                int cur_is_obj = seg_is_obj;
                /* 只把「两头都被 [对话:结束] 正常收尾的对象段」配成对。
                 * seed_full 里大量 [原语:对象] … [原语:对象] … [原语:分割] 的
                 * 片段不是一问一答，配进去会污染检索库（实测会检索出
                 * 「你好 → 朋友」这种边片段）。 */
                /* 只用「被显式话题标注过的块」里的相邻段做检索库。
                 * 这比纠缠「段有没有被 [对话:结束] 收尾」的布尔标记可靠得多：
                 * 话题块就是生成器里写死的「一问一答」，边界天然正确；
                 * seed_full / generated 没有话题标注，直接不参与。 */
                if (plen > 0 && prev_seg_n > 0 && prev_was_obj && cur_is_obj &&
                    cur_topic != ASSOC_TOPIC_NONE) {
                    size_t cn = plen > AI_MAX_SENT ? AI_MAX_SENT : plen;
                    ai_sent_add(ai, prev_seg, prev_seg_n, seg, cn, cur_topic);
                }
                if (getenv("PAIRDBG")) fprintf(stderr, "FLUSH plen=%zu prev_n=%zu prevobj=%d curobj=%d pairs=%zu\n", plen, prev_seg_n, prev_was_obj, cur_is_obj, ai->pairs_n);
                /* 只有 [原语:对象] 段才是「一句完整的话」；其它段（[原语:连接]
                 * 这类）会把链断开，免得把不相关的片段配成对。 */
                if (plen > 0 && cur_is_obj) {
                    size_t cn = plen > AI_MAX_SENT ? AI_MAX_SENT : plen;
                    memcpy(prev_seg, seg, cn * sizeof *prev_seg);
                    prev_seg_n = cn;
                    prev_was_obj = 1;
                } else if (plen > 0) {
                    prev_seg_n = 0;
                    prev_was_obj = 0;
                }
                seg_n = 0;
                if (at_end) break;

                if (strcmp(words[i], "[原语:对象]") == 0) {
                    in_seg = 1;
                    seg_is_obj = 1;
                } else if (strcmp(words[i], AI_REPLY_END_NAME) == 0) {
                    /* 结束标记要作为段的最后一个位置参与打标，
                     * 这样「最后一词 → 结束标记」也有回复角色（收句靠它）。 */
                    if (in_seg) {
                        Token *end = pool_token_intern(ai->pool, words[i]);
                        if (end && seg_n < 256) seg[seg_n++] = end;
                    }
                    in_seg = 0;
                    seg_is_obj = 0;
                } else {
                    in_seg = 0;
                    seg_is_obj = 0;
                }
                continue;
            }

            Token *t = pool_token_intern(ai->pool, words[i]);
            if (!t) continue;
            /* 话题投票表：话题块里出现过的词都记下，生成时用来给输入投票选话题 */
            if (cur_topic != ASSOC_TOPIC_NONE) ai_topic_vote(ai, cur_topic, t);
            if (!in_seg) continue;
            if (seg_n < 256) seg[seg_n++] = t;
        }
        ai_free_words(words, n);
        (void)done; (void)abstraction_interval;
    }
    fclose(f);

}

/* 把抽象形成跑到不动点。
 * ai_form_abstractions 每次最多建 3 个类别，所以「调用几次」直接决定最终抽象数
 * （实测同一份语料 55 vs 67）。训练收尾和读盘收尾都跑这个，两条路径才会落到
 * 同一个不动点，加载后的行为才与原地训练一致。 */
static void stabilize_abstractions(AI *ai, size_t max_rounds) {
    if (!ai) return;
    size_t prev = ai->n_abstractions;
    for (size_t i = 0; i < max_rounds; ++i) {
        ai_form_abstractions(ai);
        if (ai->n_abstractions == prev) return;
        prev = ai->n_abstractions;
    }
}

/* 训练收尾计时（AIP_TRAINDBG=1 才打印；默认关，行为不变）。 */
static double train_now_s(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0.0;
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}
static int train_dbg_on(void) {
    const char *e = getenv("AIP_TRAINDBG");
    return e && e[0] == '1';
}

/* 训练收尾护栏：图太大时跳过抽象形成 / emb（默认 200000 节点；环境变量优先于 policy）。
 * 为什么：5.65M 节点的知识图做 stabilize_abstractions 要建全图倒排、emb 的 acc 要
 * n*1024*4 字节（约 23GB）⇒ 必 OOM。小图（model.bin / 100k / 1M / 10M 合成模型
 * 均约 2k 节点）完全不受影响。0 = 不限制（显式关闭护栏）。 */
static long aip_train_limit(const char *env, const char *key, long def) {
    const char *e = getenv(env);
    if (e && *e) {
        char *end = NULL;
        long v = strtol(e, &end, 10);
        if (end && end != e) return v;
    }
    return aip_policy_int(key, def);
}

/* §7.154 退出释放策略：超大图逐节点 free 要 6 s 以上（5.65M 节点实测），而正常进程
 * 退出时 OS 会回收内存。这里给小图保留完整释放（换脑/测试/工具语义不变），大图
 * 跳过逐节点 free；ASan/LSan 下**强制完整释放**（否则泄漏报告会红），
 * `AIP_FREE_AT_EXIT=1` 也可强制释放。0 = 不限制（永远完整释放）。 */
static long aip_exit_free_limit(void) {
    return aip_train_limit("AIP_EXIT_FREE_MAX_NODES", "exit_free_max_nodes", 200000);
}
static int aip_exit_free_forced(void) {
    const char *e = getenv("AIP_FREE_AT_EXIT");
    if (e && e[0] == '1') return 1;
#if defined(__SANITIZE_ADDRESS__)
    return 1;
#endif
    return 0;
}

/* 训练收尾（两条训练路径共用；顺序与 model_io.h 读盘收尾一致）。
 * 分段计时只在 AIP_TRAINDBG=1 时写 stderr，不改变任何结果。 */
static void train_finalize(AI *ai, const char *path) {
    int dbg = train_dbg_on();
    double t0 = dbg ? train_now_s() : 0.0, t;
    reinforce_reply_slots(ai, path, 2000);
    if (dbg) { t = train_now_s(); fprintf(stderr, "[traindbg] reinforce %.3fs\n", t - t0); t0 = t; }
    rel_names_intern(ai);               /* 关系词先进词池 */
    relations_load(ai, "relations.txt"); /* 静态关系知识（对话里学的那些在模型里） */
    relprops_load(ai, "relprops.txt");  /* 谓词代数（数据：传递/对称/逆/继承/谓词同义） */
    rel_excl_build(ai);                 /* 「独占」由数据量出来 */
    frames_load(ai, "frames.txt");
    if (dbg) { t = train_now_s(); fprintf(stderr, "[traindbg] relations+frames %.3fs\n", t - t0); t0 = t; }
    long abs_cap = aip_train_limit("AIP_TRAIN_ABS_MAX_NODES", "train_abs_max_nodes", 200000);
    if (abs_cap > 0 && ai->pool && (long)ai->pool->count > abs_cap) {
        printf("[训练收尾] 符号节点 %zu > 抽象形成上限 %ld，跳过 stabilize_abstractions\n",
               ai->pool->count, abs_cap);
    } else {
        stabilize_abstractions(ai, 2000);   /* 最后一个会造词/加边的步骤 */
    }
    if (dbg) { t = train_now_s(); fprintf(stderr, "[traindbg] abstractions %.3fs (n=%zu)\n", t - t0, ai->n_abstractions); t0 = t; }
    /* ⚠ 三个派生层（emb / 槽类 / idf）必须排在**所有改图的步骤之后**，
     *   而且与 model_io.h 的装载收尾顺序完全一致 —— 它们都是「从最终的图现算」。
     *   早算一步 = 算在旧的图上：存盘存的是最终的图，读盘时又按最终的图重算，
     *   两边的派生层就不一样了。
     *   ① idf 还额外按当时的 pool->count 分配数组，早算会让后造的词越界读堆内存
     *      （拿到地址相关的垃圾浮点 → 联想链都不一样，实测差 50 个词）；
     *   ② emb 早算的症状更隐蔽：词池逐字节相同，但 810 个符号节点的 emb 不同。 */
    long emb_cap = aip_train_limit("AIP_TRAIN_EMB_MAX_NODES", "train_emb_max_nodes", 200000);
    if (emb_cap > 0 && ai->pool && (long)ai->pool->count > emb_cap) {
        ai->emb_deferred = 0; ai->emb_ready = 0; ai->emb_building = 0;
        printf("[训练收尾] 符号节点 %zu > emb 上限 %ld，跳过 emb\n", ai->pool->count, emb_cap);
    } else {
        ai_embed_build(ai);           /* 分布式表示：从最终的图现算一遍 */
    }
    if (dbg) { t = train_now_s(); fprintf(stderr, "[traindbg] emb %.3fs\n", t - t0); t0 = t; }
    ai_slots_build(ai);
    ai_idf_rebuild(ai);
    if (dbg) { t = train_now_s(); fprintf(stderr, "[traindbg] slots+idf %.3fs\n", t - t0); }
}

/* 用整份语料训练。返回成功读入的行数。 */
static size_t train_on_corpus(AI *ai, const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "打不开 %s\n", path); return 0; }
    char line[4096];
    size_t n = 0;
    while (fgets(line, sizeof line, f)) {
        size_t len = strlen(line);
        if (len && line[len-1] == '\n') line[len-1] = 0;
        if (line[0]) { learn_primitive_line(ai, line); n++; }
    }
    fclose(f);
    train_finalize(ai, path);
    printf("[预训练: %zu 行]\n", n);
    return n;
}

/* 批量训练：语料一次性灌完，并按行数周期内联做「巩固 + 抽象 + 睡眠回放」。
 * 原来这三件事挂在交互循环的「空闲睡眠」上，纯烧语料时永远不触发，
 * 训练出来的图就是很稀疏的初始态。这里按语料行确定性推进。 */
static void train_corpus_batch(AI *ai, const char *path, size_t interval) {
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "打不开 %s\n", path); return; }
    if (interval == 0) interval = 200;

    char line[4096];
    size_t n = 0, next_report = 1;
    for (;;) {
        if (!fgets(line, sizeof line, f)) break;
        size_t len = strlen(line);
        if (len && line[len-1] == '\n') line[len-1] = 0;
        if (!line[0]) continue;
        learn_primitive_line(ai, line);
        n++;

        if (n % interval) continue;
        ai->turns = n;

        /* 1 启发式巩固：按 hits 重排每个符号节点的边，再整体衰减 */
        for (size_t i = 0; i < ai->pool->count; ++i) {
            Token *t = ai->pool->tokens[i];
            if (t->is_garbage || t->count == 0) continue;
            token_consolidate(t);
            token_decay_hits(t, ai->decay_factor);
        }
        /* 3 睡眠回放：把这一段轨迹按 0.9/0.1/深度 6 再扩散一遍 */
        size_t k = ai->trace_n < 32 ? ai->trace_n : 32;
        for (size_t i = 0; i < k; ++i) {
            Token *t = ai->trace[i];
            if (!t || t->is_garbage) continue;
            ActivateCtx act;
            activate_ctx_init(&act, 0.9f, 0.1f, 6);
            act.max_visits = ai->sleep_max_visits ? ai->sleep_max_visits : AI_SLEEP_MAX_VISITS;
            /* §6.135：没有这个上限，这条回放（深度 6）永远跑不完 */
            token_activate_from(t, NULL, 0, 0.9f, &act);
            ai->n_sleep_visits += act.n_visits;
            ai->n_sleep_cuts   += act.n_cut;
            activate_ctx_free(&act);
        }
        ai->n_sleeps++;
        ai->inner.fatigue = 0.0f;
        ai->trace_n = 0;
        ai->sleep_target = 0;
        ai->sleep_cursor = 0;
        ai->sleep_in_abstraction = 0;
        /* 4 遗忘 */
        if (ai->gc.gc_interval && (n % (interval * ai->gc.gc_interval) == 0))
            ai_gc(ai);

        while (n >= next_report * 5000) {
            fprintf(stderr, "  ... %zu 行  符号节点=%zu 边=%zu 抽象=%zu 睡眠=%zu\n",
                    n, ai->pool->count, ai_stats_edges(ai),
                    ai->n_abstractions, ai->n_sleeps);
            next_report++;
        }
    }
    fclose(f);
    train_finalize(ai, path);
    printf("[批量训练: %zu 行；睡眠回放 %zu 次，抽象 %zu 个]\n",
           n, ai->n_sleeps, ai->n_abstractions);
}

static int file_exists(const char *p) {
    struct stat st;
    return p && stat(p, &st) == 0 && S_ISREG(st.st_mode);
}


/* ============================ 元命令表 ============================
 *
 * **命令名、别名、参数形状、帮助文字只在这张表里写一次。**
 * 以前它们写了两份：派发链一份（五十个 if）、::help 一份 —— 两份会漂移，
 * 症状是「帮助里有的命令其实不认」或反过来。
 * 现在：
 *   · 派发先查表拿到 id，再 switch(id) —— switch 里**没有字符串**；
 *   · ::help 由这张表生成（连分组标题都是表的 group 列）；
 *   · 表里有而 switch 里漏了的情况，default 分支当场报出来（自检）；
 *   · tests/cmdtable.sh 把帮助里列出的每条命令都真的打一遍，确认都认。
 * 加一条命令 = 表里加一行 + switch 里写它的行为（行为是代码，没法进表）。
 *
 * 参数形状 CARG_*：NONE 不收参数（给了报用法）/ OPT 可选 / REQ 必需（缺了报用法）。
 * 帮助文字里的 %M 会替换成 DEFAULT_MODEL，免得默认文件名写死在两处。 */
typedef enum {
    CMD_HELP,
    CMD_STATS,
    CMD_SAVE,
    CMD_LOAD,
    CMD_TRAIN,
    CMD_BATCH,
    CMD_GEN,
    CMD_THINK,
    CMD_FREE,
    CMD_WALK,
    CMD_FRAMEGATE,
    CMD_COIN,
    CMD_SEG,
    CMD_SSEG,
    CMD_SYM,
    CMD_ATT,
    CMD_STUDY,
    CMD_AUTO,
    CMD_UNSOLVED,
    CMD_CONFLICT,
    CMD_RECENT,
    CMD_KNOW,
    CMD_CHAIN,
    CMD_GAP,
    CMD_PLAN,
    CMD_RELBEH,
    CMD_CONCEPT,
    CMD_LEXEME,
    CMD_SENSE,
    CMD_UTTER,
    CMD_FORM,
    CMD_BYTES,
    CMD_MERGE,
    CMD_CONSTRUCT,
    CMD_QUANT,
    CMD_NEG,
    CMD_DIM,
    CMD_REALIZE,
    CMD_LINEAR,
    CMD_DISCOURSE,
    CMD_SCORE,
    CMD_SEMAUDIT,
    CMD_EPISODE,
    CMD_GCORE,
    CMD_GPAT,
    CMD_GRW,
    CMD_GPROOF,
    CMD_GSEARCH,
    CMD_GADAPT,
    CMD_GCOMPOSE,
    CMD_GALG,
    CMD_GCONT,
    CMD_GXMODAL,
    CMD_GSCALE,
    CMD_GMETA,
    CMD_GGENERAL,
    CMD_GUTM,
    CMD_GMIGRATE,
    CMD_MIND,
    CMD_DID,
    CMD_TRACE,
    CMD_INTROSPECT,
    CMD_GNEED,
    CMD_GQUAD,
    CMD_V12TOOL,
    CMD_V12CON,
    CMD_UTERM,
    CMD_UPROVE,
    CMD_GPLAN,
    CMD_GTRANSFER,
    CMD_GEMERGE,
    CMD_GUNIFY,
    CMD_ULAB,
    CMD_GTERM,
    CMD_GSELF,
    CMD_GIMPROVE,
    CMD_GANYTIME,
    CMD_GREL11,
    CMD_GMACHINE,
    CMD_GLIST,
    CMD_GGRAMMAR,
    CMD_GNAT,
    CMD_GTSEARCH,
    CMD_GFOL,
    CMD_GHORN,
    CMD_GSLD,
    CMD_GRES,
    CMD_GLEARN,
    CMD_GSDR,
    CMD_GBRIDGE,
    CMD_RELEASECHECK,
    CMD_OLDMODEL,
    CMD_CHARP95,
    CMD_SUITEAUDIT,
    CMD_BLINDCALIB,
    CMD_RELEASETAGS,
    CMD_ASSERTAUDIT,
    CMD_EFFECT,
    CMD_ROLECHECK,
    CMD_SISPLIT,
    CMD_RELDYN,
    CMD_INDUCE,
    CMD_SELFTEST,
    CMD_SELF,
    CMD_RELAY,
    CMD_FALL,
    CMD_COT,
    CMD_HYPO,
    CMD_WORLD,
    CMD_VIEW,
    CMD_DER,
    CMD_STYLE,
    CMD_REL,
    CMD_WHY,
    CMD_RELINFER,
    CMD_RELNAT,
    CMD_SEGREPORT,
    CMD_VERIFYWRITES,
    CMD_REVISE,             /* 观测改口语义开关（默认开） */
    CMD_ASKBACK,            /* §6.168/§6.172 追问回话（默认关） */
    CMD_NATCOIN,            /* §6.173 自然说法里的新词（默认关） */
    CMD_ASKCONFLICT,        /* §6.594 学到冲突时问不问"要改吗"（默认问） */
    CMD_LOCATIVE,           /* §6.596 地点学习（A V 在 B ⇒ A 在 B）开关 */
    CMD_CONTRADICT,         /* §6.602 全图扫一遍：独占关系里"互不包含"的矛盾（只报不改） */
    CMD_SOLVE,              /* §6.758 排除法求解（约束推理：糖果题这类） */
    CMD_LAW,                /* §6.760 通用逻辑律进图（::law unique 吃）—— ⚠ 不能叫 rule：已有 ::rule 是前向链规则 */
    CMD_FRAMESYNC,          /* §6.768 帧：内存里的 FrameSet 与图里的帧事实是否等价 */
    CMD_ARC,                /* §6.779 ARC 网格归纳：变换表进图（可用/停用是图上的事实），C 只执行 */
    CMD_PARAPHRASE,         /* §6.781 说法归一：内置说法表是一份数据，`::paraphrase sync` 把它写进图（同义边） */
    CMD_PATTERN,            /* §6.797 引导语/没听懂两张说法表从图里补（`::pattern sync` 把文件里的写进图） */
    CMD_CALC,               /* §6.798 算术：::calc 3+4 / 「2 的 10 次方」/「从 1 加到 100」 */
    CMD_UNIT,               /* §6.800 单位换算表进图：::unit sync/list */
    CMD_FREESYM,            /* §6.770 自由图符号（可命名/可回收/可稀疏激活）—— 不与已有 ::free（自由联想）撞名 */
    CMD_OP,                 /* 符号节点行为（图操作）：接线 / 插词 / 回收临时 */
    CMD_PREMISE,            /* 问：这两个词之间的前提符号节点是什么 */
    CMD_PREMISEOUT,         /* 前提说明是否追加进答复（默认关） */
    CMD_NOTEPAD,            /* AI 自己用记事本：写草稿 / 什么时候发送 */
    CMD_SRC,                /* 来源账：这条知识是哪来的（基准/观测/推论/他说的/假设） */
    CMD_TRIGGERS,           /* 对话触发：有哪几种说法能直接干活 */
    CMD_TRUST,              /* 逐条可信度是否参与判定（默认关） */
    CMD_PRED,               /* §6.633 谓词（多元关系）：list / make / show */
    CMD_REWARD,             /* §6.634 奖励：看/清零/开关"更谨慎" */
    CMD_RULE,               /* §6.635 规则：list / add */
    CMD_PROVE,              /* §6.635 证明：::prove 名字 参数… */
    CMD_SEARCH,             /* §7.087 有界证明搜索（步数/代价预算） */
    CMD_CMP,                /* §7.088 比较/时间线 */
    CMD_PATHSIM,            /* §7.090 类型化路径相似 */
    CMD_PATHSIG,            /* §7.090 列出词的路径签名 */
    CMD_CLAIM,              /* §6.636 待证：list / accept N / reject N */
    CMD_PAPER,              /* §6.638 读论文（离线）：read <文件> / list */
    CMD_LANG,               /* §6.639 语言包：list / load <code> / current / off */
    CMD_NET,                /* §6.680 联网检索（默认关）：status/on/off/search/get/log */
    CMD_TOOL,               /* 外部工具（本地大模型，默认关）：set/on/off/ask/log —— 答复不进图 */
    CMD_ASK,                /* §6.917 干活时的外部顾问：先搜索、再问大模型（默认关，复用 ::tool 配置） */
    CMD_WHYFOR,             /* §6.919 理由层：这个对象为什么可信（理由/证据/原因） */
    CMD_CURIOUS,            /* §6.927 好奇心队列：不会的题先进队列，再按需搜索/问 */
    CMD_WEB,                /* 网页搜索（复用 ::net 的开关/白名单）：search/parse —— 结果一律待证 */
    CMD_PREMHOLD,           /* 前提成立的判据档：说到的（默认）/ 够得着 / 有据 */
    CMD_WGATE,              /* 写入分级闸门：情境层的随口一说要不要落库 */
    CMD_DRIVE,              /* 驱动参与决策：耦合表 + 当前生效的修正 */
    CMD_ACT,                /* 受审的外部执行 + 写文件（默认关） */
    CMD_CODE,               /* 写-跑-看错-改 的机械闭环（降级版） */
    CMD_ORDER,
    CMD_FEAT,
    CMD_TSET,
    CMD_CHAR,              /* 时间顺序：谁先出现 */
    CMD_NEAR,
    CMD_ANALOGY,
    CMD_PATHBENCH,          /* §7.096 路径 p95 压测/剪枝 */
    CMD_IR,                 /* §7.097 IR 边界（只读对照） */
    CMD_IRPARITY,           /* §7.098 IR 双跑对照 */
    CMD_IRFRONT,            /* §7.101 IR 前置统计 */
    CMD_SISMIGRATE,         /* §7.109 属于拆分迁移 */
    CMD_PLANFWD,            /* §7.111 前向状态空间规划 */
    CMD_PATHINDEX,          /* §7.112 倒排路径索引 */
    CMD_SCHEMA,             /* §7.119 schema 持久化 */
    CMD_TOKENS,
    CMD_EXCL,
    CMD_FRAMES,
    CMD_OTHERS,
    CMD_PRIMS,
    CMD_PROC,                /* 过程记号：看一个过程的步骤/调用/回边（第 9 条 ①②） */
    CMD_GC,
    CMD_ASM,
    CMD_LEX,                /* ASCII 代码词法：看一眼切成哪些符号节点 + 往返判据 */
    CMD_ASCII,              /* 把代码词法接进代码通道（默认关） */
    CMD_LEARN,
    CMD_TEACH,               /* §6.159 显式教学：教一条关系事实（允许新词，当场造词） */
    CMD_INGEST,              /* §6.699 批量导入：每行 `主体\t关系\t客体`（TAB 分隔，客体里可以有空格）*/
    CMD_EDGES,
    CMD_QUIT,
    CMD_DELIB,
    CMD_PENDING,
    CMD_THINKRUN,
    CMD_THINKOUT,
    CMD_THINKLEARN,
    CMD_THINKCACHE,
    CMD_THINKBUDGET,
    CMD_THINKOBJ,           /* N1：思考对象（`[思考:N]`，内存对象 + 复核） */
    CMD_IDLE,               /* N4：空闲思考（只读；自己从 [自问:…] 里挑一个问题） */
    CMD_SELFGOAL,           /* §6.129 目标自建（从「我自己老没底」里立目标；默认关） */
    CMD_DIRTY,              /* §6.139 脏思考检查器（输出连续重复 ⇒ 截停；默认开） */
    CMD_NARRATE,            /* §6.141 叙事：看最近一次 / `now` 当场来一次（显形） */
    CMD_DRIFT,              /* §6.141 漂移：看计数与最近一次 / `now` 当场采一次 */
    CMD_THINKREDO,          /* N3：回溯 + 在线修订（默认关） */
    CMD_MOD,
    CMD_SAFE,
    CMD_PATCH,
    CMD_FINGERPRINT,
    CMD_FPALL,
    CMD_FPONE,
    CMD_PAIRS,
    CMD_TOPICS,
    CMD_POOLDUMP,
    CMD_DERIVEDUMP,
    CMD_REVCHECK,
    CMD_WTRACE,
    CMD_MODS,               /* §6.568 本智能体自己的修改账（B 腿） */
    CMD_PARTS,              /* §6.569 局部加载：save/attach/detach/stats/evict */
    CMD_BRAIN,              /* §6.571 多智能体：new/list/use/mods */
    CMD_NONE
} CmdId;

typedef enum { CARG_NONE = 0, CARG_OPT, CARG_REQ } CmdArgKind;

typedef struct {
    const char *name;
    const char *alias;
    CmdArgKind  arg;
    const char *group;
    const char *help;
    CmdId       id;
} CmdDef;

/* §6.580 词级流水的两个动作搬进了 `xbrain.h`（跨脑语义单独一个头文件）：
 *   · 存：只记**自己改过**的词（`edges_dirty`）的关系边，按名字写；
 *   · 照抄：确定性迁移 + 本地优先 + 冲突可见（详见 xbrain.h 文件头）。
 * 放在头文件里而不是 main.c，是为了**探针能测到同一份代码**
 * （`tools/xbrain.c`），不用造第二条搬运路径。 */

static const CmdDef CMDS[] = {
    { "help", "?", 0, "基本",
      "这份帮助", CMD_HELP },
    { "freesym", "[子命令]", 1, "基本",
      "**自由图符号**（草稿记忆）：`::free new <名字>` 造一个自由符号（只跟自由符号互连）；"
      "`::free link <a> <b>` 互连；`::free anchor <a> <知识词>` 临时挂到知识上；"
      "`::free show <a>` 看它连了什么；`::free list` 列全部；`::free drop <a>` 回收（标记垃圾，下次存盘就没了）；"
      "`::free activate <a>` 稀疏激活（只把它放进焦点环）。\n"
      "               这些边是**想象边**（role=IMAGINED，不占关系位、不污染知识、会自然衰减）", CMD_FREESYM },
    { "unit", "[子命令]", 1, "基本",
      "**单位换算表进图**：`::unit sync` 把内置表写成事实（`单位表:长度 --[有]--> 厘米`、"
      "`厘米 --[倍数]--> 1/100`、`摄氏度 --[偏移]--> 27315/100`）；`::unit list` 报每维多少单位。\n"
      "               对话里：`3 米 等于 多少 厘米`、`100 摄氏度 等于 多少 华氏度`、`200 的 15%`。"
      "量纲不符（米↔千克）**拒绝换算**，不猜。", CMD_UNIT },
    { "calc", "<算式>", 1, "基本",
      "**算术**（精确有理数，不查表）：`::calc 3+4`、`::calc (1+2)*3`、`::calc 2 的 10 次方`、"
      "`::calc 从 1 加到 100`。除不尽给分数 + 近似值；除以零/越界明说算不了（不瞎给）。\n"
      "               对话里也一样：句子里有算式就直接算（`3+4等于几` → `3+4 = 7`）。", CMD_CALC },
    { "pattern", "[子命令]", 1, "基本",
      "**说法层的两张表进图**：`::pattern sync` 把 `patterns.txt` 里的 `[lead]`（引导语，末尾带 `?` 表示问句框架）"
      "与 `[confuse]`（没听懂）写成图上的事实 `引导语库 --[有]--> 劳驾?`；`::pattern list` 报文件/图各有多少。\n"
      "               为什么：这两桶原来只能来自文件。进图之后教一条立刻生效（`::teach 引导语库 有 劳驾`），"
      "而且 `AIP_NODATA=1`（不读文件）时行为不变。", CMD_PATTERN },
    { "paraphrase", "[子命令]", 1, "基本",
      "**说法归一（同义词）进图**：`::paraphrase sync` 把内置说法表（可以→会、害怕→怕、是→属于…）"
      "写成图上的事实 `可以 --[同义]--> 会`；`::paraphrase list` 逐条看图上有没有。\n"
      "               为什么：归一原来是 20 多个 if —— 现在图优先（教一条 `拿手 --[同义]--> 会` 就能让"
      "`企鹅拿手游泳` 归一，不用重编译），内置表退化成冷启动种子。", CMD_PARAPHRASE },
    { "arc", "[子命令]", 1, "基本",
      "**ARC 网格归纳**（人机都用同一套判据：网格逐格相等）：`::arc solve <任务.json>` 读 ARC 格式的任务，"
      "用训练对筛候选、把规则套到测试输入上。变换表**进图**：`::arc sync` 把 26 个变换写进图"
      "（`变换:rot90 属于 变换类:几何`、`变换:rot90 有 启用 是`），`::arc list` 看图上有什么，"
      "`::arc off rot90` / `::arc on rot90` 改的是**图上的事实** ⇒ 停用一个变换不用重编译。\n"
      "               搜索：深度 1 单变换 → 深度 2 组合（`a∘b`），外加颜色映射/常量输出两个特例。", CMD_ARC },
    { "framesync", NULL, 0, "基本",
      "**帧镜像校验**：把内存里的 FrameSet（运行时用的）和**图里的帧事实**（`帧库 --[帧]--> …`、"
      "`帧:X --[问法/答法/填充]--> …`）对一遍，报帧数/模板数/填充数是否一致。"
      "用 `tools/frames2triples.sh` + `::ingest` 把帧灌进图之后跑它，就知道镜像齐不齐", CMD_FRAMESYNC },
    { "law", "[子命令]", 1, "基本",
      "**逻辑律**（让推理不靠硬编码，区别于 ::rule 的前向链）：`::law unique <关系>` 声明"
      "「每个主体恰好一个值、每个值至多一个主体」（糖果/标签题的前提）；`::law list` 看已声明的律；"
      "`::law drop <关系>` 撤销。律存 `laws.txt`（数据，可审计）", CMD_LAW },
    { "solve", "[关系]", 1, "基本",
      "**排除法求解**（约束推理）：`::solve 吃` —— 把该关系上的「不」事实和唯一性当约束，"
      "推出没明说但必然成立的值（糖果题那种：小明/小红/小刚各吃一颗、颜色不重复）\n"
      "               判据：某个主体在该关系上有 |域|-1 个「不」事实 ⇒ 剩下的那个必然成立；\n"
      "               推出后用「每个值只被一个主体取」再消一轮（可选 second 阶段）", CMD_SOLVE },
    { "stats", NULL, 0, "基本",
      "统计（符号节点/边/状态/计数器）", CMD_STATS },
    { "mods", NULL, 1, "基本",
      "这个脑自己的改动记账（只记本脑，不串别的脑）", CMD_MODS },
    { "parts", NULL, 1, "基本",
      "局部加载：save/attach/delta/journal/replay/detach/stats/verify/evict（边可暂放磁盘，按需读回）；corpus <文件.c7b>|attach <文件>|rel w000042|stats|close（7B 分片语料，8 B/边；attach 后 ::rel 直接能查）", CMD_PARTS },
    { "brain", NULL, 1, "基本",
      "多智能体：new/list/use/drop/save/mods/diff（每个脑各记各的改，互不串台）", CMD_BRAIN },
    { "save", NULL, 1, "基本",
      "保存完整模型快照（默认 %M）", CMD_SAVE },
    { "load", NULL, 1, "基本",
      "加载模型快照（默认 %M），替换当前脑", CMD_LOAD },
    { "train", NULL, 2, "基本",
      "用原语语料继续训练（只灌图）", CMD_TRAIN },
    { "batch", NULL, 2, "基本",
      "批量训练：每 N 行内联做巩固/抽象/睡眠回放（默认 200）", CMD_BATCH },
    { "gen", NULL, 2, "基本",
      "从当前模型生成一段话", CMD_GEN },
    { "think", NULL, 2, "基本",
      "看每个词的感知子图大小", CMD_THINK },
    { "free", NULL, 1, "基本",
      "自由联想（只想不回，看关联链走到哪）", CMD_FREE },
    { "walk", NULL, 1, "基本",
      "是否让联想直接决定输出（默认 off）", CMD_WALK },
    { "framegate", NULL, 1, "基本",
      "帧槽位是否允许读关联链产物（默认 on）", CMD_FRAMEGATE },
    { "coin", NULL, 1, "基本",
      "允许现场造词：没见过的复合词造成符号节点并接线（默认 on）", CMD_COIN },
    { "seg", NULL, 1, "基本",
      "允许换切分找帧：拆解（好吗→好+吗）/ 合并（人工+智能）（默认 on）", CMD_SEG },
    { "self", "<edit|rollback|status>", 1, "基本",
      "数据文件受限自改（§7.062）：::self edit policy.txt key=value（要 ::sym write on + ::sym reason）；备份/限额/账本/::self rollback", CMD_SELF },
    { "selftest", "[repair]", 1, "基本",
      "自检（§7.060）：::selftest 检查焦点容量/注意力预算/列表边界/关系名/词表/存读往返等 10 项；::selftest repair 只修可安全自动修的项目（仍记账）", CMD_SELFTEST },
    { "induce", "[N|claim <关系> <行为>]", 1, "基本",
      "行为归纳（§7.085 P3）：按已接受事实统计 trans/sym/excl 支持率与反例；只建议；::induce claim 经理由闸门写成待证", CMD_INDUCE },
    { "reldyn", "[N]", 1, "基本",
      "动态关系压力读数（§7.078 P2 前置，只读）：登记数/上限、边用到几个、id>24 的独占槽缺口、使用量 top N", CMD_RELDYN },
    { "sisplit", "[主语]", 1, "基本",
      "把现有「属于」边分成 subclass-of / instance-of / unknown（§7.077 P1，只读；按入边证据判断，迁移到 P2 双关系）", CMD_SISPLIT },
    { "rolecheck", "<关系> <主语> <宾语>", 1, "基本",
      "角色/约束只读检查（P1）：打印角色绑定与每个 cons 的状态（属于链/谓词原子/奇怪/不知道）；不写图", CMD_ROLECHECK },
    { "effect", "<apply|state|retract|log>", 1, "基本",
      "效果执行器（§7.074 P1）：::effect apply 吃 张三 米饭（要 ::sym write on + 理由）；state/retract/log；效果模板来自 relations_beh.txt 的 post", CMD_EFFECT },
    { "relbeh", "[名字]", 1, "基本",
      "关系 schema 自省（§7.073 P0）：::relbeh 列全部；::relbeh 属于 看行为/角色/约束/效果与来源；非法行与缓存命中一并显示", CMD_RELBEH },
    { "concept", "[stats|audit|merge|unmerge|词]", 1, "基本",
      "概念层自省（v0.09c）：stats/audit/merge/unmerge/词；只读派生 + 合并标记；AIP_NOCONCEPT=1 消融", CMD_CONCEPT },
    { "lexeme", "[stats|词]", 1, "基本",
      "词形层自省（v0.09d §9.1）：::lexeme stats 看 Lexeme/Form/概念计数；::lexeme 猫 看词形#/形式/概念#；只读派生、不写存档；AIP_NOLEXEME=1 消融", CMD_LEXEME },
    { "sense", "[stats|词]", 1, "基本",
      "义项层自省（v0.09d §9.2）：::sense stats 看 Sense 计数；::sense 猫 看 Sense#/概念#/标签；一概念一 sense，只读派生；AIP_NOSENSE=1 消融", CMD_SENSE },
    { "utter", "[stats|N]", 1, "基本",
      "话语层（v0.09d §9.3）：::utter stats 看 Utterance 计数；::utter 1 看第 1 句（用户/AI、原文）；标记 [话:U<id>:<hex>] 随图存盘；AIP_NOUTTER=1 消融", CMD_UTTER },
    { "form", "[stats|词]", 1, "基本",
      "字符 Form（v0.09e §10.1）：::form stats 看字节/字符计数；::form 猫 看 UTF-8 字符序列；只读派生、不写存档；AIP_NOFORM=1 消融", CMD_FORM },
    { "bytes", "[candidates]", 1, "基本",
      "字节图（v0.09e §10.2）：::bytes 看字节节点/边数；::bytes candidates 看 MDL 合并候选（只读不执行）；AIP_NOMERGE=1 消融", CMD_BYTES },
    { "merge", "apply <hh> <hh> [理由]|log|replay", 1, "基本",
      "受控合并（v0.09e §10.3）：落 [合:<a><b>] 普通标记并记 _t/merge.tsv；不改词形；log 看日志、replay 幂等回放；AIP_NOMERGE=1 消融", CMD_MERGE },
    { "construct", "define <名> <槽...>|stats|<名>", 1, "基本",
      "构式（v0.09f §11.1）：::construct define 及物 主语 动词 宾语 定义 [构式:..]/[槽:..]；stats/<名> 查看；首版不自动归纳/不合一；AIP_NOCONSTRUCT=1 消融", CMD_CONSTRUCT },
    { "quant", "set <每|所有|有些> <名词>|stats|<量词>", 1, "基本",
      "量词辖域（v0.09g §12.1）：::quant set 每 猫 登记 [量:..]/[域:..] 普通边；stats/<量词> 查看；只读表示、不推理；AIP_NOQUANT=1 消融", CMD_QUANT },
    { "neg", "set <不|没|未> <命题>|stats|<词>", 1, "基本",
      "分层否定（v0.09g §12.2）：::neg set 不 猫会飞 登记 [否:..]/[否域:..] 普通边；stats/<词> 查看；只读表示、不推理；AIP_NONEG=1 消融", CMD_NEG },
    { "dim", "time <点|段> <值>|cmp <大于|小于|等于> <左> <右>|stats", 1, "基本",
      "时间/比较维度（v0.09g §12.3）：::dim time 点 2026 / ::dim cmp 大于 5 3；[时:]/[时值:]/[比:]/[比左:]/[比右:] 普通标记；只读、不推理；AIP_NODIM=1 消融", CMD_DIM },
    { "realize", "set <关系> <模板>|show <关系>|apply <关系> <主> <宾>|stats", 1, "基本",
      "实现模板（v0.09g §12.4）：::realize set 属于 {主语} 属于 {宾语}；show/apply/stats；只做模板渲染、不接回复；AIP_NOREALIZE=1 消融", CMD_REALIZE },
    { "linear", "set <关系> <项...>|show <关系>|stats", 1, "基本",
      "线性化（v0.09g §12.5）：::linear set 属于 猫 动物；[线性:..] 普通标记存顺序；show/stats；只读表示、不接生成；AIP_NOLINEAR=1 消融", CMD_LINEAR },
    { "discourse", "set <因果|转折|并列|递进> <句id> <句id>|show <关系>|stats", 1, "基本",
      "话语关系（v0.09g §12.6）：::discourse set 因果 1 2；[话系:..] 普通标记连两句话语节点；show/stats；只读表示、不接生成；AIP_NODISCOURSE=1 消融", CMD_DISCOURSE },
    { "score", "set <对象> <0-100>|get <对象>|stats", 1, "基本",
      "评分（v0.09g §12.7）：::score set 猫 80；[分:..] 普通标记，后写覆盖；get/stats；只读表示、不接生成；AIP_NOSCORE=1 消融", CMD_SCORE },
    { "semaudit", "", 1, "基本",
      "语义/生成表示审计（v0.09g §12.8）：::semaudit 检查量词/否定/维度/模板/线性/话语/评分标记结构；只读；AIP_NOSEMANTICAUDIT=1 消融", CMD_SEMAUDIT },
    { "episode", "set <id> <项...>|show <id>|stats", 1, "基本",
      "episode（v0.09h §13.1）：::episode set e1 猫 鱼；[集:..]/[集项:..] 普通标记；show/stats；只读记录、不压缩；AIP_NOEPISODE=1 消融", CMD_EPISODE },
    { "glearn", NULL, 1, "基本",
      "v0.11c/v0.16c 规则归纳与主动学习：induce|curve|cv|tohorn|revise <谓词> | + f1,f2 ; - f1 [|| 留出]；active new|compose|name|head|derive|extract|teach|ask|plan|discover|invent|predict|auto|cautious|adapt|compare|transfer|save|load|drop|export；无一致假设返回 unknown；AIP_NOLEARN=1 消融", CMD_GLEARN },
    { "sdr", NULL, 1, "基本",
      "v0.17a 稀疏分布式联想记忆：encode <词> | bind <a> <b> | learn <a> <b> | recall <a> | concepts | concept <i> | logic <rule|fact|derive|findall|induce|check|list|stats> | logicsave|logicload <文件> | entail <learn|derive|list|stats> | discover <observe|build|verify|list|concepts|stats> | dynamics <learn|predict|stats> | causal <init|observe|do|next|check|stats> | plan <init|learn|goal|stats> | mediate <init|learn|nested|decomp|stats> | macro2 <init|traj|prune|goal|stats> | obj | drive | social | ref | auto | drift | sym | lang <teach|list|say> | decay | stats | config；逻辑为核心、语言为输出层；无神经网络", CMD_GSDR },
    { "gres", NULL, 1, "基本",
      "v0.11b 一阶二元归结：prove <goal> | <clause> ; ...；AIP_NORES=1 消融", CMD_GRES },
    { "gsld", NULL, 1, "基本",
      "v0.11b 反向 SLD：prove <goal> | <fact> ; <head> :- <body> [depth=N]；AIP_NOSLD=1 消融", CMD_GSLD },
    { "ghorn", NULL, 1, "基本",
      "v0.11b 一阶 Horn 前向链：prove <goal> | <fact> ; <rule>；AIP_NOHORN=1 消融", CMD_GHORN },
    { "gfol", NULL, 1, "基本",
      "v0.11b 命题归结：prove <goal> | <clause> ; ...（clause 用 v/~）；AIP_NOFOL=1 消融", CMD_GFOL },
    { "gtsearch", NULL, 1, "基本",
      "v0.11a 函数项搜索：run <start> => <goal> | <lhs> => <rhs> ; ... [depth=N] [budget=N]；AIP_NOTSEARCH=1 消融", CMD_GTSEARCH },
    { "gnat", NULL, 1, "基本",
      "v0.11a 自然数：encode N / decode <term> / add|mul A B；AIP_NONAT=1 消融", CMD_GNAT },
    { "ggrammar", NULL, 1, "基本",
      "v0.11a CFG：parse <规则;...> | <句子>；AIP_NOGRAM=1 消融", CMD_GGRAMMAR },
    { "glist", NULL, 1, "基本",
      "v0.11a 列表：encode <词...> / decode <term> / len <term>；AIP_NOLIST=1 消融", CMD_GLIST },
    { "gmachine", NULL, 1, "基本",
      "v0.11a 状态机：run <q0,a,q1;...> <输入> [accept=qN]；AIP_NOMACH=1 消融", CMD_GMACHINE },
    { "grel11", NULL, 1, "基本",
      "v0.11g 发布门槛：check/axes；只核对不发布；AIP_NOREL11=1 消融", CMD_GREL11 },
    { "ganytime", NULL, 1, "基本",
      "v0.11f anytime：curve <start>=> <goal> | rules [maxbudget=N]；预算-质量曲线；AIP_NOANYTIME=1 消融", CMD_GANYTIME },
    { "gimprove", NULL, 1, "基本",
      "v0.11e 自改进：propose|test|accept|rollback|list；accept 过自测闸门；AIP_NOSELFIMPROVE=1 消融", CMD_GIMPROVE },
    { "gself", NULL, 1, "基本",
      "v0.11a 行为库自描述：把宏读成 behavior(...) 项；AIP_NOSELF=1 消融", CMD_GSELF },
    { "gterm", NULL, 1, "基本",
      "v0.11a 函数符号/嵌套项：parse <term>；unify <a> = <b>（occurs check）；AIP_NOTERM=1 消融", CMD_GTERM },
    { "gtransfer", NULL, 1, "基本",
      "v0.13c 跨域归纳一致性：P1 | examples || P2 | examples；只比较规则形状，不做特征迁移", CMD_GTRANSFER },
    { "emerge", "<induce|name> ...", 1, "基本",
      "v0.15b 关系涌现：induce rel(a,b);... 从两步路径提出 rel+ 候选；name rel+ new", CMD_GEMERGE },
    { "gunify", "<add|show|audit|save|load>", 1, "基本",
      "v0.16a 统一 typed graph：add node/edge、show、audit、save/load", CMD_GUNIFY },
    { "lab", "<task|code|test|run|failure|patch>", 1, "基本",
      "v0.17a 代码实验室图 IR：task/code/test/run/failure/patch", CMD_ULAB },
    { "gplan", NULL, 1, "基本",
      "v0.13d 多步工具链：run add 2 3 | mul $ 4；$ 为上一步结果；AIP_NOGPLAN=1 消融", CMD_GPLAN },
    { "uprove", NULL, 1, "基本",
      "v0.13b 统一证明入口：prove <goal> | <clauses/rules>；含 :- 走 SLD，否则归结", CMD_UPROVE },
    { "uterm", NULL, 1, "基本",
      "v0.13a 统一 term 门面：encode|decode|kind|roundtrip list|nat；AIP_NOUTERM=1 消融", CMD_UTERM },
    { "v12con", NULL, 1, "基本",
      "v0.12a 结构化约束变换：apply {text,prefix,suffix,max_chars,must_include} | check；A5，不是 NL 生成", CMD_V12CON },
    { "v12tool", NULL, 1, "基本",
      "v0.12a 本地结构化工具：list | call add {\"a\":2,\"b\":3} | upper {\"s\":\"abc\"}；不接外部模型", CMD_V12TOOL },
    { "gquad", NULL, 1, "基本",
      "v0.11pre 二次求根符号推导：derive | check a b c；不预置公式；AIP_NOQUAD=1 消融", CMD_GQUAD },
    { "gneed", NULL, 1, "基本",
      "v0.11pre 需求驱动：缺口/子目标/尝试/配方/引理缓存；AIP_NONEED=1 消融", CMD_GNEED },
    { "introspect", NULL, 1, "基本",
      "v0.11pre 自省控制：reset 清轨迹 / note <文本> 记一条思考", CMD_INTROSPECT },
    { "mind", NULL, 1, "基本",
      "v0.11pre 自省：当前目标/上一条答复；没记录返回 unknown(未记录)", CMD_MIND },
    { "did", NULL, 1, "基本",
      "v0.11pre 自省：这一轮做了什么/说了什么；没记录返回 unknown", CMD_DID },
    { "trace", NULL, 1, "基本",
      "v0.11pre 自省：完整轨迹（想过/做过/说了）", CMD_TRACE },
    { "gbridge", NULL, 1, "基本",
      "生产问答并行图路径（v0.10）：AIP_GBRIDGE=1 接管直接边，verify 只对拍；stats 看分歧", CMD_GBRIDGE },
    { "gmigrate", NULL, 1, "基本",
      "旧图迁移盘点（v0.10）：scan/verify 只读；不改图；AIP_NOGMIGRATE=1 消融", CMD_GMIGRATE },
    { "gutm", NULL, 1, "基本",
      "小型通用图灵机（v0.10h）：::gutm run <规则表> <纸带> [max=N]；按表解释、非硬编码；AIP_NOUTM=1 消融", CMD_GUTM },
    { "ggeneral", NULL, 1, "基本",
      "通用性分轴（v0.10h）：axes/report/mark；不合并总分；release 只报待用户确认；AIP_NOGENERAL=1 消融", CMD_GGENERAL },
    { "gmeta", NULL, 1, "基本",
      "元控制（v0.10g）：choose difficulty/confidence -> strategy+budget；自测/失败复用；AIP_NOMETA=1 消融", CMD_GMETA },
    { "gscale", NULL, 1, "基本",
      "索引/分片（v0.10f）：add <bucket> <item> [hot]；lookup 只出该桶；内存内；AIP_NOSCALE=1 消融", CMD_GSCALE },
    { "gxmodal", NULL, 1, "基本",
      "跨模态 Form/证据（v0.10e）：add <mod> <form> <concept>；verify 多模态/冲突；内存内；AIP_NOXMODAL=1 消融", CMD_GXMODAL },
    { "gcont", NULL, 1, "基本",
      "持续学习事实（v0.10d）：版本/来源/回滚，不覆盖旧值；内存内；AIP_NOCONT=1 消融", CMD_GCONT },
    { "galg", NULL, 1, "基本",
      "代数片段（v0.10c）：eval <expr> x=N；eq <lhs> = <rhs> 抽样判等；roots a b c（a=0/D<0 => unknown）；AIP_NOALG=1 消融", CMD_GALG },
    { "gcompose", NULL, 1, "基本",
      "行为组合与宏（v0.10b）：边/宏/选择压力/反例回滚/impasse；内存内、只读图；AIP_NOCOMPOSE=1 消融", CMD_GCOMPOSE },
    { "gadapt", NULL, 1, "基本",
      "统一适配器（v0.10a）：::gadapt encode <文本> | decode <词...>；文本先行、只读；AIP_NOGADAPT=1 消融", CMD_GADAPT },
    { "gsearch", NULL, 1, "基本",
      "有界重写搜索（v0.10a）：::gsearch run <start> => <goal> | <lhs>=> <rhs> ; ... [depth=N] [budget=N]；AIP_NOSEARCH=1 消融", CMD_GSEARCH },
    { "gproof", NULL, 1, "基本",
      "通用证明对象（v0.10a）：make <目标> = <步;步>；refute/unknown；只读、确定性哈希；AIP_NOPROOF=1 消融", CMD_GPROOF },
    { "grw", NULL, 1, "基本",
      "通用行为重写（v0.10a）：::grw apply <lhs> => <rhs> = <句子> [cost]；只读、线性；AIP_NORW=1 消融", CMD_GRW },
    { "gpat", NULL, 1, "基本",
      "通用子图模式（v0.10a）：::gpat parse <模式>；::gpat match <模式> = <句子>；AIP_NOPAT=1 消融", CMD_GPAT },
    { "gcore", NULL, 1, "基本",
      "通用骨架类型层（v0.10a）：::gcore stats 只读计数；kinds 列 8 类；ref 校验引用；AIP_NOGCORE=1 消融", CMD_GCORE },
    { "releasecheck", "", 1, "基本",
      "发布自检（v0.09i §14.1）：::releasecheck 报 AIP_VERSION/MODEL_VERSION/IR_FRONT；只读、不等同发布验收；AIP_NORELEASECHECK=1 消融", CMD_RELEASECHECK },
    { "oldmodel", "<path>", 1, "基本",
      "旧模型探针（v0.09i §14.2）：::oldmodel foo.bin 只读 magic/version 头，报 v1..v18 可读；不装载；AIP_NOOLDMODEL=1 消融", CMD_OLDMODEL },
    { "charp95", "", 1, "基本",
      "字符级 p95（v0.09i §14.4）：::charp95 固定 100 次 form_ensure 采样，报 p50/p95 微秒；只读探针；AIP_NOCHARP95=1 消融", CMD_CHARP95 },
    { "suiteaudit", "[path]", 1, "基本",
      "套件清单审计（v0.09i §14.5）：::suiteaudit [tests/suites.txt] 统计总数/Python/Shell/注释；只读、不执行；AIP_NOSUITEAUDIT=1 消融", CMD_SUITEAUDIT },
    { "blindcalib", "[dir]", 1, "基本",
      "盲测校准（v0.09i §14.6）：::blindcalib [tools] 列出 *_blind.py 计数；只读、不执行；AIP_NOBLINDCALIB=1 消融", CMD_BLINDCALIB },
    { "releasetags", "[gitdir]", 1, "基本",
      "发布标签（v0.09i §14.8）：::releasetags [.git] 只读 packed-refs/refs/tags 的 V* 标签；不执行 git；AIP_NORELEASETAGS=1 消融", CMD_RELEASETAGS },
    { "assertaudit", "[dir]", 1, "基本",
      "断言盘点（v0.09i §14.9）：::assertaudit [tests] 统计 shell grep 词面候选与 *_blind.py 数量；只读、不执行；AIP_NOASSERTAUDIT=1 消融", CMD_ASSERTAUDIT },
    { "plan", "[run] <问句>", 1, "基本",
      "流程策略（§7.048）：按任务类型选步骤顺序（gap/local/paper/ask/sym/refuse…），::plan run 只执行安全的本地一步并记账 _t/plans.tsv", CMD_PLAN },
    { "gap", "<问句>", 1, "基本",
      "缺口检测（§7.047）：::gap 问句 —— 判缺词/缺事实/缺结构/已能回答，并给可执行的下一步（查论文/自学/::chain/::sym/::ask），记 _t/gaps.tsv", CMD_GAP },
    { "chain", "条件 ; 条件 => 问句", 1, "基本",
      "多步约束求解（§7.046）：::chain 事1 ; 事2 => A 关系 B —— 属于走传递闭包（条件边+图边），输出证明链与自检；条件不足就拒答", CMD_CHAIN },
    { "know", "<self|relations|rules|symbol 名字>", 1, "基本",
      "自我认识（§7.044）：::know self 看自己的规模/规则数；relations 看核心关系边数；rules 看校验/改写规则；symbol 看单个符号的关系卡", CMD_KNOW },
    { "recent", NULL, 0, "基本",
      "最近学到的事实（§7.034，跨轮 8 条环）：::recent 看最近 8 条；长对话回忆用", CMD_RECENT },
    { "conflict", NULL, 0, "基本",
      "冲突记录（§7.031）：::conflict 看最近学到的冲突（_t/conflict.tsv）；冲突主语也是注意力来源，来源标「冲突」", CMD_CONFLICT },
    { "unsolved", NULL, 0, "基本",
      "未解问题（§7.029）：::unsolved 看最近答不出问题的记录（_t/unsolved.tsv）；它们也是注意力来源，来源标「未解」", CMD_UNSOLVED },
    { "auto", "自主循环", 1, "基本",
      "无人值守自学循环：::auto [N]（默认 policy 的 auto_rounds）——反复取题/自答/求助/待证，记账到 _t/auto/ledger.tsv", CMD_AUTO },
    { "study", "自学", 1, "基本",
      "无人值守自学：::study（做 1 题）| run N | stats | list | ask | clear；取好奇心队列，自答→自检→归因→求助（本地/外部/问用户/::sym 建议）→待证 _t/study/proposals.tsv", CMD_STUDY },
    { "att", "注意力", 1, "基本",
      "元认知管理的注意力：::att 看预算/份额/来源/衰减；::att reset 清计数（策略在 policy.txt：att_budget/att_decay/att_topk）", CMD_ATT },
    { "sym", "符号", 1, "基本",
      "自省/自修改：active（活跃符号）/ links <名> / add|del|rename|merge / edge add|del|mod / write on|off（默认只读）", CMD_SYM },
    { "sseg", "滑动切分", 1, "基本",
      "按图做滑动匹配：先列候选切分，再按词度数+相邻边选最优，并激活与上下文相连的词义", CMD_SSEG },
    { "relay", NULL, 1, "基本",
      "允许中转词容错：和/跟/与、还是/或者、会/能 互认（默认 on）", CMD_RELAY },
    { "fall", NULL, 1, "基本",
      "允许降级答复：证据不够时改说「我 不 太 懂 <你说的词>」（默认 on）", CMD_FALL },
    { "cot", NULL, 1, "基本",
      "打印上一轮的思维链（每一步在做什么、成没成、为什么）", CMD_COT },
    { "hypo", NULL, 1, "基本",
      "看/撤回反事实假设（多层嵌套；drop N 抽掉指定那层）\n说话里也能撤：算了 / 撤回 第 2 个 假设 / 撤回 关于 猫 的 假设\n撤回 猫 属于 鸟 / 猫 属于 鸟 不算 了（按内容撤指定那层）", CMD_HYPO },
    { "world", NULL, 1, "基本",
      "开放世界（默认，没写=不知道）/ 闭合世界（没写=假）", CMD_WORLD },
    { "view", NULL, 1, "基本",
      "站到别人的视角（我自己的假设他看不见）", CMD_VIEW },
    { "der", NULL, 1, "基本",
      "看上一轮的**推导链**（按步摊开，带验证标记）；\n也可现场构造：::der 猫 有 毛", CMD_DER },
    { "style", NULL, 1, "基本",
      "换一种说法说同一份链（0结论/1结论+链/2只链/3符号）", CMD_STYLE },
    { "contradict", NULL, 1, "基本",
      "全图扫一遍**独占关系的矛盾**（§6.602）：同一个词同时属于两个互不包含的类（`猫 属于 动物` 与\n"
      "`猫 属于 植物`）。只报不改 —— 裁决方式：说「不对」走追问式改口，或显式说「X 不 R Y」。\n"
      "（`猫 属于 猫科` + `猫 属于 动物` **不算**：猫科 ⊂ 动物，包含关系不是矛盾）", CMD_CONTRADICT },
    { "rel", NULL, 2, "基本",
      "列出这个词的关系知识（属于/有/会/怕…）\n"
      "开关：`::rel first on|off` **先链后联想**（默认开，§6.124：确定性推理答不出才用同类互推答「大概」）；\n"
      "  `::rel mem on|off` **记住猜出来的结论**（默认关，§6.125：记成「记忆里的猜测」，\n"
      "  下一个问题能拿它当中转；它**不算知识**，答复照旧标「大概/推测」）；\n"
      "  `::rel chain on|off` **记忆链**（默认关，§6.131：猜出来的结论能不能当**中间跳**\n"
      "  接起来；把握按跳数衰减，话按跳数说「其中 N 环是推测的」）；\n"
      "  `::rel analogy on|off` 同类互推兜底（§6.121，默认开，`AIP_RELANALOGY=0` 退回）",
      CMD_REL },
    { "why", NULL, 2, "基本",
      "问 A 关系 B 成不成立，并打出推导路径", CMD_WHY },
    { "whyfor", "<对象>", 1, "基本",
      "**理由层**：这个对象为什么可信/为什么这么做（§6.919）。\n"
      "::whyfor 需求:数组工具集   打出它的 理由 / 证据 / 原因 / 意图 / 做法\n"
      "没有理由或证据就直说「没有理由，不敢信」——不编一个理由出来\n"
      "⚠ 纪律：配方/结论要落盘，必须同时有 `理由` 和 `证据`；失败用 `原因` 记", CMD_WHYFOR },
    { "verifywrites", "on|off", CARG_OPT, "调试/诊断",
      "写后读回校验（默认关，§6.248）：ai_write_rel 声称成功就立刻用读路径复核，\n"
      "不符就记数 —— 用来兜住「报了没学进去」那一类错", CMD_VERIFYWRITES },
    { "segreport", NULL, 0, "调试/诊断",
      "打印 `AIP_SEGTIME=1` 收集到的 11 段耗时（段名 / 次数 / 总毫秒 / 均毫秒）——\n"
      "以前**只收集不打印**，钩子形同虚设", CMD_SEGREPORT },
    { "relnat", "on|off", CARG_OPT, "基本",
      "自然说法（默认关，§6.232）：`能/可以` 归到会、`是 一种 X` 剥量词；\n"
      "以前只有环境变量能开（AIP_RELNAT=1），用户当场没法开", CMD_RELNAT },
    { "relinfer", NULL, 1, "基本",
      "关系层开关：推理 + 对话中现学知识（默认 on）", CMD_RELINFER },
    { "revise", NULL, 1, "基本",
      "改口语义：后说的观测替掉先说的对立极性（默认 on；off 回到旧语义做 A/B）", CMD_REVISE },
    { "natcoin", "on|off", CARG_OPT, "基本",
      "自然说法里的新词（默认关，§6.173）：`麒麟 属于 神兽` 这种主语/宾语没见过的说法，\n"
      "当场造词 + 学一条**核心**关系（不登记新谓语）。\n"
      "守卫：每侧最多 2 个词、多字整词只能独占一侧、有疑问词/否定/虚词都不认", CMD_NATCOIN },
    { "askconflict", "on|off", CARG_OPT, "基本",
      "学到跟已有**独占值**冲突的事实时，问不问「要 我 改 掉 旧 的 吗」（默认问，§6.586）。\n"
      "关掉之后冲突照样**说清**（不静默），只是不挂「待确认」、不追问；\n"
      "撤旧值仍可说「X 不 R Y」（显式、可追溯）。`AIP_ASKCONFLICT=0` 也能关", CMD_ASKCONFLICT },
    { "locative", "on|off", CARG_OPT, "基本",
      "地点块学习（默认开，§6.218）：`A V 在 B` / `A 在 B V` ⇒ 学 `A 在 B`（动词那半句如实说没记）。\n"
      "`AIP_LOCATIVE=0` 也能关", CMD_LOCATIVE },
    { "askback", "on|off|clear", CARG_OPT, "基本",
      "追问回话（默认关，§6.168/§6.172）：它说「没把握（只能猜/拿不准）」之后，\n"
      "你回一句「会/不 会/对/不 对」就当教学写进图；\n"
      "它答了确定答案、你说「不 对」就**改口**（并留一个 [修正:…] 标记）。\n"
      "只等一轮、只认短回话（「你 说 的 不 对」也认）", CMD_ASKBACK },
    { "op", NULL, 1, "基本",
      "符号节点行为（图操作）：::op 看清单，::op <行为> <参数…> 跑一条（经安全内核）", CMD_OP },
    { "premise", NULL, 2, "基本",
      "问 A 与 B 之间的**前提符号节点** 是什么（前提是普通符号节点：联想照走、逻辑查得到）", CMD_PREMISE },
    { "drive", NULL, 1, "基本",
      "驱动参与决策：off（默认）| on；列出**耦合表**与当前生效的修正", CMD_DRIVE },
    { "act", NULL, 1, "基本",
      "受审的外部执行 + 写文件（默认关）：::act on|off｜run <命令…>｜write <相对路径> <文本…>｜out｜timeout <ms>", CMD_ACT },
    { "code", NULL, 1, "基本",
      "写-跑-看错-改 的机械闭环（降级版）：::code try <相对路径>｜::code build <目录>（多文件一次编）"
      "｜::code learn <描述>（自学：本地先做，不会才问教师；无理由/无证据/编译不过都不落盘）"
      "｜::code accept <描述|all>（审进待灌区：理由/证据/重编三样齐才过）"
      "｜::code learn --py <描述>（Python 版自学：python3 语法检查 + 教师 TESTS）"
      "｜::code test <目录|文件.c>｜::code frag <关键词>（查图里的真实片段）｜::code strict on|off｜::code multi on|off｜::code 看痕。修法只有两类，最多改一次；改完还编不过会**还原**源码", CMD_CODE },
    { "feat", "<特征词> [特征词…]", 2, "基本",
      "**特征集合 → 概念**：把每个特征词的**入边来源**当一票，看哪个词被命中最多次\n"
      "  （只读；答的是「像什么」=联想，不是「是什么」=判定）", CMD_FEAT },
    { "char", "on|off|queue|<文本>", 2, "基本",
      "**逐字接地**（§6.120）：`on/off` 切逐字模式（默认关，关着走分词器）；`queue` 看接地的字符队列；"
      "给文本就**按顺序接地**进队列（待会要用）", CMD_CHAR },
    { "tset", "clear|<词>", 2, "基本",
      "边上的**时刻集合**（§6.111）：`clear` 全清（看护归一化用）；给个词就列它的边各自在哪些 tick 被观测过", CMD_TSET },
    { "order", "<A> <B>", 2, "基本",
      "时间顺序：这两个词**谁先出现**。先读**图里写着的顺序结构**（`next_in_time` 链 /\n"
      "`[关系:之后]` 标记边 —— `[原语:时间链]` 建的那套），图里没说才退回 tick 比较；\n"
      "两者不一致时照实说，并以图里的结构为准", CMD_ORDER },
    { "wgate", NULL, 1, "基本",
      "写入分级闸门：on = 情境层的随口一说**不落库**（借 imp 评分）；off（默认）\n"
      "::wgate ev on|off  闸门里的**候选证据项**（链长 + 链底可信度；默认关，先 A/B）", CMD_WGATE },
    { "premhold", NULL, 1, "基本",
      "前提成立的判据：mention（默认，只在注意窗口里算成立）| activate（图上够得着也算）", CMD_PREMHOLD },
    { "lang", "<子命令>", 1, "基本",
      "**语言包**（最小版）：`::lang list` 看 lang/ 下有什么；`::lang load en` 装；`::lang current` 看当前；"
      "`::lang setorder SOV|SVO`（猜不准时手动定）│`::lang off` 卸。\n装好之后**输入先逐词翻译 + 按词序重排**再走中文流水线（词表 lang/<code>/words.txt，"
      "词序 meta.txt 的 order=SVO|SOV）。\n⚠ 不是翻译器：不认的词原样留着；不做语法/形态", CMD_LANG },
    { "paper", "<子命令>", 1, "基本",
      "**读论文**：纯文本（≤256 KB）与 **PDF**（≤6 MB，自带解析：FlateDecode + ToUnicode）都认，\n"
      "抽『三段式』断言（A 关系 B）⇒ **全部进待证**（不写事实层）。\n"
      "::paper read <文件>   抽断言（.pdf 自动取文字）\n"
      "::paper text <文件> [字节数]  只把取到的文字打出来（默认前 1500，看它到底读到了什么）\n"
      "::paper list         看 papers/ 下有什么样本\n"
      "::paper fetch <名字>  从 **papers/cache/** 取本地缓存\n"
      "::paper search <关键词> 在 papers/ 与 papers/cache/ 里**本地检索**\n"
      "⚠ 断言的抽取用的是**中文关系词表**：英文论文取得到文字，但抽不出待证（照实说）", CMD_PAPER },
    { "net", "<子命令>", 1, "基本",
      "**联网检索**（默认**关**）：`::net on` 才出去。只有一个入口：arXiv 的公开 API + 正文 PDF。\n"
      "::net status         看开关/白名单/上限/本次抓了几次\n"
      "::net search <关键词> 在 arXiv 上搜（≤5 条，编号 + 标题）\n"
      "::net get <1-5|网址>  抓正文存 papers/cache/，PDF 自动取文字 ⇒ 待证\n"
      "::net log            看账（每次抓取/被拒都有一行）\n"
      "⚠ 只认 https、主机名**精确**在白名单（net/allow.txt）里、每次 ≤2 MB / ≤15 s / ≤8 次；\n"
      "不跟重定向、不碰 Cookie、不做 HTML 正文抽取；网上一律**待证**", CMD_NET },
    { "web", "<子命令>", 1, "基本",
      "**网页搜索**（默认**关**，复用 `::net on` 那道门）：只抽标题/链接/摘要，**一律待证**。\n"
      "::web search <关键词>   用 cn.bing.com 搜（≤5 条：标题 + 链接 + 摘要）\n"
      "::web parse <文件.html> 离线解析一份结果页（不联网；套件就靠它判解析器）\n"
      "⚠ 不跟重定向、不碰 Cookie、不做正文抽取；抽不到就说「没抽出来」，不瞎猜", CMD_WEB },
    { "tool", "<子命令>", 1, "基本",
      "**外部工具**（本地大模型，默认**关**）：把它当工具用，不当脑子用。\n"
      "::tool set <url> <key> <model>  配 OpenAI 兼容端点（例如 `http://127.0.0.1:18321/v1`）\n"
      "::tool on|off                   开/关（默认关：一次都不往外走）\n"
      "::tool auto on|off               自动升级：本地不会时先搜索再问（默认关）\n"
      "::tool think low|medium|high     思考强度（max_tokens 1024/4096/16384）\n"
      "::tool escalate <问题>           升级链路：先 ::net 搜索，搜不到再问大模型（两段都照实报）\n"
      "::tool ask <问题>               发过去、**原样**显示答复（带系统提示词：行动建议/先检查再结论/必要时出小题）\n"
      "::tool log                      看账（时间/模型/问题/字节/成败）\n"
      "⚠ 答复一律标 `[外部工具 <模型>]`，**不进图**：不算我的知识、不回灌关系层；\n"
      "60 s 超时、回包 ≤1 MB、不用 shell；失败照实说，不编不重试", CMD_TOOL },
    { "ask", "<问题>", 1, "基本",
      "**干活时的外部顾问**（复用 `::tool` 的开关/端点/思考强度）：平时干活也能问，不只训练。\n"
      "::ask <问题>   先 `::net` 搜索（没开网照实说），再把结果连同问题问外部大模型；\n"
      "             答复标 `[外部工具 <模型>]`、**不进图**；默认关，先 `::tool on` 并配好端点\n"
      "⚠ 它给的是**行动建议**（怎么做/先检查什么/必要时出小题），不是我的知识", CMD_ASK },
    { "curious", "<子命令>", 1, "基本",
      "**好奇心队列**（§6.927）：不会的题先记下来，不立刻乱问。\n"
      "::curious             看队列（编号/时间/问题/状态）\n"
      "::curious ask N|all   按顺序走升级链路（先搜索、再问大模型；默认关的层照旧不动）\n"
      "::curious drop N|clear 丢掉一条/清空\n"
      "⚠ 同一问题 24h 内只入队一次；外部答复不进图、只作为行动建议", CMD_CURIOUS },
    { "claim", "<子命令>", 1, "基本",
      "**待证**（不轻信）：带「听说/据说/论文/书上/网上」的话只记成待证，**不进事实层**。\n"
      "::claim            列出待证（编号/来源/内容）\n"
      "::claim accept N   你确认 ⇒ 这时才算数（并记成「是你教的」）\n"
      "::claim reject N   丢掉\n"
      "::claim ingest <文件>  把外部/蒸馏提议的 `<主语> <关系> <宾语>` 收进待证（**仍不算数**）", CMD_CLAIM },
    { "rule", "<子命令>", 1, "基本",
      "**规则即数据**：list 看已有规则；add 加一条（Horn 规则，只有肯定前提）：\n"
      "::rule add 祖先($x,$z) :- 父($x,$y), 祖先($y,$z)\n"
      "最多 4 条前提；变量写成 `$x`；规则随图存盘\n"
      "::rule check 体检（头的变量必须在前提里 / 重复规则）\n"
      "::rule apply 前向链跑到**不动点**（≤5 遍、总量 ≤200；推出的带 `[推:…]` 留痕）", CMD_RULE },
    { "prove", "<名字> <参数…>", 2, "基本",
      "**证明**：从图里的事实 + 规则推一个具体结论（后向链，深度 ≤8、步数 ≤32）。\n"
      "::prove 祖先 甲 丙    ⇒ 证明了会给**每一步**（用了哪条事实、哪条规则）；\n"
      "证不出来就说**未知** —— 不会把『推不出』说成『假』。\n"
      "证不出来时把缺口/子目标记成过程（`[过程:…]`）—— `::proc run <目标>` 逐步核对\n"
      "（认得的说「认识」、还差的说「缺条件」）", CMD_PROVE },
    { "pathsim", "<词A> <词B>", 1, "基本",
      "**类型化路径相似**（替代稠密向量）：路径加权 Jaccard + 邻居重叠；无路径 ⇒ 未知（不是 0）。\n"
      "::pathsim 猫 狗 ⇒ 分数 + top-3 证据；权重 policy `sim_w_path/sim_w_nbr`；`sim_mode=emb` 被拒", CMD_PATHSIM },
    { "pathsig", "<词>", 1, "基本",
      "列出一个词的路径签名（长度≤3、度≤64、top-32；逆关系/对称关系已规范化）", CMD_PATHSIG },
    { "cmp", "<值A> <关系> <值B>", 1, "基本",
      "**比较/时间线**：大于/小于/等于（数值），先于/后于/同时（时间）；单位自动归一。\n"
      "::cmp 3 小于 5 ⇒ 对；::cmp 1小时 先于 90分钟 ⇒ 对；量纲不同 ⇒ 不可比（不说假）", CMD_CMP },
    { "search", "<名字>(<参数,…>)", 2, "基本",
      "**有界证明搜索**：和后向链证明同一套规则/事实，但记**步数 + 代价**，超预算就说未知。\n"
      "::search 祖先(甲,丙)  ⇒ 成立时给步数/代价与每一步；超限 ⇒ 不猜（不算假）\n"
      "预算：policy `search_max_steps`、`search_max_cost`；深度用 `rule_max_depth`", CMD_SEARCH },
    { "reward", NULL, 1, "基本",
      "**奖励**：学对/改口确认 +，被拒/被纠正 −（短期值每轮 ×0.9 衰减，夹在 ±5）。\n"
      "::reward        看当前值/累计/最近 8 个事件\n"
      "::reward reset  清零\n"
      "::reward on|off **只开一个口子**：on 时『最近错得多（≤−1）』就多问一句要不要改；默认关",
      CMD_REWARD },
    { "pred", "<子命令>", 1, "基本",
      "**谓词（多元关系）**：list（列已记的谓词名）| make <名字> <参数1> <参数2> … | show <名字>。\n"
      "一条实例 = 一个节点 `[谓词:名字(参数1,参数2)]`，参数挂在 `参数K` 边上（最多 8 个）。\n"
      "它不是「理解」：只是把三元图当多元谓词用；参数里不能有括号/逗号，也不能嵌套谓词", CMD_PRED },
    { "trust", NULL, 1, "基本",
      "逐条可信度是否参与判定：off（默认，只说清我更信哪一条）| on（差得多时按它选边）", CMD_TRUST },
    { "triggers", NULL, 1, "基本",
      "对话触发（自然语言 → 符号节点行为）有哪几种说法；加说法只改 DIALOG_WORDS 一张表。\n"
      "::triggers norm on|off  切匹配器：说法归一表 + 槽位（新）/ 关键词表 + 位置算术（老）；"
      "AIP_TRIGGER=norm|kw", CMD_TRIGGERS },
    { "src", "<A> <关系> <B>", 3, "基本",
      "**来源账**：这条知识是哪来的 —— 我的图（基准/观测/推论）、推得出来吗、他说的、假设层", CMD_SRC },
    { "notepad", NULL, 1, "基本",
      "AI 自己用记事本（输出侧补丁）：off（默认）| on（写结论并发送）| hold（没结论就不说）", CMD_NOTEPAD },
    { "premiseout", NULL, 1, "基本",
      "把「有前提、没成立」追加进答复（默认 on；off 是 A/B 的另一半）", CMD_PREMISEOUT },
    { "near", NULL, 2, "基本",
      "按分布式表示（emb）列出语义邻居", CMD_NEAR },
    { "schema", "[save|load|status]", 1, "基本",
      "**schema 持久化**（P2）：`save` 把 relations_beh.txt 的行落成普通图事实；`load` 从图读；启动优先读图（`AIP_NOSCHEMA=1` 仍整块关）；不改模型版本", CMD_SCHEMA },
    { "pathindex", "[build|stats|clear]", 1, "基本",
      "**倒排路径索引**：按 (关系序列,方向) 建表；`build` 显式建、`stats` 看状态；按 pool epoch 失效；`path_index=0` 关闭使用", CMD_PATHINDEX },
    { "planfwd", "<名字>(<参数,…>)", 2, "基本",
      "**有界前向状态空间规划**（P3）：从全部事实出发、用规则单调展开；深度/代价/步数预算；只读。\n"
      "预算 policy `planfwd_max_depth`/`planfwd_max_cost`/`planfwd_max_steps`；否定前提的规则不展开", CMD_PLANFWD },
    { "sismigrate", "[--apply]", 1, "基本",
      "**属于拆分迁移**（P1）：dry-run 给计划；`--apply` 写 `子类(...)`/`实例(...)` 谓词事实，旧边保留（双读、幂等）", CMD_SISMIGRATE },
    { "irfront", "[show|reset]", 1, "基本",
      "**IR 前置统计**：开关状态 + 本进程尝试/回写/UNKNOWN/原样/命令跳过；命中账本 `_t/ir_front_stats.tsv`", CMD_IRFRONT },
    { "irparity", "<文本>", 1, "基本",
      "**IR 双跑对照（只读）**：原文→IR→规范文本→IR，比较原子一致与只读真值；不写图", CMD_IRPARITY },
    { "ir", "<文本>", 1, "基本",
      "**IR 边界（只读）**：text→IR 原子→规范文本；不改现有理解路径、不写图；`ir_adapter=0` 回退", CMD_IR },
    { "pathbench", "<A> <B> [N]", 1, "基本",
      "**路径相似 p95 压测**（冷缓存逐次清空 / 热缓存）；剪枝 policy `path_max_len`、`path_deg_cap`、`path_topk`", CMD_PATHBENCH },
    { "analogy", NULL, 2, "基本",
      "**类型化路径类比**：A:B :: C:D（同规范关系/同方向；只读、无证据 ⇒ 未知；不做稠密向量）", CMD_ANALOGY },
    { "tokens", NULL, 1, "基本",
      "列出关联最多的前 N 个符号节点", CMD_TOKENS },
    { "excl", NULL, 0, "基本",
      "「独占」判定表：样本数 / 似然比 / 是印证还是改口", CMD_EXCL },
    { "frames", NULL, 0, "基本",
      "结构化帧库（问法骨架 + 槽位）", CMD_FRAMES },
    { "others", "[<A> <关系> <B>]｜ask on|off", CARG_OPT, "基本",
      "他者模型：每个人名下**他相信的**事实（存盘里）。\n"
      "::others <A> <关系> <B>  多层合并 + 四态判定：同类别说法并进一个窗，\n"
      "  都说认/都说不认/**有分歧（待验，不是否定）**/没人说过\n"
      "::others ask on|off  ③ 让**复数主语**问出来也有回答入口（默认关；AIP_OTHERS=1）：\n"
      "  「大家/他们/别人 怎么看 X」→ 用四态判定回答，并与「我自己的知识」分开说", CMD_OTHERS },
    { "proc", "[<名字>]", CARG_OPT, "思维",
      "看**过程记号**：一个「过程」= 根 `[过程:名字]` + 从它出去的过程边（role=过程），\n"
      "控制流记号挂在动作槽上（`[步骤:N]` / `[调用]` / `[回边]`）。\n"
      "不带参数：列出所有过程；带名字：按步号打印，并把**不是过程边**的边单独标出来\n"
      "::proc on|off       过程**执行引擎**（第 9 条 ③；默认关，AIP_PROCRUN=1）\n"
      "::proc eval on|off  ② **求值层样板**（默认关，AIP_EVALNUM=1）：条件里的**数值比较**\n"
      "  （`[条件:3<5]`）真算一遍；算不出就明说判不了（回退「前提三档」）\n"
      "::proc plan on|off  ② 过程**接进决策**（**默认开**，AIP_PROCPLAN=0 退回关）：问「怎么 X」又记过\n"
      "  「过程 X」时**直接用计划回答**（步骤/条件/否则/异常/调用；引擎开着附干跑结论）\n"
      "::proc think on|off ② 过程**接进思维**（**默认开**，AIP_PROCTHINK=0 退回关）：思考收尾时认出\n"
      "  「这件事我记过过程」并写进痕；引擎开着时顺手干跑一遍（只读、不执行行为）\n"
      "::proc talk on|off  ② 过程记号**接进对话**（**默认开**，AIP_PROCTALK=0 退回关）：\n"
      "  「记个过程 X」建过程 / 「第 N 步 动作」加一步 / 「跑 X」跑一遍（都走受审通道）\n"
      "::proc dry on|off   ④ **干跑**（假设世界，**默认开**；AIP_PROCDRY=0 退回关）：前提不成立 → 假定成立\n"
      "  （记进假设层）、行为步骤不执行；跑完 pop 干净 —— 假设层用的是现成的 `Hypo`\n"
      "::proc run <名字>   把一条过程跑一遍：逐步核对（认识吗 / 前提成立吗 / 是不是行为）——\n"
      "  核对只读；哪一步是符号节点行为就走**受审通道**真执行；断点用 `DerGap` 记下来\n"
      "  控制流：`[调用]` 递归跑子过程（深度≤3）、`[回边]` 跳回第 N 步（迭代≤2）", CMD_PROC },
    { "prims", NULL, 0, "基本",
      "列出所有原语 + 各自的**栈效应**（要/拿/放 + 名字与真实行为不一致的地方）——\n"
      "干跑校验器（::asm check）判的就是这张表", CMD_PRIMS },
    { "gc", NULL, 0, "基本",
      "手动跑一遍遗忘", CMD_GC },
    { "asm", NULL, 2, "基本",
      "语言层直接执行 <原语序列>（按空白切词）。\n"
      "::asm check on|off   **干跑校验**（默认关；AIP_ASMCHECK=1）：开着时先按原语表的真实\n"
      "  栈效应干跑一遍，认「未知原语名 / 括号不配对 / 操作数不够 / 如果-结束不配对 / 空程序 /\n"
      "  参数缺失」，**没过就不执行**（关着时错名字照旧被静默吞掉，与今天逐字节相同）", CMD_ASM },
    { "lex", "<代码文本>", 2, "基本",
      "ASCII 代码词法**看一眼**：这段文本会被切成哪些符号节点（标识符/数字/**标点逐字符**、\n"
      "空白归一——符号节点里不能有空格）。判据只有一处（lex.h 的 lex_roundtrip）：\n"
      "① 逐字保留（非空白字节一个不少不改）② canonical 幂等；另打括号 `()[]{}` 配对", CMD_LEX },
    { "ascii", NULL, 1, "基本",
      "把 ASCII 代码词法接进代码通道（默认关；AIP_ASCII=1）：开着时 `::code` 的痕里多一行\n"
      "「ASCII 逐字保留 ✓/✗」（写出去的字节词法层有没有改过一个）。关着时输出逐字节同今天", CMD_ASCII },
    { "learn", "[文本]", CARG_OPT, "基本",
      "不带参数：**学习总览**（§6.596）—— 六个学习开关的当前值 + 这一会话学了几条关系事实、\n"
      "改口几次 / 冲突提示几次 / 教学留痕几个，并给出改开关的命令。\n"
      "带参数：按共现学一句普通文本（老行为）", CMD_LEARN },
    { "ingest", "<相对路径>", CARG_REQ, "基本",
      "**批量导入三元组**：每行 `主体<TAB>关系<TAB>客体`（客体里可以有空格/括号 ⇒ 代码片段能整段进图）；"
      "`::ingest --esc <文件>`（或 AIP_INGEST_ESC=1）按显式转义解码行尾反斜杠（偶数=字面量，奇数=续行）；"
      "`::ingest --records <文件>` 吃 NUL 分隔的逻辑记录（`c7b2dump --records` 导出，多行代码换行原样保留）；"
      "`#` 开头是注释。跑完报：写进去 / 重复 / 坏行 / 新造词 / 新关系。\n"
      "为什么要它：扩图到 10⁵–10⁶ 条边时，一条一条 `::teach` 是 O(n) 次交互；这是同一条写入路径的批处理", CMD_INGEST },
    { "teach", "<主语> <关系词> <宾语>", CARG_REQ, "基本",
      "**教它一条关系事实**（互动学习的显式入口）：`::teach 麒麟 属于 神兽`。\n"
      "和「直接说一句 `A R B`」的区别：那条路要求**每个词都已在词表里**（新词会被切开、学不到）；\n"
      "这条会**当场造词**（造出来的词立刻能整词识别，并随模型存盘）。\n"
      "关系词不认识就登记成**动态关系**；否定写成 `::teach 猫 不 属于 植物`。", CMD_TEACH },
    { "edges", NULL, 2, "基本",
      "列出某个符号节点的所有边（含 hits/状态；标出推出来的缓存）。\n"
      "               **边命中率**（目标：统计现有边的命中率、砍死边）：`::edges stats` 报「被读过/0 命中」的边数与分组；"
      "`::edges reset` 清零重算；`::edges dead [N]` 列 0 命中的关系边；"
      "`::edges prune <模型路径> --yes` 另存删边版（**实验性：实测会掉分，默认拒绝**）。\n"
      "               只统计回答/推理真正读到的边（rel_direct/rel_direct_neg/rel_next_cands），"
      "不统计浏览（::rel）和学习写入。", CMD_EDGES },
    { "quit", "exit", 0, "基本",
      "退出（不自动存盘；要存用 ::save）", CMD_QUIT },
    { "delib", NULL, 1, "思维（议程 / 跨轮未解问题 / 元认知看思维）",
      "看这一轮的思维过程（目标→查/推/类比/查矛盾→收束）+ 结论 + 停因 + 机制注册表", CMD_DELIB },
    { "pending", NULL, 0, "思维（议程 / 跨轮未解问题 / 元认知看思维）",
      "看还挂着的未解问题（跨轮会拿新知识再试）", CMD_PENDING },
    { "thinkrun", NULL, 1, "思维（议程 / 跨轮未解问题 / 元认知看思维）",
      "每轮是否都想一遍（默认 on）", CMD_THINKRUN },
    { "thinkout", NULL, 1, "思维（议程 / 跨轮未解问题 / 元认知看思维）",
      "是否让思维接管输出（默认 on；只接管「矛盾」「跨轮想通」「缓存被推翻」）", CMD_THINKOUT },
    { "thinklearn", NULL, 1, "思维（议程 / 跨轮未解问题 / 元认知看思维）",
      "思维能否改脑（默认 on；只经修改意图队列 + 安全内核）", CMD_THINKLEARN },
    { "thinkcache", NULL, 1, "思维（议程 / 跨轮未解问题 / 元认知看思维）",
      "推理沉淀：想通的记成一条缓存（默认 on；标成『推出来的』，\n可被观测推翻、可撤销、前提没了会自动失效）", CMD_THINKCACHE },
    { "thinkbudget", NULL, 2, "思维（议程 / 跨轮未解问题 / 元认知看思维）",
      "思维步数预算（默认 12）", CMD_THINKBUDGET },
    { "thinkobj", NULL, 1, "思维（议程 / 跨轮未解问题 / 元认知看思维）",
      "**思考对象**（N1，默认关；AIP_THINKOBJ=1）：一轮思考的产物 = 目标 + 结构化步骤\n"
      "（derive.h 那套 Derivation）+ 复核结果（der_verify，缺口数）。\n"
      "::thinkobj on|off 开关；::thinkobj verify 当场把对象里的链**独立重推**一遍；\n"
      "不给参数看当前对象（只进内存，不存盘 —— 存档格式没动）", CMD_THINKOBJ },
    { "thinkredo", NULL, 1, "思维（议程 / 跨轮未解问题 / 元认知看思维）",
      "**回溯 + 在线修订**（N3，默认关；AIP_THINKREDO=1）：思考过程中发现前提不成立时，\n"
      "把这一支压进来的子目标**退回分支起点**、换一条（同一个问题问反面）再试，\n"
      "痕上写明「为什么退」；失败那一支的痕留着，**步数预算不退**（回溯不许突破预算）", CMD_THINKREDO },
    { "idle", NULL, 1, "思维（议程 / 跨轮未解问题 / 元认知看思维）",
      "**空闲思考**（N4，默认关；AIP_IDLE=1）：没人说话的那些轮，自己从 `[自问:…]` 里\n"
      "挑一个没想通的问题来想。**只读**：不提议意图、不沉淀、不动图，也不进睡眠/巩固那些账。\n"
      "::idle on|off｜::idle every <N>（每 N 个 tick 最多想一次）｜不给参数看状态", CMD_IDLE },
    { "selfgoal", NULL, 1, "思维（议程 / 跨轮未解问题 / 元认知看思维）",
      "**目标自建**（§6.129，默认关；AIP_SELFGOAL=1）：不从用户提问、而从**自己**的状态里\n"
      "立目标 —— 判据是「我一开口从它出发就没底」（`recent_misses`）且「它连的东西太少」。\n"
      "挂上之后走既有两条自跟路（每轮重试 / ::idle 挑一条来想）+ 够得着就问用户一句；\n"
      "自闭环路也是既有的：比立目标时**多了边** ⇒ 想通；试够 ⇒ 停下；放久 ⇒ 过期。\n"
      "::selfgoal on|off|now（now = 立刻看一次，不等节流）｜不给参数看状态", CMD_SELFGOAL },
    { "dirty", NULL, 1, "思维（议程 / 跨轮未解问题 / 元认知看思维）",
      "**脏思考检查器**（§6.139，默认**开**）：说出口的话**连续重复**就当场截停 ——\n"
      "① 同一个词连着 >= 3 次；② 连续两段完全相同的片段（周期 2~8 个词，如「你好 吗 你好 吗」）。\n"
      "只截不改写（前面干净的部分留着），并在痕里记一条 `脏思考：重复输出，强制停`。\n"
      "::dirty off|on 关/开（`AIP_DIRTY=0` 一样）｜不给参数看状态与截停次数", CMD_DIRTY },
    { "narrate", NULL, 1, "时间 / 他者 / 叙事",
      "**叙事**（§6.141）：把最近几段「我在想什么」串成一段话，写进图（挂在 `ai->self` 上）。\n"
      "周期性那条每 `narrate_every`(500) 轮跑一次；这里能**当场**看/跑：\n"
      "::narrate      看最近一次叙事（哪个轮次、说了什么）与累计次数\n"
      "::narrate now  当场跑一次（与周期性那条同一处实现，走统一写入通道）", CMD_NARRATE },

    { "mod", NULL, 1, "微内核（自修改 / 安全内核 / 补丁）",
      "自修改总开关（默认 on）；不给参数看状态与最近应用\n::mod coact|gap|prune [on|off]  单个检测器：共现固化 / 缺口命名 / 休眠剪枝\n::mod try 加边|加符号节点|打关系|删边|强化 …  手动提一条意图（调试入口，走的同一条\n审查/应用链路；它不是自修改，自修改必须是系统自己提的）", CMD_MOD },
    { "safe", NULL, 1, "微内核（自修改 / 安全内核 / 补丁）",
      "安全内核总闸（默认 on）；不给参数看预算/拒绝理由/审计\n::safe newtoken|remove [on|off]  允许造新符号节点 / 允许删边（默认都允许）\n::safe freeze on|off   手动冻结/解冻；::safe reset 解冻并清空本步预算", CMD_SAFE },
    { "patch", NULL, 1, "微内核（自修改 / 安全内核 / 补丁）",
      "补丁注册表与健康（默认一个都没挂 —— 内核不依赖补丁）\n::patch mount|unmount <名字>  挂载/卸载内建补丁；::patch on|off <名字> 启停\n::patch list        列出可用内建补丁", CMD_PATCH },
    { "fingerprint", "fp", 0, "调试/诊断",
      "内存态指纹（跨进程 diff 用）", CMD_FINGERPRINT },
    { "fpall", NULL, 0, "调试/诊断",
      "逐维度指纹（定位「哪里不一样」）", CMD_FPALL },
    { "fpone", NULL, 2, "调试/诊断",
      "一个符号节点的逐字段转储", CMD_FPONE },
    { "pairs", NULL, 1, "调试/诊断",
      "整句记忆库（可带过滤词）", CMD_PAIRS },
    { "topics", NULL, 0, "调试/诊断",
      "话题表", CMD_TOPICS },
    { "pooldump", NULL, 0, "调试/诊断",
      "整个词池 + 每一条边（按 id/名字，可跨进程 diff）", CMD_POOLDUMP },
    { "revcheck", NULL, 0, "调试/诊断",
      "反查表全量对拍：图上每条关系边都应该在反查桶里；缺一条就是**漏知识**（不是慢）",
      CMD_REVCHECK },
    { "derivedump", NULL, 0, "调试/诊断",
      "派生层（idf/hv/emb/槽类/句库/话题/关系表）同样可 diff", CMD_DERIVEDUMP },
    { "wtrace", NULL, 1, "调试/诊断",
      "游走跟踪：每次选边的候选表、权重、rng、抽签结果", CMD_WTRACE },
    { NULL, NULL, CARG_NONE, NULL, NULL, CMD_NONE }
};

/* 按名字（或别名）查表。命令名**整词**匹配：::rel 与 ::relinfer 不会互相吃掉。 */
static const CmdDef *cmd_find(const char *name) {
    if (!name || !*name) return NULL;
    for (size_t i = 0; CMDS[i].name; ++i) {
        if (strcmp(CMDS[i].name, name) == 0) return &CMDS[i];
        if (CMDS[i].alias && strcmp(CMDS[i].alias, name) == 0) return &CMDS[i];
    }
    return NULL;
}

/* 帮助：**从表生成**（分组标题也是表的一列）。%M 换成默认模型文件名。 */
static void cmd_help_print(void) {
    printf("小翼 v%s —— 元命令（:: 与单个 : 都认）：共 %zu 条\n",
           AIP_VERSION, sizeof CMDS / sizeof CMDS[0] - 1);
    const char *group = NULL;
    for (size_t i = 0; CMDS[i].name; ++i) {
        const CmdDef *c = &CMDS[i];
        if (!c->group) continue;
        if (!group || strcmp(group, c->group) != 0) {
            group = c->group;
            printf("\n%s：\n", group);
        }
        char head[64];
        if (c->alias) snprintf(head, sizeof head, "%s(%s)", c->name, c->alias);
        else          snprintf(head, sizeof head, "%s", c->name);
        printf("  ::%-20s ", head);
        const char *h = c->help;
        int first = 1;
        while (h && *h) {
            const char *nl = strchr(h, '\n');
            size_t len = nl ? (size_t)(nl - h) : strlen(h);
            char buf[512];
            size_t k = 0;
            for (size_t q = 0; q < len && k + 1 < sizeof buf; ++q) {
                if (h[q] == '%' && h[q + 1] == 'M') {
                    const char *m = DEFAULT_MODEL;
                    for (size_t w = 0; m[w] && k + 1 < sizeof buf; ++w) buf[k++] = m[w];
                    q++;
                } else {
                    buf[k++] = h[q];
                }
            }
            buf[k] = 0;
            if (first) { printf("%s\n", buf); first = 0; }
            else       { printf("                       %s\n", buf); }
            if (!nl) break;
            h = nl + 1;
        }
    }
}

/* 调用方式（命令行 usage）：**只此一份**。
 * 以前文件头的注释里抄了一份、cmd_help() 里又打印一份，而且两份已经漂移
 * （`--batch --save` 只出现在其中一份里，`--interval` / `-h` 两份都没有）——
 * 「同一份清单出现在两处」的症状不是崩溃，是**文档骗人**。
 * `%M` 会替换成 DEFAULT_MODEL；命令行参数都在这张表里，说明也只有这一份。 */
typedef struct {
    const char *form;   /* 调用形状 */
    const char *what;   /* 这一行干什么 */
} UsageDef;

static const UsageDef USAGE[] = {
    { "AIPoject",                             "有 ./%M 就加载它，否则最小种子" },
    { "AIPoject <语料>",                      "先按语料训练，再进对话" },
    { "AIPoject <语料> --batch",              "批量训练（每 --interval 行做一次巩固，默认 200）" },
    { "AIPoject <语料> --save <文件>",        "训练后把快照存到指定路径" },
    { "AIPoject --model <文件>",              "启动时从指定模型文件加载" },
    { "AIPoject --sdr-<参数> <值>",           "自主发现智能体启动参数（exp-depth|exp-states|exp-hypotheses|exp-actions|exp-log|exp-samples|exp-pool|exp-candidates|ongoing-versions|ongoing-belief|ongoing-recent|ongoing-log|ongoing-threshold|transfer-skills|transfer-preds）" },
    { "AIPoject --serve <端口>",               "启动本地 OpenAI 兼容 HTTP 服务（127.0.0.1）：/v1/models、/v1/chat/completions、/v1/files、/v1/tools/execute、/v1/agent/run" },
    { "AIPoject --serve <端口> --exec",         "允许服务端真实执行器（shell / write_file / compile，沙箱目录 _t/srv_exec，默认关）" },
    { "AIPoject -h | --help",                 "只打印这份帮助就退出" },
    { NULL, NULL }
};

static void cmd_help(void) {
    /* 帮助**由元命令表生成**（命令名/用法只有一份，见文件上面的 CMDS[]）。
     * 这里只补两段不属于命令的东西：调用方式与语料格式示例。 */
    cmd_help_print();
    printf("\n用法：\n");
    for (size_t i = 0; USAGE[i].form; ++i) {
        char buf[256];
        size_t k = 0;
        for (const char *h = USAGE[i].what; *h && k + 1 < sizeof buf; ++h) {
            if (h[0] == '%' && h[1] == 'M') {
                for (const char *m = DEFAULT_MODEL; *m && k + 1 < sizeof buf; ++m)
                    buf[k++] = *m;
                h++;
            } else {
                buf[k++] = *h;
            }
        }
        buf[k] = 0;
        /* 中文一字占两列，按**显示宽度**补齐 —— 按字节数 %-40s 会参差不齐 */
        size_t w = 0;
        for (const char *f = USAGE[i].form; *f;) {
            unsigned char c = (unsigned char)*f;
            if (c < 0x80) { w += 1; f += 1; }
            else if ((c & 0xE0) == 0xC0) { w += 2; f += 2; }
            else if ((c & 0xF0) == 0xE0) { w += 2; f += 3; }
            else { w += 2; f += 4; }
        }
        printf("  %s%*s%s\n", USAGE[i].form,
               w < 40 ? (int)(40 - w) : 2, "", buf);
    }
    printf("\n语料行示例（原语格式，交给 token_lang.h 解释）：\n"
           "  [原语:对象] 猫 [原语:对象] 动物 [原语:连接]\n"
           "  [原语:对象] 我 [原语:对象] 认为 [原语:对象] 猫 [原语:对象] 好 [原语:认为]\n");
}

static void cmd_tokens(const AI *ai, size_t top) {
    const TokenPool *p = ai->pool;
    size_t shown = 0;
    printf("[符号节点前 %zu（按边数）]\n", top);
    /* 简单选择：反复挑当前最大 —— 语料规模下够用，不引额外内存 */
    size_t last_count = (size_t)-1;
    while (shown < top) {
        const Token *best = NULL;
        for (size_t i = 0; i < p->count; ++i) {
            const Token *t = p->tokens[i];
            if (t->is_garbage || t->count == 0) continue;
            if (t->count >= last_count) continue;
            if (!best || t->count > best->count) best = t;
        }
        if (!best) break;
        printf("  %-16s 边=%-4zu 分类=%d 状态=%u 最后碰=%llu\n",
               best->name ? best->name : "(无名)", best->count,
               (int)best->is_category, (unsigned)best->mem_state,
               (unsigned long long)best->last_touch_tick);
        last_count = best->count;
        shown++;
    }
}

static void cmd_edges(const AI *ai, const char *word) {
    const Token *t = find_token_const(ai->pool, word);
    if (!t) { printf("[没有这个符号节点: %s]\n", word); return; }
    printf("[%s] 有 %zu 条边：\n", word, t->count);
    for (size_t i = 0; i < t->count; ++i) {
        const AssocEntry *e = &token_assocs_ro(t)[i];
        printf("  → %-16s hits=%-4u seq=%-4u 角色=%u 状态=%u",
               e->main && e->main->name ? e->main->name : "(无名)",
               e->hits, e->seq, (unsigned)e->role, (unsigned)e->mem_state);
        if (e->n_tset > 0) {
            printf("  时刻{");
            for (uint8_t k = 0; k < e->n_tset && k < 4; ++k) printf("%s%u", k ? "," : "", e->tset[k]);
            printf("}");
        }
        if (edge_is_premise_link(e))
            printf("  **前提**（%s 是这两个词之间的前提符号节点）",
                   e->main && e->main->name ? e->main->name : "?");
        else if (edge_is_causal_guess(e))
            printf("  **因果猜想**（动作槽上的 [因果] 标记；不是知识，不参与走边）");
        else if (e->action) printf("  动作=%s", e->action->name ? e->action->name : "?");
        /* **来源档放行尾**：老看护按「状态=N 语境[...]」的顺序钉格式，
         * 追加在最后就不会打断它们（来源是**新增**信息，不是改老字段）。 */
        printf("  来源=%s", assoc_role_name(e->role));
        printf("\n");
    }
}

/* ============================ `::proc`：看一个过程（第 9 条 ①②） ============================
 *
 * 过程 = 根符号节点 `[过程:名字]` + 从它出去的**过程边**（role=过程，动作槽上挂着
 * `[步骤:N]` / `[调用]` / `[回边]`）。这个命令把两者一起打出来，并且**明确分开**：
 * 哪些边是过程的一部分、哪些只是普通共现 —— 这正是用户拍板要 role 标记解决的那个问题。 */
static int proc_step_cmp(const void *x, const void *y) {
    const AssocEntry *a = *(const AssocEntry *const *)x;
    const AssocEntry *b = *(const AssocEntry *const *)y;
    return edge_step_index(a) - edge_step_index(b);
}

static void proc_print_one(const Token *root) {
    /* 收集指针（边的数组是动态的，没有固定容量宏）—— 按"步骤 / 调用 / 回边 / 普通"分堆 */
    const AssocEntry *steps[PROC_SHOW_MAX], *calls[PROC_SHOW_MAX];
    const AssocEntry *backs[PROC_SHOW_MAX], *plain[PROC_SHOW_MAX];
    const AssocEntry *conds[PROC_SHOW_MAX], *elses[PROC_SHOW_MAX], *excs[PROC_SHOW_MAX];
    size_t ns = 0, nc = 0, nb = 0, np = 0, ncd = 0, nel = 0, nex = 0;
    for (size_t i = 0; i < root->count; ++i) {
        const AssocEntry *e = &token_assocs_ro(root)[i];
        if (edge_step_index(e) > 0)      { if (ns < PROC_SHOW_MAX) steps[ns++] = e; }
        else if (edge_is_cond(e))        { if (ncd < PROC_SHOW_MAX) conds[ncd++] = e; }
        else if (edge_is_else(e))        { if (nel < PROC_SHOW_MAX) elses[nel++] = e; }
        else if (edge_is_exc(e))         { if (nex < PROC_SHOW_MAX) excs[nex++] = e; }
        else if (edge_is_call(e))        { if (nc < PROC_SHOW_MAX) calls[nc++] = e; }
        else if (edge_is_back(e))        { if (nb < PROC_SHOW_MAX) backs[nb++] = e; }
        else                             { if (np < PROC_SHOW_MAX) plain[np++] = e; }
    }
    if (ns > 1) qsort(steps, ns, sizeof steps[0], proc_step_cmp);
    printf("[过程] %s —— %zu 步 + %zu 条件 + %zu 否则 + %zu 异常 + %zu 调用 + %zu 回边"
           "（过程边共 %zu 条）\n",
           root->name ? root->name : "?", ns, ncd, nel, nex, nc, nb,
           ns + nc + nb + ncd + nel + nex);
    for (size_t i = 0; i < ns; ++i)
        printf("  第 %d 步 %-12s（记号 %s，角色=%s）\n", edge_step_index(steps[i]),
               steps[i]->main && steps[i]->main->name ? steps[i]->main->name : "?",
               steps[i]->action && steps[i]->action->name ? steps[i]->action->name : "?",
               assoc_role_name(steps[i]->role));
    for (size_t i = 0; i < ncd; ++i) {
        char cb[64];
        (void)proc_mark_bare(conds[i]->action ? conds[i]->action->name : NULL,
                             PROC_COND_PREFIX, cb, sizeof cb);
        printf("  条件 %-14s → %-12s（记号 %s，角色=%s）\n", cb,
               conds[i]->main && conds[i]->main->name ? conds[i]->main->name : "?",
               conds[i]->action && conds[i]->action->name ? conds[i]->action->name : "?",
               assoc_role_name(conds[i]->role));
    }
    for (size_t i = 0; i < nel; ++i)
        printf("  否则    %-14s（记号 %s，角色=%s）\n",
               elses[i]->main && elses[i]->main->name ? elses[i]->main->name : "?",
               PROC_ELSE_MARK, assoc_role_name(elses[i]->role));
    for (size_t i = 0; i < nex; ++i) {
        char xb[64];
        (void)proc_mark_bare(excs[i]->action ? excs[i]->action->name : NULL,
                             PROC_EXC_PREFIX, xb, sizeof xb);
        printf("  异常 %-14s → %-12s（记号 %s，角色=%s）\n", xb,
               excs[i]->main && excs[i]->main->name ? excs[i]->main->name : "?",
               excs[i]->action && excs[i]->action->name ? excs[i]->action->name : "?",
               assoc_role_name(excs[i]->role));
    }
    for (size_t i = 0; i < nc; ++i)
        printf("  调用    %-14s（记号 %s，角色=%s）\n",
               calls[i]->main && calls[i]->main->name ? calls[i]->main->name : "?",
               PROC_CALL_MARK, assoc_role_name(calls[i]->role));
    for (size_t i = 0; i < nb; ++i)
        printf("  回边 →  %-14s（记号 %s，角色=%s）\n",
               backs[i]->main && backs[i]->main->name ? backs[i]->main->name : "?",
               PROC_BACK_MARK, assoc_role_name(backs[i]->role));
    if (np)
        printf("  另有 %zu 条**不是过程边**的边（角色=%s）—— 过程与共现就靠这个分开\n",
               np, assoc_role_name(plain[0]->role));
    if (!ns && !nc && !nb && !ncd && !nel && !nex) {
        const char *bare = (root->name && strlen(root->name) > strlen(PROC_TOKEN_PREFIX) + 1)
                         ? root->name + strlen(PROC_TOKEN_PREFIX) : "名字";
        printf("  （还没有过程边 —— `::op 加步骤 %s <动作>` 加一步）\n", bare);
    }
}

static void proc_gen(AI *ai, const char *bare);   /* 定义在下面（生成原语程序，C③） */

static void cmd_proc(AI *ai, const char *cmd) {
    if (!ai) return;
    /* 注意：`cmd` 指向的是**去掉 "::" 之后**的命令行（"proc 泡茶"）——
     * 下标按命令名长度算（"proc" 4 个字母），写成 6 会永远拿不到参数（实测踩过）。 */
    const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;
    while (arg && *arg == ' ') arg++;
    if (arg && !strncmp(arg, "gen", 3) && (arg[3] == 0 || arg[3] == ' ')) {
        const char *v = arg + 3;
        while (*v == ' ') v++;
        if (!strncmp(v, "genexec", 7)) {
            const char *w = v + 7;
            while (*w == ' ') w++;
            if (!strcmp(w, "on"))       ai->gen_exec = 1;
            else if (!strcmp(w, "off")) ai->gen_exec = 0;
            else if (*w) { printf("[用法] ::proc genexec on|off\n"); return; }
            printf("[生成的原语程序真跑 = %s]\n", ai->gen_exec ? "开" : "关（默认：只生成 + 校验）");
            return;
        }
        if (!*v) { printf("[用法] ::proc gen <过程名>｜::proc genexec on|off\n"); return; }
        proc_gen(ai, v);
        return;
    }
    if (arg && !strncmp(arg, "eval", 4) && (arg[4] == 0 || arg[4] == ' ')) {
        /* ② 求值层样板：条件里的数值比较（`[条件:3<5]`）真算一遍 */
        const char *v = arg + 4;
        while (*v == ' ') v++;
        if (!strcmp(v, "on"))       ai->eval_num = 1;
        else if (!strcmp(v, "off")) ai->eval_num = 0;
        else if (*v) { printf("[用法] ::proc eval on|off\n"); return; }
        printf("[求值层（数值比较样板）= %s]（%s）\n", ai->eval_num ? "开" : "关（默认）",
               ai->eval_num ? "条件写成 `[条件:3<5]` 时**真算一遍**（算不出就明说判不了，回退图内判据）"
                            : "条件照旧走「提到过/够得着/有据」三档");
        return;
    }
    if (arg && !strncmp(arg, "plan", 4) && (arg[4] == 0 || arg[4] == ' ')) {
        const char *v = arg + 4;
        while (*v == ' ') v++;
        if (!strcmp(v, "on"))       ai->proc_plan = 1;
        else if (!strcmp(v, "off")) ai->proc_plan = 0;
        else if (*v) { printf("[用法] ::proc plan on|off\n"); return; }
        printf("[过程接进决策 = %s]（%s）\n", ai->proc_plan ? "开" : "关（默认）",
               ai->proc_plan ? "问「怎么 X」而我又记过过程 X ⇒ **直接用计划回答**（引擎开着附干跑结论）"
                             : "照旧走流水线（痕里那条「这我记过过程」还留着）");
        return;
    }
    if (arg && !strncmp(arg, "think", 5) && (arg[5] == 0 || arg[5] == ' ')) {
        /* ② 过程接进**思维**（默认关、只读）：思考收尾时自己认"这件事我记过过程" */
        const char *v = arg + 5;
        while (*v == ' ') v++;
        if (!strcmp(v, "on"))       ai->proc_think = 1;
        else if (!strcmp(v, "off")) ai->proc_think = 0;
        else if (*v) { printf("[用法] ::proc think on|off\n"); return; }
        printf("[过程接进思维 = %s]（%s）\n", ai->proc_think ? "开" : "关（默认）",
               ai->proc_think ? "思考收尾时对一下「这件事我记过过程没」；引擎开着时顺手干跑一遍（只读）"
                              : "思考里一个字都不加");
        return;
    }
    if (arg && !strncmp(arg, "talk", 4) && (arg[4] == 0 || arg[4] == ' ')) {
        /* ② 过程记号接进**对话**（默认关）：说「记个过程 泡茶」「第 1 步 烧水」「跑 泡茶」 */
        const char *v = arg + 4;
        while (*v == ' ') v++;
        if (!strcmp(v, "on"))       ai->proc_talk = 1;
        else if (!strcmp(v, "off")) ai->proc_talk = 0;
        else if (*v) { printf("[用法] ::proc talk on|off\n"); return; }
        printf("[过程记号接进对话 = %s]（%s）\n", ai->proc_talk ? "开" : "关（默认）",
               ai->proc_talk ? "「记个过程 X」建 / 「第 N 步 动作」加 / 「跑 X」跑（走受审通道）"
                             : "这些话照走流水线，一句都不认");
        return;
    }
    if (arg && !strncmp(arg, "dry", 3) && (arg[3] == 0 || arg[3] == ' ')) {
        /* 第 9 条 ④ **干跑**（假设世界）：前提不成立改成"假定成立"（记进假设层）、
         * 行为步骤不执行；跑完把假设层 pop 回原样 —— 默认关。 */
        const char *v = arg + 3;
        while (*v == ' ') v++;
        if (!strcmp(v, "on"))       ai->proc_dry = 1;
        else if (!strcmp(v, "off")) ai->proc_dry = 0;
        else if (*v) { printf("[用法] ::proc dry on|off\n"); return; }
        printf("[过程**干跑** = %s]（%s）\n", ai->proc_dry ? "开（默认）" : "关",
               ai->proc_dry ? "前提不成立 → 假定成立（记进假设层）；行为步骤不执行；跑完 pop 干净"
                            : "实跑：前提不成立就是断点；行为步骤走受审通道真执行");
        printf("  假设层就是现成的 `Hypo`（临时覆盖层）：进一个过程压一层、回退按步撤、出时 pop\n");
        return;
    }
    if (arg && (!strncmp(arg, "on", 2) || !strncmp(arg, "off", 3)) &&
        (arg[2] == 0 || arg[2] == ' ' || arg[3] == 0 || arg[3] == ' ')) {
        /* 过程**执行引擎**（第 9 条 ③，默认关）：只开关这一件事，别的行为一个字不变 */
        if (arg[0] == 'o' && arg[1] == 'n')  ai->proc_run = 1;
        else                                 ai->proc_run = 0;
        printf("[过程执行引擎 = %s]（%s）\n", ai->proc_run ? "开" : "关（默认）",
               ai->proc_run ? "`::proc run <名字>` 会真的跑一遍：逐步核对 + 受审执行"
                            : "`::proc run` 只回一句「关着」，既有行为逐字节不变");
        printf("  三条判据都是现成的：① 动作词在图上有没有连结 ② 根与这一步之间的前提成立吗\n"
               "  ③ 是符号节点行为吗（是就走受审通道真执行；要参数的 v1 不猜，只记断点）\n");
        return;
    }
    if (arg && !strncmp(arg, "run", 3) && (arg[3] == 0 || arg[3] == ' ')) {
        const char *w = arg + 3;
        while (*w == ' ') w++;
        if (!*w) { printf("[用法] ::proc run <名字>（先 `::proc on` 打开执行引擎）\n"); return; }
        /* 开关判在引擎入口里（一处），这里只管转过去 */
        char nm[64] = {0};
        if (sscanf(w, "%63s", nm) != 1) return;
        /* §6.509 B3：`::proc run <名字> [实参…]` —— 实参供步骤/断言/条件里的 `$1`..`$4` 用 */
        char abuf[PROC_ARG_MAX][48];
        char *av[PROC_ARG_MAX];
        size_t an = 0;
        const char *q2 = w + strlen(nm);
        size_t skipped = 0;
        while (1) {
            while (*q2 == ' ') ++q2;
            if (!*q2) break;
            char tmp[128] = {0};
            if (sscanf(q2, "%127s", tmp) != 1) break;
            if (an < PROC_ARG_MAX) {
                /* §6.510 超长实参**明说被截断**（以前静默截，跑起来"认不全"却不知道是截断） */
                if (strlen(tmp) >= sizeof abuf[an]) {
                    printf("（实参「%.8s…」超过 %zu 字节，**截断**成 %zu 字节）\n",
                           tmp, strlen(tmp), sizeof abuf[an] - 1);
                    tmp[sizeof abuf[an] - 1] = 0;
                }
                snprintf(abuf[an], sizeof abuf[an], "%s", tmp);
                av[an] = abuf[an];
                ++an;
            } else {
                ++skipped;
            }
            q2 += strlen(tmp);
        }
        if (skipped)
            printf("（实参最多 %d 个：后面 %zu 个**没带进去**）\n", PROC_ARG_MAX, skipped);
        (void)proc_run_args(ai, nm, NULL, av, an);
        return;
    }
    if (arg && *arg) {
        char w[64] = {0};
        if (sscanf(arg, "%63s", w) != 1) return;
        char full[80];
        snprintf(full, sizeof full, "%s%s]", PROC_TOKEN_PREFIX, w);
        const Token *root = find_token_const(ai->pool, full);
        if (!root) { printf("[没有这个过程：%s —— `::op 建过程 %s` 建一个]\n", w, w); return; }
        proc_print_one(root);
        return;
    }
    size_t n = 0;
    for (size_t i = 0; i < ai->pool->count; ++i) {
        const Token *t = ai->pool->tokens[i];
        if (!t || !t->name || t->is_garbage) continue;
        if (strncmp(t->name, PROC_TOKEN_PREFIX, strlen(PROC_TOKEN_PREFIX)) != 0) continue;
        proc_print_one(t);
        n++;
    }
    if (!n)
        printf("[还没有过程 —— `::op 建过程 <名字>` 建一个，再用 `::op 加步骤` 加步骤]\n"
               "  过程边与共现边靠 **role 标记**分开（用户 2026-10-10 拍板的方案）\n");
}

static void cmd_prims(AI *ai) {
    /* **从原语表生成**（`token_lang.h` 的 PRIMS[] + PRIM_SYMS[]）——
     * 以前这里手抄了第三份名字清单，加原语时它不会跟着变：
     * 症状是 `::prims` 漏列新原语（**文档骗人**，和当年命令表那个坑同一类）。 */
    size_t np = prim_count(), ns = 0;
    while (PRIM_SYMS[ns]) ns++;
    printf("[原语 %zu 条 + 符号 %zu 个]\n", np, ns);
    for (size_t i = 0; PRIMS[i].name; ++i) {
        /* 名字 + **栈效应**（同一张表；干跑校验器判的就是它 —— 白箱：别让人猜） */
        printf("  %s  （%s）\n", PRIMS[i].name, prim_effect_text(PRIMS[i].kind));
        if (ai) (void)pool_token_intern(ai->pool, PRIMS[i].name);   /* 列出来就顺带认得出 */
    }
    for (size_t i = 0; PRIM_SYMS[i]; ++i) {
        printf("  %s （符号）\n", PRIM_SYMS[i]);
        if (ai) (void)pool_token_intern(ai->pool, PRIM_SYMS[i]);
    }
}

/* 生成：从 seed 词出发。 */
static void cmd_gen(AI *ai, const char *arg) {
    if (!arg || !*arg) { printf("[用法] ::gen <词>\n"); return; }
    char seedbuf[256];
    snprintf(seedbuf, sizeof seedbuf, "%s", arg);
    Token *seed = pool_token_intern(ai->pool, seedbuf);
    if (!seed) { printf("[空的 seed]\n"); return; }
    float conf = 0.0f;
    char *resp = ai_plan_and_act(ai, seed, NULL, &conf, NULL, 0);
    printf("conf=%.3f  %s\n", (double)conf, resp ? resp : "");
    free(resp);
}

/* 自由联想：只跑关联链，把「想出来的东西」打印出来（不决定回复）。 */
static void cmd_free(AI *ai, const char *text) {
    if (!text || !*text) {
        /* 没给词：把上一轮的内部联想拿出来看 */
        if (ai->last_idea) printf("[内部联想] %s\n", ai->last_idea);
        else printf("[还没有联想产物；给它一个词，或先说句话]\n");
        return;
    }
    size_t n;
    char **words = ai_tokenize(ai, text, &n);
    if (!words || n == 0) { ai_free_words(words, n); printf("[空的]\n"); return; }
    Token *seed = pool_token_intern(ai->pool, words[n - 1]);
    float conf = 0.0f;
    char *idea = ai_plan_and_act(ai, seed, NULL, &conf, words, n);
    printf("[自由联想] %s\n", idea ? idea : "(没联想出来)");
    if (idea) {
        /* 用 last_walk_path（被选中那条候选的路径）：last_path 是循环里最后生成的那条，
         * 和上面打印的产物未必是同一条。模型刚加载、还没游走过时退回 last_path。 */
        const AIPath *wp = (ai->last_walk_path.n > 0) ? &ai->last_walk_path : &ai->last_path;
        printf("[路径]");
        for (size_t i = 0; i < wp->n; ++i)
            printf(" %s", wp->path[i] && wp->path[i]->name
                          ? wp->path[i]->name : "?");
        printf("\n");
    }
    free(idea);
    ai_free_words(words, n);
}

/* 思考：看每个词的感知子图。 */
static void cmd_think(AI *ai, const char *text) {
    if (!text || !*text) { printf("[用法] ::think <文本>\n"); return; }
    size_t n;
    char **words = ai_tokenize(ai, text, &n);
    if (!words || n == 0) { ai_free_words(words, n); printf("[没有可思考的词]\n"); return; }
    printf("[思考 %zu 个词]\n", n);
    for (size_t i = 0; i < n; ++i) {
        Token *t = pool_token_intern(ai->pool, words[i]);
        printf("  %-14s 边=%zu 状态=%u 缺失感=%.2f\n", words[i],
               t ? t->count : 0, t ? (unsigned)t->mem_state : 0,
               t ? (double)token_gap(t) : 1.0);
    }
    ai_free_words(words, n);
}

/* 把一行按空白切成词（`::asm` 的输入语法；**不许**用 ai_tokenize —— 那是中文/词表那一路的）。
 * 返回词数；`names` 指向 `buf` 里的片段。 */
static size_t asm_split(const char *src, char *buf, size_t cap, const char **names, size_t nmax) {
    size_t n = 0;
    if (!src || !buf || !cap) return 0;
    snprintf(buf, cap, "%s", src);
    char *q = buf;
    while (*q && n < nmax) {
        while (*q == ' ' || *q == '\t') q++;
        if (!*q) break;
        char *s = q;
        while (*q && *q != ' ' && *q != '\t') q++;
        if (*q) *q++ = 0;
        names[n++] = s;
    }
    return n;
}

/* 语言层直接执行一串原语名（与语料同一路径）。
 * `ai->asm_check_on` 开着时先**干跑校验**（token_check_program）：没过就不执行 ——
 * 这是"语法约束/校验"落到 CLI 的那一步（线 A ④）。默认关 = 与今天逐字节相同。 */
/* ============ C③ **生成原语程序**（§6.96）：把过程翻译成原语序列 ============
 *
 * 这是"会写代码"这一线缺的那一节：以前只会**读外面写好的**程序（`code.h` 明说不生成代码）。
 * 现在拿一个**过程**（`[过程:X]` 的步骤/条件/否则）当意图，翻译成**原语程序文本**，
 * 先过 `token_check_program` 干跑校验，再（可选）走受审通道真执行。
 *
 * 为什么是原语语言而不是 C：原语层是这个项目**自己能读懂、能校验、能审计**的语言；
 * 生成 C 需要"意图↔C"的对照语料（属于语料类，用户明确不碰）。
 *
 * 形状（都按 `PRIMS[]` 里声明的栈效应来，保证**过校验**）：
 *   步骤        → `[原语:对象] <动作词>`（动作词是 `[执行:…]` 时再补一个 `[原语:执行]`）
 *   条件/否则   → `[原语:对象] <条件词> [原语:如果] [原语:对象] <条件动作> [原语:否则] [原语:对象] <否则动作> [原语:结束]`
 *   回边/循环   → **不翻译**（原语层没有循环操作）—— 照实说，不假装。
 * 生成的东西**不直接进图**：它是文本，走校验 + （可选）执行，跟 `::asm` 同一条路。 */
static void proc_gen(AI *ai, const char *bare) {
    Token *root = proc_root_of(ai, bare);
    if (!root) { printf("[生成] 没有这个过程：%s\n", bare); return; }
    /* 步骤：按步号排（小数组，选择排序足够） */
    const Token *step_tok[32];
    int step_idx[32];
    size_t ns = 0;
    for (size_t i = 0; i < root->count && ns < 32; ++i) {
        int k = edge_step_index(&token_assocs_ro(root)[i]);
        if (k > 0 && token_assocs_ro(root)[i].main) { step_tok[ns] = token_assocs_ro(root)[i].main; step_idx[ns] = k; ns++; }
    }
    for (size_t i = 0; i + 1 < ns; ++i)
        for (size_t j = i + 1; j < ns; ++j)
            if (step_idx[j] < step_idx[i]) {
                const Token *tt = step_tok[i]; step_tok[i] = step_tok[j]; step_tok[j] = tt;
                int kk = step_idx[i]; step_idx[i] = step_idx[j]; step_idx[j] = kk;
            }
    char prog[2048];
    size_t off = 0;
    #define PG_ADD(str_) do { const char *q_ = (str_); \
        while (*q_ && off + 1 < sizeof prog) prog[off++] = *q_++; } while (0)
    for (size_t i = 0; i < ns; ++i) {
        PG_ADD("[原语:对象] "); PG_ADD(step_tok[i]->name ? step_tok[i]->name : "?"); PG_ADD(" ");
        if (step_tok[i]->name && strncmp(step_tok[i]->name, MICRO_EXEC_TOKEN_PREFIX,
                                         strlen(MICRO_EXEC_TOKEN_PREFIX)) == 0)
            PG_ADD("[原语:执行] ");
    }
    for (size_t i = 0; i < root->count; ++i) {
        const AssocEntry *e = &token_assocs_ro(root)[i];
        if (!edge_is_cond(e)) continue;
        char cb[64];
        (void)proc_mark_bare(e->action ? e->action->name : NULL, PROC_COND_PREFIX, cb, sizeof cb);
        PG_ADD("[原语:对象] "); PG_ADD(cb); PG_ADD(" [原语:如果] [原语:对象] ");
        PG_ADD(e->main && e->main->name ? e->main->name : "?");
        PG_ADD(" ");
        for (size_t k = 0; k < root->count; ++k)        /* 否则支（只取第一条） */
            if (edge_is_else(&token_assocs_ro(root)[k])) {
                PG_ADD("[原语:否则] [原语:对象] ");
                PG_ADD(token_assocs_ro(root)[k].main && token_assocs_ro(root)[k].main->name
                       ? token_assocs_ro(root)[k].main->name : "?");
                PG_ADD(" ");
                break;
            }
        PG_ADD("[原语:结束] ");
    }
    prog[off] = 0;
    #undef PG_ADD
    printf("[生成] 过程「%s」⇒ 原语程序（%zu 字节）：\n  %s\n", bare, off, prog);
    /* 拆词 → 干跑校验（和 `::asm` 同一条判据）→（可选）受审执行 */
    {
        char sbuf[2048];
        const char *names[256];
        size_t n = asm_split(prog, sbuf, sizeof sbuf, names, 256);
        TokenCheck ck;
        token_check_program(names, n, &ck);
        printf("[生成] 干跑校验：%s（%d 条问题 / %zu 个词）\n",
               ck.n_err ? "**没过**" : "通过", ck.n_err, n);
        if (ck.n_err) { token_check_print(&ck); return; }
        if (ai->gen_exec) {
            token_run_names_ctx(ai->pool, names, n, interp_op_host, ai);
            printf("[生成] 已走受审通道执行（%zu 个词）\n", n);
        } else {
            printf("[生成] 校验通过；要真跑：`::proc genexec on`\n");
        }
    }
}

static void cmd_asm(AI *ai, const char *src) {
    if (!src || !*src) { printf("[用法] ::asm <原语序列>｜::asm check on|off\n"); return; }
    char buf[4096];
    const char *names[256];
    size_t n = asm_split(src, buf, sizeof buf, names, 256);
    if (n == 0) {
        if (ai->asm_check_on) {                       /* 空程序在校验里也是一条问题 */
            TokenCheck ck;
            token_check_program(names, 0, &ck);
            token_check_print(&ck);
            return;
        }
        printf("[空的序列]\n");
        return;
    }
    if (ai->asm_check_on) {
        TokenCheck ck;
        token_check_program(names, n, &ck);
        token_check_print(&ck);
        if (ck.n_err) return;                         /* 没过就不执行：图一个字都不动 */
    }
    /* **观察遍**（和语料那条路一致，§6.80）：语料行一直是"先观察 n-gram、再跑原语"两步，
     * 但 `::asm` 以前只跑原语 ⇒ 同一串东西在语料里学得到、在 `::asm` 里学不到
     * （实测 `甲 乙 丙 连接` 只建 乙→丙，甲→乙 那条共现边没有）。补上这一步。 */
    token_observe_names(ai->pool, (const char *const *)names, n, 5);
    token_run_names_ctx(ai->pool, names, n, interp_op_host, ai);
    printf("[执行了 %zu 个符号节点]（另：观察遍也走了一遍 —— 和语料行同一条路）\n", n);
}

/* `::asm check [on|off]`：看/切干跑校验（默认关，`AIP_ASMCHECK=1`） */
static void cmd_asm_check(AI *ai, const char *arg) {
    if (arg && !strcmp(arg, "on"))  { ai->asm_check_on = 1; printf("[原语干跑校验 = 开]\n"); }
    else if (arg && !strcmp(arg, "off")) { ai->asm_check_on = 0; printf("[原语干跑校验 = 关]\n"); }
    else if (arg && *arg) { printf("[用法] ::asm check on|off\n"); return; }
    else printf("[原语干跑校验 = %s（默认关；AIP_ASMCHECK=1）]\n", ai->asm_check_on ? "开" : "关");
    printf("开着时 `::asm <序列>` 先干跑：认「未知原语名 / 括号不配对 / 操作数不够 /"
           " 如果-结束不配对 / 空程序 / 参数缺失」，**没过就不执行**。\n");
    printf("  判据来自原语表里**代码真实行为**的栈效应（`[原语:分割]` 是清空整栈、"
           "`包裹/嵌套/捆绑` 是整栈折成一个 —— 名字与行为不一致的地方按行为写）。\n");
    printf("  干跑**不 intern**：打错的原语名不会被当场造成符号节点。\n");
}

/* §6.248 写后读回校验的钩子：`ai_write_rel` 声称成功之后，用**读路径**复核一遍。
 * 放在 main.c 是因为 rel_direct/rel_direct_neg 在 rel.h（ai.h 之后才 include）。 */
static int aip_rel_verify(const Token *a, const Token *b, RelId rid, int neg) {
    return neg ? rel_direct_neg((Token *)a, rid, (Token *)b) : rel_direct((Token *)a, rid, (Token *)b);
}

/* §6.600 **parts 上下文的生命周期**：`Agent.parts` 指向的上下文绑定在**某个池**上。
 * 只要池子被换掉/释放（`::load`、`::brain use/drop`、退出），旧上下文里 `pt->pool` 就是**悬垂**
 * 指针 —— 之后任何一次 `::parts attach` 走到 `aip_parts_close(pt)` 就是 use-after-free（实测 SEGV）。
 * 所以换脑之前统一走这一个口：先 close（它会把还挂在磁盘上的边读回来），再清池上的钩子。 */
static void brain_parts_release(Agent *a) {
    if (!a) return;
    AI *b = a->brain;
    if (a->parts) {
        AIPartsClose cr = aip_parts_close((AIParts *)a->parts);
        a->parts = NULL;
        if (cr.resolved || cr.lost)
            printf("[分段加载] 换脑之前读回 %zu 个词的边%s\n", cr.resolved,
                   cr.lost ? "（有词读不回来，边已丢）" : "");
    }
    if (b && b->pool) {
        /* 池上的三个钩子也清掉：它们指向的上下文可能已经被 close 掉了 */
        if (b->pool->parts) b->pool->parts = NULL;
        if (b->pool->part_load) b->pool->part_load = NULL;
        if (b->pool->part_touch) b->pool->part_touch = NULL;
    }
}

/* §6.603 **裁决建议**：一条独占矛盾该怎么撤？（只建议，不下手）
 * 证据顺序（越靠前越硬）：
 *   ① 只有一条是**用户教的**（图上有 `[教:…]` 留痕）⇒ 撤另一条（"你教的那条更可信"）；
 *   ② 否则比**写入序号 `seq`**：后说的算（§6.585 的老规矩）；
 *   ③ 否则比**命中数**：差 2 倍以上才说话（"证据更少"）；
 *   ④ 都对不上就说"看不出该撤哪条"（不硬编一个理由）。
 * 返回要撤的那个 Token（NULL = 不表态），`why` 里写理由。 */
static Token *contradict_verdict(AI *b, const AipExclConflict *r, char *why, size_t cap) {
    if (why && cap) why[0] = 0;
    if (!b || !r) return NULL;
    Token *A = pool_token_by_id(b->pool, r->a_id);
    Token *B1 = pool_token_by_id(b->pool, r->b1_id);
    Token *B2 = pool_token_by_id(b->pool, r->b2_id);
    if (!A || !B1 || !B2) return NULL;
    const AssocEntry *e1 = NULL, *e2 = NULL;
    uint16_t bit = REL_BIT(r->rid);
    for (size_t i = 0; i < A->count; ++i) {
        const AssocEntry *e = &token_assocs_ro(A)[i];
        if (!(e->rel & bit)) continue;
        if (e->main == B1 && !e1) e1 = e;
        if (e->main == B2 && !e2) e2 = e;
    }
    if (!e1 || !e2) return NULL;
    /* ① 教学留痕：名字和 `agent_teach_name` 同一份规则 */
    char mk[160];
    int t1, t2;
    agent_teach_name(mk, sizeof mk, A->name ? A->name : "", 0, rel_name_of(b, r->rid),
                     B1->name ? B1->name : "");
    { Token *m = pool_find(b->pool, mk); t1 = (m && !m->is_garbage); }
    agent_teach_name(mk, sizeof mk, A->name ? A->name : "", 0, rel_name_of(b, r->rid),
                     B2->name ? B2->name : "");
    { Token *m = pool_find(b->pool, mk); t2 = (m && !m->is_garbage); }
    if (t1 != t2) {
        snprintf(why, cap, "你教的那条更可信（%s 有教学留痕）", t1 ? B1->name : B2->name);
        return t1 ? B2 : B1;
    }
    /* ② 写入序号：后说的算 */
    if (e1->seq != e2->seq) {
        snprintf(why, cap, "后说的算（写入序号 %u / %u，撤序号小的那条）", e1->seq, e2->seq);
        return (e1->seq < e2->seq) ? B1 : B2;
    }
    /* ③ 命中数：差 2 倍以上才说话 */
    {
        uint32_t h1 = e1->hits, h2 = e2->hits;
        uint32_t hi = h1 > h2 ? h1 : h2, lo = h1 > h2 ? h2 : h1;
        if (lo == 0 || hi >= lo * 2) {
            snprintf(why, cap, "证据更少（命中 %u vs %u）", h1, h2);
            return (h1 < h2) ? B1 : B2;
        }
    }
    snprintf(why, cap, "看不出该撤哪条（教学留痕/写入序号/命中都相当）");
    return NULL;
}

/* §6.640 归纳用的"关系词"判据（用当前 AI 的关系表） */
static AI *g_lang_ai;
static int lang_rel_word_cb(const char *zh) {
    return g_lang_ai && zh && rel_id_of(g_lang_ai, zh, 0) != 0;
}

/* §6.711 打开着的语料分片（CLI 级状态）*/
static C7B *g_c7b = NULL;

/* §6.760 **逻辑律表**（数据，不是代码）：`rules.txt` 一行 `unique <关系>`。
 * 为什么需要：`::solve` 的"每行恰好一个、每列至多一个"原来是写死的；
 * 用户要求"图里放之大部分地方都准的逻辑"，于是把律做成数据 —— 换题/加律都不用改代码。
 * ⚠ 试过用普通事实表达（`吃 唯一 是` / `规则:唯一 适用 吃`）：**都不进图**（关系名当主/宾会被拒）。 */
/* §6.773 **自由符号池**：自由符号住在**独立的 TokenPool** 里 ——
 * 主图的节点数/边数一点不变（`tests/factorymodel.sh` 的指纹不会被它扰动）。
 * 代价（照实说）：
 *   · 自由符号**不存盘**（`::save` 只存主池）⇒ 会话结束就没了，这正合"草稿"语义；
 *   · 与知识的连接走**假设层**（`hypo_add`，pop 就撤），不写进主图边。
 * 好处：这是"自由图符号"最干净的形态 —— 只跟自己人连，跟知识只临时沾一下。 */
static TokenPool *g_freepool = NULL;
static TokenPool *freepool_get(void) {
    if (!g_freepool) g_freepool = pool_new();
    return g_freepool;
}

#define N_RULES 64   /* laws.txt 里最多这么多条 */
static char g_rule_unique[N_RULES][32];
static int  g_nrule_unique = 0;

static int rule_unique_has(const char *rel) {
    for (int i = 0; i < g_nrule_unique; ++i) if (!strcmp(g_rule_unique[i], rel)) return 1;
    return 0;
}
static void rule_unique_add(const char *rel) {
    if (!rel || !*rel || rule_unique_has(rel)) return;
    if (g_nrule_unique >= N_RULES) return;
    snprintf(g_rule_unique[g_nrule_unique], sizeof g_rule_unique[0], "%s", rel);
    g_nrule_unique++;
}
/* 从 rules.txt 读（可选文件；不存在就空表） */
static void laws_load(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char kind[32] = {0}, rel[32] = {0};
        if (sscanf(line, "%31s %31s", kind, rel) == 2 && !strcmp(kind, "unique")) rule_unique_add(rel);
    }
    fclose(f);
}
static void laws_save(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    for (int i = 0; i < g_nrule_unique; ++i) fprintf(f, "unique %s\n", g_rule_unique[i]);
    fclose(f);
}


/* 图上的 ARC 策略：`变换库 有 深度3`、`变换库 有 预算240000`。
 * 读不到就用缺省（深度 3 / 预算 24 万）。**策略也在图里**，改它不用重编译。 */
static void arc_graph_cfg(AI *ai, int *depth, int *budget) {
    if (!ai) return;
    Token *lib = pool_find(ai->pool, "变换库");
    if (!lib) return;
    RelId rid = rel_id_of(ai, "有", 0);
    if (!rid) return;
    char nm[24];
    for (int k = 1; k <= ARC_MAX_DEPTH; ++k) {
        snprintf(nm, sizeof nm, "深度%d", k);
        Token *o = pool_find(ai->pool, nm);
        if (o && rel_direct(lib, rid, o)) *depth = k;
    }
    static const long tiers[] = {60000L, 120000L, 240000L, 480000L};
    for (int k = 0; k < 4; ++k) {
        snprintf(nm, sizeof nm, "预算%ld", tiers[k]);
        Token *o = pool_find(ai->pool, nm);
        if (o && rel_direct(lib, rid, o)) *budget = (int)(tiers[k] / 30000L);
    }
}

/* 写策略：同一组事实里"只有一个成立"，其余写成否定边（读侧只认肯定边） */
static void arc_graph_set_cfg(AI *ai, const char *kind, int value) {
    Token *lib = pool_token_intern(ai->pool, "变换库");
    RelId rid = rel_id_of(ai, "有", 1);
    if (!rid) return;
    char nm[24];
    static const long tiers[] = {60000L, 120000L, 240000L, 480000L};
    if (!strcmp(kind, "depth")) {
        for (int k = 1; k <= ARC_MAX_DEPTH; ++k) {
            snprintf(nm, sizeof nm, "深度%d", k);
            Token *o = pool_token_intern(ai->pool, nm);
            ai_write_rel(ai, lib, o, rid, (k == value) ? 0 : 1, AI_WSRC_RELATION);
        }
    } else {
        for (int k = 0; k < 4; ++k) {
            snprintf(nm, sizeof nm, "预算%ld", tiers[k]);
            Token *o = pool_token_intern(ai->pool, nm);
            ai_write_rel(ai, lib, o, rid, (tiers[k] == (long)value) ? 0 : 1, AI_WSRC_RELATION);
        }
    }
}

/* ---------------- §6.779 ARC：图上的变换表 ---------------- */
typedef struct { int op; int enabled; } ArcOpPick;

/* 从图里读"有哪些变换、哪些被停用"。
 * 图上**一个 `变换:` 节点都没有** ⇒ 返回 0（调用方退回表里全部，别让空图把能力关掉）。 */
static int arc_graph_picks(AI *ai, ArcOpPick *out, int max) {
    if (!ai) return 0;
    RelId rid_have = rel_id_of(ai, "有", 0);
    Token *t_yes = pool_find(ai->pool, "是");
    Token *t_no  = pool_find(ai->pool, "否");
    int n = 0;
    for (int i = 0; i < ARC_N_OPS && n < max; ++i) {
        char nm[80];
        snprintf(nm, sizeof nm, "变换:%s", ARC_OPS[i].name);
        Token *t = pool_find(ai->pool, nm);
        if (!t) continue;
        int en = 1;
        if (rid_have && t_no && rel_direct(t, rid_have, t_no)) en = 0;
        if (rid_have && t_yes && rel_direct(t, rid_have, t_yes)) en = 1;
        out[n].op = i; out[n].enabled = en; n++;
    }
    return n;
}

/* 把一个变换登记进图（幂等）：属于 变换类:X / 有 序号 N / 有 启用 是 */
static void arc_graph_put(AI *ai, int i, int ordinal) {
    char nm[80], cn[80], on[16];
    snprintf(nm, sizeof nm, "变换:%s", ARC_OPS[i].name);
    snprintf(cn, sizeof cn, "变换类:%s", ARC_OPS[i].cls);
    snprintf(on, sizeof on, "%d", ordinal);
    Token *t = pool_token_intern(ai->pool, nm);
    Token *k = pool_token_intern(ai->pool, cn);
    Token *o = pool_token_intern(ai->pool, on);
    Token *yes = pool_token_intern(ai->pool, "是");
    uint8_t r_belong = rel_id_of(ai, "属于", 1);
    uint8_t r_have = rel_id_of(ai, "有", 1);
    if (r_belong) ai_write_rel(ai, t, k, r_belong, 0, AI_WSRC_RELATION);
    if (r_have) ai_write_rel(ai, t, o, r_have, 0, AI_WSRC_RELATION);
    if (r_have) ai_write_rel(ai, t, yes, r_have, 0, AI_WSRC_RELATION);
}

/* 开/关一个变换：写的是**图上的事实**（`有 是` / `有 否`），不碰代码 */
static int arc_graph_toggle(AI *ai, const char *name, int on) {
    char nm[80];
    snprintf(nm, sizeof nm, "变换:%s", name);
    Token *t = pool_find(ai->pool, nm);
    if (!t) return -1;
    uint8_t r_have = rel_id_of(ai, "有", 1);
    Token *keep = pool_token_intern(ai->pool, on ? "是" : "否");
    Token *drop = pool_token_intern(ai->pool, on ? "否" : "是");
    if (!r_have) return -1;
    ai_write_rel(ai, t, drop, r_have, 1, AI_WSRC_RELATION);   /* 撤销另一面（否定边） */
    ai_write_rel(ai, t, keep, r_have, 0, AI_WSRC_RELATION);
    return 0;
}



/* ---------------- §6.800 单位表：内置 ↔ 图 ---------------- */
/* 把内置表写成图事实。编码：`单位表:<维>` --[有]--> <单位>；<单位> --[倍数]--> n/d；温度再 --[偏移]--> n/d */
static int unit_sync(AI *br) {
    units_builtin();
    RelId rid_have = rel_id_of(br, "有", 1);
    RelId rid_scale = rel_id_of(br, "倍数", 1);
    RelId rid_off = rel_id_of(br, "偏移", 1);
    if (!rid_have) return 0;
    int n = 0;
    for (int i = 0; i < g_units_n; ++i) {
        char lib[96];
        snprintf(lib, sizeof lib, "单位表:%s", g_units[i].dim);
        Token *lt = pool_token_intern(br->pool, lib);
        Token *ut = pool_token_intern(br->pool, g_units[i].unit);
        if (!lt || !ut) continue;
        if (ai_write_rel(br, lt, ut, rid_have, 0, AI_WSRC_RELATION) == 0) n++;
        char sc[64], of[64];
        snprintf(sc, sizeof sc, "%lld/%lld", (long long)g_units[i].scale.n, (long long)g_units[i].scale.d);
        snprintf(of, sizeof of, "%lld/%lld", (long long)g_units[i].offset.n, (long long)g_units[i].offset.d);
        Token *st = pool_token_intern(br->pool, sc);
        if (st && rid_scale) ai_write_rel(br, ut, st, rid_scale, 0, AI_WSRC_RELATION);
        Token *ot = pool_token_intern(br->pool, of);
        if (ot && rid_off) ai_write_rel(br, ut, ot, rid_off, 0, AI_WSRC_RELATION);
    }
    return n;
}

/* 从 "n/d" 字符串解析有理数 */
static CalcRat unit_parse_rat(const char *s) {
    if (!s || !*s) return calc_bad();
    CalcP c; c.p = s; c.err = 0;
    CalcRat r = calc_expr(&c);
    calc_ws(&c);
    return (c.err || *c.p) ? calc_bad() : r;
}

/* 图 → 表：`AIP_UNITS=graph` 时**整张表只从图里来**（证明图能独立顶住）；
 * 默认只把图上的值当**覆盖**（改一个系数不用改代码）。 */
static void unit_apply_graph(AI *br) {
    const char *mode = getenv("AIP_UNITS");
    int only_graph = mode && !strcmp(mode, "graph");
    if (only_graph) units_reset();
    if (!br) return;
    RelId rid_have = rel_id_of(br, "有", 0);
    RelId rid_scale = rel_id_of(br, "倍数", 0);
    RelId rid_off = rel_id_of(br, "偏移", 0);
    /* 先扫"单位表:<维>"节点，建 (维, 单位) 列表 */
    static char dims[UNITS_MAX][24], names[UNITS_MAX][32];
    static CalcRat scales[UNITS_MAX], offs[UNITS_MAX];
    int n = 0;
    if (only_graph) {
        for (size_t i = 0; i < br->pool->count && n < UNITS_MAX; ++i) {
            Token *tk = br->pool->tokens[i];
            if (!tk || !tk->name || strncmp(tk->name, "单位表:", strlen("单位表:"))) continue;
            const char *dim = tk->name + strlen("单位表:");
            for (size_t k = 0; k < tk->count && n < UNITS_MAX; ++k) {
                const AssocEntry *e = &token_assocs_ro(tk)[k];
                if (!e->main || !e->main->name || !rel_edge_is(e, rid_have, NULL)) continue;
                snprintf(dims[n], sizeof dims[n], "%.23s", dim);
                snprintf(names[n], sizeof names[n], "%.31s", e->main->name);
                scales[n] = calc_mk(1, 1);
                offs[n] = calc_mk(0, 1);
                ++n;
            }
        }
        /* 再补每个单位的系数/偏移 */
        for (int i = 0; i < n; ++i) {
            Token *ut = pool_find(br->pool, names[i]);
            if (!ut) continue;
            for (size_t k = 0; k < ut->count; ++k) {
                const AssocEntry *e = &token_assocs_ro(ut)[k];
                if (!e->main || !e->main->name) continue;
                /* §6.800 `倍数`/`偏移` 是**动态关系**（`::unit sync` 当场登记的）⇒ 必须用
                 * rel_edge_is（位掩码只认核心关系；第一版用位掩码，系数全被忽略、默认成 1/1，
                 * 实测「3 米 = 3 厘米」）。 */
                if (rid_scale && rel_edge_is(e, rid_scale, NULL)) {
                    CalcRat r = unit_parse_rat(e->main->name);
                    if (r.ok) scales[i] = r;
                }
                if (rid_off && rel_edge_is(e, rid_off, NULL)) {
                    CalcRat r = unit_parse_rat(e->main->name);
                    if (r.ok) offs[i] = r;
                }
            }
        }
        /* 装进全局表 */
        g_units_n = 0;
        for (int i = 0; i < n && g_units_n < UNITS_MAX; ++i) {
            static char dimkeep[UNITS_MAX][24], namekeep[UNITS_MAX][32];
            snprintf(dimkeep[g_units_n], sizeof dimkeep[0], "%.23s", dims[i]);
            snprintf(namekeep[g_units_n], sizeof namekeep[0], "%.31s", names[i]);
            g_units[g_units_n].dim = dimkeep[g_units_n];
            g_units[g_units_n].unit = namekeep[g_units_n];
            g_units[g_units_n].scale = scales[i];
            g_units[g_units_n].offset = offs[i];
            ++g_units_n;
        }
        return;
    }
    /* 覆盖模式：只改图上明确写了的那些单位 */
    units_builtin();
    for (int i = 0; i < g_units_n; ++i) {
        Token *ut = pool_find(br->pool, g_units[i].unit);
        if (!ut) continue;
        for (size_t k = 0; k < ut->count; ++k) {
            const AssocEntry *e = &token_assocs_ro(ut)[k];
            if (!e->main || !e->main->name) continue;
            if (rid_scale && rel_edge_is(e, rid_scale, NULL)) {
                CalcRat r = unit_parse_rat(e->main->name);
                if (r.ok) g_units[i].scale = r;
            }
            if (rid_off && rel_edge_is(e, rid_off, NULL)) {
                CalcRat r = unit_parse_rat(e->main->name);
                if (r.ok) g_units[i].offset = r;
            }
        }
    }
}

/* 第 3 步：**子目标 → 过程记号 → `::proc run`**（docs/step3-plan.md）。
 *
 * `::prove` 证不出来时，`rule_prove` 已经写好一份"缺口"文本（`事实：` / `子目标：` 两种行）。
 * 这一步把这份文本**记成一条过程**，让 `::proc run` 能按步跑、逐步说核对结果：
 *   · `事实：P(…)`   = 这次已经认得的那一步 ⇒ 说「认识（成立）」；
 *   · `子目标：P(…)` = 还差的那一步         ⇒ 说「缺条件：P(…)」。
 * 形状照 micro.h 的 MOD_ADD_ASSOC（第 9 条 ①）：
 *   根 `[过程:目标文本]`；每条一步 `[步骤:N@说:…]`（`proc_step_say` 读的就是动作槽），
 *   边的 role 标成**过程** —— 插词/加前提的守卫（`micro_edge_removable`）于是绕开它。
 * 只建一次：目标的过程已经有步骤就原样返回 0（重复 prove 不会把步骤越堆越多）。
 * 返回建了几步；`bare_out` 带出目标文本（`::proc run` 的写法），空目标/失败时为空串。 */
static size_t proc_build_from_prove(AI *ai, const char *name, char *const *args, size_t nargs,
                                    const char *trace, char *bare_out, size_t bare_cap) {
    if (bare_out && bare_cap) bare_out[0] = 0;
    if (!ai || !name || !name[0] || !args || nargs == 0 || nargs > PRED_MAX_ARGS) return 0;
    if (!trace) return 0;
    char full[PRED_NAME_CAP];
    if (!rule_atom_text(name, args, nargs, full, sizeof full)) return 0;
    /* `pred_full_name` 给的是完整实例名 `[谓词:祖先(甲,丁)]`；过程根 / `::proc run` 要的是**裸文本** */
    if (strncmp(full, PRED_PREFIX, strlen(PRED_PREFIX)) != 0) return 0;
    const char *pl = full + strlen(PRED_PREFIX);
    size_t plen = strlen(pl);
    if (plen && pl[plen - 1] == ']') plen--;
    char bare[PRED_NAME_CAP];
    snprintf(bare, sizeof bare, "%.*s", (int)plen, pl);
    if (bare_out && bare_cap) snprintf(bare_out, bare_cap, "%s", bare);
    char rootname[PRED_NAME_CAP + 16];
    int rn = snprintf(rootname, sizeof rootname, "%s%s]", PROC_TOKEN_PREFIX, bare);
    if (rn <= 0 || (size_t)rn >= sizeof rootname) return 0;
    Token *root = pool_token_intern(ai->pool, rootname);
    if (!root) return 0;
    /* 已经记过（有步骤边）⇒ 不再动它：同一条过程不该越堆越长 */
    for (size_t i = 0; i < root->count; ++i)
        if (edge_step_index(&token_assocs(root)[i]) > 0) return 0;
    char seen[32][PRED_NAME_CAP];
    size_t nseen = 0, made = 0;
    const char *p = trace;
    while (p && *p) {
        const char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        char line[256];
        if (len >= sizeof line) len = sizeof line - 1;
        memcpy(line, p, len); line[len] = 0;
        const char *q = NULL;
        if (!strncmp(line, "事实：", strlen("事实：")))       q = line + strlen("事实：");
        else if (!strncmp(line, "子目标：", strlen("子目标："))) q = line + strlen("子目标：");
        if (q) {
            /* 原子 = 到第一个空白为止（trace 的行尾是「证不出来 / 图里没有…」，不是原子的一部分） */
            char atom[PRED_NAME_CAP];
            size_t k = 0;
            while (q[k] && q[k] != ' ' && q[k] != '\t' && k + 1 < sizeof atom) { atom[k] = q[k]; k++; }
            atom[k] = 0;
            /* 只要具体的 `名字(参数…)`：`父(…)`（图里没实例）里的省略号不是词，跳过 */
            if (atom[0] && strchr(atom, '(') && !strstr(atom, "…")) {
                int dup = 0;
                for (size_t s = 0; s < nseen; ++s)
                    if (!strcmp(seen[s], atom)) { dup = 1; break; }
                if (dup) { /* 同一个子目标只记一步 */ }
                else if (nseen >= 32) break;       /* 步骤上限：和 RuleTrace 的步数上限同一个量级 */
                else {
                    snprintf(seen[nseen++], sizeof seen[0], "%s", atom);
                    char par[PRED_NAME_CAP];
                    snprintf(par, sizeof par, "%s", atom);
                    char pn[48];
                    char *pa[PRED_MAX_ARGS];
                    size_t pan = 0;
                    RuleAtom at;
                    memset(&at, 0, sizeof at);
                    if (rule_parse_atom(par, pn, sizeof pn, pa, &pan) && pan <= PRED_MAX_ARGS) {
                        snprintf(at.name, sizeof at.name, "%.39s", pn);
                        at.n = pan;
                        for (size_t j = 0; j < pan; ++j)
                            snprintf(at.args[j], sizeof at.args[0], "%.39s", pa[j]);
                        /* 「已满足吗」用现成的判据：谓词实例在不在（read-only，绝不造事实） */
                        Token *node = NULL;
                        int known = rule_atom_to_node(ai, &at, &node);
                        char say[192];
                        if (known)
                            snprintf(say, sizeof say, "子目标 %d %.60s ⇒ 认识（成立，图里有这条）",
                                     (int)made + 1, atom);
                        else
                            snprintf(say, sizeof say, "子目标 %d %.60s ⇒ 缺条件：%.60s",
                                     (int)made + 1, atom, atom);
                        char mk[320];
                        int mn = snprintf(mk, sizeof mk, "%s%d%s%s]",
                                          PROC_STEP_PREFIX, (int)made + 1, PROC_STEP_SAY, say);
                        if (mn > 0 && (size_t)mn < sizeof mk) {
                            Token *mark = pool_token_intern(ai->pool, mk);
                            Token *endp = known ? node : pool_token_intern(ai->pool, atom);
                            if (mark && endp && token_add_assoc_unique(root, endp) == 0) {
                                long ei = micro_edge_index(root, endp);
                                if (ei >= 0) {
                                    (void)token_set_action_by_target(root, endp, mark);
                                    token_assocs(root)[ei].role = ASSOC_ROLE_PROCESS;
                                    token_assocs(root)[ei].hits += 1;
                                    made++;
                                }
                            }
                        }
                    }
                }
            }
        }
        if (!eol) break;
        p = eol + 1;
    }
    return made;
}


/* §6.915/§6.916 升级链路（可被 `::tool escalate` 与“不会自动升级”共用）：
 * ① 搜索（联网关着就照实说）→ ② 拼问题 → ③ 问外部大模型（答复不进图）。 */
static void tool_escalate_once(ToolCfg *tc, const char *q) {
    if (!tc || !q || !*q) return;
    if (!tc->on || !tc->url[0]) {
        printf("[升级] 外部工具没开/没配（::tool on + ::tool set …），不能升级；先本地解决。\n");
        return;
    }
    char ctx[3072];
    ctx[0] = 0;
    size_t cl = 0;
    if (g_net.on) {
        WebHit hits[WEB_MAX_HITS];
        char why[256] = {0};
        int hn = web_search(q, hits, 3, why, sizeof why);
        printf("[升级] ① 搜索「%s」：%d 条%s\n", q, hn, hn ? "" : "（没成）");
        for (int i = 0; i < hn && cl < sizeof ctx - 400; ++i)
            cl += (size_t)snprintf(ctx + cl, sizeof ctx - cl,
                "%d. %s\n   %s\n   %s\n", i + 1, hits[i].title, hits[i].url, hits[i].snip);
        if (!hn) snprintf(ctx, sizeof ctx, "（搜索没成：%s）", why[0] ? why : "没结果");
    } else {
        snprintf(ctx, sizeof ctx, "联网关着：::net on 之后才会真去搜；这次没搜");
        printf("[升级] ① 搜索：跳过（%s）\n", ctx);
    }
    char qq[4096];
    snprintf(qq, sizeof qq,
             "【升级】用户问题：%s\n\n"
             "背景：本内核内部知识未命中；以下是网络检索的结果（可能是空的/失败的）：\n%s\n"
             "请按系统提示词回答：问怎么做就给可执行步骤；问做没做好就先检查材料再下结论；"
             "必要时出几道小题。", q, ctx);
    printf("[升级] ② 问外部大模型（%s，思考强度 %s）…\n",
           tc->model[0] ? tc->model : "?", tc->think >= 2 ? "高" : tc->think == 1 ? "中" : "低");
    char ans[8192], err[256];
    if (tool_ask(tc, qq, ans, sizeof ans, err, sizeof err))
        printf("[外部工具 %s] 答（**不是我的知识**，不进图）：\n%s\n", tc->model[0] ? tc->model : "?", ans);
    else
        printf("[升级] 外部工具没答上来：%s（搜索结果是照实的，可自己看）\n", err[0] ? err : "（没原因）");
}


/* §6.920 学习用系统提示词：只要“代码 + 理由 + 证据”三段，格式固定，便于机器验证。 */
static const char *LEARN_SYS =
    "你是代码教师。只输出下面四段格式，不要多余的话：\n"
    "### CODE\n```c\n<完整、自包含、可编译的 C11 程序>\n```\n"
    "### RATIONALE\n<为什么这样实现（一句话）>\n"
    "### TESTS\n<每行一个用例：IN: <标准输入一行> => OUT: <期望输出一行>>\n"
    "### EVIDENCE\n<你怎么验证的（一句话；没验证就写没验证）>\n"
    "硬规则：代码只 include 标准库；必须能独立编译；必须给至少 2 个 TESTS；"
    "不许伪造理由、测试或证据。";

/* 去掉换行/制表符，把一段文本压成一行（写 triples 用） */
static void learn_flatten(const char *src, char *out, size_t cap) {
    size_t n = 0;
    if (!out || !cap) return;
    for (const char *p = src; p && *p && n + 1 < cap; ++p) {
        char ch = *p;
        if (ch == '\n' || ch == '\r' || ch == '\t') ch = ' ';
        out[n++] = ch;
    }
    out[n] = 0;
    while (n && out[n - 1] == ' ') out[--n] = 0;
}

/* §6.927 好奇心队列：`_t/curious.tsv`，一行 `时间戳\t问题\t状态`。
 * 只记本地问题，不联网；同一问题 24h 内只入队一次。 */
static void curious_resolve(const char *what);

static void curious_enqueue(const char *what, const char *why) {
    if (!what || !*what) return;
    mkdir("_t", 0755);
    mkdir("_t/work", 0755);
    long now = (long)time(NULL);
    FILE *f = fopen("_t/curious.tsv", "rb");
    if (f) {
        char line[2048];
        while (fgets(line, sizeof line, f)) {
            long ts = atol(line);
            char *tab = strchr(line, '\t');
            if (!tab) continue;
            char *q = tab + 1;
            char *tab2 = strchr(q, '\t');
            if (!tab2) continue;
            *tab2 = 0;
            if (!strcmp(q, what) && now - ts < 24 * 3600) { fclose(f); return; }   /* 24h 去重 */
        }
        fclose(f);
    }
    FILE *a = fopen("_t/curious.tsv", "ab");
    if (a) { fprintf(a, "%ld\t%s\t%s\tpending\n", now, what, (why && *why) ? why : "（没有记录原因）"); fclose(a); }
}

/* §7.001 teacher-free 复用（C）：同描述学过、且**存着的测试重跑全过**才复用；
 * 放在本地合成之前——否则“本地自测绿但语义错”会一直盖住学到的正解（实测 learn_blind 3/3）。 */
static int aip_registry_replay(AI *ai, const char *d) {
    if (!d || !*d) return -1;
    FILE *rf = fopen("_t/learn/registry.tsv", "rb");
    if (!rf) return -1;
    char hit[512] = {0};
    char rl[2048];
    while (fgets(rl, sizeof rl, rf)) {
        char *tab = strchr(rl, '\t');
        if (!tab) continue;
        *tab = 0;
        char *cp = tab + 1;
        char *nl = strchr(cp, '\n');
        if (nl) *nl = 0;
        if (!strcmp(rl, d)) { snprintf(hit, sizeof hit, "%s", cp); break; }
    }
    fclose(rf);
    if (!hit[0]) return -1;
    mkdir("_t", 0755);
    mkdir("_t/work", 0755);
    char dst[160];
    snprintf(dst, sizeof dst, "_t/work/synth_learn_%ld.c", (long)getpid());
    FILE *sf = fopen(hit, "rb"), *df = fopen(dst, "wb");
    if (!sf || !df) { if (sf) fclose(sf); if (df) fclose(df); return -1; }
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, sf)) > 0) fwrite(buf, 1, n, df);
    fclose(sf); fclose(df);
    char lnote[512] = {0};
    char rel[200];
    snprintf(rel, sizeof rel, "synth_learn_%ld.c", (long)getpid());
    if (code_test_file(ai, rel, lnote, sizeof lnote) != 0) return -1;
    printf("[合成] 本地记住的解（teacher-free）：%s\n", hit);
    printf("       ⇒ **测试全绿**（%s）\n", lnote);
    return 0;
}

static void aip_curious_hook(AI *ai, const char *q, const char *why) {
    (void)ai;
    curious_enqueue(q, why);
}

/* §6.928 学会后销项：把队列里同一问题的 pending 标成 learned（不删，留痕） */
static void curious_resolve(const char *what) {
    if (!what || !*what) return;
    FILE *f = fopen("_t/curious.tsv", "rb");
    if (!f) return;
    char tmp[512];
    snprintf(tmp, sizeof tmp, "_t/curious.%ld.tmp", (long)getpid());
    FILE *g = fopen(tmp, "wb");
    if (!g) { fclose(f); return; }
    char line[2048];
    while (fgets(line, sizeof line, f)) {
        char *t1 = strchr(line, '\t');
        if (t1) {
            char *q = t1 + 1;
            char *t2 = strchr(q, '\t');
            if (t2) {
                char qsave = *t2;
                (void)qsave;
                char *qend = t2;
                char saved = *qend;
                *qend = 0;
                int same = !strcmp(q, what);
                *qend = saved;
                if (same) {
                    char *t3 = strstr(t2 + 1, "\t");
                    if (t3) {
                        char *nl = strchr(t3, '\n');
                        if (nl) {
                            snprintf(t3, (size_t)(nl - t3) + 1, "\tlearned");
                            strncat(line, "\n", sizeof line - strlen(line) - 1);
                        }
                    }
                }
            }
        }
        fputs(line, g);
    }
    fclose(f);
    fclose(g);
    remove("_t/curious.tsv");
    rename(tmp, "_t/curious.tsv");
}


/* ============================ §7.011 无人值守自学闭环 ============================
 * 用户要求（2026-11-22）：给几个题，它自己做；错了会反思、搜索、问 DeepSeek、问用户、用自省工具；
 * 明确“什么时候该用”。这一版先做**骨架**：
 *   取题（好奇心队列 pending）→ 自答（走对话流水线）→ 自检（拒答关键词）→ 反思归因
 *   → 求助链（本地代码合成 → 联网/DuckDuckGo → 问 DeepSeek → 问用户 → ::sym 建议）
 *   → 答案只进“待证”（proposals.tsv），全程限流/记账；不做任何无审计的写图。
 * 每轮一条结构改动：本轮只做“出题+自答+归因+求助分类+待证+统计”，外部通道复用既有 tool/web。
 */
typedef struct {
    size_t nq;         /* 本轮/累计出题数 */
    size_t solved;     /* 自答成功（未外部验证） */
    size_t failed;     /* 自答失败 */
    size_t help_local; /* 求助：本地代码合成 */
    size_t help_ext;   /* 求助：联网/外部大模型 */
    size_t help_user;  /* 求助：写进“要问用户”队列 */
    size_t help_sym;   /* 求助：给出 ::sym 建议（不自动写） */
    size_t propose;    /* 写进待证的条数 */
    size_t verified;   /* 自解中**经图复核**过的条数（§7.070） */
} StudyStats;
static StudyStats g_study;

static void study_log(const char *file, const char *fmt, ...) {
    mkdir("_t", 0755);
    mkdir("_t/study", 0755);
    FILE *f = fopen(file, "ab");
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fclose(f);
}

static int study_is_refusal(const char *ans) {
    if (!ans || !ans[0]) return 1;
    /* 拒答检测要先**去掉空格**再比：同一句话在不同路径里空格数不同
     * （“不 知道” vs “不 知 道”），按原串比会漏（实测）。 */
    char z[512];
    size_t o = 0;
    for (const char *p = ans; *p && o + 1 < sizeof z; ++p)
        if (*p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') z[o++] = *p;
    z[o] = 0;
    /* §7.027 拒答词表**下沉 policy**：这是“什么算答不出来”的证据标准，不是代码。
     * 实测补过的说法（想想/答不上/不太会/不太确定…）漏掉会把拒答误记成自解。 */
    char list[1024];
    if (!aip_policy_str("refuse_words", list, sizeof list) || !list[0])
        snprintf(list, sizeof list, "%s",
                 "不太懂,不知道,没记过,不认识,不确定,不太确定,没匹配,还没学过,"
                 "没有这条,拒答,不编,答不上,答不出,不太会,不会,想想,说不清,说不准,"
                 "你说给我听,能告诉我吗,教教我");
    char *cur = list;
    for (char *w = aip_policy_next(&cur); w; w = aip_policy_next(&cur))
        if (w[0] && strstr(z, w)) return 1;
    return 0;
}

static double study_score(Agent *a, const char *q, const char *why);   /* §7.017 定义在后面 */

/* §7.016 取题顺序由**注意力**决定：题目里 token 的注意力份额越高越先做；
 * 来源是论文的（why 里带“论文”）再加成——这是“注意力影响行为”的第一处。
 * AIP_ATT=0 时注意力为空 ⇒ 退化成“最早入队优先”。返回 1=取到。 */
static int study_pick(Agent *a, char *q, size_t cap) {
    if (!a || !a->brain) return 0;
    FILE *f = fopen("_t/curious.tsv", "rb");
    if (!f) return 0;
    char line[2048];
    char best[512] = {0};
    double best_score = -1.0;
    int att_on = !(getenv("AIP_ATT") && getenv("AIP_ATT")[0] == '0');
    while (fgets(line, sizeof line, f)) {
        char *t1 = strchr(line, '\t');
        if (!t1) continue;
        char *qq = t1 + 1;
        char *t2 = strchr(qq, '\t');
        if (!t2) continue;
        char *st = strrchr(line, '\t');
        if (!st || !strstr(st, "pending")) continue;
        char *why = t2 + 1;
        size_t ql = (size_t)(t2 - qq);
        if (ql >= sizeof best) ql = sizeof best - 1;
        char cand[512];
        memcpy(cand, qq, ql);
        cand[ql] = 0;
        double sc = att_on ? study_score(a, cand, why) : 0.0;
        if (sc > best_score) { best_score = sc; snprintf(best, sizeof best, "%s", cand); }
    }
    fclose(f);
    if (!best[0]) return 0;
    snprintf(q, cap, "%s", best);
    return 1;
}

/* 把同一问题的状态改成 studied（保留其余行，原子替换） */
static void study_mark(const char *q, const char *status) {
    FILE *f = fopen("_t/curious.tsv", "rb");
    if (!f) return;
    char tmp[512];
    snprintf(tmp, sizeof tmp, "_t/curious.%ld.study", (long)getpid());
    FILE *g = fopen(tmp, "wb");
    if (!g) { fclose(f); return; }
    char line[2048];
    while (fgets(line, sizeof line, f)) {
        char *t1 = strchr(line, '\t');
        if (t1) {
            char *qq = t1 + 1;
            char *t2 = strchr(qq, '\t');
            if (t2) {
                char saved = *t2;
                *t2 = 0;
                int same = !strcmp(qq, q);
                *t2 = saved;
                if (same) {
                    size_t l = strlen(line);
                    while (l && (line[l-1] == '\n' || line[l-1] == '\r')) line[--l] = 0;
                    char *st = strrchr(line, '\t');
                    if (st) snprintf(st + 1, sizeof line - (size_t)(st - line) - 1, "%s\n", status);
                }
            }
        }
        fputs(line, g);
    }
    fclose(f);
    fclose(g);
    remove("_t/curious.tsv");
    rename(tmp, "_t/curious.tsv");
}

/* 归因：图里缺什么？（缺词 / 缺事实 / 缺结构） */
static void study_reflect(AI *ai, const char *q, char *why, size_t cap) {
    why[0] = 0;
    size_t n = 0;
    char **w = ai_tokenize(ai, q, &n);
    const char *miss = NULL;
    char miss_buf[64] = {0};
    RelId rid_last = 0;
    size_t run_s = 0;   /* 连续未知单字的起点（多字词被切碎时，合起来算缺词） */
    for (size_t i = 0; i <= n; ++i) {
        int unk_single = 0;
        if (i < n && w[i] && w[i][0]) {
            if (pool_find(ai->pool, w[i])) {
                RelId r = rel_id_of(ai, w[i], 0);
                if (r) rid_last = r;
                /* 刚被对话造出来的“新词”（没有任何边）也按缺词归因：
                 * 它只是被 intern 了，不是“图里有它的事实”。 */
                else if (!miss && strlen(w[i]) >= 6) {
                    /* 只有共现、没有一点关系边的“新词” ⇒ 缺词（对话把它 intern 了，不算图里有） */
                    Token *tk0 = pool_find(ai->pool, w[i]);
                    int has_rel_edge = 0;
                    for (size_t q0 = 0; tk0 && q0 < tk0->count; ++q0)
                        if (token_assocs_ro(tk0)[q0].main && token_assocs_ro(tk0)[q0].rel) { has_rel_edge = 1; break; }
                    if (!has_rel_edge) miss = w[i];
                }
            } else if (strlen(w[i]) == 3) {
                unk_single = 1;
            } else if (!miss) {
                miss = w[i];
            }
        }
        if (!unk_single) {
            if (i - run_s >= 2 && run_s + 1 < i && !miss) {
                size_t bl = 0;
                for (size_t k = run_s; k < i && bl + 8 < sizeof miss_buf; ++k) {
                    size_t l = strlen(w[k]);
                    memcpy(miss_buf + bl, w[k], l);
                    bl += l;
                }
                miss_buf[bl] = 0;
                miss = miss_buf;
            }
            run_s = i + 1;
        }
    }
    if (!miss) {
        /* 主语里出现“只有共现、没有关系边”的词（多字词被切碎时合起来看）⇒ 缺词 */
        size_t ri = 0;
        uint8_t rfirst = 0;
        for (size_t i = 0; i < n; ++i)
            if (w[i] && (rfirst = rel_id_of(ai, w[i], 0)) != 0) { ri = i; break; }
        if (rfirst && ri > 0) {
            char subj[64];
            size_t bl = 0;
            for (size_t k = 0; k < ri && bl + 8 < sizeof subj; ++k) {
                size_t l = strlen(w[k]);
                memcpy(subj + bl, w[k], l);
                bl += l;
            }
            subj[bl] = 0;
            Token *st = pool_find(ai->pool, subj);
            int has_rel = 0;
            for (size_t q0 = 0; st && q0 < st->count; ++q0)
                if (token_assocs_ro(st)[q0].main && token_assocs_ro(st)[q0].rel) { has_rel = 1; break; }
            if (!st || !has_rel) snprintf(miss_buf, sizeof miss_buf, "%s", subj);
            if (!st || !has_rel) miss = miss_buf;
        }
    }
    if (miss) snprintf(why, cap, "缺词「%s」（图里没有这个词的关系边）", miss);
    else if (rid_last) snprintf(why, cap, "缺事实（关系「%s」在图里没有这条边）",
                                rel_name_of(ai, rid_last) ? rel_name_of(ai, rid_last) : "?");
    else snprintf(why, cap, "缺结构（问法没接住）");
    ai_free_words(w, n);
}

/* 从问题里猜一条 ::sym 建议（只建议，不自动写） */
static void study_sym_hint(AI *ai, const char *q, char *out, size_t cap) {
    out[0] = 0;
    size_t n = 0;
    char **w = ai_tokenize(ai, q, &n);
    RelId rid = 0;
    size_t ri = 0;
    for (size_t i = 0; i < n; ++i) {
        RelId r = w[i] ? rel_id_of(ai, w[i], 0) : 0;
        if (r) { rid = r; ri = i; }
    }
    /* 宾语 = 关系词之后、语气词之前的 token 拼起来（中文单字要连写，别只取最后一个字） */
    char obj[128];
    size_t ol = 0;
    for (size_t i = ri + 1; rid && i < n; ++i) {
        if (!w[i] || !w[i][0]) continue;
        if (strcmp(w[i], "吗") == 0 || strcmp(w[i], "呢") == 0 || strcmp(w[i], "什么") == 0 ||
            strcmp(w[i], "谁") == 0 || strcmp(w[i], "哪") == 0) break;
        size_t l = strlen(w[i]);
        if (ol + l + 2 >= sizeof obj) break;
        if (ol && l > 3) obj[ol++] = ' ';
        memcpy(obj + ol, w[i], l);
        ol += l;
    }
    obj[ol] = 0;
    if (rid && obj[0] && ri > 0) {
        snprintf(out, cap, "::sym edge add %s %s %s（先 ::sym write on + ::sym reason 为什么）",
                 w[0], rel_name_of(ai, rid) ? rel_name_of(ai, rid) : "?", obj);
    } else {
        snprintf(out, cap, "::sym active / ::sym links <词>（先看图上有什么）");
    }
    ai_free_words(w, n);
}

/* 取 _t/work 下最新的 .c（合成器产物）；返回 1=找到 */
static int study_newest_c(char *out, size_t cap) {
    DIR *d = opendir("_t/work");
    if (!d) return 0;
    char best[768] = {0};
    time_t bt = 0;
    struct dirent *de;
    while ((de = readdir(d))) {
        size_t l = strlen(de->d_name);
        if (l < 3 || strcmp(de->d_name + l - 2, ".c") != 0) continue;
        char p[600];
        snprintf(p, sizeof p, "_t/work/%s", de->d_name);
        struct stat st;
        if (stat(p, &st) != 0) continue;
        if (st.st_mtime >= bt) { bt = st.st_mtime; snprintf(best, sizeof best, "%s", p); }
    }
    closedir(d);
    if (!best[0]) return 0;
    snprintf(out, cap, "%s", best);
    return 1;
}

/* 代码是否真的读输入（stdin / argv）：用来挡“演示骨架”（写死数字却自称会） */
static int study_code_reads_input(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char buf[16384];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    return strstr(buf, "scanf") || strstr(buf, "fgets") || strstr(buf, "getchar") ||
           strstr(buf, "getline") || strstr(buf, "argv");
}

/* §7.012 属性校验：题目要求“答案必须满足什么性质”，从图里查（verify.triples）。
 * 只对**本地合成的候选**做；找不到规则时按“未验证”放行（读数里会单列）。
 * 性质是**通用原语**（区间/子集偶数/公因数/上界差/成员），不是按题名写死。 */
static int study_prop_check(AI *ai, const char *q, const char *cand, char *why, size_t cap) {
    if (!ai || !q || !cand || !why) return -1;
    RelId rid_kw = rel_id_of(ai, "关键词", 0);
    RelId rid_pr = rel_id_of(ai, "性质", 0);
    if (rid_kw < REL_DYN_BASE || rid_pr < REL_DYN_BASE) return -1;
    uint32_t d_kw = (uint32_t)(rid_kw - REL_DYN_BASE + 1);
    uint32_t d_pr = (uint32_t)(rid_pr - REL_DYN_BASE + 1);
    const char *prop = NULL;
    for (size_t i = 0; i < ai->pool->count && !prop; ++i) {
        Token *t = ai->pool->tokens[i];
        if (!t || !t->name || t->is_garbage || strncmp(t->name, "校验:", 7)) continue;
        int kw_hit = 0;
        for (size_t j = 0; j < t->count; ++j) {
            const AssocEntry *e = &token_assocs_ro(t)[j];
            if (e->main && e->main->name && e->dyn == d_kw && strstr(q, e->main->name)) { kw_hit = 1; break; }
        }
        if (!kw_hit) continue;
        for (size_t j = 0; j < t->count; ++j) {
            const AssocEntry *e = &token_assocs_ro(t)[j];
            if (e->main && e->main->name && e->dyn == d_pr) { prop = e->main->name; break; }
        }
    }
    if (!prop) return -1;
    /* ---------- 字符串族：单独一套固定输入（不走整数解析） ---------- */
    if (!strcmp(prop, "字符串长度") || !strcmp(prop, "单词个数") ||
        !strcmp(prop, "翻转单词") || !strcmp(prop, "回文")) {
        char exe2[640];
        snprintf(exe2, sizeof exe2, "%s.out", cand);
        const char *inputs[2] = { "ab cd ef", "abcba" };
        const char *wants[2]  = { "", "" };
        int nt = 1;
        if (!strcmp(prop, "字符串长度")) wants[0] = "8";
        else if (!strcmp(prop, "单词个数")) wants[0] = "3";
        else if (!strcmp(prop, "翻转单词")) wants[0] = "efcdab";   /* 去空格比 */
        else {
            nt = 2;
            inputs[0] = "abcba"; wants[0] = "yes";
            inputs[1] = "abc";   wants[1] = "no";
        }
        for (int k = 0; k < nt; ++k) {
            char ip[160], op[160], cmd[1200];
            snprintf(ip, sizeof ip, "_t/work/vs_%ld.in", (long)getpid());
            snprintf(op, sizeof op, "_t/work/vs_%ld.out", (long)getpid());
            FILE *f = fopen(ip, "wb");
            if (!f) return 0;
            fprintf(f, "%s\n", inputs[k]);
            fclose(f);
            snprintf(cmd, sizeof cmd, "timeout 5 %s < %s > %s 2>/dev/null", exe2, ip, op);
            { int rc = system(cmd); (void)rc; }
            char got[512] = {0};
            FILE *g = fopen(op, "rb");
            if (g) { size_t n = fread(got, 1, sizeof got - 1, g); got[n] = 0; fclose(g); }
            remove(ip); remove(op);
            char zg[512];
            size_t zo = 0;
            for (const char *q = got; *q && zo + 1 < sizeof zg; ++q)
                if (*q != ' ' && *q != '\t' && *q != '\n' && *q != '\r') zg[zo++] = *q;
            zg[zo] = 0;
            /* 合成器模板会在末尾打自测行（ok/FAIL）：答案是前面那部分 */
            size_t zl = strlen(zg);
            if (zl >= 2 && strcmp(zg + zl - 2, "ok") == 0) zg[zl - 2] = 0;
            else if (zl >= 4 && strcmp(zg + zl - 4, "FAIL") == 0) zg[zl - 4] = 0;
            if (strcmp(zg, wants[k]) != 0) {
                snprintf(why, cap, "字符串「%s」校验不过（输出 %.40s，期望 %s）",
                         prop, zg[0] ? zg : "（空）", wants[k]);
                return 0;
            }
        }
        snprintf(why, cap, "性质「%s」通过（字符串族）", prop);
        return 1;
    }
    /* 固定两组输入（确定性）：只测一组会被巧合蒙混（实测：min 与相邻差最小在一组样本上相等）；
     * 两组形状不同、且刻意让常见混淆量（min/max/均值）与目标量分开。 */
    static const long sets[2][6] = { { 7, 1, 9, 3, 8, 2 }, { 4, 10, 1, 6, 2, 8 } };
    long in[6];
    char ip[160], op[160], exe[640], cmd[1200];
    snprintf(ip, sizeof ip, "_t/work/verify_%ld.in", (long)getpid());
    snprintf(op, sizeof op, "_t/work/verify_%ld.out", (long)getpid());
    for (int si = 0; si < 2; ++si) {
    memcpy(in, sets[si], sizeof in);
    snprintf(exe, sizeof exe, "%s.out", cand);
    FILE *f = fopen(ip, "wb");
    if (!f) return -1;
    for (int i = 0; i < 6; ++i) fprintf(f, "%ld ", in[i]);
    fprintf(f, "\n");
    fclose(f);
    snprintf(cmd, sizeof cmd, "timeout 5 %s < %s > %s 2>/dev/null", exe, ip, op);
    { int rc = system(cmd); (void)rc; }
    long outv[32];
    int no = 0;
    char raw[256] = {0};
    FILE *g = fopen(op, "rb");
    if (!g) { remove(ip); return 0; }
    {
        size_t rn = fread(raw, 1, sizeof raw - 1, g);
        raw[rn] = 0;
        rewind(g);
    }
    while (no < 32 && fscanf(g, "%ld", &outv[no]) == 1) no++;
    fclose(g);
    remove(ip);
    remove(op);
    if (no == 0) { snprintf(why, cap, "输出为空（%s）", prop); return 0; }
    /* 整数语义的题：输出里出现小数点就不收（"5.00" 与 "5" 是不同契约，盲测也按字符串比）。 */
    if (strchr(raw, '.')) {
        snprintf(why, cap, "输出不是整数（%.40s）", raw);
        return 0;
    }
    if (!strcmp(prop, "区间")) {
        long mn = in[0], mx = in[0];
        for (int i = 1; i < 6; ++i) { if (in[i] < mn) mn = in[i]; if (in[i] > mx) mx = in[i]; }
        if (no != 1 || outv[0] < mn || outv[0] > mx) {
            snprintf(why, cap, "区间校验不过（输出 %ld 不在 [%ld,%ld]）", outv[0], mn, mx);
            return 0;
        }
    } else if (!strcmp(prop, "子集偶数")) {
        for (int i = 0; i < no; ++i) {
            int found = 0;
            for (int k = 0; k < 6; ++k) if (in[k] == outv[i]) { found = 1; break; }
            if (!found || outv[i] % 2 != 0) {
                snprintf(why, cap, "子集偶数校验不过（%ld 不是输入里的偶数）", outv[i]);
                return 0;
            }
        }
    } else if (!strcmp(prop, "公因数")) {
        /* 必须是**最大**公因数，不能只当“任意公因数”（否则输出恒 1 也能混过——实测误收）。 */
        long a = in[0] < 0 ? -in[0] : in[0], b = in[1] < 0 ? -in[1] : in[1];
        while (b) { long t = a % b; a = b; b = t; }
        for (int i = 2; i < 6; ++i) {
            long x = in[i] < 0 ? -in[i] : in[i], y = a;
            while (x) { long t = y % x; y = x; x = t; }
            a = y;
        }
        if (no != 1 || outv[0] != a) {
            snprintf(why, cap, "公因数校验不过（输出 %ld，期望最大公约数 %ld）", outv[0], a);
            return 0;
        }
    } else if (!strcmp(prop, "上界差")) {
        long mn = in[0], mx = in[0];
        for (int i = 1; i < 6; ++i) { if (in[i] < mn) mn = in[i]; if (in[i] > mx) mx = in[i]; }
        if (no != 1 || outv[0] < 0 || outv[0] > mx - mn) {
            snprintf(why, cap, "上界差校验不过（输出 %ld 不在 [0,%ld]）", outv[0], mx - mn);
            return 0;
        }
    } else if (!strcmp(prop, "最大值") || !strcmp(prop, "最小值")) {
        long want = in[0];
        for (int i = 1; i < 6; ++i) {
            if (!strcmp(prop, "最大值") && in[i] > want) want = in[i];
            if (!strcmp(prop, "最小值") && in[i] < want) want = in[i];
        }
        if (no != 1 || outv[0] != want) {
            snprintf(why, cap, "%s校验不过（输出 %ld，期望 %ld）", prop, outv[0], want);
            return 0;
        }
    } else if (!strcmp(prop, "平方和")) {
        long want = 0;
        for (int i = 0; i < 6; ++i) want += in[i] * in[i];
        if (no != 1 || outv[0] != want) {
            snprintf(why, cap, "平方和校验不过（输出 %ld，期望 %ld）", outv[0], want);
            return 0;
        }
    } else if (!strcmp(prop, "奇数和")) {
        long want = 0;
        for (int i = 0; i < 6; ++i) if (in[i] % 2) want += in[i];
        if (no != 1 || outv[0] != want) {
            snprintf(why, cap, "奇数和校验不过（输出 %ld，期望 %ld）", outv[0], want);
            return 0;
        }
    } else if (!strcmp(prop, "第二大")) {
        long mx = in[0], se = -1; int have = 0;
        for (int i = 1; i < 6; ++i) {
            if (in[i] > mx) { se = mx; mx = in[i]; have = 1; }
            else if (in[i] < mx && (!have || in[i] > se)) { se = in[i]; have = 1; }
        }
        long want = have ? se : mx;
        if (no != 1 || outv[0] != want) {
            snprintf(why, cap, "第二大校验不过（输出 %ld，期望 %ld）", outv[0], want);
            return 0;
        }
    } else if (!strcmp(prop, "中位上")) {
        long s[6];
        memcpy(s, in, sizeof s);
        for (int i = 1; i < 6; ++i) { long v = s[i]; int j = i;
            while (j > 0 && s[j-1] > v) { s[j] = s[j-1]; --j; } s[j] = v; }
        long want = s[6 / 2];   /* 上中位 */
        if (no != 1 || outv[0] != want) {
            snprintf(why, cap, "中位上校验不过（输出 %ld，期望 %ld）", outv[0], want);
            return 0;
        }
    } else if (!strcmp(prop, "求和")) {
        long s = 0;
        for (int i = 0; i < 6; ++i) s += in[i];
        if (no != 1 || outv[0] != s) {
            snprintf(why, cap, "求和校验不过（输出 %ld，期望 %ld）", outv[0], s);
            return 0;
        }
    } else if (!strcmp(prop, "均值")) {
        long s = 0;
        for (int i = 0; i < 6; ++i) s += in[i];
        long want = s / 6;
        if (no != 1 || outv[0] != want) {
            snprintf(why, cap, "均值校验不过（输出 %ld，期望 %ld）", outv[0], want);
            return 0;
        }
    } else if (!strcmp(prop, "相邻差最小")) {
        long best = -1;
        for (int i = 1; i < 6; ++i) {
            long d = in[i] - in[i - 1];
            if (d < 0) d = -d;
            if (best < 0 || d < best) best = d;
        }
        if (best < 0) best = 0;
        if (no != 1 || outv[0] != best) {
            snprintf(why, cap, "相邻差最小校验不过（输出 %ld，期望 %ld）", outv[0], best);
            return 0;
        }
    } else if (!strcmp(prop, "成员")) {
        int found = 0;
        for (int i = 0; i < no && !found; ++i)
            for (int k = 0; k < 6; ++k) if (in[k] == outv[i]) { found = 1; break; }
        if (!found) { snprintf(why, cap, "成员校验不过（输出不在输入里）"); return 0; }
    }
    }   /* for si */
    snprintf(why, cap, "性质「%s」通过（2 组输入）", prop);
    return 1;
}

/* 一轮自学；返回 1=处理了一道题，0=队列空 */
static void gap_trim(char *s);
static int gap_find_path(AI *ai, Token *A, Token *B, RelId rid, char *out, size_t cap, int *depth_out);
static int study_round(Agent *a) {
    AI *ai = a->brain;
    char q[512];
    if (!study_pick(a, q, sizeof q)) return 0;
    g_study.nq++;
    printf("[自学] 出题（来自好奇心队列）：%s\n", q);
    char ans[2048];
    ans[0] = 0;
    (void)agent_step(a, q, ans, sizeof ans);
    int solved = !study_is_refusal(ans);
    int vkind = 0;
    int local_ok = 0, local_verified = 0;
    char why[256];
    study_reflect(ai, q, why, sizeof why);
    printf("[自学] 自答：%.120s\n", ans[0] ? ans : "（空）");
    printf("[自学] 自检：%s；归因：%s\n", solved ? "答出了（**未外部验证**）" : "答不出", why);
    if (solved) {
        g_study.solved++;
        /* §7.070 复核：自判“答出了”不等于对；能在图上找到直边/传递路径/否定直边才记 verified。 */
        char vwhy[96] = "未验证（只有自判）";
        int v_on = (int)aip_policy_int("study_verify", 1);
        if (!v_on) snprintf(vwhy, sizeof vwhy, "%s", "关（study_verify=0），按未验证计");
        if (v_on) {
            const char *rpos = NULL; char rel[32] = {0};
            for (RelId rid0 = 1; rid0 < REL_DYN_BASE; ++rid0) {
                const char *rn = rel_name_of(ai, rid0);
                if (!rn || !rn[0]) continue;
                const char *pp = strstr(q, rn);
                if (pp && (!rpos || pp < rpos)) { rpos = pp; snprintf(rel, sizeof rel, "%s", rn); }
            }
            if (rpos) {
                char sbj[64] = {0}, obj[64] = {0};
                size_t sl = (size_t)(rpos - q);
                if (sl >= sizeof sbj) sl = sizeof sbj - 1;
                memcpy(sbj, q, sl); sbj[sl] = 0;
                snprintf(obj, sizeof obj, "%s", rpos + strlen(rel));
                gap_trim(sbj); gap_trim(obj);
                Token *A = sbj[0] ? pool_find(ai->pool, sbj) : NULL;
                Token *B = obj[0] ? pool_find(ai->pool, obj) : NULL;
                RelId rid = rel_id_of(ai, rel, 0);
                if (A && B && rid) {
                    int derived0 = 0;
                    if (rel_direct_as(A, rid, B, &derived0)) {
                        vkind = 1;
                        snprintf(vwhy, sizeof vwhy, "%s", derived0 ? "传递（缓存边）" : "直边");
                    }
                    else if (rel_direct_neg(A, rid, B)) { vkind = 1; snprintf(vwhy, sizeof vwhy, "否定直边"); }
                    else {
                        char path[512] = {0}; int depth = 0;
                        if (gap_find_path(ai, A, B, rid, path, sizeof path, &depth)) {
                            vkind = 1;
                            snprintf(vwhy, sizeof vwhy, "传递路径 %d 跳", depth);
                        }
                    }
                }
            }
        }
        printf("[自学] 复核：%s\n", vwhy);
        if (vkind) g_study.verified++;
        study_log("_t/study/proposals.tsv", "%ld\t自解（%s）\t%s\t%s\n",
                  (long)time(NULL), vkind ? "已验证" : "未验证", q, ans);
        g_study.propose++;
    } else {
        g_study.failed++;
        int helped = 0;
        int codeish = (strstr(q, "写一个") || strstr(q, "实现") || strstr(q, "程序")) ? 1 : 0;
        /* §7.023 **什么时候该用哪个工具**由策略表决定，而不是 C 里固定顺序：
         * `study_order_code / study_order_word / study_order_fact / study_order_struct`
         * 值形如 `local,ext,user,sym`（未知项忽略）。改数据即可改求助顺序，可消融。 */
        char cls[16];
        snprintf(cls, sizeof cls, "%s",
                 codeish ? "code" :
                 strstr(why, "缺词") ? "word" :
                 strstr(why, "缺事实") ? "fact" : "struct");
        char order[128];
        {
            const char *dflt = !strcmp(cls, "code") ? "local,ext,user,sym" :
                               !strcmp(cls, "word") ? "sym,user" :
                               !strcmp(cls, "fact") ? "ext,user,sym" : "user,sym";
            char key[32];
            snprintf(key, sizeof key, "study_order_%s", cls);
            if (!aip_policy_str(key, order, sizeof order) || !order[0])
                snprintf(order, sizeof order, "%s", dflt);
        }
        int ran_local = 0, ran_ext = 0, ran_user = 0, ran_sym = 0;
        char *osave = NULL;
        for (char *step = strtok_r(order, ",，", &osave); step; step = strtok_r(NULL, ",，", &osave)) {
            while (*step == ' ' || *step == '\t') step++;
            size_t sl = strlen(step);
            while (sl && (step[sl-1] == ' ' || step[sl-1] == '\t')) step[--sl] = 0;
            if (!*step) continue;
            if (!strcmp(step, "local") && !ran_local) {
                ran_local = 1;
                if (!codeish) continue;
                char note[512] = {0};
                int saved_act = ai->act_on;
                ai->act_on = 1;
                int src_rc = code_synth(ai, q, note, sizeof note);
                ai->act_on = saved_act;
                if (src_rc == 0) {
                    char cand[600] = {0};
                    int wants_input = strstr(q, "读入") || strstr(q, "输入") || strstr(q, "命令行");
                    int reads = study_newest_c(cand, sizeof cand) && study_code_reads_input(cand);
                    char vwhy[256] = {0};
                    int vrc = cand[0] ? study_prop_check(ai, q, cand, vwhy, sizeof vwhy) : -1;
                    if (vrc == 0) {
                        printf("[自学] 求助①本地合成：**性质校验不过** ⇒ 拒收（%s）\n", vwhy);
                    } else if (wants_input && !reads) {
                        printf("[自学] 求助①本地合成：合成器产物**不读输入**（演示骨架）⇒ 拒收（%s）\n",
                               cand[0] ? cand : "找不到产物");
                    } else {
                        g_study.help_local++;
                        helped = 1;
                        local_ok = 1;
                        local_verified = (vrc == 1);
                        printf("[自学] 求助①本地合成：成功（%s）→ 待证（%s；%s）\n",
                               note[0] ? note : "编过", cand[0] ? cand : "?",
                               vrc == 1 ? vwhy : "未验证");
                        study_log("_t/study/proposals.tsv", "%ld\t本地合成（%s）\t%s\t%s | %s\n",
                                  (long)time(NULL), vrc == 1 ? "已验证" : "未验证", q,
                                  note[0] ? note : "（合成成功）",
                                  cand[0] ? cand : "?");
                        g_study.propose++;
                    }
                } else {
                    printf("[自学] 求助①本地合成：不成（%s）\n", note[0] ? note : "没匹配");
                }
            } else if (!strcmp(step, "ext") && !ran_ext) {
                ran_ext = 1;
                if (helped || aip_policy_int("study_ext_help", 1) == 0) continue;
                ToolCfg tc;
                tool_load(&tc);
                if (tc.on && tc.url[0]) {
                    char ext[4096] = {0}, err[256] = {0};
                    char qq[1200];
                    snprintf(qq, sizeof qq, "请回答这个问题，并给出可核对的依据：%s", q);
                    if (tool_ask(&tc, qq, ext, sizeof ext, err, sizeof err) && ext[0]) {
                        g_study.help_ext++;
                        helped = 1;
                        printf("[自学] 求助②外部大模型：拿到答复（**不是我的知识**）→ 待证\n");
                        study_log("_t/study/proposals.tsv", "%ld\t外部（待证）\t%s\t%.600s\n",
                                  (long)time(NULL), q, ext);
                        g_study.propose++;
                    } else {
                        printf("[自学] 求助②外部：没答上来（%s）\n", err[0] ? err : "没原因");
                    }
                } else {
                    printf("[自学] 求助②外部：没开/没配（::tool on + ::tool set）——不擅自联网\n");
                }
            } else if (!strcmp(step, "user") && !ran_user) {
                ran_user = 1;
                if (helped || aip_policy_int("study_ask_user", 1) == 0) continue;
                g_study.help_user++;
                study_log("_t/study/ask_user.tsv", "%ld\t%s\t%s\n", (long)time(NULL), q, why);
                printf("[自学] 求助③问用户：已写进 _t/study/ask_user.tsv（等你答）\n");
            } else if (!strcmp(step, "sym") && !ran_sym) {
                ran_sym = 1;
                if (helped) continue;
                char hint[512];
                study_sym_hint(ai, q, hint, sizeof hint);
                g_study.help_sym++;
                study_log("_t/study/sym_hints.tsv", "%ld\t%s\t%s\n", (long)time(NULL), q, hint);
                printf("[自学] 求助④自省工具建议：%s\n", hint);
            }
        }
        if (!ran_local && !ran_ext && !ran_user && !ran_sym)
            printf("[自学] 策略表里没有可用步骤（order=%.40s）\n", order);
    }
    /* 统计**落盘**：进程内计数会随每次 REPL 重开清零（实测），所以持久化成 tsv，
     * `::study stats` 从文件汇总。 */
    {
        int success = solved || local_ok;
        char flags[64];
        snprintf(flags, sizeof flags, "%s%s%s%s%s",
                 solved ? (vkind ? "selfv" : "self")
                        : (local_ok ? (local_verified ? "localv" : "localu") : "-"),
                 (!success && g_study.help_ext) ? ",ext" : "",
                 (!success && g_study.help_user) ? ",user" : "",
                 (!success && g_study.help_sym) ? ",sym" : "",
                 "");
        study_log("_t/study/stats.tsv", "%ld\t%s\t%s\t%s\n",
                  (long)time(NULL), success ? "solved" : "failed", flags, q);
    }
    study_mark(q, "studied");
    return 1;
}


/* §7.046 `::solve`：**给定条件 + 已知知识 → 结论 → 自检** 的最小约束求解。
 * 输入：`::solve 事实1 ; 事实2 ; … => 问句`（事实是 `A 关系 B`，问句是 `A 关系 B [吗]`）。
 * 规则：本版只做**属于 的传递闭包**（从条件边 + 图里已有的属于边一起走 BFS），
 * 其它关系只查图里的直边/否定边。条件**不写进图**（纯局部推理）。
 * 输出：对/不对 + 证明链 + 自检（每一步的来源：给定/图）。条件不足就拒答。 */
static int solve_do(Agent *a, const char *arg) {
    if (!a || !a->brain || !arg) return 0;
    AI *ai = a->brain;
    const char *arrow = strstr(arg, "=>");
    if (!arrow) { printf("[求解] 用法：::solve 事实1 ; 事实2 => 问句\n"); return 1; }
    char cond[1024], qry[512];
    size_t cl = (size_t)(arrow - arg);
    if (cl >= sizeof cond) cl = sizeof cond - 1;
    memcpy(cond, arg, cl); cond[cl] = 0;
    snprintf(qry, sizeof qry, "%s", arrow + 2);

    typedef struct { Token *A, *B; RelId rid; } SE;
    SE E[32]; size_t ne = 0;
    char *save = NULL;
    for (char *f = strtok_r(cond, ";；", &save); f && ne < 32; f = strtok_r(NULL, ";；", &save)) {
        /* 条件按**空白**切，不按分词：未见过的新词（`甲兽`）必须保持整词 */
        char *t[8]; size_t tn = 0;
        char *fs = NULL;
        for (char *tok = strtok_r(f, " \t", &fs); tok && tn < 8; tok = strtok_r(NULL, " \t", &fs)) {
            char z[64];
            (void)aip_strip_punct_chars(tok, z, sizeof z);
            if (!z[0]) continue;
            t[tn++] = strdup(z);
        }
        if (tn >= 3) {
            RelId rid = rel_id_of(ai, t[1], 0);
            if (!rid) rid = rel_id_of(ai, t[1], 1);
            if (rid && ne < 32) {
                E[ne].A = pool_token_intern(ai->pool, t[0]);
                E[ne].B = pool_token_intern(ai->pool, t[2]);
                E[ne].rid = rid;
                ne++;
            }
        }
        for (size_t i = 0; i < tn; ++i) free(t[i]);
    }

    char *t2[8]; size_t tn2 = 0;
    {
        char *qs = NULL;
        for (char *tok = strtok_r(qry, " \t", &qs); tok && tn2 < 8; tok = strtok_r(NULL, " \t", &qs)) {
            char z[64];
            (void)aip_strip_punct_chars(tok, z, sizeof z);
            if (!z[0] || !strcmp(z, "吗")) continue;
            t2[tn2++] = strdup(z);
        }
    }
    if (tn2 < 3) {
        printf("[求解] 条件 %zu 条；问句没读懂（要 `A 关系 B`）⇒ 拒答\n", ne);
        for (size_t i = 0; i < tn2; ++i) free(t2[i]);
        return 1;
    }
    Token *QA = pool_token_intern(ai->pool, t2[0]);
    RelId qrid = rel_id_of(ai, t2[1], 0);
    if (!qrid) qrid = rel_id_of(ai, t2[1], 1);
    Token *QB = pool_token_intern(ai->pool, t2[2]);
    for (size_t i = 0; i < tn2; ++i) free(t2[i]);
    if (!qrid) { printf("[求解] 关系「%s」不认识 ⇒ 拒答\n", t2[1]); return 1; }

    /* BFS：属于 走传递（条件边 + 图边），其它关系只看直边 */
    int found = 0;
    Token *path[64]; size_t pn = 0;
    if (qrid == REL_IS_A) {
        Token *vis[64]; size_t vn = 0;
        int prev[64];
        vis[vn] = QA; prev[vn] = -1; vn++;
        for (size_t qi = 0; qi < vn; ++qi) {
            Token *cur = vis[qi];
            if (cur == QB) {
                Token *chain[64]; size_t cn = 0;
                int k = (int)qi;
                while (k >= 0 && cn < 64) { chain[cn++] = vis[k]; k = prev[k]; }
                for (size_t kk = cn; kk > 0; --kk) path[pn++] = chain[kk - 1];
                found = 1;
                break;
            }
            /* 条件边 */
            for (size_t e = 0; e < ne && vn < 64; ++e) {
                if (E[e].rid != REL_IS_A || E[e].A != cur) continue;
                int seen = 0;
                for (size_t v = 0; v < vn; ++v) if (vis[v] == E[e].B) { seen = 1; break; }
                if (seen) continue;
                vis[vn] = E[e].B; prev[vn] = (int)qi; vn++;
            }
            /* 图边 */
            for (uint32_t ti = 0; ti < ai->pool->count && vn < 64; ++ti) {
                Token *x = ai->pool->tokens[ti];
                if (!x || x->is_garbage || x == cur) continue;
                if (!rel_direct(cur, REL_IS_A, x)) continue;
                int seen = 0;
                for (size_t v = 0; v < vn; ++v) if (vis[v] == x) { seen = 1; break; }
                if (seen) continue;
                vis[vn] = x; prev[vn] = (int)qi; vn++;
            }
        }
    } else {
        for (size_t e = 0; e < ne; ++e)
            if (E[e].A == QA && E[e].rid == qrid && E[e].B == QB) { found = 1; break; }
        if (!found) found = rel_direct(QA, qrid, QB);
        if (found) { path[0] = QA; path[1] = QB; pn = 2; }
    }

    if (found) {
        printf("[求解] 条件 %zu 条 ⇒ **对**", ne);
        if (pn) {
            printf("（链：");
            for (size_t i = 0; i < pn; ++i)
                printf("%s%s", i ? " -> " : "", path[i]->name ? path[i]->name : "?");
            printf("）\n");
        } else printf("\n");
        printf("[自检] 每一步都来自给定条件或图；共 %zu 步（%s）\n",
               pn > 1 ? pn - 1 : 0, pn > 2 ? "含传递" : "直边");
        return 1;
    }
    int neg = rel_direct_neg(QA, qrid, QB);
    if (!neg && qrid == REL_IS_A) {
        /* 反向成立（图里**或给定条件里**）⇒ 这条为假 */
        if (rel_direct(QB, REL_IS_A, QA)) neg = 1;
        else {
            Token *vis[64]; size_t vn = 0;
            vis[vn++] = QB;
            int reach = 0;
            for (size_t qi = 0; qi < vn && !reach; ++qi) {
                Token *cur = vis[qi];
                if (cur == QA) { reach = 1; break; }
                for (size_t e = 0; e < ne && vn < 64; ++e) {
                    if (E[e].rid != REL_IS_A || E[e].A != cur) continue;
                    int seen = 0;
                    for (size_t v = 0; v < vn; ++v) if (vis[v] == E[e].B) { seen = 1; break; }
                    if (!seen) vis[vn++] = E[e].B;
                }
                for (uint32_t ti = 0; ti < ai->pool->count && vn < 64; ++ti) {
                    Token *x = ai->pool->tokens[ti];
                    if (!x || x->is_garbage || x == cur) continue;
                    if (!rel_direct(cur, REL_IS_A, x)) continue;
                    int seen = 0;
                    for (size_t v = 0; v < vn; ++v) if (vis[v] == x) { seen = 1; break; }
                    if (!seen) vis[vn++] = x;
                }
            }
            if (reach) neg = 1;
        }
    }
    if (neg)
        printf("[求解] 条件 %zu 条 ⇒ **不对**（图里或反方向有依据）\n", ne);
    else
        printf("[求解] 条件 %zu 条 ⇒ **条件不足，拒答**（不编）\n", ne);
    return 1;
}


/* §7.047 `::gap`：**自己哪里不明白 + 下一步查什么**。
 * 对一个问句做干跑（不回答、不写图）：找缺词/缺结构/缺事实/已能回答，
 * 然后给出**可执行的下一步命令序列**，并记 `_t/gaps.tsv`（可审计）。 */
/* 去掉首尾空白/标点/语气词（不破坏词内字节） */
static void gap_trim(char *s) {
    if (!s) return;
    char *p = s;
    while (*p == ' ' || *p == '\t' || *p == '?') p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t l = strlen(s);
    static const char *tail[] = { "吗", "呢", "吧", "？", "?", "。", "，", " ", "\t", NULL };
    int changed = 1;
    while (changed) {
        changed = 0;
        for (size_t i = 0; tail[i]; ++i) {
            size_t tl = strlen(tail[i]);
            while (l >= tl && !strcmp(s + l - tl, tail[i])) { s[l - tl] = 0; l -= tl; changed = 1; }
        }
    }
}


/* §7.048 `::plan`：**流程策略化**——按任务类型选“检索/提问/求证/放弃”的顺序，
 * 可观测（打印计划）、可执行（`run` 只跑安全的本地一步）、可审计（_t/plans.tsv）。
 * 步骤表在 policy.txt：plan_steps_fact / code / math / paper / other（逗号分隔的步骤名）。 */
static const char *plan_label(const char *step) {
    if (!strcmp(step, "gap"))    return "::gap <问句>（先定位缺口）";
    if (!strcmp(step, "local"))  return "本地图检索/推理（能答就停）";
    if (!strcmp(step, "paper"))  return "::paper search <关键词>（找出处）";
    if (!strcmp(step, "ask"))    return "::ask <问句>（外部；需 ::tool on）";
    if (!strcmp(step, "sym"))    return "::sym edge add …（理由+开门）";
    if (!strcmp(step, "code"))   return "::act on + ::code synth（本地合成/验证）";
    if (!strcmp(step, "calc"))   return "计算/单位/百分比（精确函数，不猜）";
    if (!strcmp(step, "refuse")) return "放弃并明说（不编；记未解）";
    return step;
}


/* §7.065 流程 trace：判断缺口类型（给 `::plan run` 逐步执行用，只读）。 */
static void plan_gap_kind(AI *ai, const char *q, char *kind, size_t cap) {
    snprintf(kind, cap, "%s", "缺结构");
    const char *rpos = NULL; char rel[32] = {0};
    RelId srid = rel_scan_text(ai, q, &rpos);
    if (srid) snprintf(rel, sizeof rel, "%s", rel_name_of(ai, srid));
    if (!rpos) return;
    char sbj[64] = {0}, obj[64] = {0};
    size_t sl = (size_t)(rpos - q);
    if (sl >= sizeof sbj) sl = sizeof sbj - 1;
    memcpy(sbj, q, sl); sbj[sl] = 0;
    snprintf(obj, sizeof obj, "%s", rpos + strlen(rel));
    gap_trim(sbj); gap_trim(obj);
    if (!sbj[0] || !obj[0]) return;
    Token *A = pool_find(ai->pool, sbj), *B = pool_find(ai->pool, obj);
    RelId rid = rel_id_of(ai, rel, 0);
    if (!A || !B) { snprintf(kind, cap, "%s", "缺词"); return; }
    if (!rid) { snprintf(kind, cap, "%s", "缺结构"); return; }
    if (rel_direct(A, rid, B) || rel_direct_neg(A, rid, B)) { snprintf(kind, cap, "%s", "已能回答"); return; }
    snprintf(kind, cap, "%s", "缺事实");
}

static int plan_do(Agent *a, const char *arg) {
    if (!a || !a->brain || !arg) return 0;
    AI *ai = a->brain;
    int run = 0;
    const char *q = arg;
    if (!strncmp(q, "run", 3) && (q[3] == ' ' || q[3] == 0)) {
        run = 1; q += 3;
        while (*q == ' ') q++;
    }
    if (!*q) { printf("[计划] 用法：::plan [run] <问句>\n"); return 1; }

    const char *type = "other";
    if (strstr(q, "写一个") || strstr(q, "程序") || strstr(q, "实现") || strstr(q, "函数") ||
        strstr(q, "代码")) type = "code";
    else if (strstr(q, "论文") || strstr(q, "文档") || strstr(q, "段落") || strstr(q, "文中"))
        type = "paper";
    else {
        int digit = 0;
        for (const char *p = q; *p; ++p) if (*p >= '0' && *p <= '9') { digit = 1; break; }
        if (digit || strstr(q, "换算") || strstr(q, "百分比") || strstr(q, "多少"))
            type = "math";
        else if (strstr(q, "吗") || strstr(q, "什么") || strstr(q, "谁") || strstr(q, "哪"))
            type = "fact";
    }

    char key[32];
    snprintf(key, sizeof key, "plan_steps_%s", type);
    char steps[256];
    if (!aip_policy_str(key, steps, sizeof steps) || !steps[0]) {
        const char *dflt = !strcmp(type, "fact") ? "gap,local,paper,ask,sym,refuse" :
                           !strcmp(type, "code") ? "code,gap,local,paper,refuse" :
                           !strcmp(type, "math") ? "calc,gap,local,refuse" :
                           !strcmp(type, "paper") ? "paper,gap,local,ask,refuse" : "gap,local,refuse";
        snprintf(steps, sizeof steps, "%s", dflt);
    }
    printf("[计划] 任务类型：%s｜步骤：\n", type);
    int idx = 0;
    char *cur = steps;
    for (char *s = aip_policy_next(&cur); s; s = aip_policy_next(&cur)) {
        printf("  %d) %s\n", ++idx, plan_label(s));
    }

    const char *outcome = "只出计划（未执行）";
    if (run) {
        printf("[流程] 开始按步骤执行（只跑本地安全步骤）：\n");
        int idx2 = 0;
        char steps2[256];
        if (!aip_policy_str(key, steps2, sizeof steps2) || !steps2[0])
            snprintf(steps2, sizeof steps2, "%s", steps);
        char *c2 = steps2;
        int stopped = 0;
        for (char *s = aip_policy_next(&c2); s && !stopped; s = aip_policy_next(&c2)) {
            idx2++;
            if (!strcmp(s, "gap")) {
                char gk[32]; plan_gap_kind(ai, q, gk, sizeof gk);
                printf("  [流程] %d) gap → %s\n", idx2, gk);
            } else if (!strcmp(s, "local")) {
                const char *rpos = NULL; char rel[32] = {0};
                {
                    RelId srid = rel_scan_text(ai, q, &rpos);
                    if (srid) snprintf(rel, sizeof rel, "%s", rel_name_of(ai, srid));
                }
                int can = 0, neg = 0;
                if (rpos) {
                    char sbj[64] = {0}, obj[64] = {0};
                    size_t sl = (size_t)(rpos - q);
                    if (sl >= sizeof sbj) sl = sizeof sbj - 1;
                    memcpy(sbj, q, sl); sbj[sl] = 0;
                    snprintf(obj, sizeof obj, "%s", rpos + strlen(rel));
                    gap_trim(sbj); gap_trim(obj);
                    Token *A = sbj[0] ? pool_find(ai->pool, sbj) : NULL;
                    Token *B = obj[0] ? pool_find(ai->pool, obj) : NULL;
                    RelId rid = rel_id_of(ai, rel, 0);
                    if (A && B && rid) {
                        if (rel_direct(A, rid, B)) can = 1;
                        else if (rel_direct_neg(A, rid, B)) neg = 1;
                    }
                }
                if (can) { printf("  [流程] %d) local → 能答（有直边）→ 停\n", idx2); outcome = "能答"; stopped = 1; }
                else if (neg) { printf("  [流程] %d) local → 能答（否定边）→ 停\n", idx2); outcome = "能答（否定）"; stopped = 1; }
                else printf("  [流程] %d) local → 本地答不出\n", idx2);
            } else if (!strcmp(s, "paper")) {
                printf("  [流程] %d) paper → 未自动执行（要出处用 ::paper search）\n", idx2);
            } else if (!strcmp(s, "ask")) {
                printf("  [流程] %d) ask → 拒绝：外部请求需 ::tool on，不擅自联网\n", idx2);
            } else if (!strcmp(s, "sym")) {
                printf("  [流程] %d) sym → 拒绝：改图需 ::sym write on + 理由，不自动写\n", idx2);
            } else if (!strcmp(s, "code") || !strcmp(s, "calc")) {
                printf("  [流程] %d) %s → 未自动执行（需精确函数/动作层，计划保留）\n", idx2, s);
            } else if (!strcmp(s, "refuse")) {
                printf("  [流程] %d) refuse → 明说不会，记未解\n", idx2);
                outcome = "拒";
                if (aip_policy_int("plan_note_unsolved", 1)) {
                    snprintf(ai->last_ask, sizeof ai->last_ask, "%s", q);
                    agent_note_unsolved(ai, "不知道");
                    printf("  [流程] 已记入未解（::unsolved 可看；::study next 会先挑它）\n");
                    if (aip_policy_int("plan_queue_study", 1)) {
                        curious_enqueue(q, "未解（流程放弃）");
                        printf("  [流程] 已排入自学队列（::study next 可直接取）\n");
                    }
                }
            } else {
                printf("  [流程] %d) %s → 不认识的步骤，跳过\n", idx2, s);
            }
        }
        printf("[流程] 结果：%s（共走 %d 步）\n", outcome, idx2);
    }
    mkdir("_t", 0755);
    FILE *f = fopen("_t/plans.tsv", "ab");
    if (f) { fprintf(f, "%ld\t%s\t%d\t%s\t%s\n", (long)time(NULL), type, idx, run ? "run" : "dry", outcome); fclose(f); }
    return 1;
}


/* §7.060 `::selftest`：**自检 10 项**（E18 自举前的健康检查）。
 * 只读内存 + 一次 /tmp 存读往返；不改图、不改文件（除 /tmp 临时档）。 */

/* §7.062 `::self edit/rollback/status`：**数据文件**的受限自修改。
 * 只允许 policy.txt / patterns.txt；必须 ::sym write on + 理由；写前备份、记账、限额；
 * 只做格式检查（语义要看下次进程），rollback 恢复最近一次备份。 */
static int g_self_edits = 0;
static int self_allowed(const char *f) {
    return !strcmp(f, "policy.txt") || !strcmp(f, "patterns.txt");
}
static int self_format_ok(const char *f, const char *text) {
    if (!strcmp(f, "policy.txt")) {
        const char *eq = strchr(text, '=');
        if (!eq || eq == text) return 0;
        for (const char *p = text; p < eq; ++p)
            if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_')) return 0;
        return 1;
    }
    return text[0] == '[';   /* patterns.txt：形状/类/答复行 */
}
static int self_do(Agent *a, const char *arg) {
    if (!a || !arg) return 0;
    while (*arg == ' ') arg++;
    if (!strncmp(arg, "status", 6) || !*arg) {
        printf("[自改] 状态：写入门=%s｜理由=%s｜本进程已改=%d/5｜允许文件=policy.txt,patterns.txt\n",
               g_sym_write ? "开" : "关", g_sym_reason[0] ? g_sym_reason : "（空）", g_self_edits);
        printf("       账本=_t/self/ledger.tsv｜最近备份=_t/self/last.tsv\n");
        return 1;
    }
    if (!strncmp(arg, "rollback", 8)) {
        FILE *lf = fopen("_t/self/last.tsv", "rb");
        if (!lf) { printf("[自改] 没有可回滚的备份\n"); return 1; }
        char file[128], backup[256];
        if (fscanf(lf, "%127s %255s", file, backup) != 2) { fclose(lf); printf("[自改] 备份记录坏了\n"); return 1; }
        fclose(lf);
        FILE *src = fopen(backup, "rb");
        FILE *dst = src ? fopen(file, "wb") : NULL;
        if (!src || !dst) {
            if (src) fclose(src);
            if (dst) fclose(dst);
            printf("[自改] 回滚失败（备份或目标打不开：%s）\n", backup);
            return 1;
        }
        char buf[4096]; size_t n;
        while ((n = fread(buf, 1, sizeof buf, src)) > 0) fwrite(buf, 1, n, dst);
        fclose(src); fclose(dst);
        remove("_t/self/last.tsv");
        printf("[自改] 已回滚 %s（从 %s 恢复；新进程生效）\n", file, backup);
        return 1;
    }
    if (!strncmp(arg, "edit", 4)) {
        const char *rest = arg + 4;
        while (*rest == ' ') rest++;
        char file[64]; size_t fl = 0;
        while (*rest && *rest != ' ' && fl + 1 < sizeof file) file[fl++] = *rest++;
        file[fl] = 0;
        while (*rest == ' ') rest++;
        if (!file[0] || !*rest) { printf("[用法] ::self edit <policy.txt|patterns.txt> <一行文本>\n"); return 1; }
        if (!self_allowed(file)) { printf("[自改] 只允许 policy.txt / patterns.txt（拒绝 %s）\n", file); return 1; }
        if (!sym_write_gate()) return 1;
        if (!g_sym_reason[0]) { printf("[自改] 必须给理由：先 ::sym reason <为什么>\n"); return 1; }
        if (g_self_edits >= 5) { printf("[自改] 本进程已达 5 次上限\n"); return 1; }
        if (strlen(rest) > 200) { printf("[自改] 文本太长（>200 字节）\n"); return 1; }
        if (strchr(rest, '\n') || strchr(rest, '\r')) { printf("[自改] 只允许单行\n"); return 1; }
        if (!self_format_ok(file, rest)) { printf("[自改] 格式检查不通过（policy 要 key=value；patterns 要以 [ 开头）\n"); return 1; }
        FILE *chk = fopen(file, "rb");
        if (!chk) { printf("[自改] 目标文件不存在：%s\n", file); return 1; }
        fseek(chk, 0, SEEK_END);
        long sz = ftell(chk);
        int need_nl = 1;
        if (sz > 0) { fseek(chk, -1, SEEK_END); need_nl = (fgetc(chk) != '\n'); }
        fclose(chk);
        mkdir("_t", 0755); mkdir("_t/self", 0755); mkdir("_t/self/backup", 0755);
        char backup[256];
        snprintf(backup, sizeof backup, "_t/self/backup/%s.%ld.%d", file, (long)time(NULL), g_self_edits);
        FILE *s = fopen(file, "rb"), *d = s ? fopen(backup, "wb") : NULL;
        if (!s || !d) { if (s) fclose(s); if (d) fclose(d); printf("[自改] 备份失败，未修改\n"); return 1; }
        char b[4096]; size_t n;
        while ((n = fread(b, 1, sizeof b, s)) > 0) fwrite(b, 1, n, d);
        fclose(s); fclose(d);
        int replaced = 0;
        if (!strcmp(file, "policy.txt")) {
            /* policy：同名 key 就**替换那一行**（追加在末尾会被前面的同 key 盖住） */
            FILE *rf = fopen(file, "rb");
            char *buf = rf ? (char *)malloc(1 << 20) : NULL;
            size_t rn = 0;
            if (rf && buf) { rn = fread(buf, 1, (1 << 20) - 1, rf); buf[rn] = 0; }
            if (rf) fclose(rf);
            if (buf) {
                char key[64]; size_t kl = 0;
                const char *eq = strchr(rest, '=');
                while (rest + kl < eq && kl + 1 < sizeof key) { key[kl] = rest[kl]; kl++; }
                key[kl] = 0;
                FILE *wf = fopen(file, "wb");
                char *save = NULL, *line = strtok_r(buf, "\n", &save);
                while (line) {
                    if (!replaced && !strncmp(line, key, strlen(key)) && line[strlen(key)] == '=') {
                        fprintf(wf, "%s\n", rest);
                        replaced = 1;
                    } else {
                        fprintf(wf, "%s\n", line);
                    }
                    line = strtok_r(NULL, "\n", &save);
                }
                if (!replaced) fprintf(wf, "%s\n", rest);
                fclose(wf);
                free(buf);
            }
        }
        if (strcmp(file, "policy.txt") != 0) {
            FILE *f = fopen(file, "ab");
            if (!f) { printf("[自改] 打不开目标文件，未修改\n"); return 1; }
            if (need_nl) fputc('\n', f);
            fprintf(f, "%s\n", rest);
            fclose(f);
        }
        (void)replaced;
        g_self_edits++;
        study_log("_t/self/ledger.tsv", "%ld\t%s\t%s\t理由=%s\t备份=%s\n",
                  (long)time(NULL), file, rest, g_sym_reason, backup);
        FILE *lf = fopen("_t/self/last.tsv", "wb");
        if (lf) { fprintf(lf, "%s %s\n", file, backup); fclose(lf); }
        printf("[自改] 已写入 %s（备份 %s）；格式检查通过，**新进程生效**；回滚：::self rollback\n",
               file, backup);
        return 1;
    }
    printf("[用法] ::self edit <file> <文本>｜::self rollback｜::self status\n");
    return 1;
}

static int selftest_run(Agent *a, int repair) {
    if (!a || !a->brain) return 1;
    AI *ai = a->brain;
    if (getenv("AIP_SELFTEST_BREAK") && !strcmp(getenv("AIP_SELFTEST_BREAK"), "budget")) {
        /* 测试钩子：造一个“注意力超预算”的状态（att_n=3、各 1.0、预算 0.01） */
        ai->att_n = 3;
        for (size_t i = 0; i < 3; ++i) ai->att_w[i] = 1.0f;
        ai->att_budget = 0.01f;
    }
    int pass = 0, fail = 0;
    #define ST(name, cond) do { \
        int _ok = (cond) ? 1 : 0; \
        printf("  [%s] %s\n", _ok ? "OK" : "FAIL", name); \
        if (_ok) pass++; else fail++; \
    } while (0)
    printf("[自检] 逐项：\n");
    ST("焦点环不超过容量", ai->focus_n <= AI_MAX_FOCUS);
    float sum = 0.0f;
    for (size_t i = 0; i < ai->att_n; ++i) sum += ai->att_w[i];
    ST("注意力分配不超预算", ai->att_n == 0 || sum <= ai->att_budget + 0.01f);
    ST("未解/冲突/论文列表不越界",
       ai->unsolved_n <= 8 && ai->conflict_n <= 8 && ai->paper_n <= 8);
    {
        int okrel = 1;
        for (RelId rid = 1; rid < REL_DYN_BASE; ++rid)
            if (!rel_name_of(ai, rid)) { okrel = 0; break; }
        ST("核心关系 1..9 都有名字", okrel);
    }
    ST("类词表数量合理（≥10）", g_class_n >= 10);
    ST("拒答词表在数据里", aip_policy_list_has("refuse_words", "不知道,不太懂", "不知道"));
    ST("时间线词表在数据里", aip_policy_list_has("time_marker", "之前,之后", "之前"));
    ST("流程策略表在数据里", aip_policy_list_has("plan_steps_fact", "gap,local,refuse", "local"));
    ST("自我节点存在", ai->self != NULL);
    {
        char path[96];
        snprintf(path, sizeof path, "/tmp/aip_selftest.%ld.bin", (long)getpid());
        size_t wn = ai_save_file(ai, path);
        AI *ld = wn > 0 ? ai_load_file(path) : NULL;
        int same = ld && ld->pool && ld->pool->count == ai->pool->count;
        ST("存读往返（/tmp）", same);
        if (ld) ai_free(ld);
        remove(path);
    }
    if (repair && fail > 0) {
        printf("[修复] 尝试修可安全自动修的项目：\n");
        int fixed = 0;
        float sum2 = 0.0f;
        for (size_t i = 0; i < ai->att_n; ++i) sum2 += ai->att_w[i];
        if (ai->att_n && sum2 > ai->att_budget + 0.01f) {
            float scale = ai->att_budget / sum2;
            for (size_t i = 0; i < ai->att_n; ++i) ai->att_w[i] *= scale;
            printf("  [修复] 注意力权重按 %.3f 缩放（和 %.3f → ≤ %.3f）\n",
                   scale, sum2, ai->att_budget);
            fixed++;
        }
        if (ai->focus_n > AI_MAX_FOCUS) { ai->focus_n = AI_MAX_FOCUS; printf("  [修复] 焦点环截断到 %d\n", AI_MAX_FOCUS); fixed++; }
        if (ai->unsolved_n > 8) { ai->unsolved_n = 8; printf("  [修复] 未解列表截断到 8\n"); fixed++; }
        if (ai->conflict_n > 8) { ai->conflict_n = 8; printf("  [修复] 冲突列表截断到 8\n"); fixed++; }
        if (ai->paper_n > 8) { ai->paper_n = 8; printf("  [修复] 论文列表截断到 8\n"); fixed++; }
        printf("[修复] 实际修了 %d 项；复检：\n", fixed);
        pass = 0; fail = 0;
        ST("焦点环不超过容量", ai->focus_n <= AI_MAX_FOCUS);
        float sum3 = 0.0f;
        for (size_t i = 0; i < ai->att_n; ++i) sum3 += ai->att_w[i];
        ST("注意力分配不超预算", ai->att_n == 0 || sum3 <= ai->att_budget + 0.01f);
        ST("未解/冲突/论文列表不越界",
           ai->unsolved_n <= 8 && ai->conflict_n <= 8 && ai->paper_n <= 8);
    } else if (repair) {
        printf("[修复] 没有需要修的项目\n");
    }
    printf("[自检] 结果：%d 过 / %d 红（共 %d）\n", pass, fail, pass + fail);
    mkdir("_t", 0755);
    FILE *f = fopen("_t/selftest.tsv", "ab");
    if (f) { fprintf(f, "%ld\t%d\t%d\t%s\n", (long)time(NULL), pass, fail, repair ? "repair" : "check"); fclose(f); }
    #undef ST
    return fail == 0 ? 0 : 1;
}

static int gap_do(Agent *a, const char *q) {
    if (!a || !a->brain || !q) return 0;
    AI *ai = a->brain;
    /* **按字符串**找关系词：中文没有空格，分词会把新词切碎，干跑判据不能靠分词。 */
    const char *rpos = NULL; char rel[32] = {0};
    {
        RelId srid = rel_scan_text(ai, q, &rpos);
        if (srid) snprintf(rel, sizeof rel, "%s", rel_name_of(ai, srid));
    }
    char sbj[64] = {0}, obj[64] = {0};
    const char *kind = NULL, *evidence = NULL;
    Token *A = NULL, *B = NULL;
    RelId rid = 0;
    if (!rpos) { kind = "缺结构"; evidence = "问法里没有认识的关系词"; }
    if (!kind) {
        size_t sl = (size_t)(rpos - q);
        if (sl >= sizeof sbj) sl = sizeof sbj - 1;
        memcpy(sbj, q, sl); sbj[sl] = 0;
        gap_trim(sbj);
        snprintf(obj, sizeof obj, "%s", rpos + strlen(rel));
        gap_trim(obj);
        if (!sbj[0] || !obj[0]) { kind = "缺结构"; evidence = "主语或宾语为空"; }
    }
    if (!kind) {
        rid = rel_id_of(ai, rel, 0);
        A = pool_find(ai->pool, sbj);
        B = pool_find(ai->pool, obj);
        if (!A || !B) {
            kind = "缺词";
            evidence = !A ? sbj : obj;
        } else if (!rid) { kind = "缺结构"; evidence = rel; }
        else if (rel_direct(A, rid, B) || rel_direct_neg(A, rid, B)) {
            kind = "已能回答"; evidence = "图里有直边或否定边";
        } else {
            kind = "缺事实"; evidence = "图里没有这条关系边";
        }
    }

    printf("[缺口] 类型：%s（证据：%s）\n", kind, evidence ? evidence : "?");
    printf("[下一步]\n");
    if (!strcmp(kind, "缺词")) {
        printf("  1) ::paper search %s\n", evidence);
        printf("  2) ::study pose %s\n", q);
        printf("  3) ::ask %s（外部；需 ::tool on）\n", q);
        printf("  4) ::sym add %s（先 ::sym write on + ::sym reason …）\n", evidence);
    } else if (!strcmp(kind, "缺事实")) {
        printf("  1) ::paper search %s%s\n", rel, obj);
        printf("  2) ::study pose %s\n", q);
        printf("  3) ::chain %s %s 甲 => %s %s 甲（先试传递）\n", sbj, rel, sbj, rel);
        printf("  4) ::sym edge add %s %s %s（理由+开门）\n", sbj, rel, obj);
        printf("  5) ::ask %s（外部；需 ::tool on）\n", q);
    } else if (!strcmp(kind, "缺结构")) {
        printf("  1) ::paper search %.*s\n", (int)(strlen(q) < 60 ? strlen(q) : 60), q);
        printf("  2) ::ask %s（外部；需 ::tool on）\n", q);
        printf("  3) 关系若不在数据里：往 relations.txt 加（不是改 C）\n");
    } else {
        printf("  1) 直接问：%s（或 ::att 看注意力分配）\n", q);
        printf("  2) 想复核出处：::claim / ::sym links %s\n", sbj[0] ? sbj : "?");
    }
    mkdir("_t", 0755);
    FILE *f = fopen("_t/gaps.tsv", "ab");
    if (f) {
        fprintf(f, "%ld\t%s\t%s\t第一 步：%s\n", (long)time(NULL), kind, q,
                !strcmp(kind, "缺词") ? "::paper search" :
                !strcmp(kind, "缺事实") ? "::chain/::sym edge add" :
                !strcmp(kind, "缺结构") ? "::paper search/relations.txt" : "直接问");
        fclose(f);
    }
    return 1;
}



/* §7.064 `::gap do`：缺口计划 → **执行本地求证** → 验证，可观测三段。
 * 只在本地图上做传递搜索（深度 ≤4，同一关系）；找不到不联网、不猜。 */
static int gap_find_path(AI *ai, Token *A, Token *B, RelId rid, char *out, size_t cap, int *depth_out) {
    if (!ai || !A || !B || !rid) return 0;
    Token *q[256]; int par[256]; int qn = 0;
    Token *seen[256]; int sn = 0;
    q[qn] = A; par[qn] = -1; qn++;
    seen[sn++] = A;
    for (int d = 0; d < 4 && qn < 256; ++d) {
        int end = qn;
        for (int i = 0; i < end; ++i) {
            Token *cur = q[i];
            for (size_t k = 0; k < cur->count; ++k) {
                const AssocEntry *e = &token_assocs_ro(cur)[k];
                if (!e->main || !(e->rel & (1u << (rid - 1)))) continue;
                Token *nb = e->main;
                if (!nb) continue;
                int dup = 0;
                for (int s = 0; s < sn; ++s) if (seen[s] == nb) { dup = 1; break; }
                if (dup) continue;
                if (sn < 256) seen[sn++] = nb;
                if (qn < 256) { q[qn] = nb; par[qn] = i; qn++; }
                if (nb == B) {
                    /* 回溯：用 par 链把路径写出来 */
                    int idx = qn - 1;
                    Token *path[8]; int pn = 0;
                    while (idx >= 0 && pn < 8) { path[pn++] = q[idx]; idx = par[idx]; }
                    size_t used = 0;
                    for (int p = pn - 1; p >= 0; --p) {
                        int w = snprintf(out + used, cap > used ? cap - used : 0, "%s%s",
                                         path[p]->name ? path[p]->name : "?", p ? " " : "");
                        if (w < 0) break;
                        used += (size_t)w;
                        if (used >= cap) break;
                    }
                    if (depth_out) *depth_out = d + 1;
                    return 1;
                }
            }
        }
    }
    return 0;
}

static int gap_exec(Agent *a, const char *q) {
    if (!a || !a->brain || !q) return 0;
    AI *ai = a->brain;
    const char *rpos = NULL; char rel[32] = {0};
    {
        RelId srid = rel_scan_text(ai, q, &rpos);
        if (srid) snprintf(rel, sizeof rel, "%s", rel_name_of(ai, srid));
    }
    char sbj[64] = {0}, obj[64] = {0};
    const char *kind = NULL, *evidence = NULL;
    Token *A = NULL, *B = NULL;
    RelId rid = 0;
    if (!rpos) { kind = "缺结构"; evidence = "问法里没有认识的关系词"; }
    if (!kind) {
        size_t sl = (size_t)(rpos - q);
        if (sl >= sizeof sbj) sl = sizeof sbj - 1;
        memcpy(sbj, q, sl); sbj[sl] = 0; gap_trim(sbj);
        snprintf(obj, sizeof obj, "%s", rpos + strlen(rel)); gap_trim(obj);
        if (!sbj[0] || !obj[0]) { kind = "缺结构"; evidence = "主语或宾语为空"; }
    }
    if (!kind) {
        rid = rel_id_of(ai, rel, 0);
        A = pool_find(ai->pool, sbj); B = pool_find(ai->pool, obj);
        if (!A || !B) { kind = "缺词"; evidence = !A ? sbj : obj; }
        else if (!rid) { kind = "缺结构"; evidence = rel; }
        else if (rel_direct(A, rid, B) || rel_direct_neg(A, rid, B)) { kind = "已能回答"; evidence = "图里有直边或否定边"; }
        else { kind = "缺事实"; evidence = "图里没有这条关系边"; }
    }
    printf("[缺口·执行] 类型：%s（%s）\n", kind, evidence ? evidence : "?");
    printf("[缺口·执行] 计划→执行→验证：\n");
    const char *result = "none";
    if (!strcmp(kind, "缺事实")) {
        printf("  计划：本地传递搜索（同一关系，深度≤4）\n");
        int enabled = (int)aip_policy_int("gap_do_local", 1);
        if (!enabled) {
            printf("  执行：本地搜索被策略关闭（gap_do_local=0）\n");
            printf("  验证：未执行 —— 降级为人工/外部求证\n");
            result = "disabled";
        } else {
            char path[512] = {0}; int depth = 0;
            int found = gap_find_path(ai, A, B, rid, path, sizeof path, &depth);
            printf("  执行：BFS 完成（从 %s 到 %s，关系 %s）\n", sbj, obj, rel);
            if (found) {
                printf("  验证：找到传递路径（%d 跳）：%s\n", depth, path);
                printf("  结论：**本地可求证**（路径可当证据；要落图仍需理由+开门）\n");
                result = "found";
            } else {
                printf("  验证：本地无路径（4 跳内）\n");
                printf("  结论：本地求证失败 → 下一步：::paper search %s%s / ::study pose %s / ::ask（需 ::tool on）\n",
                       rel, obj, q);
                result = "notfound";
            }
        }
    } else if (!strcmp(kind, "缺词")) {
        printf("  计划：本地找同义词/上位词\n");
        printf("  执行：词表里没有「%s」\n", evidence);
        printf("  验证：不能自动补 → 数据缺口（[syn] / 教学 / ::sym add）\n");
        result = "need_data";
    } else if (!strcmp(kind, "缺结构")) {
        printf("  计划：检查关系词表\n");
        printf("  执行：关系「%s」不在数据里\n", evidence);
        printf("  验证：往 relations.txt 加（不改 C）\n");
        result = "need_structure";
    } else {
        printf("  计划：直接验证直边\n");
        printf("  执行：图里有这条关系\n");
        printf("  验证：可以直接回答（答案仍按既有置信/否定位规则）\n");
        result = "direct";
    }
    mkdir("_t", 0755);
    FILE *f = fopen("_t/gap_exec.tsv", "ab");
    if (f) { fprintf(f, "%ld\t%s\t%s\t%s\n", (long)time(NULL), kind, result, q); fclose(f); }
    return 1;
}

static void study_stats_counts(size_t *nq, size_t *solved) {
    *nq = 0; *solved = 0;
    FILE *f = fopen("_t/study/stats.tsv", "rb");
    if (!f) return;
    char line[2048];
    while (fgets(line, sizeof line, f)) {
        (*nq)++;
        if (strstr(line, "\tsolved\t")) (*solved)++;
    }
    fclose(f);
}

static void study_stats_print(void) {
    FILE *f = fopen("_t/study/stats.tsv", "rb");
    size_t nq = 0, solved = 0, failed = 0, hl = 0, he = 0, hu = 0, hs = 0, prop = 0;
    size_t verified = 0, unverified = 0;
    if (f) {
        char line[2048];
        while (fgets(line, sizeof line, f)) {
            nq++;
            if (strstr(line, "\tsolved\t")) {
                solved++;
                if (strstr(line, "\tselfv\t") || strstr(line, "\tlocalv\t")) verified++;
                else if (strstr(line, "\tself\t") || strstr(line, "\tlocalu\t")) unverified++;
            } else failed++;
            if (strstr(line, "localv") || strstr(line, "localu")) hl++;
            if (strstr(line, "ext")) he++;
            if (strstr(line, "user")) hu++;
            if (strstr(line, "sym")) hs++;
        }
        fclose(f);
    }
    {
        FILE *pf = fopen("_t/study/proposals.tsv", "rb");
        if (pf) {
            char line[2048];
            while (fgets(line, sizeof line, pf)) prop++;
            fclose(pf);
        }
    }
    double rate = nq ? (100.0 * (double)solved / (double)nq) : 0.0;
    printf("[自学统计] 出题 %zu｜自解 %zu（%.1f%%，其中已验证 %zu / 未验证 %zu）｜答不出 %zu｜求助分布：本地 %zu（含已验证） / 外部 %zu / 问用户 %zu / ::sym 建议 %zu｜待证 %zu\n",
           nq, solved, rate, verified, unverified, failed, hl, he, hu, hs, prop);
}

/* §7.017 取题打分（注意力份额 + 论文加成）；权重在 policy.txt，可消融 */
static double study_score(Agent *a, const char *q, const char *why) {
    if (!a || !a->brain || !q) return 0.0;
    AI *ai = a->brain;
    if (getenv("AIP_ATT") && getenv("AIP_ATT")[0] == '0') return 0.0;
    double sc = 0.0;
    size_t wn = 0;
    char **w = ai_tokenize(ai, q, &wn);
    for (size_t k = 0; k < wn; ++k) {
        Token *tk = w[k] ? pool_find(ai->pool, w[k]) : NULL;
        if (!tk) continue;
        for (size_t i = 0; i < ai->att_n; ++i)
            if (ai->att_top[i] == tk) { sc += ai->att_w[i]; break; }
    }
    ai_free_words(w, wn);
    double wf = (double)aip_policy_float("att_pick_paper_focus", 0.25f);
    double ws = (double)aip_policy_float("att_pick_paper_src", 0.50f);
    if (wf > 0.0)
        for (size_t k = 0; k < ai->paper_n; ++k) {
            const char *nm = ai->paper_focus[k]->name;
            if (nm && strstr(q, nm)) { sc += wf; break; }
        }
    if (ws > 0.0 && why && strstr(why, "论文")) sc += ws;
    /* §7.068 未解优先：流程/对话里“没答上来”的题，元认知给一个固定加成（策略可关可调）。 */
    double wu = (double)aip_policy_float("att_pick_unsolved", 0.60f);
    if (wu > 0.0 && why && (strstr(why, "未解") || strstr(why, "流程放弃") || strstr(why, "没答")))
        sc += wu;
    return sc;
}

/* §7.013 自出变式题：从已自解的题（proposals）出发，用 `改写:A --改写--> B` 的**方向反过来**
 * （把 B 换成 A）造同义变式，作为 pending 入队。出题也由数据驱动（改写表），不是内置题库。 */
static int study_gen(Agent *a, int want) {
    if (!a || !a->brain || want <= 0) want = (want <= 0 ? 1 : want);
    AI *ai = a->brain;
    FILE *pf = fopen("_t/study/proposals.tsv", "rb");
    if (!pf) return 0;
    char seeds[8][512];
    int ns = 0, nout = 0;
    char line[4096];
    while (ns < 8 && nout < want && fgets(line, sizeof line, pf)) {
        char *t1 = strchr(line, '\t');
        if (!t1) continue;
        char *t2 = strchr(t1 + 1, '\t');
        if (!t2) continue;
        char *q = t2 + 1;
        char *t3 = strchr(q, '\t');
        if (!t3) continue;
        *t3 = 0;
        if (!strstr(line, "自解") && !strstr(line, "本地合成")) continue;
        snprintf(seeds[ns++], sizeof seeds[0], "%s", q);
    }
    fclose(pf);
    if (ns == 0) return 0;
    RelId rid = rel_id_of(ai, "改写", 0);
    if (rid < REL_DYN_BASE) return 0;
    uint8_t d = (uint32_t)(rid - REL_DYN_BASE + 1);
    for (int si = 0; si < ns && nout < want; ++si) {
        for (size_t i = 0; i < ai->pool->count && nout < want; ++i) {
            Token *t = ai->pool->tokens[i];
            if (!t || !t->name || t->is_garbage) continue;
            if (strncmp(t->name, "改写:", 7)) continue;
            const char *to = NULL;
            for (size_t j = 0; j < t->count; ++j) {
                const AssocEntry *e = &token_assocs_ro(t)[j];
                if (e->main && e->main->name && e->dyn == d) { to = e->main->name; break; }
            }
            if (!to || !to[0] || !strstr(seeds[si], to)) continue;
            const char *from = t->name + 7;
            char vq[640];
            const char *pos = strstr(seeds[si], to);
            size_t pre = (size_t)(pos - seeds[si]);
            if (pre + strlen(from) + strlen(pos + strlen(to)) + 2 >= sizeof vq) continue;
            snprintf(vq, sizeof vq, "%.*s%s%s", (int)pre, seeds[si], from, pos + strlen(to));
            /* 去重：队列里已有同题就不再加 */
            int dup = 0;
            FILE *cf = fopen("_t/curious.tsv", "rb");
            if (cf) {
                char cl[2048];
                while (fgets(cl, sizeof cl, cf)) if (strstr(cl, vq)) { dup = 1; break; }
                fclose(cf);
            }
            if (dup) continue;
            mkdir("_t", 0755);
            FILE *f = fopen("_t/curious.tsv", "ab");
            if (!f) return nout;
            fprintf(f, "%ld\t%s\t自学出题（变式）\tpending\n", (long)time(NULL), vq);
            fclose(f);
            nout++;
        }
    }
    return nout;
}

static void study_cmd(Agent *a, const char *arg) {
    while (arg && *arg == ' ') arg++;
    if (arg && !strncmp(arg, "stats", 5)) { study_stats_print(); return; }
    if (arg && !strncmp(arg, "clear", 5)) {
        memset(&g_study, 0, sizeof g_study);
        remove("_t/study/stats.tsv");
        remove("_t/study/proposals.tsv");
        printf("[自学] 统计/待证清零（ask_user/sym_hints 保留，等你处理）\n");
        return;
    }
    if (arg && !strncmp(arg, "next", 4) && strstr(arg, "run")) {
        /* §7.069 选题 + 自做 + 自检 + 归因 + 求助 一条命令 */
        if (!study_round(a)) { printf("[自学] 没有待学的题\n"); return; }
        study_stats_print();
        return;
    }
    if (arg && !strncmp(arg, "next", 4)) {
        char q[512];
        if (!study_pick(a, q, sizeof q)) { printf("[自学] 没有待学的题\n"); return; }
        char why_sel[256] = {0};
        {
            FILE *cf = fopen("_t/curious.tsv", "rb");
            if (cf) {
                char cl[2048];
                while (fgets(cl, sizeof cl, cf)) {
                    if (!strstr(cl, q)) continue;
                    char *t1 = strchr(cl, '\t');
                    char *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
                    char *t3 = t2 ? strchr(t2 + 1, '\t') : NULL;
                    if (t3) { *t3 = 0; snprintf(why_sel, sizeof why_sel, "%s", t2 + 1); }
                    break;
                }
                fclose(cf);
            }
        }
        printf("[自学] 下一题（注意力得分 %.2f）：%s\n", study_score(a, q, why_sel), q);
        return;
    }
    if (arg && !strncmp(arg, "gen", 3)) {
        const char *n = arg + 3;
        while (*n == ' ') n++;
        int want = (*n ? atoi(n) : 0);
        if (want <= 0) want = (int)aip_policy_int("study_gen", 3);
        int got = study_gen(a, want);
        printf("[自学] 自出变式 %d 条（从已自解的题 + 改写表反向替换）\n", got);
        if (got == 0) printf("[自学] 没有种子/改写规则可用：先 ::study pose + ::study run，或看改写表\n");
        return;
    }
    if (arg && !strncmp(arg, "pose", 4)) {
        const char *q = arg + 4;
        while (*q == ' ') q++;
        if (!*q) { printf("[自学] 用法：::study pose <一个问题>\n"); return; }
        mkdir("_t", 0755);
        mkdir("_t/work", 0755);
        /* §7.068 修：走 curious_enqueue（24h 去重），别直接 append —— 否则同一题重复入队 */
        curious_enqueue(q, "用户出题");
        printf("[自学] 已出题（pending，重复题 24h 内不重复入队）：%s\n", q);
        return;
    }
    if (arg && !strncmp(arg, "list", 4)) {
        FILE *f = fopen("_t/curious.tsv", "rb");
        if (!f) { printf("[自学] 好奇心队列是空的\n"); return; }
        char line[2048];
        int i = 0, pend = 0;
        while (fgets(line, sizeof line, f)) {
            i++;
            char *t1 = strchr(line, '\t');
            if (!t1) continue;
            char *q = t1 + 1;
            char *t2 = strchr(q, '\t');
            if (!t2) continue;
            char saved = *t2; *t2 = 0;
            printf("  %d. %s\n", i, q);
            *t2 = saved;
            if (strstr(line, "pending")) pend++;
        }
        fclose(f);
        printf("[自学] 共 %d 条，其中 pending %d 条\n", i, pend);
        return;
    }
    if (arg && !strncmp(arg, "ask", 3)) {
        FILE *f = fopen("_t/study/ask_user.tsv", "rb");
        if (!f) { printf("[自学] 没有待问用户的问题\n"); return; }
        char line[2048];
        while (fgets(line, sizeof line, f)) printf("  %s", line);
        fclose(f);
        return;
    }
    int want = 1;
    if (arg && !strncmp(arg, "run", 3)) {
        const char *n = arg + 3;
        while (*n == ' ') n++;
        want = atoi(n);
        if (want <= 0) want = 1;
    } else if (arg && *arg) {
        printf("[自学] 用法：::study [run N|stats|list|ask|clear]\n");
        return;
    }
    long cap = aip_policy_int("study_rounds", 3);
    if (cap < 1) cap = 1;
    if (want > cap) want = (int)cap;
    int done = 0;
    for (int i = 0; i < want; ++i) {
        if (!study_round(a)) break;
        done++;
    }
    if (!done) printf("[自学] 没有待学的题（好奇心队列空了）。先问几个我答不出的问题，再来。\n");
    study_stats_print();
}


/* §7.073 P0：关系 schema 自省。 */

/* §7.077 P1：`::sisplit` —— 把现有「属于」边分成 subclass-of / instance-of / unknown。
 * 只读，不改图；迁移策略：P2 才拆成两个关系 id，本命令先用**入边证据**给分类与不确定性。 */
typedef struct { size_t subclass, instance, unknown, total; } SiSplitStat;


/* §7.078 P2 前置：动态关系压力读数（只读）。
 * 量化：已登记 n/96、边实际用到几个、id>REL_TABLE_MAX 的有几个（独占槽缺失）、上限告警。 */
static void reldyn_run(AI *ai, int limit) {
    if (!ai) return;
    if (limit <= 0 || limit > 200) limit = 12;
    size_t edges = 0;
    size_t used[AI_MAX_DYNREL + 1];
    memset(used, 0, sizeof used);
    for (uint32_t i = 0; i < ai->pool->count; ++i) {
        Token *t = ai->pool->tokens[i];
        if (!t || t->is_garbage) continue;
        for (size_t j = 0; j < t->count; ++j) {
            const AssocEntry *e = &token_assocs_ro(t)[j];
            if (!e->main || !e->dyn) continue;
            if (e->dyn <= AI_MAX_DYNREL) used[e->dyn]++;
            edges++;
        }
    }
    long soft = aip_policy_int("dynrel_soft_limit", AI_MAX_DYNREL);
    if (soft <= 0 || soft > AI_MAX_DYNREL) soft = AI_MAX_DYNREL;
    printf("[关系符号] 动态关系 %zu / %d（软上限 %ld，REL_DYN_BASE=%u, REL_TABLE_MAX=%d）\n",
           ai->dynrel_n, AI_MAX_DYNREL, soft, (unsigned)REL_DYN_BASE, REL_TABLE_MAX);
    int with_edges = 0;
    for (size_t i = 0; i < ai->dynrel_n; ++i)
        if (used[i + 1]) with_edges++;
    printf("[关系符号] 边用到 %d 个动态关系（dyn 边共 %zu 条）；id>24 的 0 个（REL_TABLE_MAX=%d，独占槽覆盖全部 RelId）\n",
           with_edges, edges, REL_TABLE_MAX);
    if ((long)ai->dynrel_n >= soft)
        printf("[关系符号] **已满**：新谓语登记会失败（当前上限 %ld；§7.089 已到编译上限 4096）\n", soft);
    printf("[关系符号] 使用量 top %d：\n", limit);
    int shown = 0;
    while (shown < limit) {
        size_t best = 0, bestc = 0;
        for (size_t i = 1; i <= AI_MAX_DYNREL && i <= ai->dynrel_n; ++i)
            if (used[i] > bestc) { bestc = used[i]; best = i; }
        if (!best) break;
        printf("  #%zu %s id=%u 边 %zu\n", best, ai->dynrel_name[best - 1] ? ai->dynrel_name[best - 1] : "?",
               (unsigned)(REL_DYN_BASE + best - 1), bestc);
        used[best] = 0;
        shown++;
    }
    if (!shown) printf("  （还没有用到的动态关系边）\n");
}

static void sisplit_run(AI *ai, const char *only) {
    if (!ai || !ai->pool) return;
    size_t n = ai->pool->count;
    int min_in = (int)aip_policy_int("sisplit_min_inbound", 2);
    if (min_in < 1) min_in = 1;
    Token *only_tok = (only && *only) ? pool_find(ai->pool, only) : NULL;
    if (only && *only && !only_tok) { printf("[属于拆分] 图里没有「%s」\n", only); return; }
    unsigned char *has_in = (unsigned char *)calloc(n ? n : 1, 1);
    if (!has_in) return;
    unsigned char *is_class = (unsigned char *)calloc(n ? n : 1, 1);
    SiSplitStat st = {0, 0, 0, 0};
    /* 一遍扫出“有入边（作为某个 属于 的宾语）”的 token ⇒ 类候选 */
    for (uint32_t i = 0; i < ai->pool->count; ++i) {
        Token *t = ai->pool->tokens[i];
        if (!t || t->is_garbage) continue;
        for (size_t j = 0; j < t->count; ++j) {
            const AssocEntry *e = &token_assocs_ro(t)[j];
            if (!e->main || !(e->rel & REL_BIT(REL_IS_A)) || e->nrel) continue;
            if (e->main->id < n && has_in[e->main->id] < 255) has_in[e->main->id]++;
        }
    }
    for (uint32_t i = 0; i < n; ++i) {
        Token *t = ai->pool->tokens[i];
        if (!t || t->is_garbage || !t->name) continue;
        int out_has = 0;
        for (size_t j = 0; j < t->count; ++j) {
            const AssocEntry *e = &token_assocs_ro(t)[j];
            if (e->main && (e->rel & REL_BIT(REL_IS_A)) && !e->nrel) { out_has = 1; break; }
        }
        (void)out_has;
        is_class[i] = (unsigned char)(has_in[i] >= min_in);
    }
    printf("[属于拆分] 模式：入边数 ≥ %d 才算类（sisplit_min_inbound=%d）%s%s\n",
           min_in, min_in, only_tok ? "；只看：" : "", only_tok ? only_tok->name : "");
    for (uint32_t i = 0; i < n; ++i) {
        Token *a = ai->pool->tokens[i];
        if (!a || a->is_garbage || !a->name) continue;
        if (only_tok && a != only_tok) continue;
        for (size_t j = 0; j < a->count; ++j) {
            const AssocEntry *e = &token_assocs_ro(a)[j];
            if (!e->main || !(e->rel & REL_BIT(REL_IS_A)) || e->nrel) continue;
            Token *b = e->main;
            if (!b || !b->name) continue;
            st.total++;
            int a_cls = a->id < n ? is_class[a->id] : 0;
            int b_cls = b->id < n ? is_class[b->id] : 0;
            const char *kind;
            if (!b_cls) { kind = "unknown"; st.unknown++; }
            else if (a_cls) { kind = "subclass-of"; st.subclass++; }
            else { kind = "instance-of"; st.instance++; }
            if (st.total <= 12)
                printf("  %-6s --[属于]--> %-6s ⇒ %s%s\n", a->name, b->name, kind,
                       b_cls ? (a_cls ? "（两边都是类）" : "（个体→类）") : "（宾语没有入边/类证据）");
        }
    }
    printf("[属于拆分] 共 %zu 条：subclass-of %zu / instance-of %zu / unknown %zu（只读，不改图）\n",
           st.total, st.subclass, st.instance, st.unknown);
    free(has_in); free(is_class);
}

/* §7.109 P1：把「属于」的拆分**迁移成显式谓词事实**（子类/实例），旧边保留（双读）。
 * 默认 dry-run；--apply 才写。写的是 pred 层普通事实（随图存盘），不新增关系 id/不改格式。 */
static void sismigrate_run(AI *ai, int apply) {
    if (!ai || !ai->pool) return;
    size_t n = ai->pool->count;
    int min_in = (int)aip_policy_int("sisplit_min_inbound", 2);
    if (min_in < 1) min_in = 1;
    unsigned char *has_in = (unsigned char *)calloc(n ? n : 1, 1);
    if (!has_in) return;
    for (uint32_t i = 0; i < n; ++i) {
        Token *t = ai->pool->tokens[i];
        if (!t || t->is_garbage) continue;
        for (size_t j = 0; j < t->count; ++j) {
            const AssocEntry *e = &token_assocs_ro(t)[j];
            if (e->main && !e->nrel && (e->rel & REL_BIT(REL_IS_A)) && e->main->id < n &&
                has_in[e->main->id] < 255) has_in[e->main->id]++;
        }
    }
    size_t sub = 0, inst = 0, unknown = 0, wrote = 0, existed = 0;
    for (uint32_t i = 0; i < n; ++i) {
        Token *a = ai->pool->tokens[i];
        if (!a || a->is_garbage || !a->name) continue;
        for (size_t j = 0; j < a->count; ++j) {
            const AssocEntry *e = &token_assocs_ro(a)[j];
            if (!e->main || e->nrel || !(e->rel & REL_BIT(REL_IS_A))) continue;
            Token *b = e->main;
            if (!b || !b->name) continue;
            int b_cls = b->id < n && has_in[b->id] >= min_in;
            int a_cls = a->id < n && has_in[a->id] >= min_in;
            const char *kind = NULL;
            if (!b_cls) { unknown++; continue; }
            else if (a_cls) { kind = "子类"; sub++; }
            else { kind = "实例"; inst++; }
            if (!apply) continue;
            char *args[2] = { (char *)a->name, (char *)b->name };
            if (pred_find(ai, kind, args, 2)) { existed++; continue; }
            if (pred_make_fact(ai, kind, args, 2)) wrote++;
        }
    }
    free(has_in);
    printf("[属于迁移] %s：subclass-of %zu / instance-of %zu / unknown %zu%s\n",
           apply ? "已执行" : "计划（dry-run，不写图）", sub, inst, unknown,
           apply ? "" : " —— 加 --apply 才写");
    if (apply) printf("          新写谓词事实 %zu 条（已存在 %zu 条，幂等）；旧「属于」边保留（双读）\n", wrote, existed);
    printf("          分类阈值：sisplit_min_inbound=%d；回退：忽略谓词事实即可（旧边仍可读）\n", min_in);
}

static void der_ids_cmd(AI *ai) {
    der_dump_ids(ai, &ai->last_der, stdout);
    const Derivation *d = &ai->last_der;
    for (size_t i = 0; i < d->n; ++i) {
        const DerStep *st = &d->step[i];
        if (!st->subj && !st->obj) continue;
        ConceptId scid = st->subj_cid ? st->subj_cid : (st->subj ? concept_of_token(st->subj) : 0);
        ConceptId ocid = st->obj_cid ? st->obj_cid : (st->obj ? concept_of_token(st->obj) : 0);
        LexemeId slid = st->subj_lex ? st->subj_lex : (st->subj ? lexeme_of_token(st->subj) : 0);
        LexemeId olid = st->obj_lex ? st->obj_lex : (st->obj ? lexeme_of_token(st->obj) : 0);
        printf("  %zu. 概念#%u/%u 词形#%u/%u（%s → %s）\n", i + 1, scid, ocid, slid, olid,
               st->subj ? st->subj->name : "-", st->obj ? st->obj->name : "-");
    }
}

static void relbeh_show(AI *ai, const char *name) {
    char nbuf[64];
    if (name && *name) name = rel_name_norm(ai, name, nbuf, sizeof nbuf);
    if (!rel_schema_active()) {
        printf("[关系schema] 当前**回退 AI_RELS**（AIP_NOSCHEMA=1 或无 relations_beh.txt）\n");
        if (name && *name) {
            const RelDef *rd = rel_by_name(name);
            if (!rd) { printf("[关系schema] 图里没有「%s」\n", name); return; }
            printf("[关系schema] %s id=%u trans=%u inherit=%u sym=%u inv=%s excl=%u prereq=%u（AI_RELS）\n",
                   rd->name, rd->id, rd->trans, rd->inherit, rd->sym,
                   rd->inv ? rel_by_id(rd->inv)->name : "-", rd->excl, rd->prereq);
        }
        return;
    }
    if (name && *name) {
        const RelSchema *x = NULL;
        const char *alias_to = NULL;
        uint32_t alias_id = 0;
        for (size_t i = 0; i < rel_schema_count(); ++i) {
            const RelSchema *r = rel_schema_at(i);
            if (!r || r->illegal) continue;
            if (!r->alias[0] && !strcmp(r->name, name)) { x = r; break; }
            if (r->alias[0] && !strcmp(r->name, name)) { alias_to = r->alias; alias_id = r->alias_id; }
        }
        if (!x && alias_to) {
            x = rel_schema_by_id(alias_id);   /* §8.5 别名目标只用装载时解析出的 id */
            if (x) printf("[关系schema] %s 是别名 → %s id=%u；", name, x->name, x->id);
        }
        if (!x) { printf("[关系schema] 无 schema：「%s」= 纯标签，不参与推理\n", name); return; }
        printf("[关系schema] %s id=%u line=%d flags=", x->name, x->id, x->line);
        int any = 0;
        for (uint32_t b = 1; b <= RELB_EQUIV; b <<= 1)
            if (x->flags & b) { printf("%s%s", any ? "," : "", rel_schema_flag_name(b)); any = 1; }
        if (!any) printf("-");
        printf(" inv=%s card=%s dim=%s roles=", x->inv ? (rel_schema_by_id(x->inv) ? rel_schema_by_id(x->inv)->name : "?") : (x->inv_name[0] ? x->inv_name : "-"),
               x->card == REL_CARD_SINGLE ? "single" : x->card == REL_CARD_MULTI ? "multi" : "any",
               rel_schema_dim_name(x->dim));
        for (uint8_t k = 0; k < x->n_roles; ++k) printf("%s%s", k ? "," : "", x->roles[k]);
        if (x->cons[0][0] || x->post[0][0]) {
            printf(" cons=");
            for (int k = 0; k < REL_SCHEMA_ROLES && x->cons[k][0]; ++k) printf("%s%s", k ? "," : "", x->cons[k]);
            printf(" post=");
            for (int k = 0; k < REL_SCHEMA_ROLES && x->post[k][0]; ++k) printf("%s%s", k ? "," : "", x->post[k]);
        }
        printf(" attrs=%s evidence=%s\n", x->attrs[0] ? x->attrs : "-",
               x->evidence == REL_EV_AXIOM ? "axiom" : x->evidence == REL_EV_OBSERVED ? "observed" : "inferred");
        return;
    }
    printf("[关系schema] 行 %zu（含非法），非法 %d，缓存 hit=%zu miss=%zu\n",
           rel_schema_count(), rel_schema_illegal_count(), rel_schema_hits(), rel_schema_misses());
    for (size_t i = 0; i < rel_schema_count(); ++i) {
        const RelSchema *x = rel_schema_at(i);
        if (!x) continue;
        if (x->illegal) { printf("  [非法] %s line=%d\n", x->name, x->line); continue; }
        if (x->alias[0]) { printf("  [别名] %s -> %s (line %d)\n", x->name, x->alias, x->line); continue; }
        printf("  %-6s id=%-2u line=%-3d flags=", x->name, x->id, x->line);
        int any = 0;
        for (uint32_t b = 1; b <= RELB_EQUIV; b <<= 1)
            if (x->flags & b) { printf("%s%s", any ? "," : "", rel_schema_flag_name(b)); any = 1; }
        printf("%s inv=%s card=%s\n", any ? "" : "-",
               x->inv ? (rel_schema_by_id(x->inv) ? rel_schema_by_id(x->inv)->name : "?") : "-",
               x->card == REL_CARD_SINGLE ? "single" : x->card == REL_CARD_MULTI ? "multi" : "any");
    }
}


/* §7.087 `::search` 的参数解析：`名字 参数…` 或 `名字(参数,…)`（与 ::prove 同口径）。 */
static int parse_atom_cmd(const char *r, char *nm, size_t ncap,
                          char abuf[][64], char **args, size_t *na) {
    if (!r || !nm || !abuf || !args || !na) return 0;
    *na = 0;
    while (*r == ' ' || *r == '\t') r++;
    if (!*r) return 0;
    if (strchr(r, '(') && !strchr(r, ' ')) {
        char buf[256];
        snprintf(buf, sizeof buf, "%s", r);
        char *lp = strchr(buf, '('), *rp = strrchr(buf, ')');
        if (!lp || !rp || rp <= lp) return 0;
        *lp = 0; *rp = 0;
        snprintf(nm, ncap, "%.63s", buf);
        char *q = lp + 1;
        while (*q && *na < PRED_MAX_ARGS) {
            while (*q == ' ' || *q == '\t' || *q == ',') q++;
            if (!*q) break;
            char *st = q;
            while (*q && *q != ',' && *q != ' ') q++;
            char sv = *q; *q = 0;
            snprintf(abuf[*na], 64, "%s", st);
            args[*na] = abuf[*na];
            (*na)++;
            if (!sv) break;
            q++;
        }
        return *na > 0;
    }
    if (sscanf(r, "%63s", nm) != 1) return 0;
    const char *p = r + strlen(nm);
    while (*p && *na < PRED_MAX_ARGS) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        size_t L = 0;
        while (p[L] && p[L] != ' ' && p[L] != '\t' && L + 1 < 64) L++;
        memcpy(abuf[*na], p, L); abuf[*na][L] = 0;
        args[*na] = abuf[*na];
        (*na)++;
        p += L;
    }
    return *na > 0;
}

const char *g_aip_model_path = "model.bin";

static void der_concept_id_hook(const Token *t, uint32_t *cid, uint32_t *lex) {
    if (cid) *cid = t ? concept_of_token((Token *)t) : 0;
    if (lex) *lex = t ? lexeme_of_token((Token *)t) : 0;
}

/* 处理 ::ingest 的一条**逻辑记录**（主体<TAB>关系<TAB>客体，可含换行）。 */
static void aip_ingest_record(AI *br, char *line,
                              size_t *n_ok, size_t *n_dup, size_t *n_bad) {
    if (!line || !line[0] || line[0] == '#') return;
    char *t1 = strchr(line, '\t');
    if (!t1) { (*n_bad)++; return; }
    *t1++ = 0;
    char *t2 = strchr(t1, '\t');
    if (!t2) { (*n_bad)++; return; }
    *t2++ = 0;
    if (!line[0] || !t1[0] || !t2[0]) { (*n_bad)++; return; }
    RelId rid = rel_id_of(br, t1, 1);
    if (rid == 0) { (*n_bad)++; return; }
    Token *ta = pool_token_intern(br->pool, line);
    Token *tb = pool_token_intern(br->pool, t2);
    if (!ta || !tb) { (*n_bad)++; return; }
    int w = ai_write_rel(br, ta, tb, rid, 0, AI_WSRC_RELATION);
    if (w != 0) { (*n_dup)++; return; }
    (*n_ok)++;
}

/* 装好一份读盘的脑：把只存在于 main 侧的钩子/派生视图补齐。
 * 启动加载、::load、::brain new、::fork 共用 —— 少补一个钩子，换了脑之后就会
 * 「模型在但工具/好奇心/单位表/说法层全丢」。schema 图装载仍由启动路径单独做
 * （::load 以前就没做，保持原行为）。 */
static void brain_install_loaded(AI *m) {
    if (!m) return;
    /* §8.9 旧档词节点→concept/lexeme 迁移视图；§7.154 大图按需（见 concept.h） */
    concept_scan_all_if_needed(m->pool);
    utter_restore(m->pool);                 /* §9.3 话语标记重建 */
    m->rel_verify_hook = aip_rel_verify;    /* §6.248 */
    m->tool_hook = toolcall_hook;           /* §6.993 */
    m->curious_hook = aip_curious_hook;     /* §6.995 */
    aip_shell_mirror_lead(m);               /* §6.515 外壳边重建（默认关时是空操作） */
    unit_apply_graph(m);                    /* §6.800 单位系数从图里补 */
    aip_graph_patterns_merge(m);            /* §6.805 说法层从图里补 */
    rel_schema_seed_excl(m);                /* §7.073 换脑之后按 schema 回填独占声明 */
}

int main(int argc, char **argv) {
    /* §6.169 一进来报版本（唯一出处：ai.h 的 `AIP_VERSION`；不是存档格式版本）。 */
    printf("[TlndebrSeek v%s · 白箱 AI 内核（C11）]\n", AIP_VERSION);
    adapter_set_english(english_confirm);   /* §7.114 英语适配器默认实现 */
    rel_set_name_normalizer(adapter_rel_name_normalize);  /* §8.4 关系名边界归一 */
    der_set_id_hook(der_concept_id_hook);                 /* §8.8 证据步固化概念/词形 id */
    adapter_set_wordmath(english_wordmath); /* §7.115 英语应用题适配器默认实现 */
    rel_set_sim_path_hook(path_sim_hook_pct);    /* §7.092 R5：路径相似替换 emb 余弦（sim_mode 控制） */
    rel_schema_load_dims("dims.txt");            /* §7.088 量纲注册（先于 schema 校验） */
    rel_schema_load_file("relations_beh.txt");   /* §7.073 P0：关系行为 schema（NOSCHEMA 时回退） */
    const char *corpus = NULL;
    const char *model_path = DEFAULT_MODEL;
    const char *save_after_train = NULL;
    int    model_explicit = 0;
    int    batch = 0;
    size_t interval = 200;
    int    serve_port = 0;
    int    serve_exec = 0;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--model") == 0 && i + 1 < argc) { model_path = argv[++i]; model_explicit = 1; continue; }
        if (strcmp(argv[i], "--save") == 0 && i + 1 < argc) { save_after_train = argv[++i]; continue; }
        if (strcmp(argv[i], "--batch") == 0) { batch = 1; continue; }
        if (strcmp(argv[i], "--interval") == 0 && i + 1 < argc) {
            long v = strtol(argv[++i], NULL, 10);
            if (v > 0) interval = (size_t)v;
            continue;
        }
        if (strncmp(argv[i], "--sdr", 5) == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "[sdr] %s 需要值\n", argv[i]); return 1; }
            const char *flag = argv[i];
            const char *val = argv[++i];
            int rc = sdr_config_parse_flag(sdr_config(), flag, val);
            if (rc == 0) { fprintf(stderr, "[sdr] 未知启动参数：%s\n", flag); return 1; }
            if (rc < 0) { fprintf(stderr, "[sdr] 启动参数值非法：%s %s\n", flag, val); return 1; }
            continue;
        }
        if (strcmp(argv[i], "--serve") == 0 && i + 1 < argc) {
            serve_port = atoi(argv[++i]);
            continue;
        }
        if (strcmp(argv[i], "--exec") == 0) {
            serve_exec = 1;
            continue;
        }
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) { cmd_help(); return 0; }
        if (!corpus) corpus = argv[i];
    }

    adapter_load_rel_schema("relations.schema");   /* v0.10：关系名先于建模加载 */
    adapter_install_gadapt();                      /* v0.10：gadapt 成为核的语言入口 */
    Agent *a = agent_new(stdin_perceive, stdout_act, NULL);
    if (!a) { fprintf(stderr, "agent_new 失败\n"); return 1; }
    ir_set_bridge(gbridge_ir_answer);   /* v0.10：IR 边界的统一图并行路径 */
    rel_schema_seed_excl(a->brain);
    a->brain->tool_hook = toolcall_hook;   /* §6.993 模型可调用工具（::sym） */
    a->brain->curious_hook = aip_curious_hook;   /* §6.995 答不出入好奇心队列 */
    laws_load("laws.txt");   /* §6.760 逻辑律（可选文件） */
    paper_map_load("paraphrase.map");   /* §6.760 外部说法表（可选文件；归纳出来的映射放这里） */
    paper_cf_load("circumfix.map");     /* §6.762 外部框式表（以…为X 这类，可归纳） */
    /* §6.571 初始脑就是 #0（`::brain new` 之后可以并存多个） */
    g_brains[0] = a; g_nbrains = 1; g_curbrain = 0;

    /* 1) 给了语料 → 先训练。
     * **显式 `--model` + 语料 = 从该模型继续训练**（原来 corpus 分支总是从
     * ai_new() 新脑开始，显式 `--model` 被静默忽略 ⇒ 知识灌图模型没法接着训练语言）。
     * 默认（没传 --model）+ 语料 行为完全不变：仍从空白脑训练。 */
    size_t trained = 0;
    if (corpus) {
        if (model_explicit) {
            if (!file_exists(model_path)) {
                fprintf(stderr, "[继续训练] 模型不存在：%s\n", model_path);
                return 1;
            }
            AI *m = ai_load_file(model_path);
            if (!m) {
                fprintf(stderr, "[继续训练] 模型加载失败（格式不认识或内容损坏）：%s\n", model_path);
                return 1;
            }
            brain_parts_release(a);
            ai_free(a->brain);
            a->brain = m;
            brain_install_loaded(m);
            printf("[继续训练] 已加载模型 %s，从它继续训练 %s\n", model_path, corpus);
        }
        if (batch) train_corpus_batch(a->brain, corpus, interval);
        else       trained = train_on_corpus(a->brain, corpus);
    }

    /* 2) 没给语料 → 尝试加载模型 */
    int loaded = 0;
    g_aip_model_path = model_path;
    if (!corpus && file_exists(model_path)) {
        AI *m = ai_load_file(model_path);
        if (m) {
            ai_free(a->brain);
            a->brain = m;
            brain_install_loaded(m);
            loaded = 1;
            printf("[已加载模型 %s]\n", model_path);
            if (!getenv("AIP_NOSCHEMA") || strcmp(getenv("AIP_NOSCHEMA"), "1")) {
                if (schema_graph_present(m)) {
                    size_t sn = schema_load_graph(m);
                    printf("[关系schema] 图优先：从图装载 %zu 行（文件 relations_beh.txt 被覆盖）\n", sn);
                }
            }
        } else {
            if (!file_exists(model_path))
                fprintf(stderr, "[加载失败 %s：文件不存在 —— 退到最小种子]\n", model_path);
            else
                fprintf(stderr, "[加载失败 %s：格式不认识或内容损坏 —— 退到最小种子]\n", model_path);
        }
    }
    /* §6.942 首闸自检（消融用）：固定描述里“首闸/首闸数组”是否命中图数据 */
    if (getenv("AIP_SELFTEST_SHAPE") && a && a->brain) {
        int f = code_shape_word_graph(a->brain, "从大到小排序后输出第二个数", "首闸");
        int r = code_shape_word_graph(a->brain, "从大到小排序后输出第二个数", "首闸数组");
        printf("shape_first=%d shape_arr=%d\n", f, r);
        return 0;
    }
    /* §6.941 停用词自检入口（消融用）：固定几个词，数几个被判停用 */
    if (getenv("AIP_SELFTEST_STOP") && a && a->brain) {
        const char *words[] = {"输出", "读入", "第", "最大值"};
        int n = 0;
        for (int i = 0; i < 4; ++i) if (code_is_stop2(a->brain, words[i])) n++;
        printf("stop2=%d\n", n);
        return 0;
    }
    /* §6.940 形态词闸门的自检入口：只为“行为级消融”提供可复现读数。
     * AIP_SELFTEST_FORM=1 ⇒ 用当前模型对一个合成描述跑 code_gate_artifacts，打印条数后退出。 */
    if (getenv("AIP_SELFTEST_FORM") && a && a->brain) {
        Token *u = pool_find(a->brain->pool, "运算:数组和");
        if (!u) u = pool_find(a->brain->pool, "任务:数组和");
        char miss[256] = {0};
        int n = u ? code_gate_artifacts(a->brain, u, "输出最大值的下标", miss, sizeof miss) : -1;
        printf("formgate=%d missing=%s unit=%s\n", n, miss, u && u->name ? u->name : "（无）");
        return 0;
    }
    if (!corpus && !loaded) {
        ai_learn_text(a->brain, "我 是 我");
        ai_learn_text(a->brain, "我 在 这里");
        ai_learn_text(a->brain, "你 好");
    }

    /* 3) 训练后按需立刻存盘 */
    if (save_after_train) {
        size_t sz = ai_save_file(a->brain, save_after_train);
        if (sz) printf("[训练完成，已保存 %zu 字节 → %s]\n", sz, save_after_train);
        else    printf("[保存失败 → %s]\n", save_after_train);
    }

    ai_stats(a->brain);
    if (trained) printf("[本次训练 %zu 行；'::save' 保存模型]\n", trained);
    if (serve_port > 0) {
        AipServer srv;
        memset(&srv, 0, sizeof srv);
        srv.agent = a;
        srv.ai = a->brain;
        srv.port = serve_port;
        aip_exec_init(&srv.exec, "_t/srv_exec", 10, 512, serve_exec);
        snprintf(srv.model_name, sizeof srv.model_name, "tlndbcompleter-%s", AIP_VERSION);
        int rc = aipsrv_run(&srv);
        return rc == 0 ? 0 : 1;
    }
    printf("(Ctrl-D 退出，'::help' 看命令，'::save 文件' 保存模型)\n\n");

    int want_quit = 0;
    while (1) {
        if (want_quit) break;
        const char *input = stdin_perceive(NULL);
        if (!input) break;
        if (input[0] && input[0] != ':') {
            utter_record(a->brain, 0, input);
            introspect_record(IN_THOUGHT, input, "处理输入", "main");
        }

        /* §7.100 IR 前置（默认关）：能解析的句子先回写成规范文本，再走原管线。
         * UNKNOWN/命令/中文以外的算式原样透传；`ir_front=0` 时完全不变。 */
        char irfront_buf[512];
        int irr = ir_front_observe(a->brain, input, irfront_buf, sizeof irfront_buf);
        if (irr == 2 && gbridge_mode() == 2) {
            IrAtom vat;
            if (ir_from_text(a->brain, input, &vat) && vat.kind == IR_QUERY &&
                vat.rid && vat.rid < REL_DYN_BASE) {
                char *vb = gbridge_ir_at(a->brain, vat.a, (unsigned)vat.rid, vat.neg, vat.b);
                if (vb) gbridge_record(vb, irfront_buf);   /* 只比对两条路径都敢答的 */
                free(vb);
            }
        }
        if (irr == 2) {                       /* §7.120 核直接吃 IR 的答复 */
            if (micro_of(a->brain) && micro_of(a->brain)->patches.n > 0) {
                char ir_orig[512];
                snprintf(ir_orig, sizeof ir_orig, "%s", irfront_buf);
                patch_stage_all(a->brain, irfront_buf);
                micro_patch_act(a->brain, irfront_buf);
                int pemit = patch_emit_all(a->brain, irfront_buf, sizeof irfront_buf);
                if (pemit == 1 && !irfront_buf[0]) snprintf(irfront_buf, sizeof irfront_buf, "%s", ir_orig);
                if (pemit < 0) {             /* 补丁明确“这一轮不发” */
                    if (getenv("AIP_SRC_ECHO")) fprintf(stderr, "[src] %s\n", ai_src_name(g_last_src));
                    continue;
                }
            }
            printf("AI > %s\n", irfront_buf);
            introspect_record(IN_SAY, input, irfront_buf, "ir");
            utter_record(a->brain, 1, irfront_buf);
            if (getenv("AIP_SRC_ECHO")) fprintf(stderr, "[src] %s\n", ai_src_name(g_last_src));
            /* 与文本出口同：记住上一句问题/答复（“再说一遍”“刚才说了什么”“那狗呢”要用） */
            snprintf(a->brain->last_ask, sizeof a->brain->last_ask, "%s", input);
            agent_history_record(a->brain, input);
            if (irfront_buf[0] && strcmp(irfront_buf, "……") != 0) {
                size_t lr = strlen(irfront_buf);
                if (lr >= sizeof a->brain->last_reply) lr = sizeof a->brain->last_reply - 1;
                memcpy(a->brain->last_reply, irfront_buf, lr);
                a->brain->last_reply[lr] = 0;
            }
            ir_last_output_from_answer(a->brain, irfront_buf);   /* 下一轮因果协变用 */
            continue;
        }
        if (irr) input = irfront_buf;

        /* 元命令：::xxx 与 :xxx 都认 */
        const char *cmd = NULL;
        if (input[0] == ':') cmd = (input[1] == ':') ? input + 2 : input + 1;

        if (cmd) {
            while (*cmd == ' ') cmd++;
            if (*cmd == 0) { cmd_help(); continue; }     /* 裸 :: 直接给帮助 */
            /* 拆成「命令名 + 参数」，查**元命令表**拿 id。
             * 名字整词匹配（::rel 与 ::relinfer 不会互相吃掉）。 */
            char cname[64];
            const char *carg = NULL;
            {
                const char *sp = strchr(cmd, ' ');
                size_t nl = sp ? (size_t)(sp - cmd) : strlen(cmd);
                if (nl >= sizeof cname) nl = sizeof cname - 1;
                memcpy(cname, cmd, nl); cname[nl] = 0;
                carg = sp ? sp + 1 : NULL;
                while (carg && *carg == ' ') carg++;
            }
            const CmdDef *cd = cmd_find(cname);
            if (!cd) {
                printf("[未知命令 %s —— '::help' 看帮助]\n", cname);
                continue;
            }
            if (cd->arg == CARG_NONE && carg && *carg) {
                printf("[%s 不收参数 —— 用法：::%s]\n", cname, cname);
                continue;
            }
            if (cd->arg == CARG_REQ && (!carg || !*carg)) {
                printf("[%s 要参数 —— 用法见 ::help]\n", cname);
                continue;
            }
            switch (cd->id) {
            case CMD_HELP: { cmd_help(); continue; }
            case CMD_UNIT: {
                /* §6.800 单位表进图：`::unit sync` 写、`::unit list` 看 */
                const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;
                while (arg && *arg == ' ') arg++;
                if (!arg || !*arg || !strncmp(arg, "list", 4)) {
                    units_builtin();
                    printf("[单位表] 共 %d 条（%s）\n", g_units_n,
                           (getenv("AIP_UNITS") && !strcmp(getenv("AIP_UNITS"), "graph"))
                               ? "只从图里读（AIP_UNITS=graph）" : "内置 + 图上的覆盖");
                    for (int i = 0; i < g_units_n; ++i) {
                        printf("  %s\t%s\t1%s = %lld/%lld 基准", g_units[i].dim, g_units[i].unit,
                               g_units[i].unit, (long long)g_units[i].scale.n, (long long)g_units[i].scale.d);
                        if (g_units[i].offset.n) printf("\t偏移 %lld/%lld", (long long)g_units[i].offset.n,
                                                        (long long)g_units[i].offset.d);
                        printf("\n");
                    }
                    continue;
                }
                if (!strncmp(arg, "sync", 4)) {
                    int n = unit_sync(a->brain);
                    unit_apply_graph(a->brain);
                    printf("[单位表] 写进图 %d 条（随 ::save 存盘；改一个系数不用改代码）\n", n);
                    continue;
                }
                printf("[用法] ::unit sync | list\n");
                continue;
            }
            case CMD_CALC: {
                /* §6.798 算术命令：和对话里走的是**同一个**求值器（calc_answer），所以两边不会不一致 */
                const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;
                while (arg && *arg == ' ') arg++;
                if (!arg || !*arg) { printf("[用法] ::calc <算式>（例：3+4 / (1+2)*3 / 2 的 10 次方 / 从 1 加到 100）\n"); continue; }
                char res[512];
                if (calc_answer(arg, res, sizeof res)) printf("[算] %s\n", res);
                else printf("[算] 认不出算式：「%s」（支持 + - * / ^ 括号 小数 中文数字，以及「从 A 加到 B」）\n", arg);
                continue;
            }
            case CMD_PATTERN: {
                /* §6.797 说法层两张表（引导语 / 没听懂）写进图、从图里读 */
                AI *br = a->brain;
                const char *v = carg ? carg : "";
                while (*v == ' ') v++;
                RelId rid = rel_id_of(br, "有", 1);
                if (!rid) { printf("[说法层] 登记不了「有」\n"); continue; }
                Token *libs[2] = { pool_token_intern(br->pool, "引导语库"), pool_token_intern(br->pool, "没听懂库") };

                if (!*v || !strncmp(v, "list", 4)) {
                    /* §6.814 逐桶报"内存 / 图上"：19 张表一次看全，别只报前四张 */
                    const char *names[19] = {
                        "引导语库", "没听懂库", "量词库", "拒答库", "同义词库", "词缀库", "句尾库",
                        "填充词库", "词类库", "答复库", "改写库", "答复规则库", "疑问词库", "疑问成分库",
                        "裸回话库", "关系别名库", "占位词库", "代词库", "判词组库"
                    };
                    size_t memn2[19] = {
                        g_lead_n, g_confuse_n, g_measure_n, g_refuse_n, g_syn_n, g_aff_n, g_tail_n,
                        g_fill_n, g_class_n, g_say_n, g_shape_n, g_reply_n, g_qword_n, g_qpart_n,
                        g_bare_n[0] + g_bare_n[1] + g_bare_n[2], g_alias_n, g_slot_n,
                        g_pron_n[0] + g_pron_n[1] + g_pron_n[2] + g_pron_n[3],
                        g_verd_n[0] + g_verd_n[1] + g_verd_n[2] + g_verd_n[3] + g_verd_n[4] + g_verd_n[5]
                    };
                    for (int t = 0; t < 19; ++t) {
                        Token *lib = pool_find(br->pool, names[t]);
                        size_t g = 0;
                        if (lib)
                            for (size_t k = 0; k < lib->count; ++k) {
                                const AssocEntry *e = &token_assocs_ro(lib)[k];
                                if (rel_edge_is(e, rid, NULL)) g++;
                            }
                        printf("  %s：内存（文件+图）%zu 条 / 图上 %zu 条\n", names[t], memn2[t], g);
                    }
                    continue;
                }
                if (!strncmp(v, "sync", 4)) {
                    int n = 0;
                    for (int t = 0; t < 2; ++t) {
                        if (!libs[t]) continue;
                        size_t cnt = t ? g_confuse_n : g_lead_n;
                        for (size_t i = 0; i < cnt; ++i) {
                            char w[80];
                            if (t == 0 && i < AIP_PAT_MAX && g_lead_q[i])
                                snprintf(w, sizeof w, "%.*s?", (int)sizeof w - 2, g_lead[i].w);   /* `?` = 问句框架 */
                            else
                                snprintf(w, sizeof w, "%.*s", (int)sizeof w - 1, t ? g_confuse[i].w : g_lead[i].w);
                            Token *o = pool_token_intern(br->pool, w);
                            if (o && ai_write_rel(br, libs[t], o, rid, 0, AI_WSRC_RELATION) == 0) n++;
                        }
                    }
                    /* §6.806 同义词：`同义词库 --[有]--> 猫咪` + `猫咪 --[同义]--> 猫` */
                    {
                        Token *ls = pool_token_intern(br->pool, "同义词库");
                        RelId rid_syn = rel_id_of(br, "同义", 1);
                        for (size_t i = 0; ls && rid_syn && i < g_syn_n; ++i) {
                            Token *f = pool_token_intern(br->pool, g_syn_from[i]);
                            Token *t = pool_token_intern(br->pool, g_syn_to[i]);
                            if (!f || !t) continue;
                            if (ai_write_rel(br, ls, f, rid, 0, AI_WSRC_RELATION) == 0) n++;
                            if (ai_write_rel(br, f, t, rid_syn, 0, AI_WSRC_RELATION) == 0) n++;
                        }
                    }
                    /* §6.813 关系别名 / 占位词 / 代词 / 判词组 */
                    {
                        Token *la = pool_token_intern(br->pool, "关系别名库");
                        RelId rid_std = rel_id_of(br, "规范关系", 1);
                        for (size_t i = 0; la && rid_std && i < g_alias_n; ++i) {
                            Token *w = pool_token_intern(br->pool, g_alias_w[i]);
                            Token *t = pool_token_intern(br->pool, g_alias_rel[i]);
                            if (!w || !t) continue;
                            if (ai_write_rel(br, la, w, rid, 0, AI_WSRC_RELATION) == 0) n++;
                            if (ai_write_rel(br, w, t, rid_std, 0, AI_WSRC_RELATION) == 0) n++;
                        }
                        Token *ls = pool_token_intern(br->pool, "占位词库");
                        for (size_t i = 0; ls && i < g_slot_n; ++i) {
                            Token *o = pool_token_intern(br->pool, g_slot[i].w);
                            if (o && ai_write_rel(br, ls, o, rid, 0, AI_WSRC_RELATION) == 0) n++;
                        }
                        Token *lp = pool_token_intern(br->pool, "代词库");
                        RelId rid_word = rel_id_of(br, "词", 1);
                        const char *pgs[4] = { "指代", "省略指代", "人称", "须分隔" };
                        for (int gi = 0; lp && rid_word && gi < 4; ++gi) {
                            Token *g = pool_token_intern(br->pool, pgs[gi]);
                            if (!g) continue;
                            ai_write_rel(br, lp, g, rid, 0, AI_WSRC_RELATION);
                            for (size_t i = 0; i < g_pron_n[gi]; ++i) {
                                Token *o = pool_token_intern(br->pool, g_pron[gi][i]);
                                if (o && ai_write_rel(br, g, o, rid_word, 0, AI_WSRC_RELATION) == 0) n++;
                            }
                        }
                        Token *lv = pool_token_intern(br->pool, "判词组库");
                        const char *vgs[6] = { "回答肯定", "回答否认", "判词肯定", "判词否认", "不懂肯定", "不懂否认" };
                        for (int gi = 0; lv && rid_word && gi < AIP_VERD_GROUPS; ++gi) {
                            Token *g = pool_token_intern(br->pool, vgs[gi]);
                            if (!g) continue;
                            ai_write_rel(br, lv, g, rid, 0, AI_WSRC_RELATION);
                            for (size_t i = 0; i < g_verd_n[gi]; ++i) {
                                Token *o = pool_token_intern(br->pool, g_verd[gi][i]);
                                if (o && ai_write_rel(br, g, o, rid_word, 0, AI_WSRC_RELATION) == 0) n++;
                            }
                        }
                    }
                    /* §6.812 疑问词 / 疑问成分 / 裸回话 */
                    {
                        Token *lq = pool_token_intern(br->pool, "疑问词库");
                        for (size_t i = 0; lq && i < g_qword_n; ++i) {
                            Token *o = pool_token_intern(br->pool, g_qword[i]);
                            if (o && ai_write_rel(br, lq, o, rid, 0, AI_WSRC_RELATION) == 0) n++;
                        }
                        Token *lp = pool_token_intern(br->pool, "疑问成分库");
                        for (size_t i = 0; lp && i < g_qpart_n; ++i) {
                            Token *o = pool_token_intern(br->pool, g_qpart[i]);
                            if (o && ai_write_rel(br, lp, o, rid, 0, AI_WSRC_RELATION) == 0) n++;
                        }
                        Token *lb = pool_token_intern(br->pool, "裸回话库");
                        RelId rid_word = rel_id_of(br, "词", 1);
                        const char *groups[3] = { "肯定", "否定", "不懂" };
                        for (int gi = 0; lb && rid_word && gi < 3; ++gi) {
                            Token *g = pool_token_intern(br->pool, groups[gi]);
                            if (!g) continue;
                            ai_write_rel(br, lb, g, rid, 0, AI_WSRC_RELATION);
                            for (size_t i = 0; i < g_bare_n[gi]; ++i) {
                                Token *o = pool_token_intern(br->pool, g_bare[gi][i]);
                                if (o && ai_write_rel(br, g, o, rid_word, 0, AI_WSRC_RELATION) == 0) n++;
                            }
                        }
                    }
                    /* §6.811 答复规则：`答复规则库 --[有]--> 回复规则:N` + 关键词/回复 两条边 */
                    {
                        Token *lr = pool_token_intern(br->pool, "答复规则库");
                        RelId rid_kw = rel_id_of(br, "关键词", 1);
                        RelId rid_tx = rel_id_of(br, "回复", 1);
                        for (size_t i = 0; lr && rid_kw && rid_tx && i < g_reply_n; ++i) {
                            char id[32];
                            snprintf(id, sizeof id, "回复规则:%zu", i);
                            Token *it = pool_token_intern(br->pool, id);
                            Token *kt = pool_token_intern(br->pool, g_reply_kw[i]);
                            Token *tt = pool_token_intern(br->pool, g_reply_txt[i]);
                            if (!it || !kt || !tt) continue;
                            if (ai_write_rel(br, lr, it, rid, 0, AI_WSRC_RELATION) == 0) n++;
                            if (ai_write_rel(br, it, kt, rid_kw, 0, AI_WSRC_RELATION) == 0) n++;
                            if (ai_write_rel(br, it, tt, rid_tx, 0, AI_WSRC_RELATION) == 0) n++;
                        }
                    }
                    /* §6.810 改写规则：`改写库 --[有]--> <left>=<right>` */
                    {
                        Token *lsh = pool_token_intern(br->pool, "改写库");
                        for (size_t i = 0; lsh && i < g_shape_n; ++i) {
                            char line[256];
                            snprintf(line, sizeof line, "%s=%s", g_shape_l[i], g_shape_r[i]);
                            Token *o = pool_token_intern(br->pool, line);
                            if (o && ai_write_rel(br, lsh, o, rid, 0, AI_WSRC_RELATION) == 0) n++;
                        }
                    }
                    /* §6.809 答复模板：`答复库 --[有]--> 判词.对` + `判词.对 --[答复]--> 对` */
                    {
                        Token *ls = pool_token_intern(br->pool, "答复库");
                        RelId rid_txt = rel_id_of(br, "答复", 1);
                        for (size_t i = 0; ls && rid_txt && i < g_say_n; ++i) {
                            Token *kt = pool_token_intern(br->pool, g_say_key[i]);
                            Token *tt = pool_token_intern(br->pool, g_say_txt[i]);
                            if (!kt || !tt) continue;
                            if (ai_write_rel(br, ls, kt, rid, 0, AI_WSRC_RELATION) == 0) n++;
                            if (ai_write_rel(br, kt, tt, rid_txt, 0, AI_WSRC_RELATION) == 0) n++;
                        }
                    }
                    /* §6.808 填充词与词类（每个词一条事实，带权重的原样存） */
                    {
                        Token *lf = pool_token_intern(br->pool, "填充词库");
                        for (size_t i = 0; lf && i < g_fill_n; ++i) {
                            Token *o = pool_token_intern(br->pool, g_fill[i].w);
                            if (o && ai_write_rel(br, lf, o, rid, 0, AI_WSRC_RELATION) == 0) n++;
                        }
                        Token *lc = pool_token_intern(br->pool, "词类库");
                        RelId rid_word = rel_id_of(br, "词", 1);
                        for (size_t i = 0; lc && rid_word && i < g_class_n; ++i) {
                            Token *c = pool_token_intern(br->pool, g_class_name[i]);
                            if (!c) continue;
                            ai_write_rel(br, lc, c, rid, 0, AI_WSRC_RELATION);
                            char buf[AIP_CLASS_WORDS_LEN];
                            snprintf(buf, sizeof buf, "%s", g_class_words[i]);
                            char *save = NULL;
                            for (char *w = strtok_r(buf, ",", &save); w; w = strtok_r(NULL, ",", &save)) {
                                Token *wt = pool_token_intern(br->pool, w);
                                if (wt && ai_write_rel(br, c, wt, rid_word, 0, AI_WSRC_RELATION) == 0) n++;
                            }
                        }
                    }
                    /* §6.807 词缀（pre/post）与句尾语气词 */
                    {
                        Token *la = pool_token_intern(br->pool, "词缀库");
                        RelId rid_pos = rel_id_of(br, "词缀位置", 1);
                        for (size_t i = 0; la && rid_pos && i < g_aff_n; ++i) {
                            Token *w = pool_token_intern(br->pool, g_aff[i]);
                            Token *pv = pool_token_intern(br->pool, g_aff_kind[i] == 'p' ? "pre" : "post");
                            if (!w || !pv) continue;
                            if (ai_write_rel(br, la, w, rid, 0, AI_WSRC_RELATION) == 0) n++;
                            if (ai_write_rel(br, w, pv, rid_pos, 0, AI_WSRC_RELATION) == 0) n++;
                        }
                        Token *lt = pool_token_intern(br->pool, "句尾库");
                        for (size_t i = 0; lt && i < g_tail_n; ++i) {
                            Token *o = pool_token_intern(br->pool, g_tail[i]);
                            if (o && ai_write_rel(br, lt, o, rid, 0, AI_WSRC_RELATION) == 0) n++;
                        }
                    }
                    /* §6.805 量词（多高/多重…）和拒答说法（不知道时怎么说）也进图 */
                    {
                        Token *lm = pool_token_intern(br->pool, "量词库");
                        Token *lr = pool_token_intern(br->pool, "拒答库");
                        for (size_t i = 0; lm && i < g_measure_n; ++i) {
                            Token *o = pool_token_intern(br->pool, g_measure[i]);
                            if (o && ai_write_rel(br, lm, o, rid, 0, AI_WSRC_RELATION) == 0) n++;
                        }
                        for (size_t i = 0; lr && i < g_refuse_n; ++i) {
                            Token *o = pool_token_intern(br->pool, g_refuse[i]);
                            if (o && ai_write_rel(br, lr, o, rid, 0, AI_WSRC_RELATION) == 0) n++;
                        }
                    }
                    aip_graph_patterns_merge(br);     /* 立刻把新写的并回内存表 */
                    printf("[说法层] 十八张表进图：%d 条（引导语 %zu + 没听懂 %zu + 量词 %zu + 拒答 %zu + 同义词 %zu + 词缀 %zu + 句尾 %zu + 填充 %zu + 词类 %zu + 答复模板 %zu + 改写 %zu + 答复规则 %zu + 疑问词 %zu + 疑问成分 %zu + 裸回话 %zu + 别名 %zu + 占位 %zu + 代词/判词 %zu；随 ::save 存盘）\n",
                           n, g_lead_n, g_confuse_n, g_measure_n, g_refuse_n, g_syn_n, g_aff_n, g_tail_n,
                           g_fill_n, g_class_n, g_say_n, g_shape_n, g_reply_n,
                           g_qword_n, g_qpart_n, g_bare_n[0] + g_bare_n[1] + g_bare_n[2],
                           g_alias_n, g_slot_n,
                           g_pron_n[0] + g_pron_n[1] + g_pron_n[2] + g_pron_n[3] +
                           g_verd_n[0] + g_verd_n[1] + g_verd_n[2] + g_verd_n[3] +
                           g_verd_n[4] + g_verd_n[5]);
                    continue;
                }
                printf("[用法] ::pattern sync | list\n");
                continue;
            }
            case CMD_PARAPHRASE: {
                /* §6.781 说法归一：内置表是一份**数据**，可以整体写进图；归一顺序 = 图 → 外部映射 → 内置。
                 * `list` 同时是校验：逐条说图上有没有这条同义边。 */
                AI *br = a->brain;
                const char *v = carg ? carg : "";
                while (*v == ' ') v++;
                RelId rid = rel_id_of(br, "同义", 1);
                if (!rid) { printf("[说法] 登记不了「同义」这个关系\n"); continue; }
                if (!*v || !strncmp(v, "list", 4)) {
                    int has = 0, total = 0;
                    for (int i = 0; i < PAPER_CANON_N; ++i) {
                        Token *x = pool_find(br->pool, PAPER_CANON_BUILTIN[i].from);
                        Token *y = pool_find(br->pool, PAPER_CANON_BUILTIN[i].to);
                        int ok = (x && y && rel_direct(x, rid, y));
                        has += ok; total++;
                        if (!ok) printf("  ✗ %s → %s（图上没有；::paraphrase sync 写入）\n",
                                        PAPER_CANON_BUILTIN[i].from, PAPER_CANON_BUILTIN[i].to);
                    }
                    for (int i = 0; i < g_pmap_n; ++i) {
                        Token *x = pool_find(br->pool, g_pmap_from[i]);
                        Token *y = pool_find(br->pool, g_pmap_to[i]);
                        int ok = (x && y && rel_direct(x, rid, y));
                        has += ok; total++;
                        if (!ok) printf("  ✗ %s → %s（外部表有、图上没有）\n", g_pmap_from[i], g_pmap_to[i]);
                    }
                    printf("[说法] 图上同义事实：%d / %d（内置 %d 条 + 外部映射 %d 条）\n",
                           has, total, PAPER_CANON_N, g_pmap_n);
                    continue;
                }
                if (!strncmp(v, "sync", 4)) {
                    int n = 0;
                    /* §6.784 四张小表也进图：`<库> --[有]--> <词>`（教一条就能扩展，不重编译） */
                    {
                        struct { const char *lib; const char *const *items; int cnt; } T[4] = {
                            { "后缀库",     PAPER_OBJ_SUFFIX,
                              (int)(sizeof PAPER_OBJ_SUFFIX / sizeof PAPER_OBJ_SUFFIX[0]) },
                            { "前缀库",     PAPER_OBJ_PREFIX,
                              (int)(sizeof PAPER_OBJ_PREFIX / sizeof PAPER_OBJ_PREFIX[0]) },
                            { "主语后缀库", PAPER_SUBJ_SUFFIX,
                              (int)(sizeof PAPER_SUBJ_SUFFIX / sizeof PAPER_SUBJ_SUFFIX[0]) },
                            { "拆分动词库", PAPER_SPLIT_VERBS,
                              (int)(sizeof PAPER_SPLIT_VERBS / sizeof PAPER_SPLIT_VERBS[0]) },
                        };
                        uint8_t rh = rel_id_of(br, "有", 1);
                        for (int t = 0; t < 4; ++t) {
                            Token *lib = pool_token_intern(br->pool, T[t].lib);
                            for (int k = 0; k < T[t].cnt; ++k) {
                                Token *it = pool_token_intern(br->pool, T[t].items[k]);
                                if (rh && ai_write_rel(br, lib, it, rh, 0, AI_WSRC_RELATION) == 0) n++;
                            }
                        }
                    }
                    for (int i = 0; i < PAPER_CANON_N; ++i) {
                        Token *x = pool_token_intern(br->pool, PAPER_CANON_BUILTIN[i].from);
                        Token *y = pool_token_intern(br->pool, PAPER_CANON_BUILTIN[i].to);
                        if (ai_write_rel(br, x, y, rid, 0, AI_WSRC_RELATION) == 0) n++;
                    }
                    for (int i = 0; i < g_pmap_n; ++i) {
                        Token *x = pool_token_intern(br->pool, g_pmap_from[i]);
                        Token *y = pool_token_intern(br->pool, g_pmap_to[i]);
                        if (ai_write_rel(br, x, y, rid, 0, AI_WSRC_RELATION) == 0) n++;
                    }
                    printf("[说法] 归一表进图：%d 条（同义 %d + 外部 %d + 四张小表）；随 ::save 存盘\n",
                           n, PAPER_CANON_N, g_pmap_n);
                    continue;
                }
                printf("[用法] ::paraphrase sync | list\n");
                continue;
            }
            case CMD_ARC: {
                /* §6.779 ARC 网格归纳：**变换表在图里**（启用/停用是图上的事实），C 只负责执行与搜索。
                 * 判据和基准脚本一致：网格逐格相等才算解出；解不出就明说，不猜。 */
                const char *v = carg ? carg : "";
                while (*v == ' ') v++;
                if (!*v || !strncmp(v, "list", 4)) {
                    ArcOpPick picks[ARC_N_OPS];
                    int n = arc_graph_picks(a->brain, picks, ARC_N_OPS);
                    if (!n) { printf("[ARC] 图上还没有变换表（内置 %d 个）—— 先跑 ::arc sync\n", ARC_N_OPS); continue; }
                    int on = 0;
                    for (int i = 0; i < n; ++i) on += picks[i].enabled;
                    printf("[ARC] 图上登记 %d 个变换（启用 %d）：\n", n, on);
                    for (int i = 0; i < n; ++i)
                        printf("  变换:%-14s（%s）%s\n", ARC_OPS[picks[i].op].name, ARC_OPS[picks[i].op].cls,
                               picks[i].enabled ? "" : "  ← 图上停用");
                    continue;
                }
                if (!strncmp(v, "sync", 4)) {
                    for (int i = 0; i < ARC_N_OPS; ++i) arc_graph_put(a->brain, i, i + 1);
                    printf("[ARC] 变换表进图：%d 个（属于 变换类:X / 有 序号 N / 有 启用 是；随 ::save 存盘）\n",
                           ARC_N_OPS);
                    continue;
                }
                if (!strncmp(v, "on", 2) || !strncmp(v, "off", 3)) {
                    int want = (v[0] == 'o' && v[1] == 'n');
                    const char *name = v + (want ? 2 : 3);
                    while (*name == ' ') name++;
                    if (!*name) { printf("[用法] ::arc %s <变换名>（::arc list 看名字）\n", want ? "on" : "off"); continue; }
                    if (arc_graph_toggle(a->brain, name, want) != 0) {
                        printf("[ARC] 图上没有「变换:%s」—— 先 ::arc sync，或名字写错了（::arc list）\n", name);
                        continue;
                    }
                    printf("[ARC] 已把「变换:%s」在图里标成 %s（改的是图上的事实，不改代码；::save 会带走）\n",
                           name, want ? "启用" : "停用");
                    continue;
                }
                if (!strncmp(v, "depth", 5) || !strncmp(v, "budget", 6)) {
                    int is_depth = (v[0] == 'd');
                    const char *num = v + (is_depth ? 5 : 6);
                    while (*num == ' ') num++;
                    if (!*num) { printf("[用法] ::arc %s <数>（深度 1~%d / 预算档 6万·12万·24万·48万）\n",
                                        is_depth ? "depth" : "budget", ARC_MAX_DEPTH); continue; }
                    long val = strtol(num, NULL, 10);
                    if (is_depth && (val < 1 || val > ARC_MAX_DEPTH)) { printf("[ARC] 深度只能是 1~%d\n", ARC_MAX_DEPTH); continue; }
                    if (!is_depth) {
                        static const long tiers[] = {60000L, 120000L, 240000L, 480000L};
                        int valid = 0;
                        for (int k = 0; k < 4; ++k) if (tiers[k] == val) valid = 1;
                        if (!valid) { printf("[ARC] 预算只能是 60000/120000/240000/480000\n"); continue; }
                    }
                    arc_graph_set_cfg(a->brain, is_depth ? "depth" : "budget", (int)val);
                    printf("[ARC] 策略写进图：%s = %ld（改的是图上的事实；::save 会带走）\n",
                           is_depth ? "深度" : "预算", val);
                    continue;
                }
                if (!strncmp(v, "solve", 5)) {
                    const char *path = v + 5;
                    while (*path == ' ') path++;
                    if (!*path) { printf("[用法] ::arc solve <任务.json>\n"); continue; }
                    ArcTask t;
                    if (arc_task_load(path, &t) != 0) { printf("[ARC] 读不了任务：%s\n", path); continue; }
                    ArcOpPick picks[ARC_N_OPS];
                    const char *en[ARC_N_OPS];
                    int n = arc_graph_picks(a->brain, picks, ARC_N_OPS);
                    int ne = 0;
                    for (int i = 0; i < n; ++i) if (picks[i].enabled) en[ne++] = ARC_OPS[picks[i].op].name;
                    if (!n) for (int i = 0; i < ARC_N_OPS; ++i) en[ne++] = ARC_OPS[i].name;
                    printf("[ARC] 训练 %d 对 / 测试 %d 个｜%s启用 %d 个变换\n",
                           t.n_train, t.n_test, n ? "图上" : "图上没表，退回内置全部：", ne);
                    int depth = 3, budget = 8;      /* 缺省：深度 3 / 预算档 8（=24 万节点） */
                    arc_graph_cfg(a->brain, &depth, &budget);
                    printf("[ARC] 策略：深度 %d / 预算档 %d（图上的 `变换库 有 深度N`；缺省 3/8）\n", depth, budget);
                    ArcSolution sol;
                    arc_solve(&t, en, ne, depth, budget, &sol);
                    if (!sol.solved) { printf("[ARC] 解不出（试了 %ld 个候选）—— 不猜\n", sol.tried); continue; }
                    printf("[ARC] 解出：%s（深度 %d，试了 %ld 个候选）\n", sol.how, sol.depth, sol.tried);
                    for (int k = 0; k < sol.n_pred; ++k) {
                        char b[2048];
                        arc_grid_str(&sol.pred[k], b, sizeof b);
                        printf("  预测%d: %s\n", k + 1, b);
                    }
                    continue;
                }
                printf("[用法] ::arc sync | list | on <名> | off <名> | solve <任务.json>\n");
                continue;
            }
            case CMD_FREESYM: {
                /* §6.773 自由图符号（**独立池**版）：主图零改动。
                 *   new/link/show/list/drop/activate 都在自由池里；
                 *   anchor 走**假设层**（临时，pop 就撤），不写主图边 ⇒ 不污染知识。 */
                const char *v = carg ? carg : "";
                while (*v == ' ') v++;
                char sub[16] = {0};
                { size_t k = 0; while (*v && *v != ' ' && k + 1 < sizeof sub) sub[k++] = *v++; }
                while (*v == ' ') v++;
                TokenPool *fp = freepool_get();
                if (!strcmp(sub, "list")) {
                    size_t alive = 0;
                    for (size_t i = 0; i < fp->count; ++i)
                        if (fp->tokens[i] && !fp->tokens[i]->is_garbage && fp->tokens[i]->name) alive++;
                    printf("[自由符号] 池里有 %zu 个（主图 %zu 个，未受影响）：\n", alive, a->brain->pool->count);
                    for (size_t i = 0; i < fp->count; ++i) {
                        Token *t = fp->tokens[i];
                        if (!t || t->is_garbage || !t->name) continue;
                        printf("  %s（边 %zu）\n", t->name, t->count);
                    }
                    continue;
                }
                if (!*v) { printf("[用法] ::freesym new|link|anchor|show|drop|activate|list <名字> [<名字>]\n"); continue; }
                char nm1[64] = {0};
                { size_t k = 0; while (*v && *v != ' ' && k + 1 < sizeof nm1) nm1[k++] = *v++; nm1[k] = 0; }
                while (*v == ' ') v++;
                char nm2[64] = {0};
                { size_t k = 0; while (*v && *v != ' ' && k + 1 < sizeof nm2) nm2[k++] = *v++; nm2[k] = 0; }
                if (!strcmp(sub, "new")) {
                    Token *t = pool_token_intern(fp, nm1);
                    printf("[自由符号] 造了 %s（在自由池，主图节点数不变）\n", t ? nm1 : "?");
                    continue;
                }
                if (!strcmp(sub, "link")) {
                    Token *ta = pool_token_intern(fp, nm1);
                    Token *tb = pool_token_intern(fp, nm2);
                    if (!ta || !tb) { printf("[自由符号] 造不出来\n"); continue; }
                    (void)ai_write_assoc(a->brain, ta, tb, AI_WSRC_IMAGINE);
                    (void)ai_write_assoc(a->brain, tb, ta, AI_WSRC_IMAGINE);
                    AssocEntry *e1 = token_find_assoc_action(ta, tb, NULL);
                    if (e1) e1->role = ASSOC_ROLE_IMAGINED;
                    AssocEntry *e2 = token_find_assoc_action(tb, ta, NULL);
                    if (e2) e2->role = ASSOC_ROLE_IMAGINED;
                    printf("[自由符号] %s 互连 %s（自由池内的想象边）\n", nm1, nm2);
                    continue;
                }
                if (!strcmp(sub, "anchor")) {
                    /* 只挂到**已有知识**上，而且是假设层（临时、不存盘、pop 就撤）*/
                    Token *ta = pool_token_intern(fp, nm1);
                    Token *tb = pool_find(a->brain->pool, nm2);
                    if (!ta) { printf("[自由符号] 造不出来\n"); continue; }
                    if (!tb) { printf("[自由符号] 图里没有「%s」（anchor 只能挂到已有知识上）\n", nm2); continue; }
                    RelId rid = rel_id_of(a->brain, "属于", 0);
                    if (!hypo_add(&a->brain->hypo, ta, tb, rid, 0)) { printf("[自由符号] 假设层满了，挂不上\n"); continue; }
                    printf("[自由符号] %s 临时挂到 %s（假设层，pop/轮末就撤；主图不写边）\n", nm1, nm2);
                    continue;
                }
                if (!strcmp(sub, "show")) {
                    Token *t = pool_find(fp, nm1);
                    if (!t) { printf("[自由符号] 没有「%s」（它不在主图，只在自由池）\n", nm1); continue; }
                    printf("[自由符号] %s 连了 %zu 个：\n", nm1, t->count);
                    for (size_t j = 0; j < t->count && j < 24; ++j) {
                        const AssocEntry *e = &token_assocs_ro(t)[j];
                        if (!e->main || !e->main->name) continue;
                        printf("   → %s%s\n", e->main->name, (e->role == ASSOC_ROLE_IMAGINED) ? "（想象）" : "");
                    }
                    continue;
                }
                if (!strcmp(sub, "drop")) {
                    Token *t = pool_find(fp, nm1);
                    if (!t) { printf("[自由符号] 没有「%s」\n", nm1); continue; }
                    t->is_garbage = 1;
                    printf("[自由符号] 回收 %s（自由池里标垃圾，不占主图）\n", nm1);
                    continue;
                }
                if (!strcmp(sub, "activate")) {
                    Token *t = pool_find(fp, nm1);
                    if (!t) { printf("[自由符号] 没有「%s」\n", nm1); continue; }
                    ai_focus_push(a->brain, t, 1.0f);
                    printf("[自由符号] 激活 %s（进焦点环；不动主图）\n", nm1);
                    continue;
                }
                printf("[用法] ::freesym new|link|anchor|show|drop|activate|list\n");
                continue;
            }
            case CMD_FRAMESYNC: {
                /* §6.768 帧镜像校验：内存 FrameSet vs 图里的帧事实 */
                FrameSet *fs = (FrameSet *)a->brain->frames;
                if (!fs) { printf("[帧] 内存里没有帧（frames.txt 没加载）\n"); continue; }
                size_t mem_fr = fs->n_fr, mem_ask = 0, mem_ans = 0, mem_fill = 0;
                for (size_t i = 0; i < fs->n_fr; ++i) {
                    mem_ask += fs->fr[i].ask.n_tmpl;
                    mem_ans += fs->fr[i].ans.n_tmpl;
                    /* 图里每个帧的填充是**一条**逗号连起来的事实 ⇒ 这里按"有填充的帧数"比 */
                    size_t words = 0;
                    for (size_t k = 0; k < fs->fr[i].n_slot; ++k) words += fs->fr[i].slot[k].n_fill;
                    if (words) mem_fill++;
                }
                Token *lib = pool_find(a->brain->pool, "帧库");
                size_t g_fr = 0, g_ask = 0, g_ans = 0, g_fill = 0, g_fill_frames = 0;
                if (lib) {
                    for (size_t j = 0; j < lib->count; ++j) {
                        const AssocEntry *e = &token_assocs_ro(lib)[j];
                        if (!e->main || !e->main->name) continue;
                        g_fr++;
                        Token *fn = e->main;
                        int has_fill = 0;
                        for (size_t q = 0; q < fn->count; ++q) {
                            const AssocEntry *fe = &token_assocs_ro(fn)[q];
                            if (!fe->dyn || !fe->main) continue;
                            const char *dn = rel_dyn_name(a->brain, (RelId)(REL_DYN_BASE + fe->dyn - 1));
                            if (!dn) continue;
                            if (!strcmp(dn, "问法")) g_ask++;
                            else if (!strcmp(dn, "答法")) g_ans++;
                            else if (!strcmp(dn, "填充")) { g_fill++; has_fill = 1; }
                        }
                        if (has_fill) g_fill_frames++;
                    }
                }
                printf("[帧镜像] 内存：%zu 帧 / 问法 %zu / 答法 %zu / 有填充的帧 %zu\n", mem_fr, mem_ask, mem_ans, mem_fill);
                printf("         图里：%zu 帧 / 问法 %zu / 答法 %zu / 有填充的帧 %zu\n", g_fr, g_ask, g_ans, g_fill_frames);
                if (!lib) printf("         ⚠ 图里没有「帧库」节点：先 sh tools/frames2triples.sh + ::ingest\n");
                printf("         结论：%s\n", (g_fr == mem_fr && g_ask == mem_ask && g_ans == mem_ans && g_fill_frames == mem_fill)
                       ? "一致（图是内存的忠实镜像）" : "不一致（见上面四项）");
                continue;
            }
            case CMD_LAW: {
                /* §6.760 `::law unique <关系>` / `list` / `drop <关系>`
                 * —— 把"推理前提"做成**数据**（laws.txt），而不是写死在 C 里。 */
                const char *v = carg ? carg : "";
                while (*v == ' ') v++;
                if (!*v || !strncmp(v, "list", 4)) {
                    printf("[逻辑律] 已声明 %d 条：\n", g_nrule_unique);
                    for (int i = 0; i < g_nrule_unique; ++i)
                        printf("  unique %s（每个主体恰好一个值、每个值至多一个主体）\n", g_rule_unique[i]);
                    if (!g_nrule_unique) printf("  （空；用 ::law unique 吃 声明一条）\n");
                    continue;
                }
                if (!strncmp(v, "unique", 6)) {
                    const char *r = v + 6;
                    while (*r == ' ') r++;
                    if (!*r) { printf("[用法] ::law unique <关系>\n"); continue; }
                    rule_unique_add(r);
                    laws_save("laws.txt");
                    printf("[逻辑律] 记下：unique %s（已写 laws.txt）\n", r);
                    continue;
                }
                if (!strncmp(v, "drop", 4)) {
                    const char *r = v + 4;
                    while (*r == ' ') r++;
                    int found = 0;
                    for (int i = 0; i < g_nrule_unique; ++i)
                        if (!strcmp(g_rule_unique[i], r)) {
                            for (int j = i; j + 1 < g_nrule_unique; ++j)
                                snprintf(g_rule_unique[j], sizeof g_rule_unique[0], "%s", g_rule_unique[j + 1]);
                            g_nrule_unique--; found = 1; break;
                        }
                    laws_save("laws.txt");
                    printf(found ? "[逻辑律] 撤销 unique %s\n" : "[逻辑律] 没有 unique %s\n", r);
                    continue;
                }
                printf("[用法] ::law list | unique <关系> | drop <关系>\n");
                continue;
            }
            case CMD_SOLVE: {
                /* §6.758 **糖果推理（排除法/约束求解）**：`::solve <关系> [值1 值2 …]`
                 * 模型：每个主体在该关系上**恰好取一个**值，每个值**至多被一个主体取**
                 *      （糖果题的标准前提；不满足就报"约束不够"，不硬猜）。
                 * 做法：把事实翻译成 主体×值 的三态表（真/假/未知），然后双向传播：
                 *   · 行：某行只剩一个"未知" ⇒ 置真；其余置假
                 *   · 列：某列只剩一个"未知" ⇒ 置真；其余置假
                 * 到不动点为止；每一步打印理由。不写进图（要写用 ::learn）。 */
                char relname[64] = {0};
                {
                    const char *q2 = carg ? carg : "";
                    size_t l2 = 0;
                    while (*q2 && *q2 != ' ' && l2 + 1 < sizeof relname) relname[l2++] = *q2++;
                    relname[l2] = 0;
                }
                RelId rid = rel_id_of(a->brain, relname, 0);
                if (!rid) { printf("[求解] 图里没有关系「%s」\n", relname); continue; }
                TokenPool *pl = a->brain->pool;
                /* §6.759 **规则从图里读**：关系名这个节点上如果有 `唯一` 这条事实
                 *   （例如：`吃 唯一 是`），就表示"每个主体恰好一个值、每个值至多一个主体"。
                 * 这样"解法"是**图里的通用逻辑律**，不是写死在命令里 —— 换一道题不用改代码。 */
                /* §6.766 律先从**图里**读：`吃 --[有]--> 唯一性`（用 ::ingest 教进去），
                 * 读不到再退回 laws.txt（`::law unique 吃`）。这样律也是数据、能随模型走。 */
                int rule_unique = 0;
                {
                    Token *rt = pool_find(pl, relname);
                    if (rt) {
                        for (size_t j = 0; j < rt->count; ++j) {
                            const AssocEntry *e = &token_assocs_ro(rt)[j];
                            if (!e->main || !e->main->name) continue;
                            if (!strcmp(e->main->name, "唯一性") || !strcmp(e->main->name, "唯一")) { rule_unique = 1; break; }
                        }
                    }
                    if (!rule_unique) rule_unique = rule_unique_has(relname);
                }
                printf("[求解] 规则：%s\n", rule_unique
                       ? "已声明「唯一」（图里的 `有 唯一性` 或 laws.txt；每行恰好一个、每列至多一个）"
                       : "没有声明「唯一」⇒ 只用事实做排除（可能推不出）");
                /* 值域：显式给的优先；没给就取该关系"不"事实里出现过的值 */
                Token *vals[32]; size_t nv = 0;
                {
                    const char *q2 = carg;
                    while (*q2 && *q2 != ' ') q2++;
                    while (*q2 == ' ') q2++;
                    while (*q2 && nv < 32 && strncmp(q2, "--", 2) != 0) {
                        const char *st = q2;
                        while (*q2 && *q2 != ' ') q2++;
                        char nm[64]; size_t l = (size_t)(q2 - st);
                        if (l >= sizeof nm) l = sizeof nm - 1;
                        memcpy(nm, st, l); nm[l] = 0;
                        Token *t2 = pool_find(pl, nm);
                        if (t2) vals[nv++] = t2;
                        while (*q2 == ' ') q2++;
                    }
                }
                /* 主体：`--` 之后显式给的优先（糖果题里"还没被提到的人"也是候选，
                 * 不显式给就只收"在值域里有过事实"的主体 —— 实测漏掉没事实的人，
                 * 导致两已知那种题解不出来） */
                Token *subs[32]; size_t ns = 0;
                {
                    const char *q3 = strstr(carg ? carg : "", "--");
                    if (q3) {
                        const char *p3 = q3 + 2;
                        while (*p3 == ' ') p3++;
                        while (*p3 && ns < 32) {
                            const char *st3 = p3;
                            while (*p3 && *p3 != ' ') p3++;
                            char nm3[64]; size_t l3 = (size_t)(p3 - st3);
                            if (l3 >= sizeof nm3) l3 = sizeof nm3 - 1;
                            memcpy(nm3, st3, l3); nm3[l3] = 0;
                            Token *t3 = pool_find(pl, nm3);
                            if (t3) subs[ns++] = t3;
                            while (*p3 == ' ') p3++;
                        }
                    }
                }
                for (size_t i = 0; i < pl->count && ns < 32 && ns == 0; ++i) {
                    Token *tk = pl->tokens[i];
                    if (!tk || tk->is_garbage || !tk->name) continue;
                    int mine = 0;
                    for (size_t j = 0; j < tk->count; ++j) {
                        const AssocEntry *e = &token_assocs_ro(tk)[j];
                        if (!rel_edge_is(e, rid, NULL)) continue;
                        if (nv == 0) { if (nv < 32) vals[nv++] = e->main; mine = 1; continue; }
                        /* ⚠ 只收"在这道题的值域里"的主体：基础模型里 猫/狗/老师 也有 吃 事实，
                         *   全收进来会让求解器替它们硬派答案（实测：猫/狗 都被派了蓝糖果）。 */
                        for (size_t k = 0; k < nv; ++k) if (vals[k] == e->main) { mine = 1; break; }
                    }
                    if (mine) subs[ns++] = tk;
                }
                if (nv < 2 || ns < 2) {
                    printf("[求解] 值域 %zu / 主体 %zu —— 至少要 2×2；显式给值域：::solve %s 值1 值2 …\n", nv, ns, relname);
                    continue;
                }
                signed char st[32][32];
                memset(st, 0, sizeof st);   /* 0 未知 / 1 真 / -1 假 */
                for (size_t i = 0; i < ns; ++i) {
                    for (size_t j = 0; j < subs[i]->count; ++j) {
                        const AssocEntry *e = &token_assocs_ro(subs[i])[j];
                        if (!e->main) continue;
                        int pol = 0;
                        if (!rel_edge_is(e, rid, &pol)) continue;
                        for (size_t k = 0; k < nv; ++k) {
                            if (vals[k] != e->main) continue;
                            st[i][k] = pol ? -1 : 1;
                        }
                    }
                }
                printf("[求解] 关系「%s」主体 %zu × 值域 %zu：", relname, ns, nv);
                for (size_t k = 0; k < nv; ++k) printf(" %s", vals[k]->name);
                printf("\n");
                int changed = 1, rounds = 0, deduced = 0;
                while (changed && rounds < 64) {
                    changed = 0; rounds++;
                    for (size_t i = 0; i < ns; ++i) {           /* 行：只剩一个未知 */
                        int unk = 0, ui = -1, yes = 0;
                        for (size_t k = 0; k < nv; ++k) {
                            if (st[i][k] == 0) { unk++; ui = (int)k; }
                            else if (st[i][k] == 1) yes++;
                        }
                        if (yes == 0 && unk == 1) {
                            st[i][ui] = 1; changed = 1; deduced++;
                            printf("  ⇒ %s %s %s（行排除：该行只剩这一个未知）\n",
                                   subs[i]->name, relname, vals[ui]->name);
                        }
                    }
                    for (size_t k = 0; k < nv; ++k) {           /* 列：只剩一个未知 */
                        int unk = 0, ui = -1, yes = 0;
                        for (size_t i = 0; i < ns; ++i) {
                            if (st[i][k] == 0) { unk++; ui = (int)i; }
                            else if (st[i][k] == 1) yes++;
                        }
                        if (yes == 0 && unk == 1) {
                            st[ui][k] = 1; changed = 1; deduced++;
                            printf("  ⇒ %s %s %s（列排除：该值只剩这一个主体可能）\n",
                                   subs[ui]->name, relname, vals[k]->name);
                        }
                    }
                    /* 真值传播：某格为真 ⇒ 同行/同列其它格为假 */
                    for (size_t i = 0; i < ns; ++i) for (size_t k = 0; k < nv; ++k) {
                        if (st[i][k] != 1) continue;
                        for (size_t j = 0; j < nv; ++j) if (j != k && st[i][j] == 0) { st[i][j] = -1; changed = 1; }
                        for (size_t q = 0; q < ns; ++q) if (q != i && st[q][k] == 0) { st[q][k] = -1; changed = 1; }
                    }
                }
                if (!deduced) { printf("[求解] 没有能被排除法逼出来的结论（约束不够，不猜）\n"); }
                else {
                    printf("[求解] 推出 %d 条。答案表：\n", deduced);
                    for (size_t i = 0; i < ns; ++i) {
                        printf("  %s：", subs[i]->name);
                        for (size_t k = 0; k < nv; ++k) if (st[i][k] == 1) printf("%s ", vals[k]->name);
                        int any = 0;
                        for (size_t k = 0; k < nv; ++k) if (st[i][k] == 1) any = 1;
                        if (!any) printf("（定不下来）");
                        printf("\n");
                    }
                }
                continue;
            }
            case CMD_STATS: {
                ai_stats(a->brain);
                (void)micro_of(a->brain); micro_stats(a->brain);
                (void)think_of(a->brain); think_stats(a->brain);
                continue;
            }
            /* §6.569 局部加载：把"边"搬到磁盘、按需读回（`parts.h`） */
            case CMD_PARTS: {
                const char *sp = strchr(cmd, ' ');
                const char *sub = sp ? sp + 1 : "";
                while (*sub == ' ') sub++;
                char parch[256] = {0}, ovl[256] = {0};
                const char *pp = sub;
                while (*pp && *pp != ' ') pp++;
                while (*pp == ' ') pp++;
                {
                    const char *pe = pp;
                    while (*pe && *pe != ' ') pe++;
                    size_t pl = (size_t)(pe - pp);
                    if (pl >= sizeof parch) pl = sizeof parch - 1;
                    memcpy(parch, pp, pl); parch[pl] = 0;
                    if (!parch[0]) snprintf(parch, sizeof parch, "model.parts");
                    while (*pe == ' ') pe++;
                    snprintf(ovl, sizeof ovl, "%s", *pe ? pe : "");
                }
                AIParts *pt = (AIParts *)a->parts;
                if (!strncmp(sub, "corpus", 6) && (sub[6] == 0 || sub[6] == ' ')) {
                    /* §6.711 **7B 边分片语料**：`.c7b`（8 B/边）只读头 + 索引就能挂上，
                     * 要某个词的边才读那一段。子命令：
                     *   ::parts corpus <文件.c7b>   打开（只读索引，不读边）
                     *   ::parts corpus rel w000042   查一个词的邻居（按需读它那一段）
                     *   ::parts corpus stats         报头信息 + 读了多少字节
                     *   ::parts corpus close         关掉 */
                    const char *q = sub + 6;
                    while (*q == ' ') q++;
                    /* ⚠ act 要能放**整条路径**（第一版只有 64 字节：沙箱里路径 78 字节被截成
                     * `…/a/sha` ⇒ fopen 失败，"打不开"看着像文件坏了，其实是命令缓冲截断）*/
                    char act[512] = {0}, arg[256] = {0};
                    size_t k = 0;
                    while (*q && *q != ' ' && k + 1 < sizeof act) act[k++] = *q++;
                    act[k] = 0;
                    while (*q == ' ') q++;
                    k = 0;
                    while (*q && *q != ' ' && k + 1 < sizeof arg) arg[k++] = *q++;
                    arg[k] = 0;
                    if (!strcmp(act, "close")) {
                        if (!g_c7b) printf("[语料] 现在没开着分片\n");
                        else {
                            c7b_detach(a->brain, g_c7b);       /* 先把词上的 DISK 标签清掉 */
                            printf("[语料] 关掉 %s\n", g_c7b->path);
                            c7b_close(g_c7b); g_c7b = NULL;
                        }
                        continue;
                    }
                    if (!strcmp(act, "attach") && g_c7b && g_c7b->ver == 2) {
                        printf("[语料] v2 分片（真 KG）只支持单查：::parts corpus rel Q31\n");
                        printf("       接进脑要定「16 位属性号 → 引擎 ≤64 个关系」的映射策略（下一轮）\n");
                        continue;
                    }
                    if (!strcmp(act, "attach")) {
                        /* `::parts corpus attach <文件.c7b>`：**挂到脑上** ——
                         * 之后 `::rel w000042` / 求解器 / `::contradict` 都走正常读边路径（按需读段）。*/
                        char cerr2[192] = {0};
                        if (!arg[0]) { printf("[用法] ::parts corpus attach <文件.c7b>\n"); continue; }
                        C7B *nc2 = c7b_open(arg, cerr2, sizeof cerr2);
                        if (!nc2) { printf("[语料] 打不开：%s\n", cerr2[0] ? cerr2 : arg); continue; }
                        if (g_c7b) { c7b_detach(a->brain, g_c7b); c7b_close(g_c7b); g_c7b = NULL; }
                        int ntag = c7b_attach(a->brain, nc2, cerr2, sizeof cerr2);
                        if (ntag < 0) { printf("[语料] 挂不上：%s\n", cerr2[0] ? cerr2 : "?"); c7b_close(nc2); continue; }
                        g_c7b = nc2;
                        printf("[语料] 挂到脑上：%s（词 %u / 边 %llu / %d 个词有边；查 ::rel w000042）\n",
                               nc2->path, nc2->n_words, (unsigned long long)nc2->n_edges, ntag);
                        continue;
                    }
                    if (g_c7b && g_c7b->pool && g_c7b->pool != (void *)a->brain->pool) {
                        printf("[语料] 这句之前换过脑/脑被重建了 ⇒ 语料要重新 attach（旧池上的边已失效）\n");
                        c7b_detach(NULL, g_c7b);
                        g_c7b = NULL;
                        continue;
                    }
                    if (!strcmp(act, "stats") || act[0] == 0) {
                        if (!g_c7b) { printf("[语料] 没开着分片（::parts corpus <文件.c7b>）\n"); continue; }
                        printf("[语料] %s\n", g_c7b->path);
                        if (g_c7b->ver == 2)
                            printf("       v2：节点 %u / 属性 %u（**片内属性表**）/ 边 %llu / 文件 %.1f MB（真 KG 用）\n",
                                   g_c7b->n_words, g_c7b->n_props, (unsigned long long)g_c7b->n_edges,
                                   (double)g_c7b->size / 1000000.0);
                        printf("       词 %u / 有边的词 %u / 边 %llu / 文件 %.1f MB / 种子 %llu\n",
                               g_c7b->n_words, g_c7b->n_seg, (unsigned long long)g_c7b->n_edges,
                               (double)g_c7b->size / 1000000.0, (unsigned long long)g_c7b->seed);
                        printf("       本次查了 %zu 次、读了 %zu 段、共 %zu 字节（%.1f KB）\n",
                               g_c7b->n_lookups, g_c7b->n_reads, g_c7b->n_bytes, (double)g_c7b->n_bytes / 1024.0);
                        continue;
                    }
                    if (!strcmp(act, "find")) {
                        /* `::parts corpus find <名字> <分片目录>` —— **跨分片找名字**（§6.748）
                         * 7B 语料是几百上千个分片，"这个名字在哪片有事实"是让它可用的关键一步。
                         * 每片：开（.gz 自动解压）→ 在节点名表里找 → 有就取前几条事实 → 关。 */
                        /* ⚠ 名字已经在 `arg` 里了（上面解析 act 时顺带取走了第一个词），
                         * 这里只解析**目录**（第一版从 q 重新解析名字 ⇒ 拿到空串，命令永远只打印用法）*/
                        char dirpath[256] = {0};
                        const char *name = arg;
                        size_t kk = 0;
                        while (*q == ' ') q++;
                        while (*q && *q != ' ' && kk + 1 < sizeof dirpath) dirpath[kk++] = *q++;
                        dirpath[kk] = 0;
                        if (!name[0] || !dirpath[0]) {
                            printf("[用法] ::parts corpus find <名字> <分片目录>\n");
                            continue;
                        }
                        DIR *dp = opendir(dirpath);
                        if (!dp) { printf("[语料] 打不开目录：%s\n", dirpath); continue; }
                        struct dirent *de;
                        int nshard = 0, nhit = 0, nf = 0;
                        while ((de = readdir(dp)) != NULL) {
                            size_t L = strlen(de->d_name);
                            if (L < 4 || strcmp(de->d_name + L - 3, ".gz") != 0) continue;
                            char pp[512];
                            snprintf(pp, sizeof pp, "%s/%s", dirpath, de->d_name);
                            char e2[160] = {0};
                            C7B *c2 = c7b_open(pp, e2, sizeof e2);
                            if (!c2) continue;
                            nshard++;
                            if (c2->ver == 2) {
                                uint32_t nid2 = 0;
                                if (c7b2_find_node(c2, name, &nid2) == 0) {
                                    C7B2Fact fs2[8];
                                    int got = c7b2_facts(c2, nid2, fs2, 8);
                                    nhit++;
                                    if (got > 0) nf += got;
                                    if (nhit <= 5)
                                        printf("[语料] ✓ %s：%d 条（例：%s --[%s]--> %s）\n",
                                               de->d_name, got > 0 ? got : 0, name,
                                               got > 0 ? fs2[0].prop : "?", got > 0 ? fs2[0].obj : "?");
                                }
                            }
                            c7b_close(c2);
                        }
                        closedir(dp);
                        printf("[语料] 扫了 %d 片：%d 片有「%s」的事实（合计 %d 条）\n", nshard, nhit, name, nf);
                        continue;
                    }
                    if (!strcmp(act, "attachmerge")) {
                        /* §6.809 `::parts corpus attachmerge <文件.c7b>` —— 整片**并进同一张图**
                         * （边急切读进 RAM、按同名词合并、去重）。大分片有上限，见 AIP_C7B_MERGE_MAX。 */
                        char cerr3[192] = {0};
                        if (!arg[0]) { printf("[用法] ::parts corpus attachmerge <文件.c7b>\n"); continue; }
                        C7B *nc3 = c7b_open(arg, cerr3, sizeof cerr3);
                        if (!nc3) { printf("[语料] 打不开：%s\n", cerr3[0] ? cerr3 : arg); continue; }
                        int nm3 = c7b_attach_merge(a->brain, nc3, cerr3, sizeof cerr3);
                        if (nm3 < 0) { printf("[语料] 合并失败：%s\n", cerr3[0] ? cerr3 : "?"); c7b_close(nc3); continue; }
                        printf("[语料] 已并进图：%s（边 %llu / 合并到 %d 个词上；现在 ::rel 看得见这片）\n",
                               nc3->path, (unsigned long long)nc3->n_edges, nm3);
                        /* ⚠ 合并完就关文件：边已经在 RAM 里了，不需要留 fd */
                        c7b_close(nc3);
                        continue;
                    }
                    if (!strcmp(act, "union")) {
                        /* §6.808 **跨分片查询（路线 B 的第一小步）**：
                         * 同一个词在多个 .c7b 分片里可能都有事实 —— 逐片查、按 (关系,对象) 去重后合并。
                         * 这**不是**"一张单图"（图没合并），但"跨片看得全"这一步是路线 B 的前置。
                         * 用法：::parts corpus union w000042 <分片目录> */
                        char dirpath[256] = {0};
                        const char *name = arg;
                        size_t kk = 0;
                        while (*q == ' ') q++;
                        while (*q && *q != ' ' && kk + 1 < sizeof dirpath) dirpath[kk++] = *q++;
                        dirpath[kk] = 0;
                        unsigned wid = 0;
                        if (!name[0] || !dirpath[0] || sscanf(name, "w%u", &wid) != 1) {
                            printf("[用法] ::parts corpus union w000042 <分片目录>\n");
                            continue;
                        }
                        DIR *dp2 = opendir(dirpath);
                        if (!dp2) { printf("[语料] 打不开目录：%s\n", dirpath); continue; }
                        struct { uint16_t rel; uint32_t obj; const char *shard; } uniq[256];
                        int nu = 0, nshard = 0, nhit = 0;
                        size_t total_edges = 0;
                        struct dirent *de2;
                        while ((de2 = readdir(dp2)) != NULL) {
                            size_t L2 = strlen(de2->d_name);
                            if (L2 < 5 || strcmp(de2->d_name + L2 - 4, ".c7b") != 0) continue;
                            char pp2[512];
                            snprintf(pp2, sizeof pp2, "%s/%s", dirpath, de2->d_name);
                            char e3[160] = {0};
                            C7B *c3 = c7b_open(pp2, e3, sizeof e3);
                            if (!c3) continue;
                            nshard++;
                            uint64_t off2 = 0; uint32_t cnt2 = 0;
                            if (c3->ver == 1 && c7b_find(c3, wid, &off2, &cnt2) == 0 && cnt2) {
                                C7BEdge es[64];
                                int got = c7b_read(c3, off2, cnt2, es, 64);
                                nhit++;
                                total_edges += (size_t)(got > 0 ? got : 0);
                                for (int i = 0; i < got && nu < 256; ++i) {
                                    int dup = 0;
                                    for (int k2 = 0; k2 < nu; ++k2)
                                        if (uniq[k2].rel == es[i].rel && uniq[k2].obj == es[i].b_id) { dup = 1; break; }
                                    if (dup) continue;
                                    uniq[nu].rel = es[i].rel; uniq[nu].obj = es[i].b_id;
                                    uniq[nu].shard = de2->d_name; nu++;
                                }
                            }
                            c7b_close(c3);
                        }
                        closedir(dp2);
                        printf("[语料] union %s：扫 %d 片，%d 片有事实，读回 %zu 条，去重后 %d 条\n",
                               name, nshard, nhit, total_edges, nu);
                        for (int i = 0; i < nu && i < 20; ++i)
                            printf("           %s --[%s]--> w%06u  （%s）\n", name,
                                   c7b_rel_name(uniq[i].rel), uniq[i].obj, uniq[i].shard);
                        if (nu > 20) printf("           （还有 %d 条）\n", nu - 20);
                        continue;
                    }
                    if (!strcmp(act, "rel")) {
                        if (!g_c7b) { printf("[语料] 没开着分片（::parts corpus <文件.c7b>）\n"); continue; }
                        if (g_c7b->ver == 2) {
                            /* §6.712 v2（真 KG）：按**节点名**查（Q31 / P31） */
                            uint32_t nid = 0;
                            int r2 = c7b2_find_node(g_c7b, arg, &nid);
                            if (r2 == 1) { printf("[语料] %s：这个分片里没有它\n", arg); continue; }
                            if (r2 < 0) { printf("[语料] 查失败（%d）\n", r2); continue; }
                            C7B2Fact fs[32];
                            int got2 = c7b2_facts(g_c7b, nid, fs, 32);
                            if (got2 <= 0) { printf("[语料] %s：没有事实（%d）\n", arg, got2); continue; }
                            printf("[语料] %s 的事实 %d 条%s：\n", arg, got2, got2 >= 32 ? "（只列前 32）" : "");
                            for (int z = 0; z < got2; ++z)
                                printf("       %s --[%s]--> %s\n", arg, fs[z].prop, fs[z].obj);
                            continue;
                        }
                        unsigned wid = 0;
                        if (!arg[0] || sscanf(arg, "w%u", &wid) != 1 || wid >= g_c7b->n_words) {
                            printf("[用法] ::parts corpus rel w%%06u（词名形如 w000042；本片词数 %u）\n", g_c7b->n_words);
                            continue;
                        }
                        uint64_t off = 0; uint32_t cnt = 0;
                        int r = c7b_find(g_c7b, wid, &off, &cnt);
                        if (r == 1) { printf("[语料] w%06u：这个分片里没有边\n", wid); continue; }
                        if (r < 0) { printf("[语料] 查失败（%d）\n", r); continue; }
                        C7BEdge eb[64];
                        int got = c7b_read(g_c7b, off, cnt, eb, 64);
                        printf("[语料] w%06u 的边 %u 条%s（段偏移 %llu，本次读回 %d 条=%d 字节）：\n",
                               wid, cnt, cnt > 64 ? "（只列前 64 条）" : "", (unsigned long long)off, got, got * 8);
                        for (int z = 0; z < got; ++z)
                            printf("       w%06u --[%s]--> w%06u\n", wid, c7b_rel_name(eb[z].rel), eb[z].b_id);
                        continue;
                    }
                    /* 其它一律当文件名：打开（先关旧的） */
                    char cerr[192] = {0};
                    C7B *nc = c7b_open(act, cerr, sizeof cerr);
                    if (!nc) { printf("[语料] 打不开：%s\n", cerr[0] ? cerr : act); continue; }
                    if (g_c7b) c7b_close(g_c7b);
                    g_c7b = nc;
                    if (nc->ver == 2)
                        printf("[语料] 挂上 %s：**v2 真 KG**，节点 %u / 属性 %u / 边 %llu / 文件 %.1f MB（只读了头）\n",
                               nc->path, nc->n_words, nc->n_props, (unsigned long long)nc->n_edges,
                               (double)nc->size / 1000000.0);
                    else
                        printf("[语料] 挂上 %s：词 %u / 边 %llu / 文件 %.1f MB（只读了头，边按需读）\n",
                               nc->path, nc->n_words, (unsigned long long)nc->n_edges,
                               (double)nc->size / 1000000.0);
                    continue;
                }
                if (!strncmp(sub, "save", 4)) {
                    int n = aip_parts_save(a->brain, parch);
                    if (n < 0) printf("[分段保存] 写不进去：%s\n", parch);
                    else printf("[分段保存] %d 个有边的词 ⇒ %s（之后可以只读一部分）\n", n, parch);
                } else if (!strncmp(sub, "attach", 6)) {
                    /* §6.573 `::parts attach <base> [delta]`：先 base，再挂 delta 覆盖层 */
                    if (pt) {
                        /* §6.584 换上下文之前**先把还挂在磁盘上的边读回内存**：
                         * 以前直接 free，池里留着一堆 DISK 标签 + 指向已释放上下文的钩子 ⇒
                         * 下一句问答就是 use-after-free（`::parts detach` 之后 attach 一个坏文件
                         * 就走到这条路上）。读不回来的会如实报数。 */
                        AIPartsClose cr = aip_parts_close(pt);
                        a->parts = NULL;
                        if (cr.resolved || cr.lost)
                            printf("[分段加载] 换上下文之前读回 %zu 个词的边%s\n", cr.resolved,
                                   cr.lost ? "（有词读不回来，边已丢）" : "");
                    }
                    pt = aip_parts_open(parch);
                    if (!pt) { printf("[分段加载] 打不开索引：%s\n", parch); }
                    else {
                        a->parts = pt;
                        aip_parts_attach(a->brain, pt);
                        printf("[分段加载] 索引已挂上：%s（边按需读回）\n", parch);
                        if (*ovl) {
                            if (aip_parts_set_overlay(pt, ovl) == 0)
                                printf("[分段加载] 覆盖层：%s（自己改过的段优先）\n", ovl);
                            else
                                printf("[分段加载] 覆盖层打不开：%s\n", ovl);
                        }
                    }
                } else if (!strncmp(sub, "detach", 6)) {
                    if (!pt) { printf("[卸下] 还没 attach 过分段文件\n"); }
                    else {
                        size_t n = aip_parts_detach(a->brain);
                        printf("[卸下] %zu 个词的边已离开内存（再问会按需读回）\n", n);
                    }
                } else if (!strncmp(sub, "journal", 7)) {
                    /* §6.574/§6.580 **词级改动流水**：只记自己改过的词的关系边，按**名字**写。
                     * 跨池可用（另一具脑子照着改一遍就能有同样的知识）—— 这是"每个智能体
                     * 只维护自己的修改"真正能带走的那一份。 */
                    int n = xb_journal_save(a->brain, parch);
                    if (n < 0) printf("[流水] 写不进去：%s\n", parch);
                    else printf("[流水] %d 条关系改动 ⇒ %s（按名字记，别的脑能照着抄）\n", n, parch);
                } else if (!strncmp(sub, "replay", 6)) {
                    /* §6.580 **照抄**（默认本地优先 + 冲突可见）：
                     *   `::parts replay <流水> [force|check]`
                     * force = 明知冲突还是写；check = 只查不写（干跑）。 */
                    XbMode mode = XB_MODE_LOCAL_WINS;
                    if (!strncmp(ovl, "force", 5)) mode = XB_MODE_FORCE;
                    else if (!strncmp(ovl, "check", 5)) mode = XB_MODE_CHECK;
                    else if (ovl[0]) printf("[流水] 认不出 `%s`（只认 force / check）\n", ovl);
                    XbResult xr;
                    int r = xb_journal_replay(a->brain, parch, mode, &xr);
                    if (r < 0) printf("[流水] 打不开：%s\n", parch);
                    else if (mode == XB_MODE_CHECK)
                        printf("[流水] 只查没写：会新增 %zu 条（已知 %zu / 冲突 %zu / 坏行 %zu / 要新建词 %zu 个）\n",
                               xr.r.added, xr.r.known, xr.r.conflicts, xr.r.bad, xr.r.newwords);
                    else
                        printf("[流水] 照抄 %d 条（新增 %zu / 已知 %zu / 冲突跳过 %zu / 覆盖 %zu / 坏行 %zu / 新建词 %zu）\n",
                               r, xr.r.added, xr.r.known, xr.r.conflicts, xr.r.overridden,
                               xr.r.bad, xr.r.newwords);
                    if (xr.n_lines) {
                        if (mode == XB_MODE_FORCE)
                            printf("  ⚠ %zu 条与本地冲突，按 force 写了（并列的没有撤回旧值）：\n", xr.n_lines);
                        else if (mode == XB_MODE_CHECK)
                            printf("  ⚠ 会冲突 %zu 条（干跑，什么都没写）：\n", xr.n_lines);
                        else
                            printf("  ⚠ 冲突 %zu 条，本地优先**没写**（要硬写加 force）：\n", xr.n_lines);
                        for (size_t li = 0; li < xr.n_lines; ++li) printf("    %s\n", xr.lines[li]);
                    }
                } else if (!strncmp(sub, "overlay", 7)) {
                    if (!pt) printf("[覆盖层] 先 attach base 再挂 delta\n");
                    else if (aip_parts_set_overlay(pt, parch) == 0)
                        printf("[覆盖层] 挂上：%s（自己改过的段优先）\n", parch);
                    else printf("[覆盖层] 打不开：%s\n", parch);
                } else if (!strncmp(sub, "delta", 5)) {
                    /* §6.573 只把**这个脑自己改过**的段写成 delta（base 不动） */
                    int n = aip_parts_save_delta(a->brain, parch);
                    if (n < 0) printf("[delta] 写不进去：%s\n", parch);
                    else {
                        printf("[delta] %d 个改过的词 ⇒ %s（base 原样不动）\n", n, parch);
                        /* §6.576 刚写出来的 delta 就是这份内存的镜像 ⇒ 顺手挂成覆盖层，
                         * 这样 `verify` 立刻能对上，之后 detach/再读也不会回到旧值。 */
                        if (pt && aip_parts_set_overlay(pt, parch) == 0)
                            printf("[delta] 已挂成覆盖层（之后读优先用 delta）\n");
                    }
                } else if (!strncmp(sub, "verify", 6)) {
                    /* §6.576 自检：内存 vs 段文件到底对不对得上（stale 必须为 0） */
                    AIPartsVerify v = aip_parts_verify(a->brain);
                    printf("[自检] 有备份 %zu 个 / 还没写 delta %zu 个 / 段条数不一致 %zu 个 / 索引里的孤儿 %zu 个\n",
                           v.covered, v.nobackup, v.stale, v.orphan);
                    if (v.stale) printf("  ⚠ 有 %zu 个词的段和内存不一致 —— 先 `::parts delta` 再 detach\n", v.stale);
                } else if (!strncmp(sub, "stats", 5)) {
                    size_t l = 0, b = 0, r = 0, e = 0;
                    if (!pt) { printf("[分段统计] 还没 attach（没有索引）\n"); }
                    else {
                        aip_parts_stats(pt, &l, &b, &r, &e);
                        printf("[分段统计] 读回 %zu 段 / %zu 字节；内存里 %zu 段；换出过 %zu 次\n",
                               l, b, r, e);
                    }
                } else if (!strncmp(sub, "evict", 5)) {
                    if (!pt) { printf("[换出] 还没 attach\n"); }
                    else {
                        size_t keep = 0, skip = 0;
                        const char *kp = sub + 5;
                        while (*kp == ' ') kp++;
                        if (*kp) keep = (size_t)strtoul(kp, NULL, 10);
                        size_t ev = aip_parts_evict(a->brain, keep, &skip);
                        printf("[换出] 换出 %zu 段 / 跳过 %zu 段（脏的或磁盘上没有的不换）\n", ev, skip);
                    }
                } else {
                    printf("[用法] ::parts save|attach|delta|overlay|detach|stats|verify|evict|journal|replay\n");
                    printf("  save   [路径]   把每个有边的词写成一个段（默认 model.parts）\n");
                    printf("  attach [路径] [delta]  只读索引、装上按需读回的钩子（可顺带挂覆盖层）\n");
                    printf("  delta  [路径]   只把**自己改过**的段写出来（base 不动）\n");
                    printf("  overlay [路径]  挂一个 delta 覆盖层（自己改过的段优先）\n");
                    printf("  detach          把边交还给磁盘（内存里不再留）\n");
                    printf("  stats           读回段数/字节、内存驻留段数、换出次数\n");
                    printf("  verify          自检：内存 vs 段文件对不对得上（stale 必须是 0）\n");
                    printf("  evict N         换出到只剩 N 段（只换干净的）\n");
                    printf("  journal [路径]  把**自己改过**的关系事实按名字写成流水\n");
                    printf("  replay  [路径] [force|check]  照抄流水（默认本地优先：冲突不写，只报）\n");
                }
                continue;
            }
            /* §6.571 多智能体：开/列/切/看账（每个脑的池、账、parts 都是自己的） */
            case CMD_BRAIN: {
                const char *sp = strchr(cmd, ' ');
                const char *sub = sp ? sp + 1 : "";
                while (*sub == ' ') sub++;
                char sb[32] = {0};
                snprintf(sb, sizeof sb, "%s", sub);
                char *sp2 = strchr(sb, ' ');
                const char *arg = NULL;
                if (sp2) { *sp2 = 0; arg = sp2 + 1; while (*arg == ' ') arg++; }
                if (!strncmp(sb, "new", 3) && sb[3] == 0) {
                    int sloti = brain_alloc_slot();
                    size_t slot = sloti < 0 ? (size_t)-1 : (size_t)sloti;
                    if (sloti < 0) {
                        printf("[多脑] 最多同时 %d 个（现在 %zu 个）\n", AI_MAX_BRAINS, g_nbrains);
                    } else {
                        Agent *nb = agent_new(stdin_perceive, stdout_act, NULL);
                        if (nb) { nb->brain->tool_hook = toolcall_hook; nb->brain->curious_hook = aip_curious_hook; }
                        if (!nb) printf("[多脑] 建不出来（内存不够？）\n");
                        else {
                            nb->brain->rel_verify_hook = aip_rel_verify;
                            /* §6.572 `::brain new <模型文件>`：从盘上再开一个**独立**的脑
                             * （各自一份图；不是共享底层 —— 共享/差量还没做） */
                            if (arg && *arg) {
                                AI *m2 = ai_load_file(arg);
                                if (!m2) printf("[多脑] 读不到 %s（就当空白脑开了）\n", arg);
                                else {
                                    ai_free(nb->brain);
                                    nb->brain = m2;
                                    brain_install_loaded(m2);
                                    printf("[多脑] 从 %s 读了一份\n", arg);
                                }
                            }
                            g_brains[slot] = nb;
                            a = nb;
                            g_curbrain = slot;
                            printf("[多脑] 开了第 %zu 个（当前就是它）：%zu 个词 / %zu 条改动\n",
                                   g_nbrains, nb->brain->pool->count, ai_modlog_count(nb->brain));
                        }
                    }
                } else if (!strncmp(sb, "fork", 4) && sb[4] == 0) {
                    /* §6.581 **池级共享**：从第 N 个脑（默认当前）分出一个共享底层的脑。
                     * 共享什么、为什么只能共享这些（边数组存 `Token*` 所以不能共享），见 share.h 文件头。 */
                    size_t pi = g_curbrain;
                    if (arg && *arg) pi = (size_t)strtoul(arg, NULL, 10);
                    if (pi >= g_nbrains || !g_brains[pi]) printf("[多脑] 没有 #%zu\n", pi);
                    else {
                        int sloti = brain_alloc_slot();
                        if (sloti < 0) printf("[多脑] 最多同时 %d 个（现在 %zu 个）\n", AI_MAX_BRAINS, g_nbrains);
                        else {
                            AI *parent = g_brains[pi]->brain;
                            size_t bytes = ai_save_file(parent, ".aip_fork_tmp.bin");
                            AI *m2 = bytes ? ai_load_file(".aip_fork_tmp.bin") : NULL;
                            remove(".aip_fork_tmp.bin");
                            if (!m2) printf("[多脑] 分不出来（临时快照写/读失败）\n");
                            else {
                                Agent *nb = agent_new(stdin_perceive, stdout_act, NULL);
                                if (!nb) { ai_free(m2); printf("[多脑] 建不出来（内存不够？）\n"); }
                                else {
                                    ai_free(nb->brain);
                                    nb->brain = m2;
                                    brain_install_loaded(m2);
                                    /* §6.804 emb 惰性：fork 的语义是"共享底层 emb"，
                                     * 这里显式建一次（用户显式动作，代价可接受）；不建就共享到 0 个词。 */
                                    ai_embed_build(parent);   /* 源要有 emb；dst 未建也能直接共享 */
                                    size_t shared = pool_share_emb(nb->brain->pool, parent->pool);
                                    g_brains[sloti] = nb;
                                    a = nb;
                                    g_curbrain = (size_t)sloti;
                                    printf("[多脑] 从 #%zu 分出 #%d：共享了 %zu 个词的 emb（省 %zu 字节）\n",
                                           pi, sloti, shared, aip_buf_shared_bytes(EMB_DIM));
                                    if (!shared)
                                        printf("       （没共享成：两个图对不上或共享表满 —— 各自一份，不影响正确性）\n");
                                    printf("       （边**不共享**：边里存的是 Token*，跨池要重写 —— 见 share.h）\n");
                                }
                            }
                        }
                    }
                } else if (!strncmp(sb, "list", 4) && sb[4] == 0) {
                    printf("[多脑] %zu 个：\n", g_nbrains);
                    for (size_t i = 0; i < g_nbrains; ++i) {
                        if (!g_brains[i]) continue;
                        AI *b = g_brains[i] ? g_brains[i]->brain : NULL;
                        printf("  %c #%zu  %zu 词 / %zu 条改动%s\n", i == g_curbrain ? '*' : ' ', i,
                               b ? b->pool->count : 0, ai_modlog_count(b),
                               (b && b->pool && b->pool->part_load) ? " / 局部加载已挂" : "");
                    }
                } else if (!strncmp(sb, "use", 3) && sb[3] == 0) {
                    size_t k = arg ? (size_t)strtoul(arg, NULL, 10) : (size_t)-1;
                    if (k >= g_nbrains || !g_brains[k]) printf("[多脑] 说「::brain use N」，N 在 0..%zu 之间\n",
                                               g_nbrains ? g_nbrains - 1 : 0);
                    else {
                        brain_parts_release(a);   /* §6.600 切脑：先解挂分段（上下文绑定在旧池上）*/
                        a = g_brains[k]; g_curbrain = k;
                        printf("[多脑] 切到 #%zu\n", k);
                    }
                } else if (!strncmp(sb, "diff", 4) && sb[4] == 0) {
                    /* §6.572 `::brain diff A B`：**两本账各自改了什么**（按"图里的事实"比） */
                    size_t ia = (size_t)-1, ib = (size_t)-1;
                    if (arg) {
                        char tmp[64]; snprintf(tmp, sizeof tmp, "%s", arg);
                        char *sp3 = strchr(tmp, ' ');
                        if (sp3) { *sp3 = 0; ia = (size_t)strtoul(tmp, NULL, 10); ib = (size_t)strtoul(sp3 + 1, NULL, 10); }
                        else ia = (size_t)strtoul(tmp, NULL, 10);
                    }
                    if (ia == (size_t)-1 || ib == (size_t)-1 || ia >= g_nbrains || ib >= g_nbrains ||
                        !g_brains[ia] || !g_brains[ib]) {
                        /* §6.691 **空槽不是"没有这个号"**：`::brain drop` 会把槽置空、号还在
                         * （`brain_alloc_slot` 专门复用空槽）⇒ 这里必须判 NULL，
                         * 否则 `::brain diff` 顺着空指针解引用（扩量 fuzz 抓到过 segfault）*/
                        printf("[多脑] 说「::brain diff A B」（两个都写，0..%zu；空槽=已 drop）\n",
                               g_nbrains ? g_nbrains - 1 : 0);
                    } else {
                        AI *ba = g_brains[ia]->brain, *bb = g_brains[ib]->brain;
                        size_t only_a = 0, only_b = 0, shown = 0;
                        printf("[多脑] #%zu 与 #%zu 的差（按图里的事实比）\n", ia, ib);
                        /* A 有、B 没有 */
                        for (size_t i = 0; i < ba->pool->count && shown < 12; ++i) {
                            Token *x = ba->pool->tokens[i];
                            if (!x || !x->name || x->name[0] == '[' || x->is_garbage) continue;
                            Token *xb = pool_find(bb->pool, x->name);
                            for (size_t k = 0; k < x->count; ++k) {
                                const AssocEntry *e = &token_assocs_ro(x)[k];
                                if (!e->main || !e->main->name || e->main->name[0] == '[') continue;
                                if (!e->rel && !e->nrel) continue;
                                for (RelId r = 1; r <= REL_NEED; ++r) {
                                    int pos = (e->rel & REL_BIT(r)) != 0;
                                    int neg = (e->nrel & REL_BIT(r)) != 0;
                                    if (!pos && !neg) continue;
                                    Token *yb = xb ? pool_find(bb->pool, e->main->name) : NULL;
                                    int has = yb && (pos ? rel_direct(xb, r, yb) : rel_direct_neg(xb, r, yb));
                                    if (!has) {
                                        only_a++;
                                        if (shown < 12 && ia != ib) {
                                            printf("  只在 #%zu：%s %s%s %s\n", ia, x->name,
                                                   neg ? "不 " : "",
                                                   rel_name_of(ba, r) ? rel_name_of(ba, r) : "?", e->main->name);
                                            shown++;
                                        }
                                    }
                                    if (neg && pos) break;
                                }
                            }
                        }
                        /* B 有、A 没有（只数，不重复列 —— 上面已经列了 A 侧） */
                        for (size_t i = 0; i < bb->pool->count; ++i) {
                            Token *x = bb->pool->tokens[i];
                            if (!x || !x->name || x->name[0] == '[' || x->is_garbage) continue;
                            Token *xa = pool_find(ba->pool, x->name);
                            for (size_t k = 0; k < x->count; ++k) {
                                const AssocEntry *e = &token_assocs_ro(x)[k];
                                if (!e->main || !e->main->name || e->main->name[0] == '[') continue;
                                if (!e->rel && !e->nrel) continue;
                                for (RelId r = 1; r <= REL_NEED; ++r) {
                                    int pos = (e->rel & REL_BIT(r)) != 0;
                                    int neg = (e->nrel & REL_BIT(r)) != 0;
                                    if (!pos && !neg) continue;
                                    Token *ya = xa ? pool_find(ba->pool, e->main->name) : NULL;
                                    int has = ya && (pos ? rel_direct(xa, r, ya) : rel_direct_neg(xa, r, ya));
                                    if (!has) only_b++;
                                }
                            }
                        }
                        printf("  只在 #%zu 的：%zu 条；只在 #%zu 的：%zu 条\n", ia, only_a, ib, only_b);
                    }
                } else if (!strncmp(sb, "drop", 4) && sb[4] == 0) {
                    /* §6.578 关掉一个脑（把它占的内存还回去）；当前那个不能关 */
                    size_t k = arg ? (size_t)strtoul(arg, NULL, 10) : (size_t)-1;
                    if (k >= g_nbrains || !g_brains[k]) printf("[多脑] 没有 #%zu\n", k);
                    else if (k == g_curbrain) printf("[多脑] #%zu 是当前那个，先用 ::brain use 切走\n", k);
                    else {
                        /* §6.600 那个脑可能自己挂着 parts 上下文：先 close（读回边）再 free 池 */
                        if (g_brains[k]->parts) {
                            (void)aip_parts_close((AIParts *)g_brains[k]->parts);
                            g_brains[k]->parts = NULL;
                        }
                        agent_free(g_brains[k]);
                        g_brains[k] = NULL;
                        printf("[多脑] 关掉 #%zu（内存还回去了）\n", k);
                        /* 末尾的空槽收掉，免得 `list` 里留一堆洞 */
                        while (g_nbrains > 1 && !g_brains[g_nbrains - 1]) g_nbrains--;
                    }
                } else if (!strncmp(sb, "save", 4) && sb[4] == 0) {
                    /* §6.577 把**指定的那个脑**存盘（多脑时 `::save` 只存当前那个） */
                    size_t k = g_curbrain;
                    char fn[256] = {0};
                    if (arg) {
                        char tmp[256]; snprintf(tmp, sizeof tmp, "%s", arg);
                        char *sp3 = strchr(tmp, ' ');
                        if (sp3) {
                            *sp3 = 0;
                            k = (size_t)strtoul(tmp, NULL, 10);
                            sp3++;
                            while (*sp3 == ' ') sp3++;
                            snprintf(fn, sizeof fn, "%s", sp3);
                        }
                        else if (tmp[0] >= '0' && tmp[0] <= '9') k = (size_t)strtoul(tmp, NULL, 10);
                        else snprintf(fn, sizeof fn, "%s", tmp);
                    }
                    if (k >= g_nbrains || !g_brains[k]) printf("[多脑] 没有 #%zu（空槽=已 drop）\n", k);
                    else {
                        char def[64];
                        if (!fn[0]) { snprintf(def, sizeof def, "brain%zu.bin", k); snprintf(fn, sizeof fn, "%s", def); }
                        size_t bytes = ai_save_file(g_brains[k]->brain, fn);
                        if (bytes) printf("[多脑] #%zu 存到 %s（%zu 字节）\n", k, fn, bytes);
                        else printf("[多脑] #%zu 存不进去：%s\n", k, fn);
                    }
                } else if (!strncmp(sb, "mods", 4) && sb[4] == 0) {
                    size_t k = arg ? (size_t)strtoul(arg, NULL, 10) : g_curbrain;
                    if (k >= g_nbrains) printf("[多脑] 没有 #%zu\n", k);
                    else {
                        AI *b = g_brains[k]->brain;
                        size_t n = ai_modlog_count(b), shown = n < 10 ? n : 10;
                        printf("[#%zu 的改动 %zu 条]\n", k, n);
                        for (size_t i = 0; i < shown; ++i) {
                            const AIModEntry *e = ai_modlog_at(b, i);
                            if (!e) continue;
                            Token *ta = pool_token_by_id(b->pool, e->a_id);
                            /* b_id == 0 = 写这条账时宾语在本地还没这个词（§6.580 冲突未写）*/
                            Token *tb = e->b_id ? pool_token_by_id(b->pool, e->b_id) : NULL;
                            printf("  #%u %s  %s %s%s %s\n", e->seq,
                                   ai_modlog_kind_name(e->kind),
                                   ta && ta->name ? ta->name : "?", e->neg ? "不 " : "",
                                   e->rid ? (rel_name_of(b, e->rid) ? rel_name_of(b, e->rid) : "?") : "",
                                   tb && tb->name ? tb->name : "?");
                        }
                    }
                } else {
                    printf("[用法] ::brain new [模型]|fork [N]|list|use N|mods N|diff A B|save|drop\n");
                    printf("  new [模型] 再开一个脑（当前切到它；给了模型文件就从盘上读一份）\n");
                    printf("  fork [N] 从第 N 个脑（默认当前）分一个**共享底层**的脑：emb 共享，边不共享\n");
                    printf("  list     列出现在有几个、各多少词/多少条改动\n");
                    printf("  use N    切到第 N 个\n");
                    printf("  mods N   看第 N 个脑自己的改动账\n");
                    printf("  diff A B 两本账各自多了什么（按图里的事实比）\n");
                }
                continue;
            }
            /* §6.568 B 腿：**本机这具脑子**的改动账（多智能体时各看各的） */
            case CMD_MODS: {
                size_t n = ai_modlog_count(a->brain);
                size_t shown = n < 20 ? n : 20;
                printf("[本脑的改动 %zu 条%s]\n", n,
                       n > shown ? "（只列最近 20 条）" : "");
                for (size_t i = 0; i < shown; ++i) {
                    const AIModEntry *e = ai_modlog_at(a->brain, i);
                    if (!e) continue;
                    Token *ta = pool_token_by_id(a->brain->pool, e->a_id);
                    Token *tb = e->b_id ? pool_token_by_id(a->brain->pool, e->b_id) : NULL;
                    const char *kind = ai_modlog_kind_name(e->kind);
                    const char *anam = ta && ta->name ? ta->name : "?";
                    const char *why = "";
                    if (e->why_id) {
                        Token *tw = pool_token_by_id(a->brain->pool, e->why_id);
                        if (tw && tw->name) why = tw->name;
                    }
                    const char *bnam = tb && tb->name ? tb->name : "?";
                    /* §6.580 关系类动作 = 加关系/删关系/照抄/冲突未写/强行覆盖（都是三元组） */
                    if (e->kind == AIMOD_REL || e->kind == AIMOD_REL_DEL ||
                        e->kind == AIMOD_REL_COPY || e->kind == AIMOD_REL_CONFLICT ||
                        e->kind == AIMOD_REL_OVERRIDE) {
                        const char *rn = e->rid ? rel_name_of(a->brain, e->rid) : NULL;
                        printf("  #%u %s  %s %s%s %s  [%s]%s%s\n", e->seq, kind, anam,
                               e->neg ? "不 " : "", rn ? rn : "?", bnam,
                               ai_write_src_name((AiWriteSrc)e->src),
                               why[0] ? "  " : "", why);
                    } else {
                        printf("  #%u %s  %s → %s  [%s]%s%s\n", e->seq, kind, anam, bnam,
                               ai_write_src_name((AiWriteSrc)e->src),
                               why[0] ? "  " : "", why);
                    }
                }
                continue;
            }
            /* ---- 思维循环 ---- */
            case CMD_DELIB: {
                (void)think_of(a->brain);
                think_report(a->brain);
                continue;
            }
            case CMD_PENDING: {
                (void)think_of(a->brain);
                think_pending_report(a->brain);
                continue;
            }
            case CMD_THINKRUN: case CMD_THINKOUT: case CMD_THINKLEARN: case CMD_THINKCACHE: {
                const char *sp = strchr(cmd, ' ');
                const char *arg = sp ? sp + 1 : NULL;
                while (arg && *arg == ' ') arg++;
                int on = (arg && !strcmp(arg, "off")) ? 0 : 1;
                if (strncmp(cmd, "thinkrun", 8) == 0)        think_set_run(a->brain, on);
                else if (strncmp(cmd, "thinkout", 8) == 0)   think_set_out(a->brain, on);
                else if (strncmp(cmd, "thinkcache", 10) == 0) think_set_cache(a->brain, on);
                else                                        think_set_learn(a->brain, on);
                printf("[%s = %s]\n",
                       strncmp(cmd, "thinkrun", 8) == 0 ? "每轮想一遍" :
                       strncmp(cmd, "thinkout", 8) == 0 ? "思维接管输出" :
                       strncmp(cmd, "thinkcache", 10) == 0 ? "推理沉淀（想通了就记住）"
                                                          : "思维可改脑",
                       on ? "开" : "关");
                continue;
            }
            case CMD_THINKBUDGET: {
                const char *arg = (cmd[11] == ' ') ? cmd + 12 : NULL;
                while (arg && *arg == ' ') arg++;
                long v = arg ? strtol(arg, NULL, 10) : 0;
                if (v > 0) {
                    think_set_budget(a->brain, (size_t)v);
                    printf("[思维步数预算 = %ld（上限 %d）]\n", v, THINK_MAX_STEP);
                } else {
                    printf("[用法] ::thinkbudget <步数>（上限 %d）\n", THINK_MAX_STEP);
                }
                continue;
            }
            case CMD_THINKOBJ: {
                /* N1：看/切「思考对象」、当场复核。层里的实现在 think.h（think_obj_*）。 */
                Think *tt = think_of(a->brain);
                if (!tt) { printf("[思维还没起来]\n"); continue; }
                const char *arg = (cmd[8] == ' ') ? cmd + 9 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && !strcmp(arg, "on")) {
                    tt->obj_on = 1;
                    printf("[思考对象 = 开]这一轮之后产出 `[思考:N]`（内存对象，不存盘）。\n");
                    printf("  对象 = 目标 + 结构化步骤（derive.h 那套）+ 复核结果（der_verify，缺口数）。\n");
                    printf("  `::delib` 里会多一节「思考对象」；`::thinkobj verify` 能当场独立重推一遍。\n");
                    continue;
                }
                if (arg && !strcmp(arg, "off")) {
                    tt->obj_on = 0;
                    printf("[思考对象 = 关]（默认；关着时 trace / ::delib 与从前逐字节相同）\n");
                    continue;
                }
                if (arg && !strcmp(arg, "verify")) {
                    int gaps = think_obj_reverify(a->brain, tt);
                    if (gaps < 0) printf("[没得复核] 还没有对象（先 `::thinkobj on` 再想一轮）\n");
                    else printf("[当场复核] 把对象里的链**又独立重推了一遍**：缺口 %d%s\n",
                                gaps, gaps == 0 ? "（站得住）" : "（有缺口就不许当结论用）");
                    continue;
                }
                if (arg && *arg) { printf("[用法] ::thinkobj [on|off|verify]\n"); continue; }
                think_obj_print(a->brain, tt, "");
                continue;
            }
            case CMD_THINKREDO: {
                /* N3：回溯/在线修订的开关与状态（层里的实现在 think.h 的 think_redo_after_premise）。 */
                Think *tt = think_of(a->brain);
                if (!tt) { printf("[思维还没起来]\n"); continue; }
                const char *arg = (cmd[9] == ' ') ? cmd + 10 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && !strcmp(arg, "on"))       tt->redo_on = 1;
                else if (arg && !strcmp(arg, "off")) tt->redo_on = 0;
                else if (arg && *arg) { printf("[用法] ::thinkredo [on|off]\n"); continue; }
                printf("[回溯 + 在线修订 = %s]  退过 %zu 次（这一轮 %zu 次，上限 %d）\n",
                       tt->redo_on ? "开" : "关（默认）", tt->n_backtrack_total, tt->n_backtrack,
                       THINK_REDO_MAX);
                printf("  触发：`问前提` 那一手在这一步判定「前提没成立」⇒ 退回分支起点换一条；\n");
                printf("  痕迹：失败那一支留着 + 一条「回退：前提不成立」（::delib 里看得到）；\n");
                printf("  边界：**步数不退**（回溯的代价就是步数，不许突破预算）。\n");
                continue;
            }
            case CMD_IDLE: {
                /* N4：空闲思考的开关与状态（层里的实现在 think.h 的 think_idle）。 */
                Think *tt = think_of(a->brain);
                if (!tt) { printf("[思维还没起来]\n"); continue; }
                const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && !strcmp(arg, "on"))  { tt->idle_every = 1; }
                else if (arg && !strcmp(arg, "off")) { tt->idle_every = 0; }
                else if (arg && strncmp(arg, "every", 5) == 0) {
                    const char *v = arg + 5;
                    while (*v == ' ') v++;
                    long n = strtol(v, NULL, 10);
                    tt->idle_every = (n > 0) ? (int)n : 0;
                    if (n < 0) { printf("[用法] ::idle [on|off|every <N>]\n"); continue; }
                } else if (arg && *arg) { printf("[用法] ::idle [on|off|every <N>]\n"); continue; }
                printf("[空闲思考 = %s", tt->idle_every ? "开" : "关（默认）");
                if (tt->idle_every) printf("（每 %d 个 tick 最多一次）", tt->idle_every);
                printf("]  空闲想过 %zu 轮", tt->n_idle);
                if (tt->idle_note[0]) printf("；最近挑的是：%s", tt->idle_note);
                printf("\n");
                printf("  只在**没人说话的那一轮**跑（空输入）；只从 [自问:…] 里挑，**只读**：\n");
                printf("  不提议意图、不沉淀、不动图，也不进睡眠/巩固/衰减那些账。\n");
                printf("  想看它挑了啥：`::delib` 的痕里有一条「空闲思考：自己挑的」。\n");
                continue;
            }
            case CMD_NARRATE: {
                /* §6.141 叙事显形：看最近一次 / now 当场来一次。 */
                const char *arg = (cmd[7] == ' ') ? cmd + 8 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && !strcmp(arg, "now")) {
                    int got = ai_narrate_apply(a->brain);
                    if (got) printf("[叙事] 现在说一段（第 %zu 轮）：%s\n",
                                    a->brain->narr_last_turn, a->brain->narr_last);
                    else     printf("[叙事] 这次没串出来（时间线上还没有「在想什么」——多聊几轮再试）\n");
                } else if (arg && *arg) { printf("[用法] ::narrate [now]\n"); continue; }
                else {
                    printf("[叙事 = 每 %zu 轮一次]  累计 %zu 次\n",
                           a->brain->narrate_every, a->brain->n_narrations);
                    if (a->brain->narr_last[0])
                        printf("  最近一次（第 %zu 轮）：%s\n", a->brain->narr_last_turn,
                               a->brain->narr_last);
                    else
                        printf("  还没说过（周期性那条要 %zu 轮；想现在看就 `::narrate now`）\n",
                               a->brain->narrate_every);
                }
                continue;
            }
            case CMD_DIRTY: {
                /* §6.139 脏思考检查器：开关 + 状态。 */
                const char *arg = (cmd[5] == ' ') ? cmd + 6 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && !strcmp(arg, "on"))       a->brain->dirty_guard = 1;
                else if (arg && !strcmp(arg, "off")) a->brain->dirty_guard = 0;
                else if (arg && *arg) { printf("[用法] ::dirty [on|off]\n"); continue; }
                printf("[脏思考检查器 = %s]  截停过 %zu 次 / 共截掉 %zu 个词\n",
                       a->brain->dirty_guard ? "开（默认）" : "关", a->brain->n_dirty_stops,
                       a->brain->n_dirty_words);
                printf("  判据：① 同一个词连着 >= %d 次；② 连续两段完全相同的片段（周期 2~%d 个词）\n",
                       AI_DIRTY_RUN, AI_DIRTY_PERIOD);
                printf("  动作：**截停**（只截不改写）+ 痕里记一条 + 元认知提醒「输出在重复（脏思考）」\n");
                continue;
            }
            case CMD_SELFGOAL: {
                /* §6.129 目标自建：开关 + 状态 + `now` 立刻看一次。 */
                Think *tt = think_of(a->brain);
                if (!tt) { printf("[思维还没起来]\n"); continue; }
                const char *arg = (cmd[8] == ' ') ? cmd + 9 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && !strcmp(arg, "on"))       think_set_selfgoal(1);
                else if (arg && !strcmp(arg, "off")) think_set_selfgoal(0);
                else if (arg && !strcmp(arg, "now")) { tt->selfgoal_last = 0; tt->selfgoal_seen = 0; (void)think_selfgoal(a->brain); }
                else if (arg && *arg) { printf("[用法] ::selfgoal [on|off|now]\n"); continue; }
                printf("[目标自建 = %s]  自己立过 %zu 个\n",
                       think_selfgoal_on() ? "开" : "关（默认）", tt->n_selfmade);
                printf("  判据（两臂，都要边数 < %d，每 %d 个 tick 看一次）：\n",
                       AI_SELFGOAL_THIN, AI_SELFGOAL_EVERY);
                printf("    ① 没底：`recent_misses` >= %d（更具体；出厂模型上是死的，长会话才有）\n",
                       AI_SELFGOAL_MISSES);
                printf("    ② 常用但薄：命中合计 >= %d（实测出厂模型 84 个候选（阈值 32；8 时 252 个））\n",
                       AI_SELFGOAL_HITS);
                printf("  自跟：每轮重试 + ::idle 挑一条来想 + 够得着就问用户一句；\n");
                printf("  自闭：比立目标时多了边 ⇒ 想通（老路径 born_count=0 ⇒ 与原来逐比特相同）。\n");
                printf("  挂着的目标看 `::pending`（自己立的会标出来）。\n");
                continue;
            }
            /* ---- 微内核：自修改通道 ---- */
            case CMD_PREMISE: {
                /* 「逻辑知道这两个之间的前提符号节点是什么」——这一条就是那句话的实现。
                 * 前提符号节点是**普通符号节点**（联想照走），所以这里只回答它是谁。 */
                const char *arg = (cmd[7] == ' ') ? cmd + 8 : NULL;
                while (arg && *arg == ' ') arg++;
                char w1[64] = {0}, w2[64] = {0};
                if (!arg || sscanf(arg, "%63s %63s", w1, w2) != 2) {
                    printf("[用法] ::premise <A> <B>（问这两个之间的前提符号节点是什么）\n");
                    continue;
                }
                Token *A = pool_find(a->brain->pool, w1);
                Token *B = pool_find(a->brain->pool, w2);
                if (!A || !B) { printf("[找不到词：%s %s]\n", w1, w2); continue; }
                const Token *ps[8];
                int pol[8];
                size_t np = token_premises(A, B, ps, pol, 8);
                if (np == 0) {
                    printf("[%s 与 %s 之间没有前提]（直接连结，或压根不相连）\n", w1, w2);
                } else {
                    printf("[%s 与 %s 之间的前提符号节点：%zu 个]\n", w1, w2, np);
                    for (size_t i = 0; i < np; ++i) {
                        const Token *p = ps[i];
                        int ok = ai_premise_cond_ok(a->brain, p, pol[i]);
                        /* 说清**是靠哪一档**成立的：提到过 / 图上够得着 / 有据 */
                        const char *how = "没成立";
                        if (ok) {
                            int in_focus = 0;
                            for (size_t k = 0; k < a->brain->focus_n; ++k)
                                if (a->brain->focus_ring[k] == p) { in_focus = 1; break; }
                            if (in_focus)                        how = "成立（提到过）";
                            else if (ai_premise_wellfounded(a->brain, p)) how = "成立（够得着·有据）";
                            else                                 how = "成立（够得着）";
                        }
                        printf("    %s%s  （%s；普通符号节点：联想照走、::rel/::edges 都能正常处理它）\n",
                               pol[i] < 0 ? "前提不：" : "前提：",
                               p && p->name ? p->name : "?", how);
                    }
                }
                continue;
            }
            case CMD_NOTEPAD: {
                {   /* §6.103 草稿留痕：发送后另存一条 [草稿:…]（默认关） */
                    /* ⚠ `cmd` 不含 `::`："notepad draftkeep on" 里 cmd[7] 才是空格
                     * （第一版写成 cmd[8]/cmd+9 ⇒ 永远拿不到参数、只打用法）。 */
                    const char *aa = (cmd[7] == ' ') ? cmd + 8 : NULL;
                    while (aa && *aa == ' ') aa++;
                    if (aa && strncmp(aa, "draftkeep", 9) == 0) {
                        const char *v = aa + 9;
                        while (*v == ' ') v++;
                        if (!strcmp(v, "on"))       a->brain->draft_keep = 1;
                        else if (!strcmp(v, "off")) a->brain->draft_keep = 0;
                        else if (*v) { printf("[用法] ::notepad draftkeep on|off\n"); continue; }
                        printf("[草稿留痕 = %s]（%s）\n", a->brain->draft_keep ? "开" : "关（默认）",
                               a->brain->draft_keep ? "发送后把刚发的那句另存成 `[草稿:…]` 节点（持久可查）"
                                                    : "草稿区发送后就没了（今天的行为）");
                        continue;
                    }
                }
                /* 注意：`cmd` 已经剥掉 `::`（见主循环），所以下标按 "notepad"=7 算 */
                const char *arg = (cmd[7] == ' ') ? cmd + 8 : NULL;
                while (arg && *arg == ' ') arg++;
                Think *t = think_of(a->brain);
                if (arg && !strncmp(arg, "mid", 3) && (arg[3] == 0 || arg[3] == ' ')) {
                    /* N2：**轮中**打草稿（中间步也写进草稿区）—— 单独一个开关，默认关 */
                    const char *v = arg + 3;
                    while (*v == ' ') v++;
                    if (!strcmp(v, "on"))       t->draft_mid = 1;
                    else if (!strcmp(v, "off")) t->draft_mid = 0;
                    else if (*v) { printf("[用法] ::notepad mid on|off\n"); continue; }
                    printf("[轮中打草稿 = %s]（%s）\n",
                           t->draft_mid ? "开" : "关（默认）",
                           t->draft_mid ? "思考的中间步也写进草稿区（走受审通道，一轮最多 3 行）"
                                        : "草稿只在轮末由「AI 自己用记事本」那一手写");
                    printf("  前提：::patch mount 记事本（没挂补丁时一行都不写）；AIP_DRAFTMID=1 也能开\n");
                    continue;
                }
                if (arg && *arg) {
                    if (!strcmp(arg, "off"))       t->notepad = 0;
                    else if (!strcmp(arg, "on"))   t->notepad = 1;
                    else if (!strcmp(arg, "hold")) t->notepad = 2;
                    else { printf("[用法] ::notepad off|on|hold｜::notepad mid on|off\n"); continue; }
                }
                printf("[AI 自己用记事本 = %s]\n",
                       t->notepad == 0 ? "关（默认）" : t->notepad == 1 ? "开：有结论就写草稿并发送"
                                                                      : "hold：没结论就按住不说");
                printf("  前提：::patch mount 记事本（没挂补丁时它什么都不做）\n");
                printf("  %s\n", t->notepad ? "它会走受审通道调用 记事本 的操作（::delib 里有痕）"
                                            : "只留在 ::delib 的痕上，不改输出");
                printf("[轮中打草稿 = %s]  这一层管「一边想一边写」：思考的中间步也进草稿区（N2）\n",
                       t->draft_mid ? "开" : "关（默认）");
                if (t->n_draft_total) printf("  累计写过 %zu 行（::patch op 记事本 读 看草稿）\n",
                                             t->n_draft_total);
                continue;
            }
            case CMD_PREMISEOUT: {
                const char *arg = (cmd[10] == ' ') ? cmd + 11 : NULL;
                while (arg && *arg == ' ') arg++;
                Think *t = think_of(a->brain);
                if (arg && *arg) {
                    if (strcmp(arg, "on") == 0) t->premise_out_on = 1;
                    else if (strcmp(arg, "off") == 0) t->premise_out_on = 0;
                    else { printf("[用法] ::premiseout on|off\n"); continue; }
                }
                printf("[前提说明进答复 = %s]（%s）\n",
                       t->premise_out_on ? "开（默认）" : "关",
                       t->premise_out_on
                           ? "有连结因前提没成立而没用时，会在回答后面追加一句说明"
                           : "只留在 ::delib 的痕上，不改回答");
                printf("  量过的：tests/premiseout_ab.sh（8 套行为看护，开/关两遍 → 0/8 变）\n");
                continue;
            }
            case CMD_OP: {
                /* 符号节点行为（图操作）：一张 TOKEN_OPS[] 表，表里的展开函数只产出
                 * ModIntent，逐条走「审查 → 记账 → 应用 → 审计」——
                 * 和自修改同一条路，所以「符号节点有行为」并不等于绕过安全内核。 */
                const char *arg = (cmd[2] == ' ') ? cmd + 3 : NULL;
                while (arg && *arg == ' ') arg++;
                if (!arg || !*arg) {
                    printf("[符号节点行为（图操作）：%zu 条]\n", token_op_count());
                    for (size_t i = 0; TOKEN_OPS[i].name; ++i)
                        printf("  ::op %-12s %-22s %s\n", TOKEN_OPS[i].name,
                               TOKEN_OPS[i].shape, TOKEN_OPS[i].help);
                    size_t ntemp = 0;
                    for (size_t i = 0; i < a->brain->pool->count; ++i)
                        if (token_is_temp(a->brain->pool->tokens[i]) &&
                            !a->brain->pool->tokens[i]->is_garbage) ntemp++;
                    printf("  当前未回收的临时符号节点：%zu 个（不存盘；::op 回收临时 清理）\n", ntemp);
                    continue;
                }
                /* 9 格 = 操作名 + **8 个参数**（表里 max_args 最大是 6：`加断言`/`调用补丁`）——
                 * 原来是 `args[4]`（操作名 + 最多 3 个参数），于是"声明 6 个参数"的 `调用补丁`
                 * 从 CLI **永远够不着**（实测：`::op 加断言 a b c d` 报"参数不对"）。 */
                char *args[9] = {NULL};
                size_t nargs = 0;
                char tmp[256];
                snprintf(tmp, sizeof tmp, "%s", arg);
                for (char *q = tmp; *q && nargs < 9; ) {
                    while (*q == ' ' || *q == '\t') q++;
                    if (!*q) break;
                    args[nargs++] = q;
                    while (*q && *q != ' ' && *q != '\t') q++;
                    if (*q) *q++ = 0;
                }
                char onote[240];
                int got = token_op_run(a->brain, args[0], args + 1, nargs ? nargs - 1 : 0,
                                       onote, sizeof onote);
                if (got < 0) printf("[行为没跑成] %s\n", onote);
                else         printf("[行为 %s] %s\n", args[0], onote);
                continue;
            }
            case CMD_MOD: {
                const char *arg = (cmd[3] == ' ') ? cmd + 4 : NULL;
                while (arg && *arg == ' ') arg++;
                if (!arg || !*arg) { (void)micro_of(a->brain); micro_report(a->brain); continue; }
                /* ::mod try …：手动提一条意图，走同一条审查/应用路径。
                 * 这是**调试入口**，不是自修改（自修改必须是系统自己提的）。 */
                if (strncmp(arg, "try", 3) == 0 && (arg[3] == 0 || arg[3] == ' ')) {
                    const char *rest = arg + 3;
                    while (*rest == ' ') rest++;
                    char op[16] = {0}, x[40] = {0}, y[40] = {0}, z[40] = {0};
                    int nn = sscanf(rest, "%15s %39s %39s %39s", op, x, y, z);
                    if (nn < 2) {
                        printf("[用法] ::mod try 加边 <A> <B> | 加符号节点 <名字> [<连回>] | "
                               "打关系 <A> <关系> <B> | 删边 <A> <B> | 强化 <A> <B>\n");
                        continue;
                    }
                    ModIntent in;
                    memset(&in, 0, sizeof in);
                    Token *A = x[0] ? pool_token_intern(a->brain->pool, x) : NULL;
                    Token *B = y[0] ? pool_token_intern(a->brain->pool, y) : NULL;
                    Token *C = z[0] ? pool_token_intern(a->brain->pool, z) : NULL;
                    int bad = 0;
                    if (!strcmp(op, "加边") || !strcmp(op, "add")) {
                        in.type = MOD_ADD_ASSOC; in.target = A; in.main = B;
                    } else if (!strcmp(op, "删边") || !strcmp(op, "del")) {
                        in.type = MOD_REMOVE_ASSOC; in.target = A; in.main = B;
                    } else if (!strcmp(op, "强化") || !strcmp(op, "bump")) {
                        in.type = MOD_BUMP_HITS; in.target = A; in.main = B; in.bump = REL_BOOST;
                    } else if (!strcmp(op, "加符号节点") || !strcmp(op, "加Token") ||
                               !strcmp(op, "addtok")) {   /* 老说法照收（术语改了，命令词不废） */
                        in.type = MOD_ADD_TOKEN; in.target = B;
                        snprintf(in.name, sizeof in.name, "%s", x);
                    } else if (!strcmp(op, "打关系") || !strcmp(op, "rel")) {
                        const RelDef *rd = rel_by_name(y);
                        if (!rd) { printf("[没有这个关系：%s（::rel 看词表）]\n", y); continue; }
                        in.type = MOD_TAG_REL; in.target = A; in.main = C; in.rel_id = rd->id;
                    } else {
                        bad = 1;
                    }
                    if (bad) {
                        printf("[用法] ::mod try 加边 <A> <B> | 加符号节点 <名字> [<连回>] | "
                               "打关系 <A> <关系> <B> | 删边 <A> <B> | 强化 <A> <B>\n");
                        continue;
                    }
                    safety_step_begin(a->brain);      /* 一条命令算一步 */
                    char note[128];
                    SafeReason r = micro_try(a->brain, &in, note, sizeof note);
                    if (r == SAFE_OK)
                        printf("[手动意图已应用] %s %s\n", micro_mod_type_name(in.type), note);
                    else
                        printf("[手动意图被拒] %s —— %s\n", micro_mod_type_name(in.type),
                               SAFE_REASON_NAME[r]);
                    continue;
                }
                char sub[16] = {0}, val[16] = {0};
                int nf = sscanf(arg, "%15s %15s", sub, val);
                if (nf < 1) { printf("[用法] ::mod [on|off] | ::mod coact|gap|prune|cond [on|off]\n"); continue; }
                if (!strcmp(sub, "on") || !strcmp(sub, "off")) {
                    int on = !strcmp(sub, "on");
                    micro_set_mod(a->brain, on);
                    printf("[自修改通道 = %s]\n", on ? "开" : "关");
                } else if (!strcmp(sub, "coact") || !strcmp(sub, "gap") || !strcmp(sub, "prune") ||
                           !strcmp(sub, "cond")) {
                    if (val[0] && strcmp(val, "on") && strcmp(val, "off")) {
                        printf("[用法] ::mod %s [on|off]\n", sub);
                        continue;
                    }
                    int on = !val[0] || !strcmp(val, "on");
                    micro_set_detector(a->brain, sub, on);
                    printf("[检测器 %s = %s]\n", sub, on ? "开" : "关");
                } else {
                    printf("[用法] ::mod [on|off] | ::mod coact|gap|prune|cond [on|off]\n");
                }
                continue;
            }
            /* ---- 微内核：安全内核 ---- */
            case CMD_SAFE: {
                const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;
                while (arg && *arg == ' ') arg++;
                if (!arg || !*arg) { (void)micro_of(a->brain); safety_report(a->brain); continue; }
                char sub[16] = {0}, val[16] = {0};
                int nf = sscanf(arg, "%15s %15s", sub, val);
                if (nf < 1) { printf("[用法] ::safe [on|off|reset|freeze on|off|newtoken on|off|remove on|off|route on|off]\n"); continue; }
                if (!strcmp(sub, "on") || !strcmp(sub, "off")) {
                    int on = !strcmp(sub, "on");
                    safety_set(a->brain, "mod", on);
                    printf("[安全内核总闸 = %s（关 = 一律拒绝自修改）]\n", on ? "开" : "关");
                } else if (!strcmp(sub, "reset")) {
                    safety_reset(a->brain);
                    printf("[安全内核：已解冻并清空本步预算与关小状态]\n");
                } else if (!strcmp(sub, "route")) {
                    /* 统一写入通道：把**知识类**写入（关系事实）与**非观测**的共现写入
                     * （[时刻:] 链 / 内部对话 / 想象）改成走受审通道。
                     * 默认关 —— 观测直写是正常路径；打开是"让内核看住这些写入"。
                     * **感知共现（ai_learn_pair）刻意不路由**：它带 hits/pattern/topic
                     * 这些观测细节，转成意图会丢信息（§6.55 K6）。 */
                    if (val[0] && strcmp(val, "on") && strcmp(val, "off")) {
                        printf("[用法] ::safe route on|off\n");
                        continue;
                    }
                    int on = !strcmp(val, "on");
                    (void)micro_set_route(a->brain, on);
                    printf("[统一写入通道 路由 = %s]\n",
                           on ? "开（关系事实 + 非观测共现写入走受审通道；感知共现仍直写）"
                              : "关（都直写 —— 与今天逐字节相同）");
                    continue;
                } else if (!strcmp(sub, "freeze")) {
                    if (val[0] && strcmp(val, "on") && strcmp(val, "off")) { printf("[用法] ::safe freeze on|off\n"); continue; }
                    int on = !val[0] || !strcmp(val, "on");
                    safety_set(a->brain, "freeze", on);
                    printf("[冻结 = %s]\n", on ? "是（一律拒绝）" : "否");
                } else if (!strcmp(sub, "newtoken") || !strcmp(sub, "remove")) {
                    if (val[0] && strcmp(val, "on") && strcmp(val, "off")) { printf("[用法] ::safe %s on|off\n", sub); continue; }
                    int on = !val[0] || !strcmp(val, "on");
                    safety_set(a->brain, sub, on);
                    printf("[%s = %s]\n", !strcmp(sub, "newtoken") ? "造新符号节点" : "删边", on ? "允许" : "禁止");
                } else {
                    printf("[用法] ::safe [on|off|reset|freeze on|off|newtoken on|off|remove on|off]\n");
                }
                continue;
            }
            /* ---- 微内核：补丁注册表 ---- */
            case CMD_PATCH: {
                const char *arg = (cmd[5] == ' ') ? cmd + 6 : NULL;
                while (arg && *arg == ' ') arg++;
                if (!arg || !*arg) { (void)micro_of(a->brain); patch_report(a->brain); continue; }
                char sub[16] = {0}, name[32] = {0};
                int nf = sscanf(arg, "%15s %31s", sub, name);
                if (nf >= 1 && !strcmp(sub, "list")) { patch_list_builtin(); continue; }
                if (nf < 2) { printf("[用法] ::patch [mount|unmount|on|off <名字>|op <名字> <操作> [参数…]] | ::patch list\n"); continue; }
                if (!strcmp(sub, "op")) {
                    /* 人工/测试入口：::patch op 记事本 写 你好 —— 和 AI 自己走
                     * 「调用补丁」行为是同一条路（同一个 op 派发器）。 */
                    char rest[512];
                    snprintf(rest, sizeof rest, "%s", arg + strlen(sub));
                    char *sp = rest;
                    while (*sp == ' ') sp++;
                    char *pn = strtok(sp, " ");
                    char *opn = pn ? strtok(NULL, " ") : NULL;
                    if (!pn || !opn) { printf("[用法] ::patch op <补丁> <操作> [参数…]\n"); continue; }
                    /* 参数按空格切，但 **双引号里算一个**（这样 `改发言 "猫 跑" 走`
                     * 才能替换带空格的串 —— 以前单符号节点的限制就在这儿）。 */
                    char *argv[6];
                    size_t an = 0;
                    {
                        char *q = strtok(NULL, "");
                        while (q && an < 6) {
                            while (*q == ' ') q++;
                            if (!*q) break;
                            if (*q == '"') {
                                q++;
                                char *close = strchr(q, '"');
                                if (close) *close = 0;
                                argv[an++] = q;
                                q = close ? close + 1 : NULL;
                            } else {
                                char *sp = strchr(q, ' ');
                                if (sp) *sp = 0;
                                argv[an++] = q;
                                q = sp ? sp + 1 : NULL;
                            }
                        }
                    }
                    char rep[200];
                    int rc = patch_op_call_by_name(a->brain, pn, opn, argv, an, rep, sizeof rep);
                    if (rc < 0) printf("[补丁 %s 不认这个操作，或没挂着：%s]\n", pn, opn);
                    else        printf("[补丁 %s.%s] %s\n", pn, opn, rep[0] ? rep : "ok");
                    continue;
                }
                if (!strcmp(sub, "mount")) {
                    int rc = patch_mount_builtin(a->brain, name);
                    if (rc == 0)       printf("[已挂载补丁 %s]\n", name);
                    else if (rc == -2) printf("[%s 已经挂着了]\n", name);
                    else               printf("[没有这个补丁：%s（::patch list 看可用）]\n", name);
                } else if (!strcmp(sub, "unmount")) {
                    if (patch_unmount_by_name(a->brain, name) == 0) printf("[已卸载补丁 %s]\n", name);
                    else printf("[没有挂载 %s]\n", name);
                } else if (!strcmp(sub, "on") || !strcmp(sub, "off")) {
                    int on = !strcmp(sub, "on");
                    if (patch_set_enabled(a->brain, name, on) == 0)
                        printf("[补丁 %s = %s]\n", name, on ? "启用" : "停用");
                    else printf("[没有挂载 %s]\n", name);
                } else {
                    printf("[用法] ::patch [mount|unmount|on|off <名字>] | ::patch list\n");
                }
                continue;
            }
            case CMD_FINGERPRINT: {
                size_t na = 0;
                for (size_t i = 0; i < a->brain->pool->count; ++i)
                    na += a->brain->pool->tokens[i]->count;
                printf("[指纹] %016llx  tick=%llu 符号节点=%zu 边=%zu 已学=%zu 轮次=%zu\n",
                       (unsigned long long)state_fingerprint(a->brain),
                       (unsigned long long)a->brain->pool->current_tick,
                       a->brain->pool->count, na, a->brain->n_learned, a->brain->turns);
                fingerprint_dims(a->brain);
                continue;
            }
            case CMD_FPALL: { fingerprint_all(a->brain); continue; }
            case CMD_FPONE: {
                const char *arg = (cmd[5] == ' ') ? cmd + 6 : NULL;
                while (arg && *arg == ' ') arg++;
                if (!arg || !*arg) { printf("[用法] ::fpone <词>\n"); continue; }
                const Token *t = find_token_const(a->brain->pool, arg);
                if (!t) { printf("[没有 %s]\n", arg); continue; }
                printf("[%s] count=%zu cap=%zu next_seq=%u\n", arg, t->count, t->cap, t->next_seq);
                for (size_t j = 0; j < t->count; ++j) {
                    const AssocEntry *e = &token_assocs_ro(t)[j];
                    printf("  E%zu main=%s act=%s hits=%u seq=%u mem=%u bt=%llu lt=%llu",
                           j, e->main ? e->main->name : "-",
                           e->action ? e->action->name : "-", e->hits, e->seq,
                           (unsigned)e->mem_state,
                           (unsigned long long)e->birth_tick,
                           (unsigned long long)e->last_touch_tick);
                    printf("\n");
                }
                continue;
            }
            case CMD_PAIRS: {
                size_t top = 12;
                const char *arg = (cmd[5] == ' ') ? cmd + 6 : NULL;
                if (arg) { long v = strtol(arg, NULL, 10); if (v > 0 && v < 10000) top = (size_t)v; }
                printf("[整句库 %zu 对]\n", a->brain->pairs_n);
                for (size_t i = 0; i < a->brain->pairs_n && i < top; ++i) {
                    const AISentPair *p = &a->brain->pairs[i];
                    printf("  %zu [话题%u] IN:", i, (unsigned)p->topic);
                    for (size_t k = 0; k < p->in_n; ++k)
                        printf(" %s", p->in[k] ? p->in[k]->name : "?");
                    printf("   OUT:");
                    for (size_t k = 0; k < p->out_n; ++k)
                        printf(" %s", p->out[k] ? p->out[k]->name : "?");
                    printf("\n");
                }
                continue;
            }
            case CMD_TOPICS: {
                for (uint8_t t = 0; t < AI_MAX_TOPICS; ++t) {
                    if (a->brain->topics[t].n == 0) continue;
                    printf("话题 %u: %zu 个词  例:", (unsigned)t, a->brain->topics[t].n);
                    for (size_t k = 0; k < a->brain->topics[t].n && k < 8; ++k)
                        printf(" %s", a->brain->topics[t].seen[k]->name);
                    printf("\n");
                }
                printf("当前锁定话题 = %u\n", (unsigned)a->brain->cur_topic);
                continue;
            }
            case CMD_FRAMES: {
                FrameSet *fs = (FrameSet *)a->brain->frames;
                if (!fs) { printf("[没有帧库]\n"); continue; }
                printf("[帧库 %zu 个]  帧生成次数=%zu\n", fs->n_fr, a->brain->n_frames);
                for (size_t i = 0; i < fs->n_fr; ++i) {
                    Frame *fr = &fs->fr[i];
                    printf("  %-14s 问法=%zu 回复=%zu", fr->name,
                           fr->ask.n_tmpl, fr->ans.n_tmpl);
                    for (size_t k = 0; k < fr->n_slot; ++k)
                        printf("  <%s>允许%zu", fr->slot[k].name, fr->slot[k].n_fill);
                    printf("\n");
                }
                continue;
            }
            case CMD_PRIMS: { cmd_prims(a->brain); continue; }
            case CMD_PROC: { cmd_proc(a->brain, cmd); continue; }
            case CMD_GC: { ai_gc(a->brain); ai_stats(a->brain); continue; }
            case CMD_SAVE: {
                const char *path = (cmd[4] == ' ') ? cmd + 5 : model_path;
                while (*path == ' ') path++;
                if (!*path) path = model_path;
                size_t sz = ai_save_file(a->brain, path);
                if (sz) printf("[已保存 %zu 字节 → %s]\n", sz, path);
                else    printf("[保存失败 → %s]\n", path);
                continue;
            }
            case CMD_LOAD: {
                const char *path = (cmd[4] == ' ') ? cmd + 5 : model_path;
                while (*path == ' ') path++;
                if (!*path) path = model_path;
                AI *m = ai_load_file(path);
                if (m) {
                    brain_parts_release(a);   /* §6.600 旧脑的 parts 上下文先关掉（否则悬垂） */
                    ai_free(a->brain);
                    a->brain = m;
                    brain_install_loaded(m);   /* §6.520 换脑：钩子/迁移视图/外壳/单位/说法层/独占声明 */
                    printf("[已加载模型 %s]\n", path);
                    ai_stats(a->brain);
                } else {
                    /* §6.187 **失败要说清是哪一种**：上一轮我拿一个载入失败的存档试
                     * `::load`，输出里先看到启动时那句「[已加载模型 model.bin]」，
                     * 差点以为"::load 静默退回默认模型"（其实失败那行在后面）。
                     * 两种失败原因分开说，省得下一个人再误判。 */
                    if (!file_exists(path))
                        printf("[加载失败 %s：文件不存在（还在用原来的模型）]\n", path);
                    else
                        printf("[加载失败 %s：格式不认识或内容损坏（版本/字节对不上）——"
                               "还在用原来的模型]\n", path);
                }
                continue;
            }
            case CMD_BATCH: {
                const char *path = (cmd[5] == ' ') ? cmd + 6 : NULL;
                while (path && *path == ' ') path++;
                if (!path || !*path) { printf("[用法] ::batch <语料文件> [间隔]\n"); continue; }
                char tmp[1024];
                snprintf(tmp, sizeof tmp, "%s", path);
                size_t iv = interval;
                char *sp = strchr(tmp, ' ');
                if (sp) { *sp = 0; long v = strtol(sp + 1, NULL, 10); if (v > 0) iv = (size_t)v; }
                train_corpus_batch(a->brain, tmp, iv);
                ai_stats(a->brain);
                continue;
            }
            case CMD_TRAIN: {
                const char *path = (cmd[5] == ' ') ? cmd + 6 : NULL;
                while (path && *path == ' ') path++;
                if (!path || !*path) { printf("[用法] ::train <语料文件>\n"); continue; }
                size_t n = train_on_corpus(a->brain, path);
                printf("[继续训练 %zu 行]\n", n);
                ai_stats(a->brain);
                continue;
            }
            case CMD_FREE: {
                const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;
                while (arg && *arg == ' ') arg++;
                cmd_free(a->brain, arg);
                continue;
            }
            case CMD_WALK: {
                const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && *arg) {
                    if (strcmp(arg, "on") == 0) a->brain->walk_output = 1;
                    else if (strcmp(arg, "off") == 0) a->brain->walk_output = 0;
                    else if (strncmp(arg, "cache", 5) == 0) {
                        /* ①f 缓存参与自由联想（默认关）：缓存（推出来沉淀的）作为**最后一档** */
                        const char *v = arg + 5;
                        while (*v == ' ') v++;
                        if (strcmp(v, "on") == 0) a->brain->cache_walk = 1;
                        else if (strcmp(v, "off") == 0) a->brain->cache_walk = 0;
                        else if (*v) { printf("[用法] ::walk cache on|off\n"); continue; }
                        printf("[缓存参与自由联想 = %s]（%s）\n",
                               a->brain->cache_walk ? "开" : "关（默认）",
                               a->brain->cache_walk
                                   ? "走边的顺序里多了**最后一档**：推出来沉淀的边（可能已过时）"
                                   : "按构造进不了联想（缓存不在 role 顺序里）");
                        continue;
                    }
                    else { printf("[用法] ::walk on|off｜::walk cache on|off\n"); continue; }
                }
                printf("[联想直接输出 = %s]；[缓存参与自由联想 = %s]\n",
                       a->brain->walk_output ? "开（输出会是关联链的产物）" : "关（默认：只做内部思考）",
                       a->brain->cache_walk ? "开" : "关（默认）");
                continue;
            }
            case CMD_FRAMEGATE: {
                const char *arg = (cmd[9] == ' ') ? cmd + 10 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && *arg) {
                    if (strcmp(arg, "on") == 0) a->brain->assoc_slot_off = 0;
                    else if (strcmp(arg, "off") == 0) a->brain->assoc_slot_off = 1;
                    else { printf("[用法] ::framegate on|off\n"); continue; }
                }
                printf("[帧读关联链产物 = %s]（放行次数 %zu）\n",
                       a->brain->assoc_slot_off
                           ? "关（槽位只认 frames.txt 白名单）"
                           : "开（默认：白名单外的词按关联链证据放行）",
                       a->brain->n_frame_assoc);
                continue;
            }
            case CMD_COIN: {
                const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && *arg) {
                    if (strcmp(arg, "on") == 0) a->brain->coin_off = 0;
                    else if (strcmp(arg, "off") == 0) a->brain->coin_off = 1;
                    else { printf("[用法] ::coin on|off\n"); continue; }
                }
                printf("[现场造词 = %s]（已造出 %zu 个）\n",
                       a->brain->coin_off
                           ? "关（槽位取值不认识的复合词就按字拆）"
                           : "开（默认：把「火锅」这种没见过的词造成符号节点并现场接线）",
                       a->brain->n_coined);
                continue;
            }
            case CMD_SEG: {
                const char *arg = (cmd[3] == ' ') ? cmd + 4 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && *arg) {
                    if (strcmp(arg, "on") == 0) a->brain->seg_off = 0;
                    else if (strcmp(arg, "off") == 0) a->brain->seg_off = 1;
                    else if (strcmp(arg, "sliding") == 0) a->brain->seg_sliding = 1;
                    else if (strcmp(arg, "greedy") == 0) a->brain->seg_sliding = 0;
                    else { printf("[用法] ::seg on|off|sliding|greedy\n"); continue; }
                }
                printf("[分词 = %s]（AIP_SEG=1 / ::seg sliding 开；greedy 是旧的最长匹配）\n",
                       a->brain->seg_sliding ? "滑动联想" : "最长匹配");
                printf("[切词修正] 合并 %d 次 / 拆开 %d 次（解析失败时自动重切）\n",
                       a->brain->n_reseg_merge, a->brain->n_reseg_split);
                printf("[换切分找帧 = %s]（拆解 %zu 次 / 合并 %zu 次）\n",
                       a->brain->seg_off ? "关（只用切词器那一版切分）"
                                         : "开（默认：主切分不中时试拆解/合并）",
                       a->brain->n_split, a->brain->n_merge);
                continue;
            }
            case CMD_SELF: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                self_do(a, arg ? arg : "status");
                continue;
            }
            case CMD_SELFTEST: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                selftest_run(a, arg && !strncmp(arg, "repair", 6));
                continue;
            }
            case CMD_INDUCE: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                induce_cmd(a->brain, arg ? arg : "");
                continue;
            }
            case CMD_RELDYN: {
                int lim = (carg && *carg) ? atoi(carg) : 12;
                reldyn_run(a->brain, lim);
                continue;
            }
            case CMD_SISPLIT: {
                sisplit_run(a->brain, carg && *carg ? carg : NULL);
                continue;
            }
            case CMD_ROLECHECK: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                rolecheck_cmd(a->brain, arg ? arg : "");
                continue;
            }
            case CMD_EFFECT: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                effect_cmd(a->brain, arg ? arg : "");
                continue;
            }
            case CMD_RELBEH: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                relbeh_show(a->brain, arg ? arg : "");
                continue;
            }
            case CMD_GLEARN: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                ilb_install();
                il_sdr_install(sdr_active_hook);
                learn_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GSDR: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                sdr_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GRES: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                res_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GSLD: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                sld_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GHORN: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                hn_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GFOL: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                fol_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GTSEARCH: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                tsearch_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GNAT: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                nat_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GGRAMMAR: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                grammar_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GLIST: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                list_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GMACHINE: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                mc_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GREL11: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                release11_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GANYTIME: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                anytime_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GIMPROVE: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                selfimprove_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GSELF: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                selfdesc_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GTERM: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                term_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GTRANSFER: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                gtransfer_cmd(arg ? arg : "");
                continue;
            }
            case CMD_ULAB: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                lab_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GUNIFY: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                ug_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GEMERGE: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                emerge_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GPLAN: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                gplan_cmd(arg ? arg : "");
                continue;
            }
            case CMD_UPROVE: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                uprove_cmd(arg ? arg : "");
                continue;
            }
            case CMD_UTERM: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                uterm_cmd(arg ? arg : "");
                continue;
            }
            case CMD_V12CON: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                v12con_cmd(arg ? arg : "");
                continue;
            }
            case CMD_V12TOOL: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                v12tool_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GQUAD: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                quad_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GNEED: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                need_cmd(arg ? arg : "");
                continue;
            }
            case CMD_INTROSPECT: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                introspect_cmd(arg ? arg : "");
                continue;
            }
            case CMD_MIND:
            case CMD_DID:
            case CMD_TRACE: {
                const char *nm = cmd;
                while (*nm == ':') nm++;
                if (strncmp(nm, "mind", 4) == 0) introspect_cmd("mind");
                else if (strncmp(nm, "did", 3) == 0) introspect_cmd("did");
                else introspect_cmd("trace");
                continue;
            }
            case CMD_GBRIDGE: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                gbridge_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GMIGRATE: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                gmigrate_cmd(a->brain->pool, arg ? arg : "");
                continue;
            }
            case CMD_GUTM: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                utm_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GGENERAL: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                general_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GMETA: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                if (arg && strncmp(arg, "run ", 4) == 0) {
                    const char *p = arg + 4;
                    if (strncmp(p, "algebra", 7) == 0) { printf("[gmeta] exec=algebra source=gmeta\n"); quad_cmd("derive"); }
                    else if (strncmp(p, "term ", 5) == 0) {
                        char sub[600]; snprintf(sub, sizeof sub, "typecheck %s", p + 5);
                        printf("[gmeta] exec=term source=gmeta\n"); uterm_cmd(sub);
                    } else if (strncmp(p, "prove ", 6) == 0) { printf("[gmeta] exec=proof source=gmeta\n"); uprove_cmd(p); }
                    else if (strncmp(p, "tool ", 5) == 0) {
                        char sub[1024]; snprintf(sub, sizeof sub, "run %s", p + 5);
                        printf("[gmeta] exec=toolchain source=gmeta\n"); gplan_cmd(sub);
                    } else if (strncmp(p, "transfer ", 9) == 0) { printf("[gmeta] exec=transfer source=gmeta\n"); gtransfer_cmd(p + 9); }
                    else if (strncmp(p, "emerge ", 7) == 0) { printf("[gmeta] exec=emerge source=gmeta\n"); emerge_cmd(p + 7); }
                    else printf("[gmeta] exec=unknown reason=no_route source=gmeta\n");
                } else meta_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GSCALE: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                scale_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GXMODAL: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                xmodal_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GCONT: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                ct_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GALG: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                alg_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GCOMPOSE: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                gcp_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GADAPT: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                gadapt_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GSEARCH: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                search_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GPROOF: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                proof_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GRW: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                rw_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GPAT: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                pat_cmd(arg ? arg : "");
                continue;
            }
            case CMD_GCORE: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                gcore_cmd(a->brain->pool, arg ? arg : "");
                continue;
            }
            case CMD_RELEASECHECK: { releasecheck_cmd(strstr(cmd,"full") != NULL); continue; }
            case CMD_CHARP95: { form_p95_cmd(a->brain->pool); continue; }
            case CMD_ASSERTAUDIT: {
                const char *arg=strchr(cmd,' '); if(arg)while(*arg==' ')arg++;
                assertaudit_cmd(arg?arg:""); continue;
            }
            case CMD_RELEASETAGS: {
                const char *arg=strchr(cmd,' '); if(arg)while(*arg==' ')arg++;
                releasetags_cmd(arg?arg:""); continue;
            }
            case CMD_BLINDCALIB: {
                const char *arg=strchr(cmd,' '); if(arg)while(*arg==' ')arg++;
                blindcalib_cmd(arg?arg:""); continue;
            }
            case CMD_SUITEAUDIT: {
                const char *arg=strchr(cmd,' '); if(arg)while(*arg==' ')arg++;
                suiteaudit_cmd(arg?arg:""); continue;
            }
            case CMD_OLDMODEL: {
                const char *arg=strchr(cmd,' '); if(arg)while(*arg==' ')arg++;
                oldmodel_cmd(arg?arg:""); continue;
            }
            case CMD_EPISODE: {
                const char *arg=strchr(cmd,' '); if(arg)while(*arg==' ')arg++;
                episode_cmd(a->brain->pool,arg?arg:""); continue;
            }
            case CMD_SEMAUDIT: {
                semaudit_cmd(a->brain->pool);
                continue;
            }
            case CMD_SCORE: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                score_cmd(a->brain->pool, arg ? arg : "");
                continue;
            }
            case CMD_DISCOURSE: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                discourse_cmd(a->brain->pool, arg ? arg : "");
                continue;
            }
            case CMD_LINEAR: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                linear_cmd(a->brain->pool, arg ? arg : "");
                continue;
            }
            case CMD_REALIZE: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                realize_cmd(a->brain->pool, arg ? arg : "");
                continue;
            }
            case CMD_DIM: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                dim_cmd(a->brain->pool, arg ? arg : "");
                continue;
            }
            case CMD_NEG: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                neg_cmd(a->brain->pool, arg ? arg : "");
                continue;
            }
            case CMD_QUANT: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                quant_cmd(a->brain->pool, arg ? arg : "");
                continue;
            }
            case CMD_CONSTRUCT: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                construct_cmd(a->brain, arg ? arg : "");
                continue;
            }
            case CMD_MERGE: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                merge_cmd(a->brain->pool, arg ? arg : "");
                continue;
            }
            case CMD_BYTES: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                bytes_cmd(a->brain->pool, arg ? arg : "");
                continue;
            }
            case CMD_FORM: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                form_cmd(a->brain->pool, arg ? arg : "");
                continue;
            }
            case CMD_UTTER: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                utter_cmd(a->brain->pool, arg ? arg : "");
                continue;
            }
            case CMD_SENSE: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                sense_cmd(a->brain->pool, arg ? arg : "");
                continue;
            }
            case CMD_LEXEME: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                lexeme_cmd(a->brain->pool, arg ? arg : "");
                continue;
            }
            case CMD_CONCEPT: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                concept_cmd(a->brain->pool, arg ? arg : "");
                continue;
            }
            case CMD_PLAN: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                if (!arg || !*arg) { printf("[用法] ::plan [run] <问句>\n"); continue; }
                plan_do(a, arg);
                continue;
            }
            case CMD_GAP: {
                const char *arg = strchr(cmd, ' ');
                if (arg) while (*arg == ' ') arg++;
                if (!arg || !*arg) { printf("[用法] ::gap <问句> | ::gap do <问句>\n"); continue; }
                if (!strncmp(arg, "do ", 3)) {
                    arg += 3;
                    while (*arg == ' ') arg++;
                    if (!*arg) { printf("[用法] ::gap do <问句>\n"); continue; }
                    gap_exec(a, arg);
                } else gap_do(a, arg);
                continue;
            }
            case CMD_CHAIN: {
                const char *arg = (cmd[5] == ' ') ? cmd + 6 : NULL;
                while (arg && *arg == ' ') arg++;
                if (!arg || !*arg) { printf("[用法] ::solve 事实1 ; 事实2 => 问句\n"); continue; }
                solve_do(a, arg);
                continue;
            }
            case CMD_KNOW: {
                const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;
                while (arg && *arg == ' ') arg++;
                AI *ai = a->brain;
                if (!arg || !*arg || !strncmp(arg, "self", 4)) {
                    size_t edges = 0, neg = 0, ncur = 0, nrew = 0, act = 0;
                    for (uint32_t i = 0; i < ai->pool->count; ++i) {
                        Token *t = ai->pool->tokens[i];
                        if (!t || t->is_garbage) continue;
                        if (t->mem_state == MEM_ACTIVE) act++;
                        if (!t->name) continue;
                        if (!strncmp(t->name, "校验:", 7) && ai->pool->tokens[i]->count >= 1) ncur++;
                        if (!strncmp(t->name, "改写:", 7)) nrew++;
                        for (size_t j = 0; j < t->count; ++j) {
                            const AssocEntry *e = &token_assocs_ro(t)[j];
                            if (!e->main || !e->rel) continue;
                            edges++;
                            if (e->nrel) neg++;
                        }
                    }
                    printf("[自我] 符号 %zu（活跃 %zu）｜边 %zu（带否定位 %zu）｜核心关系 9｜校验规则 %zu｜改写规则 %zu｜类词表 %zu\n",
                           ai->pool->count, act, edges, neg, ncur, nrew, g_class_n);
                    printf("       来源档：教学/观测/推论/改口都在边的 role 与 [教:]/[修正:] 标记里（::sym links 可逐条看）\n");
                    continue;
                }
                if (!strncmp(arg, "relations", 9)) {
                    printf("[自我] 核心关系（正边/否定边 计数；全图扫描）：\n");
                    for (RelId rid = 1; rid < REL_DYN_BASE; ++rid) {
                        const char *rn = rel_name_of(ai, rid);
                        if (!rn) continue;
                        size_t pc = 0, nc = 0;
                        for (uint32_t i = 0; i < ai->pool->count; ++i) {
                            Token *t = ai->pool->tokens[i];
                            if (!t || t->is_garbage) continue;
                            for (size_t j = 0; j < t->count; ++j) {
                                const AssocEntry *e = &token_assocs_ro(t)[j];
                                if (!e->main) continue;
                                uint16_t bit = (uint16_t)(1u << (rid - 1));
                                if (e->rel & bit) pc++;
                                if (e->nrel & bit) nc++;
                            }
                        }
                        printf("  %-6s 正 %zu / 否定 %zu\n", rn, pc, nc);
                    }
                    /* §7.081 动态关系也列出来（只读计数）：教得进也要看得见 */
                    size_t shown = 0;
                    printf("[自我] 动态关系（已登记 %zu 个）：\n", ai->dynrel_n);
                    for (size_t i = 0; i < ai->dynrel_n && shown < 12; ++i) {
                        uint8_t d = (uint8_t)(i + 1);
                        size_t pc = 0;
                        for (uint32_t ti = 0; ti < ai->pool->count; ++ti) {
                            Token *t = ai->pool->tokens[ti];
                            if (!t || t->is_garbage) continue;
                            for (size_t j = 0; j < t->count; ++j) {
                                const AssocEntry *e = &token_assocs_ro(t)[j];
                                if (e->main && e->dyn == d) pc++;
                            }
                        }
                        printf("  %-12s id=%u 边 %zu%s\n", ai->dynrel_name[i] ? ai->dynrel_name[i] : "?",
                               (unsigned)(REL_DYN_BASE + d - 1), pc,
                               (REL_DYN_BASE + d - 1) > REL_TABLE_MAX ? "（无独占槽）" : "");
                        shown++;
                    }
                    if (!ai->dynrel_n) printf("  （还没有动态关系）\n");
                    continue;
                }
                if (!strncmp(arg, "rules", 5)) {
                    printf("[自我] 规则清单（名字前缀在数据里）：\n");
                    int n1 = 0, n2 = 0;
                    for (uint32_t i = 0; i < ai->pool->count; ++i) {
                        Token *t = ai->pool->tokens[i];
                        if (!t || t->is_garbage || !t->name) continue;
                        if (!strncmp(t->name, "校验:", 7)) {
                            if (n1 < 12) printf("  校验 %s\n", t->name + 7);
                            n1++;
                        } else if (!strncmp(t->name, "改写:", 7)) {
                            if (n2 < 12) printf("  改写 %s\n", t->name + 7);
                            n2++;
                        }
                    }
                    printf("  （共 校验 %d 条 / 改写 %d 条；完整列表用 ::rel 校验:<名字>）\n", n1, n2);
                    continue;
                }
                if (!strncmp(arg, "symbol", 6)) {
                    const char *nm = arg + 6;
                    while (*nm == ' ') nm++;
                    Token *t = *nm ? pool_find(ai->pool, nm) : NULL;
                    if (!t) { printf("[自我] 图里没有「%s」\n", nm); continue; }
                    size_t relc = 0;
                    for (size_t j = 0; j < t->count; ++j)
                        if (token_assocs_ro(t)[j].main && token_assocs_ro(t)[j].rel) relc++;
                    printf("[自我] 符号「%s」：度 %zu（关系边 %zu）\n", t->name, t->count, relc);
                    int shown = 0;
                    for (size_t j = 0; j < t->count && shown < 12; ++j) {
                        const AssocEntry *e = &token_assocs_ro(t)[j];
                        if (!e->main || !e->rel) continue;
                        RelId rid0 = 0;
                        for (RelId r = 1; r < REL_DYN_BASE; ++r)
                            if (e->rel & (uint16_t)(1u << (r - 1))) { rid0 = r; break; }
                        printf("  %s%s --[%s]--> %s\n",
                               (e->nrel ? "不 " : ""), t->name,
                               rid0 ? rel_name_of(ai, rid0) : "?", e->main->name);
                        shown++;
                    }
                    if (!shown) printf("  （没有关系边）\n");
                    /* §7.071 符号自省补全：入边 + 来源档分布 + 待证出处 */
                    int inc = 0;
                    {
                        int shown_in = 0;
                        for (uint32_t i = 0; i < ai->pool->count && shown_in < 6; ++i) {
                            Token *from = ai->pool->tokens[i];
                            if (!from || from == t || from->is_garbage || !from->name) continue;
                            for (size_t j = 0; j < from->count; ++j) {
                                const AssocEntry *e = &token_assocs_ro(from)[j];
                                if (!e->main || e->main != t || !e->rel) continue;
                                RelId rid0 = 0;
                                for (RelId r = 1; r < REL_DYN_BASE; ++r)
                                    if (e->rel & (uint16_t)(1u << (r - 1))) { rid0 = r; break; }
                                if (!inc) printf("  入边：\n");
                                printf("  %s%s --[%s]--> %s\n",
                                       (e->nrel ? "不 " : ""), from->name,
                                       rid0 ? rel_name_of(ai, rid0) : "?", t->name);
                                inc++; shown_in++;
                                break;
                            }
                        }
                        if (!inc) printf("  入边：0（没有别的符号指向它）\n");
                    }
                    {
                        /* 来源档：教学/感知/推论/想象 各多少条（出边 + 入边） */
                        size_t cnt[8] = {0};
                        for (size_t j = 0; j < t->count; ++j) {
                            const AssocEntry *e = &token_assocs_ro(t)[j];
                            if (e->main && e->rel && e->role < 8) cnt[e->role]++;
                        }
                        for (uint32_t i = 0; i < ai->pool->count; ++i) {
                            Token *from = ai->pool->tokens[i];
                            if (!from || from == t || !from->name) continue;
                            for (size_t j = 0; j < from->count; ++j) {
                                const AssocEntry *e = &token_assocs_ro(from)[j];
                                if (e->main == t && e->rel && e->role < 8) { cnt[e->role]++; break; }
                            }
                        }
                        printf("  来源档：");
                        int any = 0;
                        for (int r = 0; r < 8; ++r)
                            if (cnt[r]) { printf("%s%s %zu", any ? " / " : "",
                                                 assoc_role_name((uint8_t)r), cnt[r]); any = 1; }
                        printf("%s\n", any ? "" : "（没有带角色的边）");
                    }
                    {
                        Claim cl[64];
                        size_t n = claim_list(ai, cl, 64);
                        int ncl = 0;
                        for (size_t i = 0; i < n; ++i)
                            if (!strcmp(cl[i].a, t->name) || !strcmp(cl[i].b, t->name)) {
                                if (!ncl) printf("  待证（还不算数）：\n");
                                if (ncl < 4)
                                    printf("  %s %s %s（来源 %s）\n", cl[i].a, cl[i].r, cl[i].b, cl[i].src);
                                ncl++;
                            }
                        printf("  待证条数：%d\n", ncl);
                    }
                    continue;
                }
                printf("[用法] ::know self|relations|rules|symbol <名字>\n");
                continue;
            }
            case CMD_RECENT: {
                if (a->brain->facts_n == 0) { printf("[最近] 还没学到什么事实\n"); continue; }
                printf("[最近] 学到 %zu 条（最多留 8）：\n", a->brain->facts_n);
                size_t n = a->brain->facts_n;
                for (size_t k = 0; k < n; ++k) {
                    size_t idx = (a->brain->facts_head + 8 - n + k) % 8;
                    printf("  %zu. %s\n", k + 1, a->brain->facts[idx]);
                }
                continue;
            }
            case CMD_CONFLICT: {
                FILE *cf = fopen("_t/conflict.tsv", "rb");
                if (!cf) { printf("[冲突] 还没有记录（学到和旧值打架的事会写进 _t/conflict.tsv）\n"); continue; }
                char line[2048];
                int n = 0;
                printf("[冲突] 主语\t关系\t新值\t旧值\n");
                while (fgets(line, sizeof line, cf) && n < 10) { printf("  %s", line); n++; }
                fclose(cf);
                printf("[冲突] 共显示 %d 条（也是「::att」里来源「冲突」的那批主语）\n", n);
                continue;
            }
            case CMD_UNSOLVED: {
                FILE *uf = fopen("_t/unsolved.tsv", "rb");
                if (!uf) { printf("[未解] 还没有记录（没答上来的问题会写进 _t/unsolved.tsv）\n"); continue; }
                char line[2048];
                int n = 0;
                while (fgets(line, sizeof line, uf) && n < 10) { printf("  %s", line); n++; }
                fclose(uf);
                printf("[未解] 共显示 %d 条（也是「::att」里来源「未解」的那批主题）\n", n);
                continue;
            }
            case CMD_AUTO: {
                const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;
                while (arg && *arg == ' ') arg++;
                long cap = aip_policy_int("auto_rounds", 3);
                int want = (arg && *arg) ? atoi(arg) : (int)cap;
                if (want <= 0) want = (int)cap;
                if (want > cap) want = (int)cap;
                size_t nq0 = 0, sv0 = 0, nq1 = 0, sv1 = 0;
                study_stats_counts(&nq0, &sv0);
                int done = 0;
                for (int i = 0; i < want; ++i) {
                    if (!study_round(a)) break;
                    done++;
                }
                mkdir("_t", 0755);
                mkdir("_t/auto", 0755);
                study_stats_counts(&nq1, &sv1);
                FILE *lf = fopen("_t/auto/ledger.tsv", "ab");
                if (lf) {
                    fprintf(lf, "%ld\t%d\t%zu\t%zu\t%zu\t%zu\n", (long)time(NULL), done,
                            nq1 - nq0, sv1 - sv0, nq1, sv1);
                    fclose(lf);
                }
                printf("[自主] 本次跑了 %d 题（上限 %ld，剩 %s）\n", done, cap,
                       done < want ? "可能还有题" : "按预算停");
                study_stats_print();
                continue;
            }
            case CMD_STUDY: {
                const char *arg = (cmd[5] == ' ') ? cmd + 6 : NULL;
                study_cmd(a, arg ? arg : "");
                continue;
            }
            case CMD_ATT: {
                const char *arg = (cmd[3] == ' ') ? cmd + 4 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && !strncmp(arg, "reset", 5)) {
                    a->brain->att_rounds = 0;
                    printf("[注意力] 计数清零\n");
                    continue;
                }
                printf("[注意力] 预算 %.2f / 已分配 %.2f / top-k %ld / 衰减 %.2f / 轮数 %zu\n",
                       (double)a->brain->att_budget, (double)a->brain->att_spent,
                       (long)aip_policy_int("att_topk", 5), (double)a->brain->att_decay,
                       a->brain->att_rounds);
                if (getenv("AIP_ATT") && getenv("AIP_ATT")[0] == '0') {
                    printf("[注意力] 关（AIP_ATT=0）\n");
                    continue;
                }
                if (a->brain->att_n == 0) {
                    printf("[注意力] 还没有分配（先说一句话再看）\n");
                    continue;
                }
                for (size_t i = 0; i < a->brain->att_n; ++i) {
                    Token *t = a->brain->att_top[i];
                    printf("  %zu. %-12s 份额 %.3f  来源 %s\n", i + 1,
                           t && t->name ? t->name : "?", (double)a->brain->att_w[i],
                           a->brain->att_why[i] ? a->brain->att_why[i] : "?");
                }
                continue;
            }
            case CMD_SYM: {
                const char *arg = (cmd[3] == ' ') ? cmd + 4 : NULL;
                while (arg && *arg == ' ') arg++;
                sym_cmd(a->brain, arg ? arg : "active");
                continue;
            }
            case CMD_SSEG: {
                const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;
                while (arg && *arg == ' ') arg++;
                if (!arg || !*arg) { printf("[用法] ::sseg <句子>（滑动联想切分，只用图）\n"); continue; }
                sseg_run(a->brain, arg);
                continue;
            }
            case CMD_RELAY: {
                const char *arg = (cmd[5] == ' ') ? cmd + 6 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && *arg) {
                    if (strcmp(arg, "on") == 0) a->brain->relay_off = 0;
                    else if (strcmp(arg, "off") == 0) a->brain->relay_off = 1;
                    else { printf("[用法] ::relay on|off\n"); continue; }
                }
                printf("[中转词容错 = %s]（生效 %zu 次）\n",
                       a->brain->relay_off ? "关（模板的「和」只认「和」）"
                                           : "开（默认：和/跟/与、还是/或者、会/能 互认）",
                       a->brain->n_relay);
                continue;
            }
            case CMD_COT: {
                AI *b = a->brain;
                {   /* 思维侧第二条：N1 参与决策（走边没走出好东西时用它想通的结论） */
                    const char *aa = (cmd[3] == ' ') ? cmd + 4 : NULL;
                    while (aa && *aa == ' ') aa++;
                    if (aa && strncmp(aa, "decide", 6) == 0) {
                        const char *v = aa + 6;
                        while (*v == ' ') v++;
                        if (!strcmp(v, "on"))       b->n1_decide = 1;
                        else if (!strcmp(v, "off")) b->n1_decide = 0;
                        else if (*v) { printf("[用法] ::cot decide on|off\n"); continue; }
                        printf("[N1 参与决策 = %s]（%s）\n", b->n1_decide ? "开" : "关（默认）",
                               b->n1_decide ? "走边没走出好东西（分 <0.40）时，用思维对象**想通的结论**当结果"
                                            : "思维对象只进痕（::cot 看得到），不影响说什么");
                        continue;
                    }
                }
                if (b->cot.n == 0) {
                    printf("[思维链] 还没有——先说句话\n");
                    continue;
                }
                printf("[思维链：上一轮 %zu 步，累计 %zu 步]\n", b->cot.n, b->n_cot);
                /* A3a：把 **N1 思考对象**也打出来（局限里写着"`::cot` 没接它"）。
                 * 对象是"这一轮想到了什么"的结构化版本：目标 / 结论 / 缺口数 / 停因 / 链长。 */
                {
                    Think *th = think_of(b);
                    if (th && th->obj_on && th->obj.have) {
                        const ThinkObj *o = &th->obj;
                        printf("[思考对象 #%llu] 步 %zu / **缺口 %zu** / %s%s\n",
                               (unsigned long long)o->seq, o->der.n, (size_t)o->gaps,
                               o->verified ? "已复核" : "未复核",
                               o->guessed ? "（含猜测）" : "");
                        if (o->concl[0])     printf("  结论：%s\n", o->concl);
                        if (o->stop[0])      printf("  停因：%s\n", o->stop);
                    } else {
                        printf("[思考对象] 关着（`::cot obj on` / AIP_THINKOBJ=1 才有）\n");
                    }
                }
                for (size_t i = 0; i < b->cot.n; ++i) {
                    const CotStep *s = &b->cot.step[i];
                    printf("  %zu. %-4s %s  %s%s\n",
                           i + 1, cot_kind_name(s->kind),
                           s->ok ? "[成]" : "[没成]",
                           s->what,
                           s->why[0] ? "" : "");
                    if (s->why[0]) printf("        └ %s\n", s->why);
                }
                continue;
            }
            case CMD_FALL: {
                const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && *arg) {
                    if (strcmp(arg, "on") == 0) a->brain->fall_off = 0;
                    else if (strcmp(arg, "off") == 0) a->brain->fall_off = 1;
                    else { printf("[用法] ::fall on|off\n"); continue; }
                }
                printf("[降级答复 = %s]（兜住 %zu 次）\n",
                       a->brain->fall_off
                           ? "关（骨架接不住就只剩拒答）"
                           : "开（默认：改说「我 不 太 懂 <你 说 的 词>」）",
                       a->brain->n_hedge);
                continue;
            }
            case CMD_OTHERS: {
                /* 他者模型：每个人名下**他相信的事实**（不是我的知识）。
                 * 这是「归属」从标注变成持久状态的地方 —— 存盘重载还在。 */
                AI *B = a->brain;
                const char *arg = (cmd[6] == ' ') ? cmd + 7 : NULL;
                while (arg && *arg == ' ') arg++;
                /* `::others <A> <关系> <B>`：**多层合并 + 四态判定**（§6.45）——
                 * 把所有人名下"同类"的说法并进一个窗，冲突交四态（待验 ≠ 否定）。 */
                if (arg && !strncmp(arg, "pron", 4) && (arg[4] == 0 || arg[4] == ' ')) {
        /* ② 指代消解最小版：句首 他/她/它 指回最近说话的那个人 */
        const char *v = arg + 4;
        while (*v == ' ') v++;
        if (!strcmp(v, "on"))       a->brain->pron_last = 1;
        else if (!strcmp(v, "off")) a->brain->pron_last = 0;
        else if (*v) { printf("[用法] ::others pron on|off\n"); continue; }
        printf("[指代消解（他/她/它）= %s]（%s）\n", a->brain->pron_last ? "开" : "关（默认）",
               a->brain->pron_last
                   ? "句首的 他/她/它 指回**最近说话的那个人**（认不出就不动，照旧流水线）"
                   : "今天的行为：把「他」当成一个人名（于是问他的立场只会得到「我不知道他怎么想」）");
        continue;
    }
    if (arg && !strncmp(arg, "refine", 6) && (arg[6] == 0 || arg[6] == ' ')) {
        /* ② 他者视角精化：上位降权（他说的比你问的更宽 ⇒ 半票参考） */
        const char *v = arg + 6;
        while (*v == ' ') v++;
        if (!strcmp(v, "on"))       a->brain->other_weak_up = 1;
        else if (!strcmp(v, "off")) a->brain->other_weak_up = 0;
        else if (*v) { printf("[用法] ::others refine on|off\n"); continue; }
        printf("[他者上位降权 = %s]（%s）\n", a->brain->other_weak_up ? "开" : "关（默认）",
               a->brain->other_weak_up ? "他说的更宽（他说「喜欢 动物」、你问「喜欢 猫」）⇒ **半票参考**"
                                       : "只当相关，不参与判定");
        continue;
    }
    if (arg && !strncmp(arg, "ask", 3) && (arg[3] == 0 || arg[3] == ' ')) {
                    /* ③ 他者视角**进回答路径**（默认关）：复数主语（大家/他们/别人）问出来时，
                     * 用四态判定回答。开关单独一个，先 A/B 再谈翻默认。 */
                    const char *v = arg + 3;
                    while (*v == ' ') v++;
                    if (!strcmp(v, "on"))       B->others_ask = 1;
                    else if (!strcmp(v, "off")) B->others_ask = 0;
                    else if (*v) { printf("[用法] ::others ask on|off\n"); continue; }
                    printf("[他者视角进回答路径 = %s]（%s）\n",
                           B->others_ask ? "开" : "关（默认）",
                           B->others_ask ? "「大家/他们/别人 怎么看 X」会用四态判定回答"
                                         : "复数主语照走流水线（与今天逐字节相同）");
                    printf("  只读：他者信念只在**他的**名下，判定现算不落库；答复与「我自己的知识」分开说\n");
                    continue;
                }
                if (arg && *arg) {
                    char w1[64] = {0}, wr[64] = {0}, w2[64] = {0};
                    if (sscanf(arg, "%63s %63s %63s", w1, wr, w2) != 3) {
                        printf("[用法] ::others [<A> <关系> <B>]｜::others ask on|off\n");
                        continue;
                    }
                    Token *A = pool_find(B->pool, w1);
                    Token *O = pool_find(B->pool, w2);
                    RelId rid = rel_id_of(B, wr, 0);
                    if (!A || !O || rid == 0) {
                        printf("[找不到：%s %s %s]\n", w1, wr, w2);
                        continue;
                    }
                    if (B->others_n == 0) {
                        printf("[还没有「别人」的模型 —— 说一句「他 以为 …」试试]\n");
                        continue;
                    }
                    other_belief_view_print(B, A, rid, O);
                    continue;
                }
                if (B->others_n == 0) { printf("[还没有「别人」的模型 —— 说一句「他 以为 …」试试]\n"); continue; }
                for (size_t i = 0; i < B->others_n; ++i) {
                    const OtherModel *om = &B->others[i];
                    printf("[他者 %zu] %s  信任=%.2f 互动=%zu 听他说的=%zu 条\n",
                           i, om->who && om->who->name ? om->who->name : "?", (double)om->trust,
                           om->n_interactions, om->n_bel_learned);
                    for (size_t k = 0; k < om->n_bel; ++k) {
                        const HypoFact *f = &om->bel[k];
                        const RelDef *rd = rel_by_id(f->rid);
                        printf("    %s %s %s %s",
                               f->a && f->a->name ? f->a->name : "?",
                               f->neg ? "不" : "",
                               rd && rd->name ? rd->name : "?",
                               f->b && f->b->name ? f->b->name : "?");
                        /* §6.112：他**改口过几次** + 最近一次改成什么（历史里只留最近 3 条） */
                        if (om->hist[k].total) {
                            const BelHist *h = &om->hist[k];
                            uint8_t last = h->n ? (uint8_t)(h->n - 1) : 0;
                            printf("   **改口 %u 次**（最近：%s→%s @%u）",
                                   h->total,
                                   h->n ? (h->old_neg[last] ? "不认" : "认") : "?",
                                   f->neg ? "不认" : "认",
                                   h->n ? h->tick[last] : 0u);
                        }
                        printf("\n");
                    }
                }
                continue;
            }
            case CMD_EXCL: {
                /* 「独占」是**量**出来的，这里把量它的证据摆出来：
                 * 参照类给的多宾语率 p1、每条关系的样本数、似然比、判定与来源。 */
                static const char *nm[REL_TABLE_MAX + 1];
                nm[REL_IS_A] = "属于"; nm[REL_HAS] = "有"; nm[REL_CAN] = "会";
                nm[REL_FEAR] = "怕";   nm[REL_LIKE] = "喜欢"; nm[REL_EAT] = "吃";
                nm[REL_AT] = "在";
                const double bar = 10.0;   /* REL_EXCL_ODDS */
                printf("[关系独占表] 判据=似然比（≥%.0f:1 才改口）；参照多宾语率 %.1f%%"
                       "（只取「观察到过多宾语」的关系当参照类）\n",
                       bar, a->brain->rel_excl_base / 10.0);
                for (RelId r = 1; r <= REL_AT; ++r) {
                    if (!nm[r]) continue;
                    size_t sg = a->brain->rel_excl_single[r];
                    size_t mu = a->brain->rel_excl_multi[r];
                    double llr = (double)a->brain->rel_excl_llr[r];
                    double odds = exp(llr < 0 ? -llr : llr);
                    const char *side = (llr < 0) ? "独占" : "多值";
                    /* 印证 / 改口 比的是 AI_RELS 里的**声明值**（那才是先验），
                     * 不是当前值 —— 当前值已经被数据算过了，拿它比永远是「印证」。 */
                    const RelDef *def = rel_by_id((uint8_t)r);
                    int declared = def ? (def->excl ? 1 : 0) : 0;
                    const char *src;
                    if (odds >= bar) {
                        src = (a->brain->rel_excl[r] == declared) ? "数据印证" : "数据改口";
                    } else {
                        src = "证据不够→按声明";
                    }
                    printf("  %-4s %s  样本 %zu 主语（单 %zu / 多 %zu）"
                           "  似然比 %.1f:1 支持%s  [%s]\n",
                           nm[r], a->brain->rel_excl[r] ? "独占" : "多值",
                           sg + mu, sg, mu, odds, side, src);
                }
                continue;
            }
            case CMD_REL: {
                const char *arg = (cmd[3] == ' ') ? cmd + 4 : NULL;
                if (arg && strncmp(arg, "schema", 6) == 0) {
                    printf("[rel] schema=%zu（relations.schema；旧 AI_RELS 为 fallback）\n", g_rel_schema_n);
                    for (size_t si = 0; si < g_rel_schema_n; ++si)
                        printf("[rel] %s -> %u neg=%s\n", g_rel_schema[si].name,
                               (unsigned)g_rel_schema[si].d.id, g_rel_schema[si].neg);
                    continue;
                }
                if (arg && strncmp(arg, "first", 5) == 0) {
                    /* §6.124 **先链后联想**：确定性推理答不出时才轮到「大概」 */
                    const char *v = arg + 5;
                    while (*v == ' ') v++;
                    if (!strcmp(v, "on"))       a->brain->rel_first = 1;
                    else if (!strcmp(v, "off")) a->brain->rel_first = 0;
                    else if (*v) { printf("[用法] ::rel first on|off\n"); continue; }
                    printf("[先链后联想 = %s]（%s）\n", a->brain->rel_first ? "开（默认）" : "关",
                           a->brain->rel_first
                               ? "先用关系/规则把**证明过**的答案拿出来，规则答不出才用同类互推答「大概」"
                               : "老顺序：联想兜底排在确定性推理**前面**（会抢答）");
                    continue;
                }
                if (arg && strncmp(arg, "chain", 5) == 0) {
                    /* §6.131 **记忆链**：允不允许把"记忆里的猜测"当**中间跳**接起来。
                     * 关着 = §6.125 的行为（只有终点那一跳能是猜测）。 */
                    const char *v = arg + 5;
                    while (*v == ' ') v++;
                    if (!strcmp(v, "on"))       rel_chain_set(1);
                    else if (!strcmp(v, "off")) rel_chain_set(0);
                    else if (*v) { printf("[用法] ::rel chain on|off\n"); continue; }
                    printf("[记忆链 = %s]\n", rel_chain_on() ? "开" : "关（默认）");
                    printf("  开着：先前**猜**出来的结论可以当**中间跳**接起来（%s）。\n",
                           rel_chain_on() ? "现在会接" : "现在不接（只有终点那一跳能是猜测）");
                    printf("  把握**按跳数衰减**（1 环 0.45，每多一环乘 0.7，下限 0.15）；\n");
                    printf("  话也按跳数说（「其中 N 环是**推测**的」）。它照旧**不算知识**：\n");
                    printf("  `rel_direct` 查不到、复核重推不认、验证器自查也看不到。\n");
                    continue;
                }
                if (arg && strncmp(arg, "mem", 3) == 0) {
                    /* §6.125 **记忆里的猜测**：记下来的"猜出来的结论"（边上有 [类比:出处] 标记） */
                    const char *v = arg + 3;
                    while (*v == ' ') v++;
                    if (!strcmp(v, "on"))       a->brain->rel_remember = 1;
                    else if (!strcmp(v, "off")) a->brain->rel_remember = 0;
                    else if (!strcmp(v, "clear")) {
                        size_t gone = 0;
                        for (size_t i = 0; i < a->brain->pool->count; ++i) {
                            Token *tk = a->brain->pool->tokens[i];
                            if (!tk || tk->is_garbage) continue;
                            for (size_t j = 0; j < tk->count; ++j)
                                if (edge_is_guess(&token_assocs_ro(tk)[j])) gone++;
                        }
                        printf("[清记忆] 有 %zu 条猜测记忆（本次不清图，只报数 —— "
                               "要真删走撤销路：观测覆盖它 / 依据没了思维层自动撤）\n", gone);
                        a->brain->n_rel_guess_mem = 0;
                        continue;
                    } else if (*v) { printf("[用法] ::rel mem on|off|clear\n"); continue; }
                    size_t n = 0;
                    printf("[记忆里的猜测 = %s]（%s）\n", a->brain->rel_remember ? "开" : "关（默认）",
                           a->brain->rel_remember
                               ? "类比猜出来的结论会记下来，下一个问题可以拿它当中转；**不算知识**"
                               : "答完就忘（老行为）");
                    for (size_t i = 0; i < a->brain->pool->count; ++i) {
                        Token *tk = a->brain->pool->tokens[i];
                        if (!tk || tk->is_garbage) continue;
                        for (size_t j = 0; j < tk->count; ++j) {
                            const AssocEntry *e = &token_assocs_ro(tk)[j];
                            if (!edge_is_guess(e) || !e->main) continue;
                            for (RelId r = 1; r <= REL_CORE_MAX; ++r) {
                                uint16_t bit = REL_BIT(r);
                                if (!(e->rel & bit) && !(e->nrel & bit)) continue;
                                printf("  %s %s%s %s   （出处：%s）\n",
                                       tk->name ? tk->name : "?",
                                       (e->nrel & bit) ? "不 " : "",
                                       rel_name_of(a->brain, r) ? rel_name_of(a->brain, r) : "?",
                                       e->main->name ? e->main->name : "?",
                                       e->action && e->action->name ? e->action->name : "?");
                                n++;
                            }
                        }
                    }
                    printf("  共 %zu 条（上限 %d；`::rel mem on|off` 开关）\n", n, AI_GUESS_MEM_MAX);
                    continue;
                }
                if (arg && strncmp(arg, "analogy", 7) == 0) {
                    const char *v = arg + 7;
                    while (*v == ' ') v++;
                    /* §6.117：那条"接进求解器"的独立兜底已撤（它会毒掉验证器的自查：
                     * 验证器问"知识库里有吗"，兜底答"有"，于是类比链永远被判缺口）。
                     * 能力搬进了**已有的**联想引擎 `rel_guess()`（同上位兄弟算一条硬证据）。
                     * 命令保留成**兼容提示**，免得一堆套件里的 `::rel analogy solver off` 报用法。 */
                    if (!strncmp(v, "solver", 6)) {
                        printf("[结构类比 = 已并入联想引擎]（§6.117：同类互推现在走 `rel_guess`，"
                               "不再单开求解器兜底；这条命令留作兼容）\n");
                        continue;
                    }
                    if (!strcmp(v, "on"))       a->brain->rel_analogy = 1;
                    else if (!strcmp(v, "off")) a->brain->rel_analogy = 0;
                    else if (*v) { printf("[用法] ::rel analogy on|off\n"); continue; }
                    printf("[类比兜底 = %s]（%s）\n", a->brain->rel_analogy ? "开（默认）" : "关",
                           a->brain->rel_analogy
                               ? "规则答不出时用**上位/同类**答「大概」（降置信度，绝不硬说「对」）"
                               : "答不出就说不知道（今天的行为）");
                    continue;
                }
                if (arg && strncmp(arg, "open", 4) == 0 && (arg[4] == 0 || arg[4] == ' ')) {
                    /* ② 触发接求解：开放式关系问句（`A R 什么` / `谁 R B`）走求解器 */
                    const char *v = arg + 4;
                    while (*v == ' ') v++;
                    if (!strcmp(v, "on"))       a->brain->rel_open = 1;
                    else if (!strcmp(v, "off")) a->brain->rel_open = 0;
                    else if (*v) { printf("[用法] ::rel open on|off\n"); continue; }
                    printf("[开放式关系问句 = %s]（%s）\n", a->brain->rel_open ? "开" : "关（默认）",
                           a->brain->rel_open
                               ? "`猫 属于 什么` / `谁 属于 动物` 这类**缺一端**的问句走求解器"
                               : "照旧走流水线（多半答「我不太懂」）");
                    continue;
                }
                if (arg && strncmp(arg, "prop", 4) == 0 && (arg[4] == 0 || arg[4] == ' ')) {
                    /* 谓词代数表（`relprops.txt`）：传递/对称/逆/继承/谓词同义。
                     * 这张表是**数据** —— 蒸馏产物就落在这里；`AIP_NOALG=1` 是它的消融开关。 */
                    const char *v = arg + 4;
                    while (*v == ' ') v++;
                    if (*v) {
                        RelId rid = rel_id_of(a->brain, v, 0);
                        if (!rid) { printf("[%s] 不是认识的关系词\n", v); continue; }
                        RelPropView view;
                        int any = relprops_of(a->brain, rid, &view);
                        printf("[%s] 的谓词代数：%s\n", v, any ? "" : "（表里没有 ⇒ 只能直接查，不外推）");
                        if (view.trans)   printf("  可传递：A %s B, B %s C ⇒ A %s C\n", v, v, v);
                        if (view.sym)     printf("  对称：A %s B ⇔ B %s A\n", v, v);
                        if (view.inherit) printf("  可继承：A 属于 C, C %s B ⇒ A %s B\n", v, v);
                        if (view.inv[0])  printf("  逆关系：B %s A ⇒ A %s B\n", view.inv, v);
                        continue;
                    }
                    printf("[谓词代数] %zu 条属性 / %zu 条谓词同义（来源 relprops.txt；AIP_NOALG=1 关表）\n",
                           relprop_count(), relsyn_count());
                    for (size_t i = 0; i < relprop_count(); ++i) {
                        const RelProp *rp = relprop_at(i);
                        if (!rp) continue;
                        printf("  %s", rp->name);
                        if (rp->trans) printf(" 传递");
                        if (rp->sym) printf(" 对称");
                        if (rp->inherit) printf(" 继承");
                        if (rp->inv[0]) printf(" 逆=%s", rp->inv);
                        printf("\n");
                    }
                    for (size_t i = 0; i < relsyn_count(); ++i) {
                        const RelSynPair *sp = relsyn_at(i);
                        if (sp) printf("  同义: %s ≈ %s\n", sp->a, sp->b);
                    }
                    continue;
                }
                while (arg && *arg == ' ') arg++;
                if (!arg || !*arg) { printf("[用法] ::rel <词>\n"); continue; }
                Token *t = pool_find(a->brain->pool, arg);
                if (!t) { printf("[%s] 不在图里\n", arg); continue; }
                size_t shown = 0;
                printf("[%s] 的关系知识:\n", arg);
                for (size_t i = 0; i < t->count; ++i) {
                    const AssocEntry *e = &token_assocs_ro(t)[i];
                    if (!e->main || !e->main->name) continue;
                    /* 否定关系 */
                    if (e->nrel) {
                        for (size_t k = 0; AI_RELS[k].name; ++k) {
                            if (!(e->nrel & REL_BIT(AI_RELS[k].id))) continue;
                            int dup = 0;
                            for (size_t q = 0; q < k; ++q)
                                if (AI_RELS[q].id == AI_RELS[k].id) { dup = 1; break; }
                            if (dup) continue;
                            printf("   %s --[不 %s]--> %s\n", arg,
                                   AI_RELS[k].name, e->main->name);
                            shown++;
                        }
                    }
                    /* 动态关系 */
                    if (e->dyn) {
                        const char *dn = rel_dyn_name(a->brain, (RelId)(REL_DYN_BASE + e->dyn - 1));
                        /* §6.793 否定的动态关系也要显示（以前这里不分极性 ⇒ 教「乙 不 拿 红球」
                         * 看起来像「乙 拿 红球」，账面上就错了） */
                        printf("   %s --[%s%s]--> %s\n", arg,
                               edge_dyn_neg(e) ? "不 " : "", dn ? dn : "?", e->main->name);
                        shown++;
                    }
                    if (!e->rel) continue;
                    /* 一条边可能同时挂多种关系，逐位打出来 */
                    for (size_t k = 0; AI_RELS[k].name; ++k) {
                        if (!(e->rel & REL_BIT(AI_RELS[k].id))) continue;
                        /* 同名同 id 的别重复打（属于/是 是同一个 id） */
                        int dup = 0;
                        for (size_t q = 0; q < k; ++q)
                            if (AI_RELS[q].id == AI_RELS[k].id) { dup = 1; break; }
                        if (dup) continue;
                        printf("   %s --[%s]--> %s%s\n", arg,
                               AI_RELS[k].name, e->main->name,
                               e->role == ASSOC_ROLE_DERIVED ? "（推出来的，可撤）" : "");
                        shown++;
                    }
                }
                if (!shown) printf("   （还没有）\n");
                /* §6.199 **独占关系记了多个宾语 = 数据不一致**。学的时候没有拦
                 * （`我 属于 动物` 之后再说 `我 是 小明` 会写成 `我 属于 小明`），
                 * 这里至少让它**看得见** —— 白箱的意思是"不一致要能查出来"，不是"永远一致"。
                 * 去重：`属于/是` 是同一个 id，别打两遍。 */
                for (size_t k = 0; AI_RELS[k].name; ++k) {
                    RelId rid = AI_RELS[k].id;
                    int dup_id = 0;
                    for (size_t q = 0; q < k; ++q)
                        if (AI_RELS[q].id == rid) { dup_id = 1; break; }
                    if (dup_id || !rel_is_excl(a->brain, rid)) continue;
                    size_t nobj = 0;
                    for (size_t i = 0; i < t->count; ++i) {
                        const AssocEntry *e = &token_assocs_ro(t)[i];
                        if (!e->main || !e->main->name) continue;
                        if (e->role == ASSOC_ROLE_DERIVED) continue;   /* 推论不算观测 */
                        if (e->rel & REL_BIT(rid)) nobj++;
                    }
                    if (nobj > 1)
                        printf("   ⚠ 「%s」在数据里是**独占**关系，这里却记了 %zu 个宾语 —— "
                               "学的时候没拦（§6.199）；要按独占用，先改口\n",
                               AI_RELS[k].name, nobj);
                }
                continue;
            }
            case CMD_CURIOUS: {
                /* §6.927 好奇心队列：列表 / 逐条升级 / 丢弃 */
                const char *sub = carg ? carg : "";
                while (*sub == ' ') sub++;
                if (*sub && !strncmp(sub, "drop", 4)) {
                    const char *v = sub + 4;
                    while (*v == ' ') v++;
                    long want = atol(v);
                    FILE *f = fopen("_t/curious.tsv", "rb");
                    if (!f) { printf("[好奇] 队列是空的\n"); continue; }
                    char tmp[512];
                    snprintf(tmp, sizeof tmp, "_t/curious.%ld.tmp", (long)getpid());
                    FILE *g = fopen(tmp, "wb");
                    char line[2048];
                    long idx = 0, kept = 0;
                    while (f && fgets(line, sizeof line, f)) {
                        idx++;
                        if (idx == want) continue;
                        if (g) fputs(line, g);
                        kept++;
                    }
                    if (f) fclose(f);
                    if (g) fclose(g);
                    remove("_t/curious.tsv");
                    rename(tmp, "_t/curious.tsv");
                    printf("[好奇] 丢掉第 %ld 条；剩 %ld 条\n", want, kept);
                    continue;
                }
                if (*sub && !strncmp(sub, "clear", 5)) {
                    remove("_t/curious.tsv");
                    printf("[好奇] 队列清空\n");
                    continue;
                }
                if (*sub && !strncmp(sub, "ask", 3)) {
                    const char *v = sub + 3;
                    while (*v == ' ') v++;
                    int all = !strcmp(v, "all");
                    long want = all ? 0 : atol(v);
                    ToolCfg qc; tool_load(&qc);
                    if (!qc.on || !qc.url[0]) {
                        printf("[好奇] 外部工具没开/没配（::tool on + ::tool set），只能看队列，问不了。\n");
                        continue;
                    }
                    FILE *f = fopen("_t/curious.tsv", "rb");
                    if (!f) { printf("[好奇] 队列是空的\n"); continue; }
                    char line[2048];
                    long idx = 0, asked = 0;
                    while (fgets(line, sizeof line, f) && asked < (all ? 8 : 1)) {
                        idx++;
                        if (!all && idx != want) continue;
                        char *tab = strchr(line, '\t');
                        if (!tab) continue;
                        char *q = tab + 1;
                        char *tab2 = strchr(q, '\t');
                        if (tab2) *tab2 = 0;
                        char *nl2 = strchr(q, '\n');
                        if (nl2) *nl2 = 0;
                        printf("[好奇] 第 %ld 条：%s\n", idx, q);
                        tool_escalate_once(&qc, q);
                        asked++;
                    }
                    fclose(f);
                    printf("[好奇] 这次问了 %ld 条（外部答复不进图）\n", asked);
                    continue;
                }
                FILE *f = fopen("_t/curious.tsv", "rb");
                if (!f) { printf("[好奇] 队列是空的（合成失败时自动入队）\n"); continue; }
                char line[2048];
                long idx = 0;
                printf("[好奇] 队列（时间 / 问题 / 状态 / 为什么问）：\n");
                while (fgets(line, sizeof line, f)) {
                    idx++;
                    char *tab = strchr(line, '\t');
                    if (!tab) continue;
                    *tab = 0;
                    long ts = atol(line);
                    char *q = tab + 1;
                    char *t2 = strchr(q, '\t');
                    if (!t2) continue;
                    *t2 = 0;
                    char *why = t2 + 1;
                    char *t3 = strchr(why, '\t');
                    char *st = NULL;
                    if (t3) { *t3 = 0; st = t3 + 1; } 
                    char *nl2 = strchr(why, '\n');
                    if (nl2) *nl2 = 0;
                    if (st) { char *nl3 = strchr(st, '\n'); if (nl3) *nl3 = 0; }
                    (void)ts;
                    printf("  %ld. %s  [%s]  为什么问：%s\n", idx, q, st ? st : "?", why);
                }
                fclose(f);
                printf("  共 %ld 条；`::curious ask N|all` 走升级链路\n", idx);
                continue;
            }
            case CMD_WHYFOR: {
                /* §6.919 理由层：回答“为什么这么干/为什么可信”，没有就说没有。 */
                const char *obj = carg ? carg : "";
                while (*obj == ' ') obj++;
                if (!*obj) { printf("[用法] ::whyfor <对象>（例如 需求:数组工具集 / 目标:自学闭环）\n"); continue; }
                Token *tk = pool_find(a->brain->pool, obj);
                if (!tk || tk->count == 0) {
                    printf("[理由] 图里没有「%s」——没有理由，不敢信。\n", obj);
                    continue;
                }
                int shown = 0;
                for (size_t j = 0; j < tk->count; ++j) {
                    const AssocEntry *e = &token_assocs_ro(tk)[j];
                    if (!e->main) continue;
                    const char *rn = e->dyn ? rel_dyn_name(a->brain, (RelId)(REL_DYN_BASE + e->dyn - 1)) : NULL;
                    if (!rn) continue;
                    const char *label = NULL;
                    if (!strcmp(rn, "理由")) label = "理由";
                    else if (!strcmp(rn, "证据")) label = "证据";
                    else if (!strcmp(rn, "原因")) label = "原因";
                    else if (!strcmp(rn, "意图")) label = "意图";
                    else if (!strcmp(rn, "做法")) label = "做法";
                    else if (!strcmp(rn, "知识来源")) label = "来源";
                    if (!label) continue;
                    printf("  [%s] %s\n", label, e->main->name ? e->main->name : "?");
                    shown++;
                }
                if (!shown) {
                    printf("[理由] 「%s」没有登记 理由/证据/原因——**没有理由，不敢信**"
                           "（§6.919：无理由无证据的结论不落盘）。\n", obj);
                }
                continue;
            }
            case CMD_WHY: {
                const char *arg = (cmd[3] == ' ') ? cmd + 4 : NULL;
                while (arg && *arg == ' ') arg++;
                if (!arg || !*arg) { printf("[用法] ::why <主语> <关系词> <宾语>\n"); continue; }
                char *dup = (char *)malloc(strlen(arg) + 1);
                if (!dup) continue;
                memcpy(dup, arg, strlen(arg) + 1);
                char *w[4] = {NULL, NULL, NULL, NULL}; size_t nw = 0;
                for (char *p2 = dup; *p2 && nw < 4; ) {
                    while (*p2 == ' ') p2++;
                    if (!*p2) break;
                    w[nw++] = p2;
                    while (*p2 && *p2 != ' ') p2++;
                    if (*p2) *p2++ = 0;
                }
                /* §6.794 支持否定问法 `::why 猫 不 会 飞`：以前直接报用法（4 个词装不下），
                 * 于是"问它一条否定事实的依据"这条路是断的。 */
                int want_neg = 0;
                if (nw == 4 && !strcmp(w[1], "不")) {
                    w[1] = w[2]; w[2] = w[3]; nw = 3; want_neg = 1;
                }
                const RelDef *rd = (nw >= 2) ? rel_by_name(w[1]) : NULL;
                /* §6.795 关系词不认识时**再查图里的动态关系**（`拿`/`想念` 这种）。
                 * 以前只认内置清单 ⇒ 教会的动态关系问不了依据（`rel_solve` 其实已经接受 dyn id）。 */
                RelId dyn_rid = 0;
                if (nw >= 2 && !rd) {
                    dyn_rid = rel_id_of(a->brain, w[1], 0);
                    if (dyn_rid && dyn_rid < REL_DYN_BASE) dyn_rid = 0;   /* 核心关系已由 rel_by_name 覆盖 */
                }
                if (nw < 3 || (!rd && !dyn_rid)) {
                    printf("[用法] ::why <主语> <关系词> <宾语>（否定：<主语> 不 <关系词> <宾语>）\n");
                    free(dup); continue;
                }
                RelId qrid = rd ? rd->id : dyn_rid;
                Token *A = pool_find(a->brain->pool, w[0]);
                Token *B = pool_find(a->brain->pool, w[2]);
                if (A && B) {          /* 依据的**租约状态**（过期不删记录，只是说出来） */
                    long lei = micro_edge_index(A, B);
                    if (lei >= 0)
                        printf("[依据租约] %s 与 %s 之间那条：%s\n", w[0], w[2],
                               ai_lease_name(ai_edge_lease(a->brain, &token_assocs_ro(A)[lei])));
                }
                if (!A || !B) { printf("[词不在图里]\n"); free(dup); continue; }
                /* §6.794 rel_solve 的 status 是**对肯定式**的真值：
                 *   +1 = 「A R B」真、-1 = 「A R B」假（见 rel.h:1098：求否定成功时 status=-1）。
                 * 所以问「A 不 R B」时要**在显示上翻转**，不能把 status 再取反一次（踩过：
                 * 结果「猫 会 飞」被报成真、「猫 不 会 飞」被报成假，正好反了）。 */
                Proof pf;
                int status;
                rel_solve(a->brain, A, qrid, B, want_neg, &pf);
                status = pf.status;
                if (status == 0) {
                    Proof pf2;
                    rel_solve(a->brain, A, qrid, B, !want_neg, &pf2);
                    if (pf2.status != 0) { pf = pf2; status = pf2.status; }
                }
                int truth = want_neg ? (status < 0) : (status > 0);
                char line[320];
                const char *pol = want_neg ? "不 " : "";
                if (status != 0) {
                    proof_text(a->brain, &pf, line, sizeof line);
                    printf("[问] %s %s%s %s ？ → %s（%s）\n", w[0], pol, w[1], w[2],
                           truth ? "真" : "假",
                           pf.n > 2 ? "多跳推导" : "直接事实");
                    printf("  推导: %s\n", line);
                } else if (!want_neg && rel_guess(a->brain, A, qrid, B, &pf)) {
                    proof_text(a->brain, &pf, line, sizeof line);
                    printf("[问] %s %s%s %s ？ → **推测**（知识库里查不到）\n", w[0], pol, w[1], w[2]);
                    printf("  依据: %s\n", line);
                } else {
                    printf("[问] %s %s%s %s ？ → 不知道（既推不出真也推不出假）\n",
                           w[0], pol, w[1], w[2]);
                }
                free(dup);
                continue;
            }
            case CMD_NATCOIN: {
                /* §6.173 **自然说法里的新词**：默认关（`AIP_NATCOIN=1` 也能开）。 */
                const char *arg = cmd;
                while (*arg && *arg != ' ') arg++;
                while (*arg == ' ') arg++;
                if (*arg) {
                    if (strcmp(arg, "on") == 0) a->brain->nat_coin = 1;
                    else if (strcmp(arg, "off") == 0) a->brain->nat_coin = 0;
                    else { printf("[用法] ::natcoin on|off\n"); continue; }
                }
                printf("[自然说法里的新词 = %s]（%s）\n", a->brain->nat_coin ? "开" : "关（默认）",
                       a->brain->nat_coin
                           ? "`麒麟 属于 神兽` 这种会说「记下 了」并当场造词（只认核心关系）"
                           : "老行为：含新词的陈述整句掉降级答复（要教用 ::teach）");
                continue;
            }
            case CMD_ASKBACK: {
                /* §6.168/§6.172 **追问回话**：默认关（`AIP_ASKBACK=1` 也能开）。
                 * 两种 pending：没把握（回一句就教）/ 确定答案（回「不 对」就改口）。 */
                const char *arg = cmd;
                while (*arg && *arg != ' ') arg++;
                while (*arg == ' ') arg++;
                if (*arg && strcmp(arg, "clear") == 0) {
                    /* 手动丢掉挂着的追问：不然只能靠"说一句别的话"让它作废 */
                    int had = a->brain->ask_pending;
                    /* §6.188 之后必须走 `agent_ask_drop`：它会把对应的 `[追问:…]` 标记也标成垃圾，
                     * 否则**存盘再载入**时那条追问会从标记里复活（手动 clear 就等于没 clear）。 */
                    agent_ask_drop(a->brain);
                    printf("[%s]\n", had ? "丢掉了挂着的追问 —— 下一句不会再被当成回话"
                                          : "本来就没有挂着的追问");
                    continue;
                }
                if (*arg) {
                    if (strcmp(arg, "on") == 0) a->brain->askback = 1;
                    else if (strcmp(arg, "off") == 0) a->brain->askback = 0;
                    else { printf("[用法] ::askback on|off|clear\n"); continue; }
                }
                agent_ask_restore(a->brain);   /* §6.188：载入后先接回存档里的追问，状态才打得对 */
                printf("[追问回话 = %s]（%s）\n", a->brain->askback ? "开" : "关（默认）",
                       a->brain->askback
                           ? "你回一句「会/不 会/对」我就记进图；你说「不 对」我就改口"
                           : "老行为：追问的回话掉进流水线（要教用 ::teach，或开这个开关）");
                if (a->brain->ask_pending)
                    printf("  现在挂着一条追问：%s %s%s %s（%s）\n",
                           a->brain->ask_a,
                           a->brain->ask_fact_neg ? "不 " : "",
                           a->brain->ask_rid ? rel_name_of(a->brain, a->brain->ask_rid) : "?",
                           a->brain->ask_b,
                           a->brain->ask_kind == 2 ? "我给了确定答案，等你确认或纠正"
                                                   : "我没把握，等你告诉我");
                else
                    printf("  现在没有挂着的追问。\n");
                printf("  本次会话现场学到 %zu 条 / 改口 %zu 次。\n",
                       a->brain->n_rel_learned, a->brain->n_revised);
                continue;
            }
            case CMD_REVISE: {
                /* 观测改口语义：同一对词、同一条关系上，后说的观测替掉先说的对立极性。
                 * 默认开；off 是 A/B 用的对照（回到「两个极性并存 → 报矛盾」的旧语义）。 */
                const char *arg = (cmd[6] == ' ') ? cmd + 7 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && *arg) {
                    if (strcmp(arg, "on") == 0) AIP_ST(g_obs_revise, 1);
                    else if (strcmp(arg, "off") == 0) AIP_ST(g_obs_revise, 0);
                    else { printf("[用法] ::revise on|off\n"); continue; }
                }
                printf("[改口语义 = %s]（后说的观测替掉同一条边上先说的对立极性）\n",
                       g_obs_revise ? "开（默认）" : "关（旧语义：两个极性并存）");
                printf("  本次会话改口 %zu 次；关掉之后同一段对话会报「互相矛盾的依据」。\n",
                       a->brain->n_revised);
                /* **修正的记忆（来源监控）**：改口时落下的 [修正:…] 标记节点。
                 * 它是留痕：说得出「这件事被改过口」，而**不是**知识
                 * （不进关系表、不参与走边）——旧观测也不会因此复活。 */
                size_t nrev = 0;
                printf("  修正的记忆（[修正:…] 标记节点，改口时经受审通道落下）：\n");
                for (size_t i = 0; i < a->brain->pool->count; ++i) {
                    Token *t = a->brain->pool->tokens[i];
                    if (!t || t->is_garbage || !t->name) continue;
                    if (strncmp(t->name, MICRO_REVISE_TOKEN_PREFIX,
                                strlen(MICRO_REVISE_TOKEN_PREFIX)) != 0) continue;
                    nrev++;
                    const char *back = "-";
                    for (size_t j = 0; j < t->count; ++j)
                        if (token_assocs_ro(t)[j].main && token_assocs_ro(t)[j].main->name) {
                            back = token_assocs_ro(t)[j].main->name;
                            break;
                        }
                    printf("    %s  ←  %s\n", t->name, back);
                }
                if (nrev == 0) printf("    （还没有：这一会话里没发生过改口）\n");
                printf("  临时符号节点（草稿）：%s（::op 看清单 / ::op 回收临时）\n",
                       "[临:…]，不存盘");
                continue;
            }
            case CMD_RELNAT: {
                const char *arg = (cmd[6] == ' ') ? cmd + 7 : NULL;   /* "relnat" = 6 字节 */
                while (arg && *arg == ' ') arg++;
                if (arg && *arg) {
                    if (strcmp(arg, "on") == 0) a->brain->rel_nat = 1;
                    else if (strcmp(arg, "off") == 0) a->brain->rel_nat = 0;
                    else { printf("[用法] ::relnat on|off\n"); continue; }
                }
                printf("[自然说法 = %s]（%s）\n", a->brain->rel_nat ? "开" : "关（默认）",
                       a->brain->rel_nat
                           ? "`能/可以` 当「会」、`是 一种 X` 剥量词（说和问两边一致）"
                           : "只认声明过的关系词（老行为）");
                continue;
            }
            case CMD_RELINFER: {
                const char *arg = (cmd[8] == ' ') ? cmd + 9 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && *arg) {
                    if (strcmp(arg, "on") == 0) a->brain->rel_off = 0;
                    else if (strcmp(arg, "off") == 0) a->brain->rel_off = 1;
                    else { printf("[用法] ::relinfer on|off\n"); continue; }
                }
                printf("[关系层 = %s]（现场学到 %zu 条，推理答是 %zu / 答不是 %zu，多跳 %zu）\n",
                       a->brain->rel_off ? "关（不推理、也不现场学知识）"
                                         : "开（默认：类型化关系 + 传递推理 + 对话中现学）",
                       a->brain->n_rel_learned, a->brain->n_rel_yes,
                       a->brain->n_rel_no, a->brain->n_rel_deep);
                continue;
            }
            case CMD_VIEW: {
                const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && strcmp(arg, "clear") == 0) {
                    a->brain->view_who = NULL;
                    printf("[回到我自己的视角]\n");
                    continue;
                }
                if (arg && *arg) {
                    a->brain->view_who = pool_token_intern(a->brain->pool, arg);
                    printf("[已站到「%s」的视角]（我自己的假设他看不见）\n", arg);
                } else {
                    printf("[当前视角 = %s]\n",
                           a->brain->view_who && a->brain->view_who->name
                               ? a->brain->view_who->name : "我自己");
                    printf("  说「他 觉得 <问题>」也能临时换过去（只那一轮有效）\n");
                }
                continue;
            }
            case CMD_WORLD: {
                const char *arg = (cmd[5] == ' ') ? cmd + 6 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && *arg) {
                    if (strcmp(arg, "open") == 0) a->brain->closed_world = 0;
                    else if (strcmp(arg, "closed") == 0) a->brain->closed_world = 1;
                    else { printf("[用法] ::world open|closed\n"); continue; }
                }
                printf("[世界假设 = %s]\n", a->brain->closed_world
                       ? "闭合（知识库里没写就算假 —— **这是一个假设**）"
                       : "开放（知识库里没写就是不知道，默认）");
                printf("  开放：推不出否定时说「不知道」；否定靠**公理**（比如「属于」独占）。\n");
                printf("  闭合：「没写就是假」，答得快但会自信地说错。\n");
                continue;
            }
            case CMD_VERIFYWRITES: {
                const char *arg = (cmd[12] == ' ') ? cmd + 13 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && *arg) {
                    if (strcmp(arg, "on") == 0) a->brain->verify_writes = 1;
                    else if (strcmp(arg, "off") == 0) a->brain->verify_writes = 0;
                    else { printf("[用法] ::verifywrites on|off\n"); continue; }
                }
                printf("[写后读回校验 = %s]（校验过 %zu 次，不符 %zu 次）\n",
                       a->brain->verify_writes ? "开" : "关（默认）",
                       a->brain->n_verify_ok, a->brain->n_verify_miss);
                continue;
            }
            case CMD_SEGREPORT: {
                /* §6.236 `AIP_SEGTIME=1` 一直在**收集** `seg_ns/seg_hits`，却**没有任何出口** ——
                 * 想量热点时只能看到 0 行输出（实测白找了两轮）。这里补一个打印口。 */
                AI *B = a->brain;
                printf("[分段耗时]（AIP_SEGTIME=%s）\n",
                       ai_seg_on() ? "开" : "关（数据全是 0）");
                double total = 0.0;
                for (int i = 0; i < AI_SEG_N; ++i) total += (double)B->seg_ns[i] / 1e6;
                for (int i = 0; i < AI_SEG_N; ++i) {
                    double ms = (double)B->seg_ns[i] / 1e6;
                    uint32_t h = B->seg_hits[i];
                    printf("  %-10s 次数 %-8u 总 %8.1f ms  均 %7.3f ms  （占 %.1f%%）\n",
                           AI_SEG_NAMES[i], h, ms, h ? ms / (double)h : 0.0,
                           total > 0 ? ms * 100.0 / total : 0.0);
                }
                printf("  维护细分：巩固 %.1f ms（%u 次） / GC %.1f ms（%u 次） / 睡眠 %.1f ms（%u 轮）\n",
                       (double)B->mnt_ns[0] / 1e6, B->mnt_hits[0],
                       (double)B->mnt_ns[1] / 1e6, B->mnt_hits[1],
                       (double)B->mnt_ns[2] / 1e6, B->mnt_hits[2]);
                printf("  合计 %.1f ms\n", total);
                continue;
            }
            case CMD_REVCHECK: {
                /* §6.214 反查表是"只追加 + 读时校验"的；**漏写**一条的后果是漏知识，
                 * 所以这里拿图本身当基准逐条对拍：图上有的，(dst 的桶里) 必须有。 */
                AI *B = a->brain;
                size_t want = 0, missing = 0;
                if (B && B->pool) {
                    TokenPool *p = B->pool;
                    for (size_t i = 0; i < p->count; ++i) {
                        Token *t = p->tokens[i];
                        if (!t || t->is_garbage) continue;
                        for (size_t k = 0; k < t->count; ++k) {
                            const AssocEntry *e = &token_assocs_ro(t)[k];
                            if (!e->main) continue;
                            for (RelId r = 1; r < REL_DYN_BASE; ++r) {
                                uint16_t bit = REL_BIT(r);
                                if (e->rel & bit) {
                                    want++;
                                    if (!pool_rev_has(p, e->main, t->id, r, 0)) {
                                        missing++;
                                        if (missing <= 5)
                                            printf("[revcheck] 缺：%s -[%s]-> %s\n",
                                                   t->name ? t->name : "?",
                                                   rel_name_of(B, r) ? rel_name_of(B, r) : "?",
                                                   e->main->name ? e->main->name : "?");
                                    }
                                }
                                if (e->nrel & bit) {
                                    want++;
                                    if (!pool_rev_has(p, e->main, t->id, r, 1)) {
                                        missing++;
                                        if (missing <= 5)
                                            printf("[revcheck] 缺（否定）：%s -[不 %s]-> %s\n",
                                                   t->name ? t->name : "?",
                                                   rel_name_of(B, r) ? rel_name_of(B, r) : "?",
                                                   e->main->name ? e->main->name : "?");
                                    }
                                }
                            }
                            if (e->dyn) {
                                want++;
                                if (!pool_rev_has(p, e->main, t->id,
                                                  (uint32_t)(REL_DYN_BASE + e->dyn - 1),
                                                  edge_dyn_neg(e) ? 1 : 0)) {
                                    missing++;
                                    if (missing <= 5) {
                                        const char *dn = rel_dyn_name(B, (RelId)(REL_DYN_BASE + e->dyn - 1));
                                        printf("[revcheck] 缺（动态 %s）：%s -> %s\n",
                                               dn ? dn : "?", t->name ? t->name : "?",
                                               e->main->name ? e->main->name : "?");
                                    }
                                }
                            }
                        }
                    }
                    printf("[revcheck] 图上应有 %zu 条；反查表缺 %zu 条；条目总数 %zu\n",
                           want, missing, p->rev_n);
                } else printf("[revcheck] 没有池子\n");
                continue;
            }
            case CMD_DERIVEDUMP: {
                AI *B = a->brain;
                /* §6.684 这个观察面 dump 的"规范状态"**包含 emb** —— 惰性化之后
                 * 读盘态先没有 emb，不补建就会和训练态差一大堆行（model_roundtrip 抓到）。 */
                ai_embed_ensure(B);
                for (size_t i = 0; i < B->pool->count; ++i) {
                    Token *t = B->pool->tokens[i];
                    if (!t || !t->name) continue;
                    uint64_t h1 = 1469598103934665603ull, h2 = h1, h3 = h1;
                    for (int k = 0; k < EMB_DIM; ++k) {
                        if (t->emb)     { h3 = (h3 ^ (uint8_t)t->emb[k])     * 1099511628211ull; }
                    }
                    (void)h1; (void)h2;   /* §6.299 hv/hv_prev 已删：这两个哈希没有载体了 */
                    uint32_t ib = 0; float iv = 0.0f;
                    /* §6.196 边界用 `idf_n`（数组真实长度），不是 `pool->count`：
                     * 重建 idf 之后还会造词，用当前词数当边界就**越界读**
                     * （和 `ai_idf_of()` 注释里记的是同一个坑，这里又犯了一次）。
                     * ASan：`::derivedump` 在池子长过 idf_n 之后 heap-buffer-overflow。 */
                    if (B->idf && i < B->idf_n) { iv = B->idf[i]; memcpy(&ib, &iv, 4); }
                    printf("D %u %s hv=%016llx hvp=%016llx emb=%016llx idf=%.6g/%08x\n",
                           t->id, t->name, (unsigned long long)h1, (unsigned long long)h2,
                           (unsigned long long)h3, (double)iv, ib);
                }
                for (size_t q = 0; q < AI_MAX_SLOTS; ++q) {
                    if (!B->slots[q].n) continue;
                    printf("S %zu sig=%u n=%zu :", q, B->slots[q].sig, B->slots[q].n);
                    for (size_t m = 0; m < B->slots[q].n; ++m)
                        printf(" %u", B->slots[q].members[m] ? B->slots[q].members[m]->id : 0u);
                    printf("\n");
                }
                for (size_t d = 0; d < B->dynrel_n; ++d)
                    printf("R %zu %s\n", d, B->dynrel_name[d] ? B->dynrel_name[d] : "(null)");
                for (size_t t = 0; t < AI_MAX_TOPICS; ++t) {
                    if (!B->topics[t].n && !B->topics[t].votes) continue;
                    printf("P %zu n=%zu votes=%u :", t, B->topics[t].n, B->topics[t].votes);
                    for (size_t k = 0; k < B->topics[t].n; ++k)
                        printf(" %u", B->topics[t].seen[k] ? B->topics[t].seen[k]->id : 0u);
                    printf("\n");
                }
                for (size_t q = 0; q < B->pairs_n; ++q) {
                    const AISentPair *pr = &B->pairs[q];
                    printf("Q %zu t=%u in:", q, (unsigned)pr->topic);
                    for (size_t k = 0; k < pr->in_n; ++k)
                        printf(" %u", pr->in[k] ? pr->in[k]->id : 0u);
                    printf(" out:");
                    for (size_t k = 0; k < pr->out_n; ++k)
                        printf(" %u", pr->out[k] ? pr->out[k]->id : 0u);
                    printf("\n");
                }
                for (size_t i = 0; i < B->pool->count; ++i) {
                    Token *t = B->pool->tokens[i];
                    if (!t || !t->name) continue;
                    printf("N %u cap=%zu parent=%d\n", t->id, t->cap,
                           t->parent ? (int)t->parent->id : -1);
                }
                printf("Z self=%d good=%d bad=%d unk=%d causal=%d sgood=%d sbad=%d pself=%d"
                       " fself=%d split=%d expr:",
                       B->self ? (int)B->self->id : -1, B->good ? (int)B->good->id : -1,
                       B->bad ? (int)B->bad->id : -1,
                       B->unknowing ? (int)B->unknowing->id : -1,
                       B->causal ? (int)B->causal->id : -1,
                       B->social_good ? (int)B->social_good->id : -1,
                       B->social_bad ? (int)B->social_bad->id : -1,
                       B->past_self ? (int)B->past_self->id : -1,
                       B->future_self ? (int)B->future_self->id : -1,
                       B->split_tok ? (int)B->split_tok->id : -1);
                for (int q = 0; q < EXPR_COUNT; ++q)
                    printf(" %d", B->expr_root[q] ? (int)B->expr_root[q]->id : -1);
                printf("\n");
                for (size_t i = 0; i < B->others_n; ++i) {
                    const OtherModel *om = &B->others[i];
                    printf("O %zu who=%d trust=%.4f inter=%zu nbel=%zu nlearn=%zu :",
                           i, om->who ? (int)om->who->id : -1, (double)om->trust,
                           om->n_interactions, om->n_bel, om->n_bel_learned);
                    for (size_t k = 0; k < om->n_bel; ++k)
                        printf(" %d/%u/%d/%u",
                               om->bel[k].a ? (int)om->bel[k].a->id : -1,
                               (unsigned)om->bel[k].rid,
                               om->bel[k].b ? (int)om->bel[k].b->id : -1,
                               (unsigned)om->bel[k].neg);
                    printf("\n");
                }
                printf("Y pool count=%zu cap=%zu nbuck=%zu nent=%zu tick=%llu rng=%u gc=%u"
                       " trace=%zu cov=%d ratio=%d L1=%zu L2=%zu topic=%u focus=%zu cand=%d"
                       " energy=%.3f turns=%zu skipped=%zu meta=%.3f comfort=%.3f arousal=%.3f"
                       " fatigue=%.3f walks=%zu pairs=%zu skipcap=%zu\n",
                       B->pool->count, B->pool->cap, B->pool->n_buckets, B->pool->n_entries,
                       (unsigned long long)B->pool->current_tick, B->rng, B->gc_rng,
                       B->trace_n, B->last_retrieval_cov, B->last_token_ratio,
                       B->last_input_len, B->last_retrieval_len, B->cur_topic,
                       B->focus_n, B->n_candidates, (double)B->energy,
                       B->turns, B->last_skipped_n, (double)B->meta.total,
                       (double)B->inner.comfort, (double)B->inner.arousal,
                       (double)B->inner.fatigue, B->n_walks, B->pairs_n,
                       B->last_skipped_cap);
                printf("X slots_n=%zu n_frames=%zu n_rel_excl=%zu", B->slots_n, B->n_frames,
                       B->n_rel_excl_learned);
                for (size_t r = 0; r <= REL_TABLE_MAX; ++r) printf(" %u", (unsigned)B->rel_excl[r]);
                printf("\n");
                continue;
            }
            case CMD_WTRACE: {
                g_walk_trace = !g_walk_trace;
                printf("[游走跟踪 = %s]\n", g_walk_trace ? "开" : "关");
                continue;
            }
            case CMD_POOLDUMP: {
                ai_embed_ensure(a->brain);   /* §6.684 dump 行里有 emb 摘要（同 derivedump） */
                TokenPool *P = a->brain->pool;
                for (size_t i = 0; i < P->count; ++i) {
                    Token *t = P->tokens[i];
                    if (!t || !t->name) continue;
                    printf("T %u %s cnt=%zu nseq=%u miss=%u rmiss=%u cat=%u garb=%u mem=%u b=%llu tt=%llu\n",
                           t->id, t->name, t->count, t->next_seq, t->misses, t->recent_misses,
                           (unsigned)t->is_category, (unsigned)t->is_garbage,
                           (unsigned)t->mem_state,
                           (unsigned long long)t->birth_tick, (unsigned long long)t->last_touch_tick);
                    for (size_t j = 0; j < t->count; ++j) {
                        const AssocEntry *e = &token_assocs_ro(t)[j];
                        printf("  E %d h=%u s=%u mem=%u role=%u top=%u pat=%u rel=%u nrel=%u dyn=%u b=%llu tt=%llu act=%d",
                               e->main ? (int)e->main->id : -1, e->hits, e->seq,
                               (unsigned)e->mem_state, (unsigned)e->role, (unsigned)e->topic,
                               (unsigned)e->pattern, (unsigned)e->rel, (unsigned)e->nrel,
                               (unsigned)e->dyn,
                               (unsigned long long)e->birth_tick, (unsigned long long)e->last_touch_tick,
                               e->action ? (int)e->action->id : -1);
                        printf("\n");
                    }
                }
                continue;
            }
            case CMD_HYPO: {
                {   /* §6.118：假设下的结论沉淀成条件缓存（默认关） */
                    /* ⚠ `cmd` 不含 `::`："hypo cache off" 里 cmd[4] 才是空格
                     * （第一版写成 cmd[5] ⇒ 永远拿不到参数、只打用法 —— 第三次踩这个下标了）。 */
                    const char *aa = (cmd[4] == ' ') ? cmd + 5 : NULL;
                    while (aa && *aa == ' ') aa++;
                    if (aa && strncmp(aa, "cache", 5) == 0) {
                        const char *v = aa + 5;
                        while (*v == ' ') v++;
                        if (!strcmp(v, "on"))       a->brain->hypo_cache = 1;
                        else if (!strcmp(v, "off")) a->brain->hypo_cache = 0;
                        else if (*v) { printf("[用法] ::hypo cache on|off\n"); continue; }
                        printf("[假设结论沉淀 = %s]（%s）\n", a->brain->hypo_cache ? "开" : "关（默认）",
                               a->brain->hypo_cache
                                   ? "假设下的结论写成 `A —[前提]→ P → B`（P = 整条假设栈指纹）；栈一撤就失效"
                                   : "假设下的结论用完就丢（今天的行为）");
                        continue;
                    }
                }
                const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && strcmp(arg, "clear") == 0) {
                    hypo_clear(&a->brain->hypo);
                    printf("[假设已撤回，回到原本的知识]\n");
                    continue;
                }
                if (arg && strcmp(arg, "drop") == 0) {
                    if (hypo_pop(&a->brain->hypo)) printf("[弹掉最深一层假设]\n");
                    else printf("[没有可撤的假设]\n");
                    continue;
                }
                if (arg && strncmp(arg, "drop ", 5) == 0) {
                    /* ::hypo drop N —— 抽掉**指定**那一层（作用域回溯，不必从最深弹） */
                    int idx = atoi(arg + 5);
                    if (idx < 1 || (size_t)idx > a->brain->hypo.depth) {
                        printf("[用法] ::hypo drop <层号，从 1 起，当前共 %zu 层>\n",
                               a->brain->hypo.depth);
                        continue;
                    }
                    if (hypo_drop(&a->brain->hypo, (size_t)idx - 1))
                        printf("[抽掉了第 %d 层，剩下的层整体下移]\n", idx);
                    continue;
                }
                if (a->brain->hypo.depth == 0) {
                    printf("[当前没有假设]（说「如果 猫 会 飞」就可以进假设世界）\n");
                } else {
                    printf("[当前假设世界：%zu 层]\n", a->brain->hypo.depth);
                    for (size_t k = 0; k < a->brain->hypo.depth; ++k) {
                        const HypoFrame *fr = &a->brain->hypo.fr[k];
                        printf("   第 %zu 层%s：\n", k + 1,
                               (fr->who && fr->who->name) ? "（这一层算在「他」头上）" : "");
                        for (size_t i = 0; i < fr->n; ++i) {
                            const HypoFact *f = &fr->f[i];
                            printf("      %s%s %s %s%s %s\n",
                                   (fr->who && fr->who->name) ? fr->who->name : "",
                                   (fr->who && fr->who->name) ? " 以为：" : "",
                                   f->a && f->a->name ? f->a->name : "?",
                                   f->neg ? "不 " : "",
                                   rel_name_of(a->brain, f->rid),
                                   f->b && f->b->name ? f->b->name : "?");
                        }
                    }
                    printf("   （这些**只在推理时用**，没有写进知识库，也不会存盘）\n");
                }
                continue;
            }
            case CMD_DER: {
                const char *arg = (cmd[3] == ' ') ? cmd + 4 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && !strcmp(arg, "ids")) { der_ids_cmd(a->brain); continue; }
                int st = a->brain->der_style;
                if (arg && *arg) {
                    /* ::der <0-3> = 顺手换个风格再看一遍（等价于 ::style N） */
                    int v = atoi(arg);
                    if (v >= 0 && v <= 3) st = v;
                }
                /* 允许 `::der A 关系 B`：现场构造一条链来看（不改任何东西） */
                char *dup = NULL;
                if (arg && *arg && !isdigit((unsigned char)*arg)) {
                    dup = (char *)malloc(strlen(arg) + 1);
                    if (dup) {
                        memcpy(dup, arg, strlen(arg) + 1);
                        char *w[4] = {NULL, NULL, NULL, NULL}; size_t nw = 0;
                        for (char *p2 = dup; *p2 && nw < 4; ) {
                            while (*p2 == ' ') p2++;
                            if (!*p2) break;
                            w[nw++] = p2;
                            while (*p2 && *p2 != ' ') p2++;
                            if (*p2) *p2++ = 0;
                        }
                        /* §6.796 `::der 猫 不 会 飞` 这种否定式（和 ::why 一样，4 个词） */
                        int der_neg = 0;
                        if (nw == 4 && !strcmp(w[1], "不")) {
                            w[1] = w[2]; w[2] = w[3]; nw = 3; der_neg = 1;
                        }
                        const RelDef *rd = (nw >= 2) ? rel_by_name(w[1]) : NULL;
                        /* §6.795 和 `::why` 一样：关系词不在清单里就查图里的动态关系 */
                        RelId dyn_rid = 0;
                        if (nw >= 2 && !rd) {
                            dyn_rid = rel_id_of(a->brain, w[1], 0);
                            if (dyn_rid && dyn_rid < REL_DYN_BASE) dyn_rid = 0;
                        }
                        RelId qrid = rd ? rd->id : dyn_rid;
                        Token *A = (nw >= 1) ? pool_find(a->brain->pool, w[0]) : NULL;
                        Token *B = (nw >= 3) ? pool_find(a->brain->pool, w[2]) : NULL;
                        if (nw == 3 && (rd || dyn_rid) && A && B) {
                            Derivation dd;
                            Proof pp;
                            der_reset(&dd);
                            rel_solve(a->brain, A, qrid, B, der_neg ? 1 : 0, &pp);
                            if (pp.status == 0) rel_solve(a->brain, A, qrid, B, der_neg ? 0 : 1, &pp);
                            if (pp.status != 0) {
                                der_from_proof(a->brain, &dd, A, qrid, B, &pp);
                                dd.has_claim = 1;
                                {   /* status 记的是**肯定式**的真值（rel.h:1098）⇒ 否定式显示翻转 */
                                    int truth = der_neg ? -pp.status : pp.status;
                                    der_conclude(&dd, truth, 85);
                                }
                            } else {
                                dd.has_claim = 1;
                                der_goal(&dd, A, qrid, B);
                                der_gap(&dd, "知识库里推不出真也推不出假");
                                der_conclude(&dd, 0, 0);
                            }
                            der_verify(a->brain, &dd);
                            der_dump(a->brain, &dd, st, stdout);
                        } else {
                            printf("[用法] ::der [0-3]   或   ::der <主语> <关系词> <宾语>\n");
                        }
                        free(dup);
                        continue;
                    }
                }
                der_dump(a->brain, &a->brain->last_der, st, stdout);
                continue;
            }
            case CMD_STYLE: {
                const char *arg = (cmd[5] == ' ') ? cmd + 6 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && *arg) {
                    int v = atoi(arg);
                    if (v < 0 || v > 3) { printf("[用法] ::style 0|1|2|3\n"); continue; }
                    a->brain->der_style = v;
                }
                printf("[输出风格 = %d：%s]\n", a->brain->der_style,
                       der_style_name(a->brain->der_style));
                printf("  0 = 只给结论   1 = 结论 + 链（默认）   2 = 只给链   3 = 符号化\n");
                printf("  （同一份链，换种说法而已 —— 语言不是重点，链才是）\n");
                if (a->brain->last_der.n) {
                    char line[400];
                    der_say(a->brain, &a->brain->last_der, a->brain->der_style,
                            line, sizeof line);
                    printf("  上一轮这句话现在这么说：%s\n", line);
                }
                continue;
            }
            case CMD_NEAR: {
                const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;
                while (arg && *arg == ' ') arg++;
                if (!arg || !*arg) { printf("[用法] ::near <词>\n"); continue; }
                Token *t = pool_token_intern(a->brain->pool, arg);
                if (!t) { printf("[取不到这个词]\n"); continue; }
                ai_embed_ensure(a->brain);           /* §6.684 惰性：::near 要读 emb */
                int nz = 0;
                if (t->emb) for (size_t d = 0; d < EMB_DIM; ++d) if (t->emb[d]) { nz = 1; break; }
                if (!nz) {
                    printf("[%s] 还没有分布式表示（图里没有它的边）\n", arg);
                    continue;
                }
                /* 一趟扫完取前 8（榜尾比对，规模小，不做堆） */
                Token *top[8] = {0}; float sc[8] = {0};
                for (size_t i = 0; i < a->brain->pool->count; ++i) {
                    Token *u = a->brain->pool->tokens[i];
                    if (!u->emb || u->is_garbage || u == t) continue;
                    if (!u->name || u->name[0] == '[') continue;
                    float v = emb_cosine(t->emb, u->emb);
                    for (int k = 0; k < 8; ++k) {
                        if (!top[k] || v > sc[k]) {
                            for (int m = 7; m > k; --m) { top[m] = top[m-1]; sc[m] = sc[m-1]; }
                            top[k] = u; sc[k] = v;
                            break;
                        }
                    }
                }
                printf("[%s] 的语义邻居（emb 余弦，不要求有直接边）:\n", arg);
                for (int k = 0; k < 8 && top[k]; ++k)
                    printf("   %-8s %5.1f%%\n", top[k]->name, 100.0 * (double)sc[k]);
                continue;
            }
            case CMD_SCHEMA: {
                schema_cmd(a->brain, carg ? carg : "");
                continue;
            }
            case CMD_PATHINDEX: {
                pathindex_cmd(a->brain, carg ? carg : "");
                continue;
            }
            case CMD_PLANFWD: {
                const char *r = carg ? carg : "";
                char nm[64] = {0}; char abuf[PRED_MAX_ARGS][64];
                char *args[PRED_MAX_ARGS]; size_t na = 0;
                if (!parse_atom_cmd(r, nm, sizeof nm, abuf, args, &na)) {
                    printf("[前向规划] 用法：::planfwd <名字>(<参数,…>)\n");
                    continue;
                }
                char out[4096];
                int steps = 0, cost = 0, hit = 0;
                int rc = rule_plan_forward(a->brain, nm, args, na, out, sizeof out, &steps, &cost, &hit);
                printf("[前向规划] %s(%s", nm, args[0]);
                for (size_t i = 1; i < na; ++i) printf(",%s", args[i]);
                printf(") ⇒ ");
                if (rc == 1) printf("**可达**（规则尝试 %d、代价 %d）\n", steps, cost);
                else if (rc == 2) printf("**超出深度/代价/步数预算**（规则尝试 %d；不猜）\n", steps);
                else if (rc == -1) printf("**结构错误**\n");
                else printf("**不可达（未知，不是假）**（规则尝试 %d）\n", steps);
                if (out[0]) printf("%s", out);
                continue;
            }
            case CMD_SISMIGRATE: {
                const char *arg = carg ? carg : "";
                while (*arg == ' ') arg++;
                sismigrate_run(a->brain, !strcmp(arg, "--apply"));
                continue;
            }
            case CMD_IRFRONT: {
                irfront_cmd(a->brain, carg ? carg : "");
                continue;
            }
            case CMD_IRPARITY: {
                irparity_cmd(a->brain, carg ? carg : "");
                continue;
            }
            case CMD_IR: {
                ir_cmd(a->brain, carg ? carg : "");
                continue;
            }
            case CMD_PATHBENCH: {
                path_bench_cmd(a->brain, carg ? carg : "");
                continue;
            }
            case CMD_ANALOGY: {
                /* §7.092 换成类型化路径类比（原 emb 向量算术已移除，sim_mode=emb 仅留作 R5 对照） */
                analogy_cmd(a->brain, carg ? carg : "");
                continue;
            }
            case CMD_GEN: {
                const char *arg = (cmd[3] == ' ') ? cmd + 4 : NULL;
                while (arg && *arg == ' ') arg++;
                cmd_gen(a->brain, arg);
                continue;
            }
            case CMD_THINK: {
                const char *arg = (cmd[5] == ' ') ? cmd + 6 : NULL;
                while (arg && *arg == ' ') arg++;
                cmd_think(a->brain, arg);
                continue;
            }
            case CMD_TOKENS: {
                size_t top = 20;
                const char *arg = (cmd[6] == ' ') ? cmd + 7 : NULL;
                if (arg) { long v = strtol(arg, NULL, 10); if (v > 0 && v < 100000) top = (size_t)v; }
                cmd_tokens(a->brain, top);
                continue;
            }
            case CMD_DRIVE: {
                const char *arg = (cmd[5] == ' ') ? cmd + 6 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && *arg) {
                    if (!strcmp(arg, "on"))       a->brain->drive_on = 1;
                    else if (!strcmp(arg, "off")) a->brain->drive_on = 0;
                    else { printf("[用法] ::drive [on|off]\n"); continue; }
                }
                drive_policy_step(a->brain);
                printf("[驱动参与决策 = %s]\n", a->brain->drive_on ? "开" : "关（默认）");
                printf("  当前驱动：舒适=%.2f 唤醒=%.2f 疲劳=%.2f\n",
                       a->brain->inner.comfort, a->brain->inner.arousal, a->brain->inner.fatigue);
                printf("  耦合表（驱动 → 参数 → 生效条件 → 增减）：\n");
                for (size_t i = 0; i < AI_DRIVE_N; ++i) {
                    const DriveCoupling *c = &AI_DRIVE[i];
                    float v = ai_drive_value(a->brain, c->drive);
                    int active = (v >= c->lo && v <= c->hi);
                    printf("    %-4s → %-6s  %.2f..%.2f  %+d  %s%s\n",
                           c->drive, c->param, c->lo, c->hi, c->delta, c->note,
                           active ? "  ← 现在命中" : "");
                }
                printf("  这一轮生效：思考步数 %+d、生成长度 %+d、激活阈值 %+.2f\n",
                       a->brain->drive_d_steps, a->brain->drive_d_gen,
                       (double)a->brain->drive_d_cutoff);
                printf("  没打开时这些修正**一律不施加**（行为与从前逐字节相同）\n");
                continue;
            }
            case CMD_ACT: {
                /* 受审的外部执行 + 写文件（层在 action.h；这里只做参数分发）。
                 * 默认关：没 `::act on` 之前 action_run/write 一律拒，并且**留理由**。 */
                const char *arg = (cmd[3] == ' ') ? cmd + 4 : NULL;
                while (arg && *arg == ' ') arg++;
                if (!arg || !*arg) { action_print(a->brain); continue; }
                if (!strcmp(arg, "on")) {
                    a->brain->act_on = 1;
                    printf("[外部执行 + 写文件 = 开]白名单 / 超时 / 账 / 观测标记见下：\n");
                    action_print(a->brain);
                    continue;
                }
                if (!strcmp(arg, "off")) {
                    a->brain->act_on = 0;
                    printf("[外部执行 + 写文件 = 关]（再跑一律拒）\n");
                    continue;
                }
                if (strncmp(arg, "run", 3) == 0 && (arg[3] == 0 || arg[3] == ' ')) {
                    const char *rest = arg + 3;
                    while (*rest == ' ') rest++;
                    int rc = action_run(a->brain, rest);
                    if (rc == -2) {
                        printf("[没跑] %s\n", action_book()->last_reason);
                    } else {
                        printf("[跑了] rc=%d（%ld ms）%s%s\n", rc, action_book()->last_ms,
                               action_book()->last_reason[0] ? " " : "", action_book()->last_reason);
                        action_print_out("    ");
                        if (action_book()->last_mark[0])
                            printf("    落图：%s（观测标记，不是知识）\n", action_book()->last_mark);
                    }
                    continue;
                }
                if (strncmp(arg, "write", 5) == 0 && (arg[5] == 0 || arg[5] == ' ')) {
                    const char *rest = arg + 5;
                    while (*rest == ' ') rest++;
                    char path[ACTION_PATH_CAP] = {0};
                    size_t k = 0;
                    const char *q = rest;
                    while (*q && *q != ' ' && *q != '\t' && k + 1 < sizeof path) path[k++] = *q++;
                    path[k] = 0;
                    while (*q == ' ' || *q == '\t') q++;
                    /* 文本里支持 `\n` `\t` `\\` 三个转义 —— 否则**多行源码根本写不进去**
                     * （一条命令就是一行输入；这是 CLI 的语法，不是 action.h 的语义）。 */
                    char body[8192];
                    size_t bn = 0;
                    for (const char *p2 = q; *p2 && bn + 1 < sizeof body; ++p2) {
                        if (p2[0] == '\\' && p2[1] == 'n')      { body[bn++] = '\n'; p2++; }
                        else if (p2[0] == '\\' && p2[1] == 't') { body[bn++] = '\t'; p2++; }
                        else if (p2[0] == '\\' && p2[1] == '\\') { body[bn++] = '\\'; p2++; }
                        else                                     body[bn++] = *p2;
                    }
                    body[bn] = 0;
                    int rc = action_write_file(a->brain, path, body);
                    if (rc == -2)      printf("[没写] %s\n", action_book()->last_reason);
                    else if (rc != 0)  printf("[没写成] %s\n", action_book()->last_reason);
                    else               printf("[写了] %s（%zu 字节）→ 落图 %s\n",
                                              path, (size_t)bn, action_book()->last_mark);
                    continue;
                }
                if (strncmp(arg, "out", 3) == 0 && (arg[3] == 0 || arg[3] == ' ')) {
                    action_print_out("");
                    continue;
                }
                if (strncmp(arg, "timeout", 7) == 0 && (arg[7] == 0 || arg[7] == ' ')) {
                    const char *v = arg + 7;
                    while (*v == ' ') v++;
                    action_set_timeout(strtol(v, NULL, 10));
                    printf("[超时覆盖 = %ld ms]（0 = 用白名单表里每条自己的；上限 %ld）\n",
                           action_timeout_override(), ACTION_TIMEOUT_MAX);
                    continue;
                }
                printf("[用法] ::act on|off｜run <命令…>｜write <相对路径> <文本…>｜out｜timeout <ms>\n");
                continue;
            }
            case CMD_CODE: {
                /* 写-跑-看错-改（降级版）：一次真实闭环，痕留在 code.h 的 CodeRun 里。 */
                const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && strncmp(arg, "multi", 5) == 0) {
                    const char *v = arg + 5;
                    while (*v == ' ') v++;
                    if (!strcmp(v, "on"))       a->brain->code_multi = 1;
                    else if (!strcmp(v, "off")) a->brain->code_multi = 0;
                    else if (*v) { printf("[用法] ::code multi on|off\n"); continue; }
                    printf("[多轮自我修正 = %s]（最多改 %s）\n", a->brain->code_multi ? "开" : "关（默认）",
                           a->brain->code_multi ? "3 次（第二次还编不过就用**新的错误**再认规则再改）" : "1 次");
                    continue;
                }
                if (arg && strncmp(arg, "strict", 6) == 0) {
                    const char *v = arg + 6;
                    while (*v == ' ') v++;
                    if (!strcmp(v, "on"))        a->brain->code_strict = 1;
                    else if (!strcmp(v, "off"))  a->brain->code_strict = 0;
                    else if (*v) { printf("[用法] ::code strict on|off\n"); continue; }
                    printf("[测试判据 = %s]（%s）\n", a->brain->code_strict ? "严格" : "只看退出码（默认）",
                           a->brain->code_strict ? "产物 rc=0 但打了 FAIL 行 ⇒ 也算红" : "FAIL 行只报数、不参与判定");
                    continue;
                }
                if (arg && strncmp(arg, "plan", 4) == 0) {
                    /* §6.872 需求分解：一句话 → 需求树（必需/可选/排除）→ 可执行要点 */
                    const char *d = arg + 4;
                    while (*d == ' ') d++;
                    if (!*d) { printf("[用法] ::code plan <一句话需求，比如 写一个跑酷游戏>\n"); continue; }
                    /* §6.878 `::code plan --data <描述>`：额外打印它实际用到的 plan.triples 边 */
                    int show_edges = 0, do_write = 0, strict_mode = 0;
                    while (d[0] == '-' && d[1] == '-') {
                        if (strncmp(d, "--data", 6) == 0) {
                            show_edges = 1; d += 6;
                        } else if (strncmp(d, "--write", 7) == 0) {   /* §6.887 需求 → 可编译骨架 */
                            do_write = 1; d += 7;
                        } else if (strncmp(d, "--strict", 8) == 0) {  /* §6.912 未覆盖要点记为失败（CI） */
                            strict_mode = 1; d += 8;
                        } else break;
                        while (*d == ' ') d++;
                        if (!*d) { printf("[用法] ::code plan [--data|--write] <一句话需求>\n"); break; }
                    }
                    if (!*d) continue;
                    if (do_write) {
                        char *wb = malloc(2048);
                        if (!wb) { printf("[没内存]\n"); continue; }
                        wb[0] = 0;
                        int wr = code_plan_write(a->brain, d, wb, 2048, strict_mode);
                        printf("[plan --write] %s\n", wb);
                        free(wb);
                        if (wr < 0)
                            printf("[提示] 需求根没匹配上，或拆出来没有可执行要点\n");
                        continue;
                    }
                    char *pb = malloc(16384);
                    if (!pb) { printf("[没内存]\n"); continue; }
                    pb[0] = 0;
                    int nl = code_plan_ex(a->brain, d, pb, 16384, show_edges);
                    printf("%s", pb);
                    free(pb);
                    if (nl < 0)
                        printf("[提示] 需求根没匹配上：先在 code/knowledge/plan.triples 里登记这条需求\n");
                    else if (nl == 0)
                        printf("[提示] 拆出来了但没有可执行要点（补 --[实现]--> 边）\n");
                    continue;
                }
                if (arg && strncmp(arg, "accept", 6) == 0) {
                    /* §6.934 “无理由不落盘”的硬闸门：学来的东西要进图，必须
                     * ① 有理由 ② 有证据 ③ 还能编译；缺一样就拒绝，并说缺什么。 */
                    const char *want = arg + 6;
                    while (*want == ' ') want++;
                    if (!*want) { printf("[用法] ::code accept <描述|all>（把学到的候选审进待灌区）\n"); continue; }
                    FILE *f = fopen("_t/learn/accepted.tsv", "rb");
                    if (!f) { printf("[接受] 没有候选（先 ::code learn）\n"); continue; }
                    char line[4096];
                    int total = 0, okn = 0, skipped = 0;
                    mkdir("_t/learn", 0755);
                    FILE *g = fopen("_t/learn/graph.triples", "ab");
                    while (fgets(line, sizeof line, f)) {
                        total++;
                        char *t1 = strchr(line, '\t');
                        if (!t1) continue;
                        *t1 = 0;
                        char *cand = t1 + 1;
                        char *t2 = strchr(cand, '\t');
                        if (!t2) continue;
                        *t2 = 0;
                        char *rat = t2 + 1;
                        char *t3 = strchr(rat, '\t');
                        if (!t3) continue;
                        *t3 = 0;
                        char *evi = t3 + 1;
                        char *t4 = strchr(evi, '\t');
                        char *tstr = NULL;
                        if (t4) { *t4 = 0; tstr = t4 + 1; }
                        char *nl = strchr(evi, '\n');
                        if (nl) *nl = 0;
                        if (tstr) { char *nl2 = strchr(tstr, '\n'); if (nl2) *nl2 = 0; }
                        if (strcmp(want, "all") != 0 && strcmp(line, want) != 0) continue;
                        if (!rat[0] || !evi[0]) {
                            printf("[接受] 拒绝：缺%s（无理由/无证据不落盘）\n",
                                   !rat[0] ? "理由" : "证据");
                            skipped++;
                            continue;
                        }
                        char cmd[512];
                        snprintf(cmd, sizeof cmd, "gcc -std=c11 -w -o %s.out %s > /dev/null 2>&1", cand, cand);
                        { int crc = system(cmd); (void)crc; }
                        char bin[600];
                        snprintf(bin, sizeof bin, "%s.out", cand);
                        FILE *bf = fopen(bin, "rb");
                        if (!bf) { printf("[接受] 拒绝：候选编译不过（%s），不落盘\n", cand); skipped++; continue; }
                        fclose(bf);
                        /* §6.935 重跑教师 TESTS：测试不是文件里的装饰，accept 时再验一遍 */
                        if (tstr && tstr[0]) {
                            int tbad = 0, tn = 0;
                            char *sv2 = NULL;
                            char *copy = strdup(tstr);
                            if (copy) {
                                for (char *one = strtok_r(copy, ";", &sv2); one && !tbad;
                                     one = strtok_r(NULL, ";", &sv2)) {
                                    char *arrow = strstr(one, "=>");
                                    if (!arrow) continue;
                                    *arrow = 0;
                                    const char *inp = one, *outp = arrow + 2;
                                    tn++;
                                    char ip[160], op[160], ocmd[1200];
                                    snprintf(ip, sizeof ip, "_t/learn/acc_%ld.in", (long)getpid());
                                    snprintf(op, sizeof op, "_t/learn/acc_%ld.out", (long)getpid());
                                    FILE *inf = fopen(ip, "wb");
                                    if (inf) { fprintf(inf, "%s\n", inp); fclose(inf); }
                                    snprintf(ocmd, sizeof ocmd, "timeout 5 %s < %s > %s 2>/dev/null", bin, ip, op);
                                    { int trc2 = system(ocmd); (void)trc2; }
                                    char gotv[512] = {0};
                                    FILE *of2 = fopen(op, "rb");
                                    if (of2) { size_t n2 = fread(gotv, 1, sizeof gotv - 1, of2); gotv[n2] = 0; fclose(of2); }
                                    char a1[512] = {0}, b1[512] = {0};
                                    size_t an2 = 0, bn2 = 0;
                                    for (const char *q2 = gotv; *q2 && an2 + 1 < sizeof a1; ++q2)
                                        if (*q2 != ' ' && *q2 != '\t' && *q2 != '\n' && *q2 != '\r') a1[an2++] = *q2;
                                    for (const char *q2 = outp; *q2 && bn2 + 1 < sizeof b1; ++q2)
                                        if (*q2 != ' ' && *q2 != '\t' && *q2 != '\n' && *q2 != '\r') b1[bn2++] = *q2;
                                    if (strcmp(a1, b1) != 0) tbad = 1;
                                }
                                free(copy);
                            }
                            if (tbad) {
                                printf("[接受] 拒绝：测试重跑没过（%d 条里有一条不对），不落盘\n", tn);
                                skipped++;
                                continue;
                            }
                        }
                        if (g) {
                            fprintf(g, "学习:%s\t理由\t%s\n", line, rat);
                            fprintf(g, "学习:%s\t证据\t%s（重新编译通过）\n", line, evi);
                            fprintf(g, "学习:%s\t知识来源\t学来的（教师+验证）\n", line);
                        }
                        printf("[接受] 通过：%s（理由/证据/编译三样齐）\n", line);
                        okn++;
                    }
                    fclose(f);
                    if (g) fclose(g);
                    printf("[接受] 扫了 %d 条，通过 %d，拒绝 %d；待灌区 _t/learn/graph.triples\n",
                           total, okn, skipped);
                    printf("       进图：::ingest _t/learn/graph.triples（进图仍标“学来的”）\n");
                    continue;
                }
                if (arg && strncmp(arg, "learn", 5) == 0) {
                    /* §6.920 自学闭环 v1：本地先做；不会才问教师；**无理由/无证据/编译不过都不落盘**。 */
                    const char *d = arg + 5;
                    while (*d == ' ') d++;
                    int py = 0, force = 0;
                    for (;;) {
                        if (!strncmp(d, "--py", 4)) { py = 1; d += 4; while (*d == ' ') d++; }
                        else if (!strncmp(d, "--force", 7)) { force = 1; d += 7; while (*d == ' ') d++; }
                        else break;
                    }
                    if (!*d) { printf("[用法] ::code learn [--py] [--force] <中文任务描述>\n"); continue; }
                    char nb0[512] = {0};
                    int sr0 = py ? -1 : code_synth(a->brain, d, nb0, sizeof nb0);
                    if (sr0 == 0 && !force) {
                        printf("[学习] 本地已经会了（合成+自测通过），不需要教师：%s\n", d);
                        continue;
                    }
                    if (sr0 == 0 && force) {
                        /* §7.001 本地“自测通过”不等于语义对：--force 允许请教师重新核对，
                         * 教师的 TESTS 是**独立**的验收（本地自测只证明它自己那两条过）。 */
                        printf("[学习] 本地自测通过，但按 --force 请教师复核：%s\n", d);
                    }
                    if (strstr(nb0, "写文件失败") && strstr(nb0, "链：")) {
                        printf("[学习] 本地其实会，但写入门关着（先 ::act on 再重试）；本轮不落盘。\n");
                        continue;
                    }
                    /* §6.951 Python teacher-free 回放：同一描述以前学过，就重跑存的 TESTS，
                     * 全过直接复用，不再打扰教师；不过就当作“学过的失效”，不落盘。 */
                    if (py) {
                        int replayed = 0;
                        FILE *af = fopen("_t/py/accepted.tsv", "rb");
                        if (af) {
                            char line[4096];
                            while (fgets(line, sizeof line, af)) {
                                char *t1 = strchr(line, '\t');
                                if (!t1) continue;
                                *t1 = 0;
                                if (strcmp(line, d) != 0) continue;
                                char *cand = t1 + 1;
                                char *t2 = strchr(cand, '\t');
                                if (!t2) continue;
                                *t2 = 0;
                                char *rest = t2 + 1;
                                char *t4 = NULL;
                                for (int k = 0; k < 2 && rest; ++k) { t4 = strchr(rest, '\t'); if (!t4) break; rest = t4 + 1; }
                                if (!t4) continue;
                                char *tests = rest;
                                char *nl = strchr(tests, '\n');
                                if (nl) *nl = 0;
                                int tn = 0, bad = 0;
                                char *sv = NULL;
                                for (char *one = strtok_r(tests, ";", &sv); one;
                                     one = strtok_r(NULL, ";", &sv)) {
                                    char *ar = strstr(one, "=>");
                                    if (!ar) continue;
                                    *ar = 0;
                                    const char *inp = one, *exp = ar + 2;
                                    tn++;
                                    char ip[160], op[160], cmd2[700];
                                    snprintf(ip, sizeof ip, "_t/py/replay_%ld.in", (long)getpid());
                                    snprintf(op, sizeof op, "_t/py/replay_%ld.out", (long)getpid());
                                    FILE *inf = fopen(ip, "wb");
                                    if (inf) { fprintf(inf, "%s\n", inp); fclose(inf); }
                                    snprintf(cmd2, sizeof cmd2, "timeout 5 python3 %s < %s > %s 2>/dev/null", cand, ip, op);
                                    { int trc2 = system(cmd2); (void)trc2; }
                                    char gotv[512] = {0};
                                    FILE *of2 = fopen(op, "rb");
                                    if (of2) { size_t n2 = fread(gotv, 1, sizeof gotv - 1, of2); gotv[n2] = 0; fclose(of2); }
                                    char a1[512] = {0}, b1[512] = {0};
                                    size_t an2 = 0, bn2 = 0;
                                    for (const char *q2 = gotv; *q2 && an2 + 1 < sizeof a1; ++q2)
                                        if (*q2 != ' ' && *q2 != '\t' && *q2 != '\n' && *q2 != '\r') a1[an2++] = *q2;
                                    for (const char *q2 = exp; *q2 && bn2 + 1 < sizeof b1; ++q2)
                                        if (*q2 != ' ' && *q2 != '\t' && *q2 != '\n' && *q2 != '\r') b1[bn2++] = *q2;
                                    if (strcmp(a1, b1) != 0) { bad = 1; break; }
                                }
                                if (tn == 0) { printf("[学习] Python 回放：记录里没有可用测试，拒绝复用。\n"); }
                                else if (bad) { printf("[学习] Python 回放：存着的测试重跑没过，拒绝复用（%s）。\n", cand); }
                                else { printf("[学习] Python 回放通过（teacher-free）：%d 条测试全过，复用 %s\n", tn, cand); }
                                fclose(af);
                                af = NULL;
                                replayed = 1;
                                break;
                            }
                            if (af) fclose(af);
                        }
                        if (replayed) continue;
                    }
                    /* §6.952 先本地 Python 模板：自带 ≥2 条测试，跑过才算会；跑不过才问教师 */
                    if (py) {
                        char body[4096] = {0}, tbuf[1024] = {0}, nm[128] = {0};
                        if (code_py_template(a->brain, d, body, sizeof body, tbuf, sizeof tbuf,
                                             nm, sizeof nm)) {
                            char cpath[128], clog[160];
                            mkdir("_t", 0755); mkdir("_t/py", 0755);
                            snprintf(cpath, sizeof cpath, "_t/py/cand_%ld.py", (long)getpid());
                            snprintf(clog, sizeof clog, "_t/py/cand_%ld.log", (long)getpid());
                            FILE *cf = fopen(cpath, "wb");
                            if (cf) { fwrite(body, 1, strlen(body), cf); fclose(cf); }
                            if (!cf) { printf("[学习] 写不了 %s\n", cpath); }
                            else {
                                char ccmd[512];
                                snprintf(ccmd, sizeof ccmd, "python3 -m py_compile %s > %s 2>&1", cpath, clog);
                                int crc = system(ccmd);
                                if (crc != 0) printf("[学习] 模板语法没过（%s），不落盘。\n", cpath);
                                else {
                                    int tn = 0, bad = 0;
                                    /* §6.997 测试串要先**存一份**：下面 strtok 会把 tbuf 切碎，
                                     * 直接拿切碎的写 accepted.tsv ⇒ 回放时“没有可用测试”（实测）。 */
                                    char tbuf_save[1024];
                                    snprintf(tbuf_save, sizeof tbuf_save, "%s", tbuf);
                                    char *sv = NULL;
                                    for (char *one = strtok_r(tbuf, ";", &sv); one;
                                         one = strtok_r(NULL, ";", &sv)) {
                                        char *ar = strstr(one, "=>");
                                        if (!ar) continue;
                                        *ar = 0;
                                        const char *inp = one, *exp = ar + 2;
                                        tn++;
                                        char ip[160], op[160], ocmd[700];
                                        snprintf(ip, sizeof ip, "_t/py/t_%ld.in", (long)getpid());
                                        snprintf(op, sizeof op, "_t/py/t_%ld.out", (long)getpid());
                                        FILE *inf = fopen(ip, "wb");
                                        if (inf) { fprintf(inf, "%s\n", inp); fclose(inf); }
                                        snprintf(ocmd, sizeof ocmd,
                                                 "timeout 5 python3 %s < %s > %s 2>/dev/null", cpath, ip, op);
                                        { int trc = system(ocmd); (void)trc; }
                                        char gotv[512] = {0};
                                        FILE *of = fopen(op, "rb");
                                        if (of) { size_t n2 = fread(gotv, 1, sizeof gotv - 1, of); gotv[n2] = 0; fclose(of); }
                                        char a1[512] = {0}, b1[512] = {0};
                                        size_t an2 = 0, bn2 = 0;
                                        for (const char *q2 = gotv; *q2 && an2 + 1 < sizeof a1; ++q2)
                                            if (*q2 != ' ' && *q2 != '\t' && *q2 != '\n' && *q2 != '\r') a1[an2++] = *q2;
                                        for (const char *q2 = exp; *q2 && bn2 + 1 < sizeof b1; ++q2)
                                            if (*q2 != ' ' && *q2 != '\t' && *q2 != '\n' && *q2 != '\r') b1[bn2++] = *q2;
                                        if (strcmp(a1, b1) != 0) { bad = 1; break; }
                                    }
                                    if (tn < 2 || bad) printf("[学习] 模板自测没过（%d 条），转问教师。\n", tn);
                                    else {
                                        FILE *af = fopen("_t/py/accepted.triples", "ab");
                                        if (af) {
                                            fprintf(af, "学习:%s\t理由\t本地模板「%s」的测试全过，先本地后教师。\n", d, nm);
                                            fprintf(af, "学习:%s\t证据\tpython3 语法检查 + 模板自带 %d 条测试全过（%s）\n", d, tn, cpath);
                                            fprintf(af, "学习:%s\t知识来源\t学来的（本地模板+验证）\n", d);
                                            fclose(af);
                                        }
                                        FILE *tsv = fopen("_t/py/accepted.tsv", "ab");
                                        if (tsv) { fprintf(tsv, "%s\t%s\t本地模板\t模板自测 %d/%d\t%s\n", d, cpath, tn, tn, tbuf_save); fclose(tsv); }
                                        FILE *rf = fopen("_t/py/registry.tsv", "ab");
                                        if (rf) { fprintf(rf, "%s\t%s\n", d, cpath); fclose(rf); }
                                        printf("[学习] 本地模板接受：%s（%d 条测试全过，没问教师）\n", nm, tn);
                                        printf("       候选：%s\n", cpath);
                                        continue;
                                    }
                                }
                            }
                        }
                    }
                    ToolCfg lc; tool_load(&lc);
                    if (!lc.on || !lc.url[0]) {
                        printf("[学习] 本地不会，且**不能瞎写**：外部教师没开/没配（::tool on + ::tool set 后重试）。\n");
                        printf("       本轮不落盘（理由：没有可验证的来源）。\n");
                        continue;
                    }
                    char qq[2048];
                    snprintf(qq, sizeof qq, "需求：%s\n本地合成器失败：%s\n请按格式给实现。",
                             d, nb0[0] ? nb0 : "（没有匹配）");
                    printf("[学习] 问教师（%s，思考强度 %s）…\n",
                           lc.model[0] ? lc.model : "?", lc.think >= 2 ? "高" : lc.think == 1 ? "中" : "低");
                    char *ans = (char *)malloc(65536);
                    char err[256] = {0};
                    if (!ans) { printf("[学习] 没内存\n"); continue; }
                    int okq = tool_ask_sys(&lc, LEARN_SYS, qq, ans, 65536, err, sizeof err);
                    if (!okq) {
                        printf("[学习] 教师没答上来：%s；不落盘。\n", err[0] ? err : "（没原因）");
                        free(ans);
                        continue;
                    }
                    /* 解析三段 */
                    const char *code = NULL, *rat = NULL, *evi = NULL;
                    size_t codelen = 0;
                    const char *f = py ? strstr(ans, "```python") : strstr(ans, "```c");
                    if (!f) f = strstr(ans, "```");
                    if (f) {
                        f = strchr(f, '\n');
                        if (f) {
                            f++;
                            const char *g = strstr(f, "```");
                            if (g) { code = f; codelen = (size_t)(g - f); }
                        }
                    }
                    const char *r = strstr(ans, "### RATIONALE");
                    if (r) {
                        r += strlen("### RATIONALE");
                        while (*r == '\n' || *r == ' ' || *r == '\r') r++;
                        const char *e = strstr(r, "### EVIDENCE");
                        if (e) { rat = r; evi = e + strlen("### EVIDENCE"); }
                        else rat = r;
                    }
                    if (evi) while (*evi == '\n' || *evi == ' ' || *evi == '\r') evi++;
                    /* §6.922 教师必须给可复现的 TESTS：内核自己跑，跑不过就拒绝 */
                    char tin[8][256] = {{0}}, tout[8][256] = {{0}};
                    int ntests = 0;
                    const char *ts = strstr(ans, "### TESTS");
                    if (ts) {
                        char tb[4096];
                        snprintf(tb, sizeof tb, "%s", ts + 9);
                        char *sv = NULL;
                        for (char *ln = strtok_r(tb, "\n\r", &sv); ln && ntests < 8;
                             ln = strtok_r(NULL, "\n\r", &sv)) {
                            char *inp = strstr(ln, "IN:");
                            char *outp = strstr(ln, "OUT:");
                            if (!inp || !outp || outp < inp) continue;
                            inp += 3;
                            while (*inp == ' ' || *inp == '\t') inp++;
                            char *ine = outp;
                            while (ine > inp && (ine[-1] == ' ' || ine[-1] == '\t' || ine[-1] == '=' ||
                                                 ine[-1] == '>' || ine[-1] == '`')) ine--;
                            if (ine <= inp) continue;
                            size_t il = (size_t)(ine - inp);
                            if (il >= sizeof tin[0]) il = sizeof tin[0] - 1;
                            memcpy(tin[ntests], inp, il); tin[ntests][il] = 0;
                            outp += 4;
                            while (*outp == ' ' || *outp == '\t') outp++;
                            size_t ol = strlen(outp);
                            while (ol && (outp[ol-1] == ' ' || outp[ol-1] == '\t' || outp[ol-1] == '`')) ol--;
                            if (ol >= sizeof tout[0]) ol = sizeof tout[0] - 1;
                            memcpy(tout[ntests], outp, ol); tout[ntests][ol] = 0;
                            ntests++;
                        }
                    }
                    mkdir("_t", 0755);
                    mkdir("_t/learn", 0755);
                    if (!code || codelen < 20) {
                        printf("[学习] 拒绝：回包里没有可编译的代码段（不落盘）。\n");
                        continue;
                    }
                    char rat1[1024] = {0}, evi1[1024] = {0};
                    if (rat) { size_t n = strcspn(rat, "\n"); if (n > 900) n = 900; memcpy(rat1, rat, n); rat1[n] = 0; }
                    if (evi) { size_t n = strcspn(evi, "\n"); if (n > 900) n = 900; memcpy(evi1, evi, n); evi1[n] = 0; }
                    learn_flatten(rat1, rat1, sizeof rat1);
                    learn_flatten(evi1, evi1, sizeof evi1);
                    if (!rat1[0]) { printf("[学习] 拒绝：**没有理由**（§6.919：无理由不落盘）。\n"); continue; }
                    if (!evi1[0]) { printf("[学习] 拒绝：**没有证据**（§6.919：无证据不落盘）。\n"); continue; }
                    char cpath[128], clog[160];
                    if (py) { mkdir("_t", 0755); mkdir("_t/py", 0755); }
                    snprintf(cpath, sizeof cpath, py ? "_t/py/cand_%ld.py" : "_t/learn/cand_%ld.c", (long)getpid());
                    snprintf(clog, sizeof clog, "_t/learn/cand_%ld.log", (long)getpid());
                    FILE *cf = fopen(cpath, "wb");
                    if (!cf) { printf("[学习] 写不了 %s\n", cpath); free(ans); continue; }
                    fwrite(code, 1, codelen, cf);
                    fclose(cf);
                    char ccmd[512];
                    if (py) snprintf(ccmd, sizeof ccmd, "python3 -m py_compile %s > %s 2>&1", cpath, clog);
                    else snprintf(ccmd, sizeof ccmd,
                             "gcc -std=c11 -w -o %s.out %s > %s 2>&1", cpath, cpath, clog);
                    int crc = system(ccmd);
                    if (crc != 0) {
                        printf("[学习] 拒绝：编译没过（%s；证据在 %s），不落盘。\n", cpath, clog);
                        free(ans);
                        continue;
                    }
                    if (ntests < 2) {
                        printf("[学习] 拒绝：**教师没给够测试**（TESTS 少于 2 条；编译过不算证明）。\n");
                        free(ans);
                        continue;
                    }
                    int passed = 0;
                    for (int ti = 0; ti < ntests; ++ti) {
                        char ipath[160], opath[160], ocmd[700];
                        snprintf(ipath, sizeof ipath, "_t/learn/cand_%ld.in", (long)getpid());
                        snprintf(opath, sizeof opath, "_t/learn/cand_%ld.out.txt", (long)getpid());
                        FILE *inf = fopen(ipath, "wb");
                        if (inf) { fprintf(inf, "%s\n", tin[ti]); fclose(inf); }
                        if (py) snprintf(ocmd, sizeof ocmd, "timeout 5 python3 %s < %s > %s 2>/dev/null", cpath, ipath, opath);
                        else snprintf(ocmd, sizeof ocmd,
                                 "timeout 5 %s.out < %s > %s 2>/dev/null", cpath, ipath, opath);
                        { int trc = system(ocmd); (void)trc; }
                        char gotv[512] = {0};
                        FILE *of = fopen(opath, "rb");
                        if (of) { size_t n = fread(gotv, 1, sizeof gotv - 1, of); gotv[n] = 0; fclose(of); }
                        /* 归一化空白再比（不去猜格式） */
                        char a1[512] = {0}, b1[512] = {0};
                        size_t an = 0, bn = 0;
                        for (const char *q = gotv; *q && an + 1 < sizeof a1; ++q)
                            if (*q != ' ' && *q != '\t' && *q != '\n' && *q != '\r') a1[an++] = *q;
                        for (const char *q = tout[ti]; *q && bn + 1 < sizeof b1; ++q)
                            if (*q != ' ' && *q != '\t' && *q != '\n' && *q != '\r') b1[bn++] = *q;
                        if (!strcmp(a1, b1)) { passed++; continue; }
                        printf("[学习] 拒绝：教师测试没过（IN:「%s」期望「%s」实际「%s」）。\n",
                               tin[ti], tout[ti], gotv[0] ? gotv : "(空)");
                        break;
                    }
                    if (passed < ntests) { free(ans); continue; }
                    if (py) { mkdir("_t/py", 0755); }
                    FILE *af = fopen(py ? "_t/py/accepted.triples" : "_t/learn/accepted.triples", "ab");
                    if (af) {
                        FILE *tsv = fopen(py ? "_t/py/accepted.tsv" : "_t/learn/accepted.tsv", "ab");
                        if (tsv) {
                            char tenc[2048];
                            size_t te = 0;
                            tenc[0] = 0;
                            for (int ti = 0; ti < ntests && te + 8 < sizeof tenc; ++ti)
                                te += (size_t)snprintf(tenc + te, sizeof tenc - te, "%s=>%s;",
                                                       tin[ti], tout[ti]);
                            fprintf(tsv, "%s\t%s\t%s\t%s\t%s\n", d, cpath, rat1, evi1, tenc);
                            fclose(tsv);
                        }
                        fprintf(af, "学习:%s\t理由\t%s\n", d, rat1);
                        fprintf(af, "学习:%s\t证据\t%s（%s + 教师测试 %d/%d 通过，候选 %s）\n",
                                d, evi1, py ? "python3 语法检查通过" : "gcc 编译通过",
                                passed, ntests, cpath);
                        fclose(af);
                    }
                    {   /* §6.923 记住：同一描述下次不叫教师也能做（teacher-free 的最小形态） */
                        mkdir("_t", 0755);
                        mkdir("_t/learn", 0755);
                        FILE *rf = fopen(py ? "_t/py/registry.tsv" : "_t/learn/registry.tsv", "ab");
                        if (rf) { fprintf(rf, "%s\t%s\n", d, cpath); fclose(rf); }
                        curious_resolve(d);
                    }
                    printf(py ? "[学习] 接受：python3 语法检查过了，且有理由+证据。\n"
                              : "[学习] 接受：编译过了，且有理由+证据。\n");
                    printf(py ? "       候选：%s（python3 可运行）\n" : "       候选：%s（.out 可运行）\n", cpath);
                    printf("       理由：%s\n       证据：%s\n", rat1, evi1);
                    printf(py ? "       落盘：_t/py/accepted.triples（Python 侧，暂不进 C 主图）\n"
                              : "       落盘：::ingest _t/learn/accepted.triples（审核后再进主图）\n");
                    free(ans);
                    continue;
                }
                if (arg && strncmp(arg, "synth", 5) == 0) {
                    /* §6.700 合成器 v1：中文描述 → 图里查任务/骨架/代码 → 落地 → 闭环 */
                    const char *d = arg + 5;
                    while (*d == ' ') d++;
                    if (!*d) { printf("[用法] ::code synth <中文任务描述>\n"); continue; }
                    char nb[512] = {0};
                    int sr;
                    if (aip_registry_replay(a->brain, d) == 0) {
                        sr = 0;
                        snprintf(nb, sizeof nb, "本地记住的解（teacher-free）");
                    } else {
                        sr = code_synth(a->brain, d, nb, sizeof nb);
                    }
                    /* §6.837/§6.834 **只在“确实没匹配”时**加两道兜底：操作类归一 → 同义改写。 */
                    if (sr == -1 && strstr(nb, "没有匹配")) {
                        char cn[1024];
                        if (code_struct_canon(a->brain, d, cn, sizeof cn)) {
                            char nb3[512] = {0};
                            int sr3 = code_synth(a->brain, cn, nb3, sizeof nb3);
                            if (sr3 != -1) {
                                printf("[结构] %s\n", cn);
                                snprintf(nb, sizeof nb, "（结构匹配）%s", nb3);
                                sr = sr3;
                            }
                        }
                    }
                    if (sr == -1 && strstr(nb, "没有匹配")) {
                        char rw[1024];
                        if (code_rewrite(a->brain, d, rw, sizeof rw)) {
                            char nb2[512] = {0};
                            int sr2 = code_synth(a->brain, rw, nb2, sizeof nb2);
                            if (sr2 != -1) {
                                printf("[改写] %s => %s\n", d, rw);
                                snprintf(nb, sizeof nb, "（改写后命中）%s", nb2);
                                sr = sr2;
                            }
                        }
                    }
                    if (sr != 0) {
                        /* §6.923 教师关掉后仍能做：查学习注册表（同描述 → 记住的候选） */
                        FILE *rf = fopen("_t/learn/registry.tsv", "rb");
                        char hit[512] = {0};
                        if (rf) {
                            char rl[2048];
                            while (fgets(rl, sizeof rl, rf)) {
                                char *tab = strchr(rl, '\t');
                                if (!tab) continue;
                                *tab = 0;
                                char *cp = tab + 1;
                                char *nl2 = strchr(cp, '\n');
                                if (nl2) *nl2 = 0;
                                if (!strcmp(rl, d)) { snprintf(hit, sizeof hit, "%s", cp); break; }
                            }
                            fclose(rf);
                        }
                        if (hit[0]) {
                            char dst[160];
                            mkdir("_t", 0755);
                            mkdir("_t/work", 0755);
                            snprintf(dst, sizeof dst, "_t/work/synth_learn_%ld.c", (long)getpid());
                            FILE *sf = fopen(hit, "rb"), *df = fopen(dst, "wb");
                            int cp_ok = 0;
                            if (sf && df) {
                                char buf[4096];
                                size_t n;
                                while ((n = fread(buf, 1, sizeof buf, sf)) > 0) fwrite(buf, 1, n, df);
                                cp_ok = 1;
                            }
                            if (sf) fclose(sf);
                            if (df) fclose(df);
                            if (cp_ok) {
                                char lnote[512] = {0};
                                char rel[200];
                                snprintf(rel, sizeof rel, "synth_learn_%ld.c", (long)getpid());
                                int lr = code_test_file(a->brain, rel, lnote, sizeof lnote);
                                if (lr == 0) {
                                    printf("[合成] 本地记住的解（学习来的，教师已关）：%s\n", hit);
                                    printf("       ⇒ **写出来了，而且测试全绿**（%s）\n", lnote);
                                    sr = 0;
                                    snprintf(nb, sizeof nb, "本地记住的解（teacher-free）");
                                }
                            }
                        }
                    }
                    printf("[合成] %s\n", nb[0] ? nb : "（没做成）");
                    if (sr == 0) printf("       ⇒ **写出来了，而且测试全绿**（%s）\n", "::code 看痕");
                    else printf("       ⇒ 没过（rc=%d）；产物在 _t/work/ 下，源码不会替你编造\n", sr);
                    if (sr != 0) curious_enqueue(d, nb[0] ? nb : "（没有匹配）");
                    if (sr != 0) {   /* §6.917 干活时也不会了：auto 开着就先搜索再问（默认关） */
                        ToolCfg ta; tool_load(&ta);
                        if (ta.on && ta.auto_escalate) {
                            char qq[1024];
                            snprintf(qq, sizeof qq,
                                     "用 C 实现这个需求：%s。本地合成器没做出来（rc=%d），"
                                     "请给可执行的实现步骤或排查建议。", d, sr);
                            printf("[升级] 合成失败，按配置先搜索再问外部大模型…\n");
                            tool_escalate_once(&ta, qq);
                        }
                    }
                    continue;
                }
                if (arg && strncmp(arg, "frag", 4) == 0 && (arg[4] == 0 || arg[4] == ' ')) {
                    /* §6.710 片段检索：图里灌进来的**真实函数体**（`tools/c2triples.sh`）怎么找出来。
                     * 只读；不带关键词就报总量。 */
                    const char *kw = arg + 4;
                    while (*kw == ' ') kw++;
                    code_frag_search(a->brain, kw);
                    continue;
                }
                if (arg && strncmp(arg, "test", 4) == 0) {
                    const char *t = arg + 4;
                    while (*t == ' ') t++;
                    if (!*t) { printf("[用法] ::code test <目录|文件.c>\n"); continue; }
                    char nb[512] = {0};
                    size_t tl = strlen(t);
                    if (tl > 2 && !strcmp(t + tl - 2, ".c"))   /* 单文件 ⇒ 先走闭环再跑 */
                        (void)code_test_file(a->brain, t, nb, sizeof nb);
                    else
                        (void)code_test_dir(a->brain, t, nb, sizeof nb);
                    printf("[测试] %s\n", nb[0] ? nb : "（没跑成）");
                    continue;
                }
                if (arg && strncmp(arg, "build", 5) == 0) {
                    const char *dir = arg + 5;
                    while (*dir == ' ') dir++;
                    char nb[512] = {0};
                    (void)code_build_dir(a->brain, dir, nb, sizeof nb);
                    printf("[多文件] %s\n", nb[0] ? nb : "（没跑成）");
                    continue;
                }
                if (arg && strncmp(arg, "try", 3) == 0 && (arg[3] == 0 || arg[3] == ' ')) {
                    const char *rel = arg + 3;
                    while (*rel == ' ') rel++;
                    int rc = code_round(a->brain, rel);
                    code_print();
                    if (rc == -2) printf("  （没跑成）\n");
                    continue;
                }
                if (arg && *arg) {
                    printf("[用法] ::code try <相对路径>（文件在 " ACTION_WORK_DIR "/ 里）｜::code 看痕\n");
                    continue;
                }
                code_print();
                continue;
            }
            case CMD_FEAT: {
                /* **特征集合 → 概念**（§6.91）：把每个特征词的**入边来源**当一票，
                 * 看哪个词被命中最多次。**只读**（不写图、不改知识），措辞明说是"联想"不是"判定"。
                 * ⚠ 参数下标：`cmd` 不含 `::` ⇒ "feat 毛" 里 cmd[4]=' '、cmd+5 是参数
                 *   （第一版写成 cmd[5]/cmd+6，于是永远拿不到参数、只会打用法 —— 实测踩到）。 */
                const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;
                while (arg && *arg == ' ') arg++;
                if (!arg || !*arg) { printf("[用法] ::feat <特征词> [特征词…]（如 ::feat 红 透亮 上下凹）\n"); continue; }
                char tmp[256];
                snprintf(tmp, sizeof tmp, "%s", arg);
                char *fw[8]; size_t nf = 0;
                for (char *q = tmp; *q && nf < 8; ) {
                    while (*q == ' ' || *q == '\t') q++;
                    if (!*q) break;
                    fw[nf++] = q;
                    while (*q && *q != ' ' && *q != '\t') q++;
                    if (*q) *q++ = 0;
                }
                AI *b = a->brain;
                const Token *cand[64]; size_t hit[64], nc = 0;
                uint64_t strength[64];       /* 边**强度**之和（`ai_edge_weight`，不是简单计数） */
                size_t found = 0;
                for (size_t i = 0; i < nf; ++i) {
                    Token *f = pool_find(b->pool, fw[i]);
                    printf("  [%s] %s\n", fw[i], f ? "在图上" : "不在图上");
                    if (!f) continue;
                    found++;
                    for (size_t t = 0; t < b->pool->count; ++t) {
                        Token *T2 = b->pool->tokens[t];
                        if (!T2 || T2->is_garbage || T2 == f || !T2->name || T2->name[0] == '[') continue;
                        /* 只投**关系边**（`rel`/`nrel` 有位的那些），不算共现边 ——
                         * 第一版把共现存边也投了，于是「都/有」这种虚词排第一（实测：
                         * `::feat 毛` 答"动物/有/都"，而不是"猫"）⇒ 收窄之后才对。 */
                        int points = 0;
                        for (size_t e = 0; e < T2->count; ++e) {
                            const AssocEntry *ed = &token_assocs_ro(T2)[e];
                            if (ed->main != f) continue;
                            if (!ed->rel && !ed->nrel && !ed->dyn) continue;
                            points = 1; break;
                        }
                        if (!points) continue;
                        uint64_t wsum = 0;
                        for (size_t e = 0; e < T2->count; ++e) {
                            const AssocEntry *ed2 = &token_assocs_ro(T2)[e];
                            if (ed2->main != f) continue;
                            if (!ed2->rel && !ed2->nrel && !ed2->dyn) continue;
                            wsum += ai_edge_weight(b, ed2);
                        }
                        size_t k = 0;
                        for (; k < nc; ++k) if (cand[k] == T2) break;
                        if (k == nc) { if (nc >= 64) continue; cand[nc] = T2; hit[nc] = 1;
                                       strength[nc] = wsum; nc++; }
                        else { hit[k]++; strength[k] += wsum; }
                    }
                }
                if (!found) { printf("  （没有一个特征词在图上 ⇒ 联想不起来）\n"); continue; }
                /* 按命中数排前 4（小数组，直接选） */
                printf("[像是什么]（命中特征数 / 共 %zu 个特征词）：\n", found);
                for (int rank = 0; rank < 4 && nc > 0; ++rank) {
                    /* **按边强度排**（`ai_edge_weight` 现算：来源档/hits/关系位都算进去），
                     * 命中数只当并列时的次序 —— 以前是纯计数，等于把"基准知识"和"偶发共现"当一样重。 */
                    size_t best = 0;
                    for (size_t k = 1; k < nc; ++k)
                        if (strength[k] > strength[best] ||
                            (strength[k] == strength[best] && hit[k] > hit[best])) best = k;
                    if (strength[best] == 0) break;
                    printf("  %s   命中 %zu/%zu   强度 %llu\n", cand[best]->name ? cand[best]->name : "?",
                           hit[best], found, (unsigned long long)strength[best]);
                    strength[best] = 0; hit[best] = 0;
                }
                printf("  （这是**联想**：按「谁指向这些特征」投票；不是判定，命中少就是不像）\n");
                continue;
            }
            case CMD_CHAR: {
                const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;   /* ⚠ cmd 不含 :: ⇒ 下标从 4 起 */
                while (arg && *arg == ' ') arg++;
                if (!arg || !*arg) { printf("[用法] ::char on|off|queue|<文本>\n"); continue; }
                if (!strcmp(arg, "on"))  { a->brain->char_stream = 1;
                    printf("[逐字接地 = 开]（输入先**按顺序**接地；不分词，字符按顺序当「词」进思维。"
                           "分词器仍在，`::char off` 就回去）\n"); continue; }
                if (!strcmp(arg, "off")) { a->brain->char_stream = 0;
                    printf("[逐字接地 = 关（默认）]（走分词器 `ai_tokenize`，行为与一直以来的样子一致）\n");
                    continue; }
                if (!strcmp(arg, "queue")) {
                    printf("[字符队列] %zu 字节：%s\n", a->brain->cq_n,
                           a->brain->cq_n ? a->brain->cq : "（空）");
                    continue;
                }
                ai_char_ground(a->brain, arg);
                printf("[顺序接地] 接进 %zu 字节；队列现有 %zu 字节\n",
                       strlen(arg), a->brain->cq_n);
                continue;
            }
            case CMD_TSET: {
                const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;
                while (arg && *arg == ' ') arg++;
                if (!arg || !*arg) { printf("[用法] ::tset clear｜::tset <词>\n"); continue; }
                if (!strcmp(arg, "clear")) {
                    size_t n = 0;
                    for (size_t i = 0; i < a->brain->pool->count; ++i) {
                        Token *t = a->brain->pool->tokens[i];
                        if (!t || t->is_garbage) continue;
                        for (size_t e = 0; e < t->count; ++e) {
                            if (token_assocs(t)[e].n_tset) { token_assocs(t)[e].n_tset = 0; n++; }
                        }
                    }
                    printf("[时刻集合] 清了 %zu 条边（**只清这份历史记录**，不动 birth/last 两个时刻）\n", n);
                    continue;
                }
                Token *t = pool_find(a->brain->pool, arg);
                if (!t) { printf("[时刻集合] 图上没有 %s\n", arg); continue; }
                printf("[%s] 的边各自被观测过的 tick：\n", arg);
                for (size_t e = 0; e < t->count; ++e) {
                    const AssocEntry *ed = &token_assocs_ro(t)[e];
                    if (!ed->n_tset) continue;
                    printf("  → %-16s {", ed->main && ed->main->name ? ed->main->name : "?");
                    for (uint8_t k = 0; k < ed->n_tset && k < 4; ++k) printf("%s%u", k ? "," : "", ed->tset[k]);
                    printf("}\n");
                }
                continue;
            }
            case CMD_ORDER: {
                const char *arg = (cmd[5] == ' ') ? cmd + 6 : NULL;
                while (arg && *arg == ' ') arg++;
                char w1[48] = {0}, w2[48] = {0};
                if (!arg || sscanf(arg, "%47s %47s", w1, w2) != 2) {
                    printf("[用法] ::order <A> <B>（谁先出现）\n");
                    continue;
                }
                const Token *A = find_token_const(a->brain->pool, w1);
                const Token *B = find_token_const(a->brain->pool, w2);
                if (!A || !B) { printf("[找不到词：%s %s]\n", w1, w2); continue; }
                if (A == B) { printf("[%s 就是它自己，没有先后]\n", w1); continue; }
                /* 顺序不再只看"首次见到"一个点：给出**区间**（第一次 / 最近一次被碰）——
                 * 只看首次的话，"早就见过但最近一直没动"和"一直在用"看起来一样。 */
                printf("[顺序] %s：首次见到 tick=%llu，最近一次 tick=%llu；"
                       "%s：首次见到 tick=%llu，最近一次 tick=%llu\n",
                       w1, (unsigned long long)A->birth_tick,
                       (unsigned long long)A->last_touch_tick,
                       w2, (unsigned long long)B->birth_tick,
                       (unsigned long long)B->last_touch_tick);
                /* **先看图里写着的顺序**（`next_in_time` 链 / `[关系:之后]` 标记边）——
                 * 那是"写进图的结构"，比"第一次见到的 tick"硬；图里没说才退回 tick。
                 * 这一条补的是 audit §6.57 记的缺口：结构写进图了、查询层没接。 */
                char owhy[192];
                int ohops = 0;
                int ord = token_order_between(A, B, owhy, sizeof owhy, &ohops);
                if (ord != 0) {
                    printf("  → 图里的顺序：**%s 先**（依据：%s）—— 这是**写进图的结构**\n",
                           ord > 0 ? w1 : w2, owhy);
                    if (ohops) printf("     链长 %d 跳（沿着 `next_in_time` 走出来的）\n", ohops);
                }
                if (A->birth_tick == B->birth_tick)
                    printf("  → 同一轮里出现的（先后看不出来：tick 一样）\n");
                else
                    printf("  → **%s 先**（早 %llu tick）\n",
                           A->birth_tick < B->birth_tick ? w1 : w2,
                           (unsigned long long)(A->birth_tick < B->birth_tick
                                                ? B->birth_tick - A->birth_tick
                                                : A->birth_tick - B->birth_tick));
                /* 图与 tick 说法不一致时**照实说**（tick 只记"第一次见到"，不是真相） */
                if (ord != 0) {
                    int tick_says = (A->birth_tick == B->birth_tick) ? 0
                                  : (A->birth_tick < B->birth_tick) ? +1 : -1;
                    if (tick_says != ord)
                        printf("  注意：tick 那边的说法是「%s」，和图里的结构**不一致** ——"
                               "以图里的为准（tick 只记'第一次见到'）\n",
                               tick_says == 0 ? "同一轮里出现的（先后看不出来）"
                                              : (tick_says > 0 ? w1 : w2));
                }
                /* 顺序证据：最早把两个词连在一起的 [时刻:] 标记 */
                {
                    unsigned long long best = 0;
                    int found = 0;
                    for (size_t i = 0; i < a->brain->pool->count; ++i) {
                        const Token *m = a->brain->pool->tokens[i];
                        if (!m || !m->name || strncmp(m->name, "[时刻:", 9) != 0) continue;
                        int ha = 0, hb = 0;
                        for (size_t j = 0; j < m->count; ++j) {
                            if (token_assocs_ro(m)[j].main == A) ha = 1;
                            if (token_assocs_ro(m)[j].main == B) hb = 1;
                        }
                        if (!(ha && hb)) continue;
                        unsigned long long n = strtoull(m->name + 9, NULL, 10);
                        if (!found || n < best) { best = n; found = 1; }
                    }
                    if (found)
                        printf("  证据：最早同时连上它们的时刻标记是 [时刻:%llu]\n", best);
                    else
                        printf("  证据：图里没有同时连上它们的 [时刻:] 标记（这次只看首次见到的时间）\n");
                }
                continue;
            }
            case CMD_WGATE: {
                const char *arg0 = (cmd[7] == ' ') ? cmd + 8 : NULL;
                while (arg0 && *arg0 == ' ') arg0++;
                if (arg0 && strncmp(arg0, "tier", 4) == 0) {
                    const char *v = arg0 + 4;
                    while (*v == ' ') v++;
                    if (!strcmp(v, "on"))       a->brain->wgate_tier = 1;
                    else if (!strcmp(v, "off")) a->brain->wgate_tier = 0;
                    else if (*v) { printf("[用法] ::wgate tier on|off\n"); continue; }
                    printf("[闸门分层判据 = %s]（%s）\n", a->brain->wgate_tier ? "开" : "关（默认）",
                           a->brain->wgate_tier
                               ? "高档直接沉淀 / **中档要有旁证** / 低档拦 + 一条硬门槛（没旁证就拦）"
                               : "原来的单阈值");
                    continue;
                }
                const char *arg = (cmd[5] == ' ') ? cmd + 6 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && *arg) {
                    if (!strcmp(arg, "on"))       a->brain->write_gate_off = 0;
                    else if (!strcmp(arg, "off")) a->brain->write_gate_off = 1;
                    /* `::wgate ev on|off`：闸门里的**候选证据项**（默认关，先 A/B） */
                    else if (!strncmp(arg, "ev", 2)) {
                        const char *v = arg + 2;
                        while (*v == ' ') v++;
                        if (!strcmp(v, "on"))       a->brain->wgate_ev = 1;
                        else if (!strcmp(v, "off")) a->brain->wgate_ev = 0;
                        else { printf("[用法] ::wgate ev on|off\n"); continue; }
                    }
                    else { printf("[用法] ::wgate on|off | ::wgate ev on|off\n"); continue; }
                }
                printf("[写入分级闸门 = %s]\n", a->brain->write_gate_off ? "关（默认）" : "开");
                printf("  评分（与代码同一份）：0.25·生词 + 0.20·自模型信任 + 0.20·提及"
                       " + 0.20·信息量 + 0.075·惊讶 + 0.075·不累\n");
                if (a->brain->wgate_ev)
                    printf("  候选证据项 = 开（默认）：再加 0.20·support（链底可信度 − 每跳 %.2f），"
                           "并从三个常数项里各让一点；阈值同时也换成在候选总体上量的那一套"
                           "（%.2f/%.2f）\n", AI_WGATE_HOP_PENALTY,
                           AI_WGATE_EV_KNOWLEDGE, AI_WGATE_EV_LONGTERM);
                else
                    printf("  候选证据项 = 关（`::wgate ev on` 打开，AIP_WGATE_EV=1）\n");
                printf("  分层：≥%.2f 长期 / ≥%.2f 知识 / 更低 = 情境层%s\n",
                       ai_wgate_longterm(a->brain), ai_wgate_knowledge(a->brain),
                       a->brain->write_gate_off ? "（关着时照写）" : "（**不落库**）");
                if (a->brain->last_write_imp < 0.0)
                    printf("  最近一次关系写入的重要度：（还没写过）\n");
                else {
                    printf("  最近一次关系写入的重要度：%.2f（%s）\n",
                           a->brain->last_write_imp,
                           ai_write_layer_of(a->brain, a->brain->last_write_imp));
                    printf("  那条候选自己的证据：链 %d 跳 / 链底 %d 分 / 证据档 %s\n",
                           a->brain->last_write_hops, a->brain->last_write_cred,
                           think_evidence_name(a->brain->last_write_ev, 0));
                }
                continue;
            }
            case CMD_PREMHOLD: {
                const char *arg = (cmd[8] == ' ') ? cmd + 9 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && *arg) {
                    if (!strcmp(arg, "verified"))        a->brain->prem_hold_activate = 2;
                    else if (!strcmp(arg, "activate"))   a->brain->prem_hold_activate = 1;
                    else if (!strcmp(arg, "mention"))    a->brain->prem_hold_activate = 0;
                    else { printf("[用法] ::premhold mention|activate\n"); continue; }
                }
                printf("[前提成立判据 = %s]\n", a->brain->prem_hold_activate == 0
                       ? "mention（默认：只在注意窗口里算成立）"
                       : (a->brain->prem_hold_activate == 1
                          ? "activate（窗口里没有时，图上够得着也算）"
                          : "verified（够得着**且前提本身有据**才算）"));
                printf("  activate 档用的是**受限扩散**（深度≤2、能量≥0.25、从权重≥0.3 的焦点词出发）\n");
                printf("  前提本身**被提到**永远算成立；这一档只回答「没提到，但它成立吗」\n");
                continue;
            }
            case CMD_LANG: {
                /* §6.639 `::lang list|load <code>|current|off` */
                const char *r = carg ? carg : "";
                while (*r == ' ' || *r == '\t') r++;
                if (!*r || !strncmp(r, "current", 7)) {
                    if (g_lang_n == 0) printf("[语言包] 没装（都按中文处理）\n");
                    else printf("[语言包] 当前 = %s（%zu 个词，词序 %s）\n", g_lang_code, g_lang_n,
                                g_lang_sov ? "SOV" : "SVO");
                    continue;
                }
                if (!strncmp(r, "setorder", 8)) {
                    const char *v = r + 8;
                    while (*v == ' ' || *v == '\t') v++;
                    if (!strncmp(v, "SOV", 3) || !strncmp(v, "sov", 3) ||
                        !strncmp(v, "SVO", 3) || !strncmp(v, "svo", 3)) {
                        int sov = (v[0] == 'S' || v[0] == 's') && (v[1] == 'O' || v[1] == 'o');
                        char dir[256];
                        snprintf(dir, sizeof dir, "%s", g_lang_code[0] ? g_lang_code : "lang/en");
                        if (lang_set_order(dir, sov))
                            printf("[语言包] 词序改成 %s（写回 %s/meta.txt）\n", sov ? "SOV" : "SVO", dir);
                        else printf("[语言包] 词序改成 %s（没写盘：%s/meta.txt 打不开）\n",
                                    sov ? "SOV" : "SVO", dir);
                    } else {
                        printf("[用法] ::lang setorder SOV|SVO（归纳猜不准时手动定）\n");
                    }
                    continue;
                }
                if (!strncmp(r, "off", 3)) {
                    lang_reset();
                    printf("[语言包] 卸了（回到中文）\n");
                    continue;
                }
                if (!strncmp(r, "list", 4)) {
                    printf("[语言包] lang/ 下的包（用 ::lang load <code> 装）：\n");
                    FILE *p2 = popen("ls -1 lang 2>/dev/null", "r");
                    if (!p2) { printf("   （列不出来）\n"); continue; }
                    char buf[128]; int any = 0;
                    while (fgets(buf, sizeof buf, p2)) {
                        char *nl = strchr(buf, '\n'); if (nl) *nl = 0;
                        if (!buf[0]) continue;
                        printf("   %s\n", buf);
                        any = 1;
                    }
                    pclose(p2);
                    if (!any) printf("   （lang/ 是空的 —— 见 §6.639 的包格式）\n");
                    continue;
                }
                if (!strncmp(r, "induce", 6)) {
                    const char *p2 = r + 6;
                    while (*p2 == ' ' || *p2 == '\t') p2++;
                    char fn[256], code[64];
                    if (sscanf(p2, "%255s %63s", fn, code) != 2) {
                        printf("[用法] ::lang induce <平行句文件> <code>（每行：外语词… = 中文词…）\n");
                        continue;
                    }
                    FILE *in = fopen(fn, "rb");
                    if (!in) { printf("[归纳] 读不到 %s\n", fn); continue; }
                    char dir[256];
                    snprintf(dir, sizeof dir, "lang/%s", code);
                    char cmd[320];
                    snprintf(cmd, sizeof cmd, "mkdir -p '%s' 2>/dev/null", dir);
                    if (system(cmd) != 0) { /* 建不出来就在写盘那步失败 */ }
                    g_lang_ai = a->brain;
                    LangInduce st;
                    memset(&st, 0, sizeof st);
                    size_t pairs = lang_induce(in, dir, lang_rel_word_cb, &st);
                    fclose(in);
                    if (pairs == 0) {
                        printf("[归纳] 一条都没学到（有效行 %zu / 跳过 %zu）—— 不写空包\n",
                               st.lines, st.skipped);
                        continue;
                    }
                    printf("[归纳] %zu 对词，来自 %zu 行（跳过 %zu 行）\n", pairs, st.lines, st.skipped);
                    if (st.ambiguous)
                        printf("       词序**猜不准**（SVO 与 SOV 两种排法都说得通）⇒ 先按 SVO 写，"
                               "要 SOV 就改 %s/meta.txt\n", dir);
                    else
                        printf("       词序判据：SVO 冲突 %zu / SOV 冲突 %zu ⇒ %s\n",
                               st.svo_votes, st.sov_votes, st.sov ? "SOV" : "SVO");
                    printf("       写到 %s/ —— 用 ::lang load %s 装上\n", dir, code);
                    continue;
                }
                if (!strncmp(r, "load", 4)) {
                    const char *p2 = r + 4;
                    while (*p2 == ' ' || *p2 == '\t') p2++;
                    char code[64];
                    snprintf(code, sizeof code, "%s", p2);
                    if (!code[0]) { printf("[用法] ::lang load <code>（例：::lang load en）\n"); continue; }
                    char dir[256];
                    snprintf(dir, sizeof dir, "lang/%s", code);
                    size_t n = lang_load_dir(dir);
                    if (n == 0) {
                        printf("[语言包] 装不上：%s/words.txt 读不到或词表是空的（不猜）\n", dir);
                        continue;
                    }
                    printf("[语言包] 装好 %s：%zu 个词，词序 %s —— 现在的外语输入会先翻成中文\n",
                           code, n, g_lang_sov ? "SOV" : "SVO");
                    continue;
                }
                printf("[用法] ::lang list | load <code> | current | off\n");
                continue;
            }
            case CMD_PAPER: {
                /* §6.638 `::paper read <文件>` / `::paper list` */
                const char *r = carg ? carg : "";
                while (*r == ' ' || *r == '\t') r++;
                if (!strncmp(r, "order", 5)) {
                    /* §7.063 显式先后关系：`X 在 Y 之前/之后`、`X 先于 Y`、`X 晚于 Y`。
                     * 标记词表在 policy（order_before/order_after）；检测反向对并报冲突。 */
                    const char *fn = r + 5;
                    while (*fn == ' ' || *fn == '\t') fn++;
                    if (!*fn) { printf("[论文] 用法：::paper order <文件>\n"); continue; }
                    FILE *of = fopen(fn, "rb");
                    if (!of) { printf("[论文] 读不开 %s\n", fn); continue; }
                    char *txt = (char *)malloc(1 << 20);
                    if (!txt) { fclose(of); printf("[论文] 内存不够\n"); continue; }
                    size_t tn = fread(txt, 1, (1 << 20) - 1, of);
                    txt[tn] = 0;
                    fclose(of);
                    char bwlist[128], awlist[128];
                    if (!aip_policy_str("order_before", bwlist, sizeof bwlist) || !bwlist[0])
                        snprintf(bwlist, sizeof bwlist, "%s", "之前,以前,先于");
                    if (!aip_policy_str("order_after", awlist, sizeof awlist) || !awlist[0])
                        snprintf(awlist, sizeof awlist, "%s", "之后,以后,晚于");
                    char pairs[64][2][128];
                    int pn = 0;
                    printf("[论文·先后] %s：\n", fn);
                    char *save = NULL;
                    for (char *ln = strtok_r(txt, "\n", &save); ln; ln = strtok_r(NULL, "\n", &save)) {
                        while (*ln == ' ' || *ln == '\t') ln++;
                        if (!*ln) continue;
                        const char *mp = NULL, *mk = NULL;
                        int after = 0;
                        char *cur = bwlist;
                        for (char *w = aip_policy_next(&cur); w; w = aip_policy_next(&cur))
                            if (w[0] && strstr(ln, w)) { mp = strstr(ln, w); mk = w; after = 0; break; }
                        if (!mp) {
                            cur = awlist;
                            for (char *w = aip_policy_next(&cur); w; w = aip_policy_next(&cur))
                                if (w[0] && strstr(ln, w)) { mp = strstr(ln, w); mk = w; after = 1; break; }
                        }
                        if (!mp || !mk) continue;
                        const char *xs = ln, *xe = NULL, *ys = NULL, *ye = mp;
                        const char *zai = strstr(ln, " 在 ");
                        if (zai && zai < mp) {
                            xe = zai;
                            ys = zai + 5;
                            while (ys < mp && (*ys == ' ' || *ys == '\t')) ys++;
                        } else if (!strcmp(mk, "先于") || !strcmp(mk, "晚于")) {
                            xe = mp;
                            ys = mp + strlen(mk);
                            while (ys < mp + strlen(mk) + 16 && (*ys == ' ' || *ys == '\t')) ys++;
                        } else {
                            xe = mp;
                            ys = mp + strlen(mk);
                        }
                        if (!xe || !ys || ys >= ye) continue;
                        size_t xl = (size_t)(xe - xs), yl = (size_t)(ye - ys);
                        while (xl && (xs[xl-1] == ' ' || xs[xl-1] == '\t')) xl--;
                        while (yl && (ys[yl-1] == ' ' || ys[yl-1] == '\t')) yl--;
                        while (xl && (xs[0] == ' ' || xs[0] == '\t')) { xs++; xl--; }
                        while (yl && (ys[0] == ' ' || ys[0] == '\t')) { ys++; yl--; }
                        if (!xl || !yl || xl >= 128 || yl >= 128) continue;
                        char X[128], Y[128];
                        memcpy(X, xs, xl); X[xl] = 0;
                        memcpy(Y, ys, yl); Y[yl] = 0;
                        if (after) { char t[128]; snprintf(t, sizeof t, "%s", X); snprintf(X, sizeof X, "%s", Y); snprintf(Y, sizeof Y, "%s", t); }
                        printf("  %s 在 %s 之前\n", X, Y);
                        if (pn < 64) {
                            snprintf(pairs[pn][0], 128, "%s", X);
                            snprintf(pairs[pn][1], 128, "%s", Y);
                            pn++;
                        }
                    }
                    /* 冲突 = 先后关系成环（含直接反向、以及 A→B→C→A 这种传递环）。
                     * 实体映射成顶点，做传递闭包；互相可达的实体对就是环。 */
                    int nconf = 0;
                    {
                        char names[128][128];
                        int nv = 0;
                        for (int i = 0; i < pn; ++i)
                            for (int k = 0; k < 2; ++k) {
                                int found = 0;
                                for (int v = 0; v < nv; ++v)
                                    if (!strcmp(names[v], pairs[i][k])) { found = 1; break; }
                                if (!found && nv < 128) snprintf(names[nv++], 128, "%s", pairs[i][k]);
                            }
                        unsigned char reach[128][128];
                        memset(reach, 0, sizeof reach);
                        for (int i = 0; i < pn; ++i) {
                            int u = -1, v = -1;
                            for (int k = 0; k < nv; ++k) {
                                if (!strcmp(names[k], pairs[i][0])) u = k;
                                if (!strcmp(names[k], pairs[i][1])) v = k;
                            }
                            if (u >= 0 && v >= 0) reach[u][v] = 1;
                        }
                        for (int k = 0; k < nv; ++k)
                            for (int i = 0; i < nv; ++i)
                                if (reach[i][k])
                                    for (int j = 0; j < nv; ++j)
                                        if (reach[k][j]) reach[i][j] = 1;
                        for (int i = 0; i < nv; ++i)
                            for (int j = i + 1; j < nv; ++j)
                                if (reach[i][j] && reach[j][i]) {
                                    printf("  冲突（成环）：%s 与 %s 互相先后\n", names[i], names[j]);
                                    nconf++;
                                }
                    }
                    printf("[论文·先后] 共 %d 条显式先后；冲突 %d 对（只列，不裁决）\n", pn, nconf);
                    free(txt);
                    continue;
                }
                if (!strncmp(r, "timeline", 8)) {
                    /* §7.058 时间线：按文档顺序列出带时间标记的句子（数据类 time_marker）。
                     * 只做**抽取+排序**，不做矛盾判定（下一步再比对前后关系）。 */
                    const char *fn = r + 8;
                    while (*fn == ' ' || *fn == '\t') fn++;
                    if (!*fn) { printf("[论文] 用法：::paper timeline <文件>\n"); continue; }
                    FILE *tf = fopen(fn, "rb");
                    if (!tf) { printf("[论文] 读不开 %s\n", fn); continue; }
                    char *txt = (char *)malloc(1 << 20);
                    if (!txt) { fclose(tf); printf("[论文] 内存不够\n"); continue; }
                    size_t tn = fread(txt, 1, (1 << 20) - 1, tf);
                    txt[tn] = 0;
                    fclose(tf);
                    char *save = NULL;
                    int idx = 0, shown = 0;
                    printf("[论文·时间线] %s（按文档顺序）：\n", fn);
                    for (char *ln = strtok_r(txt, "\n", &save); ln; ln = strtok_r(NULL, "\n", &save)) {
                        while (*ln == ' ' || *ln == '\t') ln++;
                        if (!*ln) continue;
                        idx++;
                        const char *hit = NULL;
                        char mlist[256];
                        if (!aip_policy_str("time_marker", mlist, sizeof mlist) || !mlist[0])
                            snprintf(mlist, sizeof mlist, "%s",
                                     "之前,之后,以前,以后,先,再,然后,接着,最后,起初,后来");
                        char *mcur = mlist;
                        for (char *mw = aip_policy_next(&mcur); mw && !hit; mw = aip_policy_next(&mcur))
                            if (mw[0] && strstr(ln, mw)) hit = mw;
                        if (!hit) continue;
                        printf("  %d. [%s] %.110s\n", idx, hit, ln);
                        shown++;
                    }
                    if (!shown) printf("  （没有带时间标记的句子）\n");
                    printf("[论文·时间线] 共 %d 个时间标记句（只列，不判定矛盾）\n", shown);
                    free(txt);
                    continue;
                }
                if (!strncmp(r, "conflicts", 9)) {
                    /* §7.055 待证之间的冲突 + 与图冲突：同主语同关系不同宾语（属于/在 这类独占更明显）。
                     * 只报告，不自动裁决（人来决定 accept/reject）。 */
                    Claim cl[64];
                    size_t n = claim_list(a->brain, cl, 64);
                    int pair = 0, gconf = 0;
                    printf("[论文·冲突] 待证 %zu 条：\n", n);
                    for (size_t i = 0; i < n; ++i) {
                        /* 只有**独占类**关系才算冲突（会/有 可以多值；数据表在 policy） */
                        if (!aip_policy_list_has("paper_conflict_relations", "属于,在", cl[i].r))
                            continue;
                        for (size_t j = i + 1; j < n; ++j) {
                            if (strcmp(cl[i].a, cl[j].a) != 0) continue;
                            if (strcmp(cl[i].r, cl[j].r) != 0) continue;
                            if (strcmp(cl[i].b, cl[j].b) == 0) continue;
                            printf("  待证间冲突：%s %s %s（来源 %s） vs %s %s %s（来源 %s）\n",
                                   cl[i].a, cl[i].r, cl[i].b, cl[i].src,
                                   cl[j].a, cl[j].r, cl[j].b, cl[j].src);
                            pair++;
                        }
                        /* 与图冲突：图里已有同 A 同 R 的**不同** B，或已有否定边 */
                        Token *A = pool_find(a->brain->pool, cl[i].a);
                        RelId rid = rel_id_of(a->brain, cl[i].r, 0);
                        if (!A || !rid) continue;
                        for (uint32_t ti = 0; ti < a->brain->pool->count; ++ti) {
                            Token *B = a->brain->pool->tokens[ti];
                            if (!B || B->is_garbage || !B->name || !strcmp(B->name, cl[i].b)) continue;
                            if (rel_direct(A, rid, B)) {
                                printf("  与图冲突：图里有 %s %s %s（待证：%s，来源 %s）\n",
                                       cl[i].a, cl[i].r, B->name, cl[i].b, cl[i].src);
                                gconf++;
                                break;
                            }
                        }
                    }
                    printf("[论文·冲突] 待证间 %d 对 / 与图 %d 条（都不自动裁决）\n", pair, gconf);
                    continue;
                }
                if (r[0] == 0 || (r[0] == 'l' && r[1] == 'i' && r[2] == 's' && r[3] == 't')) {
                    /* §6.666 真的列目录（原来只打一行提示） */
                    const char *dirs[2] = { "papers", "papers/cache" };
                    for (int d = 0; d < 2; ++d) {
                        DIR *dp2 = opendir(dirs[d]);
                        if (!dp2) { printf("[论文] %s/（不存在）\n", dirs[d]); continue; }
                        printf("[论文] %s/：\n", dirs[d]);
                        struct dirent *de2;
                        int any = 0;
                        while ((de2 = readdir(dp2))) {
                            if (de2->d_name[0] == '.') continue;
                            printf("   %s\n", de2->d_name);
                            any++;
                        }
                        closedir(dp2);
                        if (!any) printf("   （空）\n");
                    }
                    printf("   读法：::paper read papers/xxx.txt ｜ 缓存：::paper fetch xxx.txt（不联网）\n");
                    continue;
                }
                if (!strncmp(r, "search", 6)) {
                    /* §6.675 **本地检索**（不联网）：在 papers/ 与 papers/cache/ 里找关键词。
                     * 只报"哪个文件、命中几行、第一行长什么样"，**不抽断言**（要抽用 read/fetch）。 */
                    const char *kw = r + 6;
                    while (*kw == ' ' || *kw == '\t') kw++;
                    if (!*kw) { printf("[论文] 用法：::paper search <关键词>（只搜 papers/ 与 papers/cache/）\n"); continue; }
                    const char *dirs2[2] = { "papers", "papers/cache" };
                    int hits = 0, files = 0;
                    for (int d = 0; d < 2; ++d) {
                        DIR *dp3 = opendir(dirs2[d]);
                        if (!dp3) continue;
                        struct dirent *de3;
                        while ((de3 = readdir(dp3)) && files < 50) {
                            if (de3->d_name[0] == '.') continue;
                            char fp[512];
                            snprintf(fp, sizeof fp, "%s/%s", dirs2[d], de3->d_name);
                            FILE *f3 = fopen(fp, "rb");
                            if (!f3) continue;
                            char line[512]; int n_hit = 0; char first[512] = {0};
                            while (fgets(line, sizeof line, f3)) {
                                if (!strstr(line, kw)) continue;
                                n_hit++;
                                if (!first[0]) {
                                    size_t ll = strlen(line);
                                    while (ll && (line[ll - 1] == '\n' || line[ll - 1] == '\r')) line[--ll] = 0;
                                    snprintf(first, sizeof first, "%s", line);
                                }
                            }
                            fclose(f3);
                            files++;
                            if (n_hit) {
                                printf("[论文] %s：命中 %d 行 —— %s\n", fp, n_hit, first);
                                hits += n_hit;
                            }
                        }
                        closedir(dp3);
                    }
                    if (!hits) printf("[论文] 本地没搜到「%s」（扫了 %d 个文件；**不联网**）\n", kw, files);
                    else printf("[论文] 共命中 %d 行（不联网；要抽断言就把命中的文件 ::paper read）\n", hits);
                    continue;
                }
                if (!strncmp(r, "fetch", 5)) {
                    /* §6.662 **不做网络**：`fetch` 只是"从本地缓存取"（papers/cache/<名字>）。
                     * 想读真论文就先把纯文本放进缓存（人来做这一步），内核不联网。 */
                    const char *nm = r + 5;
                    while (*nm == ' ' || *nm == '\t') nm++;
                    char named[256];
                    snprintf(named, sizeof named, "%s", nm);
                    if (!named[0]) {
                        printf("[论文] 用法：::paper fetch <缓存里的名字>（先把它放进 papers/cache/）\n");
                        printf("       ⚠ 这一版**不联网**：fetch 只从本地缓存取，取不到就明说\n");
                        continue;
                    }
                    char path[512];
                    snprintf(path, sizeof path, "papers/cache/%s", named);
                    FILE *cf = fopen(path, "rb");
                    if (!cf) {
                        printf("[论文] 缓存里没有 %s —— **不联网**（把纯文本放进 papers/cache/ 再 fetch）\n",
                               named);
                        continue;
                    }
                    fclose(cf);
                    printf("[论文] 从本地缓存取到 %s，开始抽断言\n", path);
                    char nb2[1536] = {0};
                    size_t made2 = 0;
                    (void)paper_ingest(a->brain, path, &made2, nb2, sizeof nb2);
                    printf("%s\n", nb2[0] ? nb2 : "（没抽到）");
                    continue;
                }
                if (!strncmp(r, "text", 4)) {
                    /* §6.678 `::paper text <文件>`：**只把取到的文字打出来**（不抽断言、不改图）。
                     * 这是"它到底读到了什么"的观察口 —— 读论文出问题时先看这个。 */
                    const char *p = r + 4;
                    while (*p == ' ' || *p == '\t') p++;
                    char fn[256];
                    snprintf(fn, sizeof fn, "%s", p);
                    if (!fn[0]) { printf("[用法] ::paper text <文件> [字节数]（.pdf 也行；不给字节数就只打前 1500）\n"); continue; }
                    /* 末尾可选一个纯数字 = 要打多少字节（`tests/pdf_real.sh` 用它整份 dump） */
                    size_t want = 1500;
                    {
                        char *sp2 = strrchr(fn, ' ');
                        if (sp2 && sp2[1]) {
                            int allnum = 1;
                            for (const char *q2 = sp2 + 1; *q2; ++q2) if (*q2 < '0' || *q2 > '9') allnum = 0;
                            if (allnum) { want = (size_t)strtoul(sp2 + 1, NULL, 10); *sp2 = 0; }
                        }
                        if (want > (1024u * 1024u)) want = 1024u * 1024u;
                    }
                    char *tb = (char *)malloc(1024u * 1024u);
                    if (!tb) { printf("[论文] 内存不够（1 MB 缓冲）\n"); continue; }
                    char tnote[256] = {0};
                    size_t tdec = 0, tskip = 0;
                    size_t tn = pdf_extract_file(fn, tb, 1024u * 1024u, &tdec, &tskip, tnote, sizeof tnote);
                    printf("[论文] %.200s\n", tnote[0] ? tnote : "（无）");
                    if (tn == 0) { free(tb); continue; }
                    size_t show = tn < want ? tn : want;
                    printf("---- 取到的文字（前 %zu / 共 %zu 字节）----\n", show, tn);
                    fwrite(tb, 1, show, stdout);
                    if (show < tn) printf("\n…（还有 %zu 字节，用 ::paper read 走断言那条路）\n", tn - show);
                    printf("\n---- 完 ----\n");
                    free(tb);
                    continue;
                }
                if (!strncmp(r, "queue", 5)) {
                    /* §7.015 把「主张但无证据」的段落推进好奇心队列（答案仍只进待证） */
                    FILE *rf = fopen("_t/paper/roles.tsv", "rb");
                    if (!rf) { printf("[论文] 还没有角色表：先 ::paper roles <文件>\n"); continue; }
                    int added = 0, seen = 0;
                    char line[2048];
                    while (fgets(line, sizeof line, rf)) {
                        if (strncmp(line, "主张\t", 7) != 0) continue;
                        seen++;
                        char *t1 = strchr(line, '\t');
                        char *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
                        if (!t2) continue;
                        char *sent = t2 + 1;
                        char *nl = strchr(sent, '\n');
                        if (nl) *nl = 0;
                        if (!sent[0]) continue;
                        /* 去重 */
                        int dup = 0;
                        FILE *cf = fopen("_t/curious.tsv", "rb");
                        if (cf) {
                            char cl[2048];
                            while (fgets(cl, sizeof cl, cf)) if (strstr(cl, sent)) { dup = 1; break; }
                            fclose(cf);
                        }
                        if (dup) continue;
                        FILE *af = fopen("_t/curious.tsv", "ab");
                        if (!af) break;
                        fprintf(af, "%ld\t%s\t论文无证据的主张（出处：%.80s）\tpending\n",
                                (long)time(NULL), sent, t1 + 1);
                        fclose(af);
                        added++;
                    }
                    fclose(rf);
                    printf("[论文] 无证据主张 %d 句，推进自学队列 %d 条（去重后）\n", seen, added);
                    continue;
                }
                if (!strncmp(r, "roles", 5)) {
                    /* §7.014 论证结构视图：主张/证据/限定/出处 + 注意力建议（先追问无证据的主张） */
                    const char *fn = r + 5;
                    while (*fn == ' ' || *fn == '\t') fn++;
                    if (!*fn) { printf("[论文] 用法：::paper roles <文件>（本地纯文本）\n"); continue; }
                    FILE *pf = fopen(fn, "rb");
                    if (!pf) { printf("[论文] 读不开 %s\n", fn); continue; }
                    char *txt = (char *)malloc(1 << 20);
                    if (!txt) { fclose(pf); printf("[论文] 内存不够\n"); continue; }
                    size_t tn = fread(txt, 1, (1 << 20) - 1, pf);
                    txt[tn] = 0;
                    fclose(pf);
                    mkdir("_t", 0755);
                    mkdir("_t/paper", 0755);
                    FILE *rf = fopen("_t/paper/roles.tsv", "wb");
                    a->brain->paper_n = 0;
                    char *save = NULL;
                    int cnt[5] = {0,0,0,0,0};
                    const char *names[5] = { "主张", "证据", "限定", "出处", "陈述" };
                    int shown = 0;
                    printf("[论文·角色] 论证结构（主张/证据/限定/出处/陈述）：\n");
                    for (char *ln = strtok_r(txt, "\n", &save); ln; ln = strtok_r(NULL, "\n", &save)) {
                        while (*ln == ' ' || *ln == '\t') ln++;
                        if (!*ln) continue;
                        char *e = ln + strlen(ln);
                        while (e > ln && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) *--e = 0;
                        const char *role = paper_arg_role(a->brain, ln);
                        int ri = 4;
                        for (int k = 0; k < 4; ++k) if (!strcmp(role, names[k])) ri = k;
                        cnt[ri]++;
                        printf("  [%s] %.110s\n", role, ln);
                        if (rf) fprintf(rf, "%s\t%s\t%s\n", role, fn, ln);
                        /* 论文主题词进注意力候选：取句子里图里认识的 2 字词（最多 8 个） */
                        {
                            size_t wn = 0;
                            char **w = ai_tokenize(a->brain, ln, &wn);
                            for (size_t k = 0; k < wn && a->brain->paper_n < 8; ++k) {
                                if (!w[k]) continue;
                                size_t wl = strlen(w[k]);
                                if (wl != 3 && wl != 6) continue;          /* 单字或两字词 */
                                if (rel_id_of(a->brain, w[k], 0) != 0) continue;  /* 关系词不算主题 */
                                Token *tk = pool_find(a->brain->pool, w[k]);
                                if (!tk || tk->is_garbage) continue;
                                int has_rel = 0;
                                for (size_t q = 0; q < tk->count; ++q)
                                    if (token_assocs_ro(tk)[q].main && token_assocs_ro(tk)[q].rel) { has_rel = 1; break; }
                                if (!has_rel) continue;                     /* 虚词不进来 */
                                int dup = 0;
                                for (size_t q = 0; q < a->brain->paper_n; ++q)
                                    if (a->brain->paper_focus[q] == tk) { dup = 1; break; }
                                if (dup) continue;
                                a->brain->paper_focus[a->brain->paper_n++] = tk;
                                ai_focus_push(a->brain, tk, 1.2f);
                            }
                            ai_free_words(w, wn);
                        }
                        shown++;
                    }
                    printf("[论文·角色] 共 %d 句：主张 %d / 证据 %d / 限定 %d / 出处 %d / 陈述 %d\n",
                           shown, cnt[0], cnt[1], cnt[2], cnt[3], cnt[4]);
                    if (rf) fclose(rf);
                    agent_attention_update(a->brain);   /* §7.015 读论文后立刻按元认知重分配注意力 */
                    printf("[注意力] 论文主题词已进焦点（%zu 个）；无证据的主张可 ::paper queue 进自学队列\n",
                           a->brain->paper_n);
                    free(txt);
                    continue;
                }
                if (!strncmp(r, "read", 4)) {
                    const char *p = r + 4;
                    while (*p == ' ' || *p == '\t') p++;
                    char fn[256];
                    snprintf(fn, sizeof fn, "%s", p);
                    if (!fn[0]) { printf("[用法] ::paper read <文件>\n"); continue; }
                    char nb[1536] = {0};
                    size_t made = 0;
                    size_t n = paper_ingest(a->brain, fn, &made, nb, sizeof nb);
                    (void)made;
                    (void)n;
                    printf("%s\n", nb[0] ? nb : "（没抽到）");
                    printf("  确认：::claim accept N    丢掉：::claim reject N\n");
                    continue;
                }
                printf("[用法] ::paper read <文件> | ::paper roles <文件> | ::paper queue | ::paper list\n");
                continue;
            }
            case CMD_WEB: {
                /* 网页搜索：只抽"标题/链接/摘要"，**一律待证**（不进事实层）。
                 * 联网还是走 net.h 那道门（默认关 + 白名单 + 只认 https + 不跟重定向）。 */
                const char *r = carg ? carg : "";
                while (*r == ' ' || *r == '\t') r++;
                if (!strncmp(r, "parse", 5)) {
                    const char *pth = r + 5;
                    while (*pth == ' ' || *pth == '\t') pth++;
                    if (!*pth) { printf("[用法] ::web parse <文件.html>\n"); continue; }
                    FILE *wf = fopen(pth, "rb");
                    if (!wf) { printf("[网页] 读不到 %s\n", pth); continue; }
                    static char wbuf[2 * 1024 * 1024 + 1];
                    size_t wn = fread(wbuf, 1, sizeof wbuf - 1, wf);
                    wbuf[wn] = 0;
                    fclose(wf);
                    WebHit hits[WEB_MAX_HITS];
                    int hn = web_parse_bing(wbuf, wn, hits, WEB_MAX_HITS);
                    printf("[网页] 解析 %s：%zu 字节 → %d 条（离线，没联网）\n", pth, wn, hn);
                    for (int i = 0; i < hn; ++i) {
                        printf("  %d. %s\n     %s\n", i + 1, hits[i].title, hits[i].url);
                        if (hits[i].snip[0]) printf("     %s\n", hits[i].snip);
                    }
                    if (!hn) printf("  （一条也没抽出来 —— 页面结构变了就照实说，不猜）\n");
                    continue;
                }
                if (!strncmp(r, "search", 6)) {
                    const char *q = r + 6;
                    while (*q == ' ' || *q == '\t') q++;
                    if (!*q) { printf("[用法] ::web search <关键词>\n"); continue; }
                    if (!g_net.on) {
                        printf("[网页] 联网这一层默认关：先 `::net on`（白名单在 net/allow.txt，"
                               "现在只有 cn.bing.com 这条搜索入口）\n");
                        continue;
                    }
                    WebHit hits[WEB_MAX_HITS];
                    char why[256];
                    int hn = web_search(q, hits, WEB_MAX_HITS, why, sizeof why);
                    printf("[网页搜索] 「%s」 %d 条（来源 cn.bing.com；**待证**：不是我的知识，要信先 ::claim）\n",
                           q, hn);
                    for (int i = 0; i < hn; ++i) {
                        printf("  %d. %s\n     %s\n", i + 1, hits[i].title, hits[i].url);
                        if (hits[i].snip[0]) printf("     %s\n", hits[i].snip);
                    }
                    if (!hn) printf("  %s\n", why[0] ? why : "没搜到");
                    continue;
                }
                printf("[用法] ::web search <关键词> ｜ ::web parse <文件.html>（两者都要先 ::net on，parse 除外）\n");
                continue;
            }
            case CMD_ASK: {
                /* §6.917 平时干活也能用：先搜索、再问外部大模型（和训练无关，默认关）。 */
                const char *q = carg ? carg : "";
                while (*q == ' ') q++;
                if (!*q) { printf("[用法] ::ask <问题>（先搜索，搜不到再问外部大模型）\n"); continue; }
                ToolCfg ta; tool_load(&ta);
                tool_escalate_once(&ta, q);
                continue;
            }
            case CMD_TOOL: {
                /* **外部工具**（本地大模型）：只显示、只记账，**绝不进图**。
                 * 这个内核不生成文本；不会答的时候，问工具是"用工具"，不是"变成它"。 */
                ToolCfg tc; tool_load(&tc);
                const char *arg = (cmd[4] == ' ') ? cmd + 5 : NULL;
                while (arg && *arg == ' ') arg++;
                if (!arg || !*arg || !strncmp(arg, "status", 6)) {
                    printf("[外部工具 = %s]（%s）\n", tc.on ? "开" : "关（默认）",
                           tc.on ? "会往本地端点发请求" : "一次都不往外走");
                    printf("  端点：%s\n  模型：%s\n  钥匙：%s\n  思考强度：%s（max_tokens=%d）\n",
                           tc.url[0] ? tc.url : "（未配：::tool set <url> <key> <model>）",
                           tc.model[0] ? tc.model : "?",
                           tc.key[0] ? "已配（不回显）" : "（未配）",
                           tc.think >= 2 ? "高" : tc.think == 1 ? "中" : "低",
                           tool_think_tokens(tc.think));
                    printf("  自动升级：%s\n", tc.auto_escalate ? "开（不会时先搜索再问）" : "关（默认）");
                    printf("  系统提示词：%s\n",
                           tc.sys_file[0] ? tc.sys_file : "（内置：行动建议/先检查再结论/必要时出小题）");
                    printf("  本次：问 %lu / 成 %lu / 败 %lu；账在 %s\n",
                           tc.n_ask, tc.n_ok, tc.n_fail, TOOL_LOG);
                    printf("  ⚠ 答复一律标 [外部工具]，**不进图**（不算我的知识）\n");
                    continue;
                }
                if (!strncmp(arg, "on", 2) && (arg[2] == 0 || arg[2] == ' ')) {
                    tc.on = 1; tool_save(&tc);
                    printf("[外部工具 = 开]（已写 %s；答复照旧标出处、不进图）\n", TOOL_CFG);
                    continue;
                }
                if (!strncmp(arg, "off", 3) && (arg[3] == 0 || arg[3] == ' ')) {
                    tc.on = 0; tool_save(&tc);
                    printf("[外部工具 = 关]\n");
                    continue;
                }
                if (!strncmp(arg, "set", 3) && (arg[3] == 0 || arg[3] == ' ')) {
                    const char *v = arg + 3;
                    while (*v == ' ') v++;
                    char w[3][TOOL_URL_LEN];
                    int nw = 0;
                    const char *p = v;
                    while (*p && nw < 3) {
                        while (*p == ' ') p++;
                        if (!*p) break;
                        const char *st = p;
                        while (*p && *p != ' ') p++;
                        size_t l = (size_t)(p - st);
                        if (l >= sizeof w[0]) l = sizeof w[0] - 1;
                        memcpy(w[nw], st, l);
                        w[nw][l] = 0;
                        nw++;
                    }
                    if (nw < 3) { printf("[用法] ::tool set <url> <key> <model>\n"); continue; }
                    /* 先按目标缓冲区截断，避免 -Wformat-truncation（w[] 是 URL 长度） */
                    snprintf(tc.url, sizeof tc.url, "%.*s", (int)sizeof tc.url - 1, w[0]);
                    snprintf(tc.key, sizeof tc.key, "%.*s", (int)sizeof tc.key - 1, w[1]);
                    snprintf(tc.model, sizeof tc.model, "%.*s", (int)sizeof tc.model - 1, w[2]);
                    tool_save(&tc);
                    printf("[外部工具已配] 端点 %s / 模型 %s（钥匙已存 %s，不回显）\n",
                           tc.url, tc.model, TOOL_CFG);
                    continue;
                }
                if (!strncmp(arg, "auto", 4) && (arg[4] == 0 || arg[4] == ' ')) {
                    const char *v = arg + 4;
                    while (*v == ' ') v++;
                    if (!strcmp(v, "on")) tc.auto_escalate = 1;
                    else if (!strcmp(v, "off")) tc.auto_escalate = 0;
                    else { printf("[用法] ::tool auto on|off（当前 %s）\n", tc.auto_escalate ? "开" : "关"); continue; }
                    tool_save(&tc);
                    printf("[自动升级 = %s]（%s）\n", tc.auto_escalate ? "开" : "关",
                           tc.auto_escalate ? "本地不会时先搜索、再问外部大模型" : "不会时只说不懂，不往外走");
                    continue;
                }
                if (!strncmp(arg, "think", 5) && (arg[5] == 0 || arg[5] == ' ')) {
                    const char *v = arg + 5;
                    while (*v == ' ') v++;
                    if (!strcmp(v, "high") || !strcmp(v, "2")) tc.think = 2;
                    else if (!strcmp(v, "medium") || !strcmp(v, "med") || !strcmp(v, "1")) tc.think = 1;
                    else if (!strcmp(v, "low") || !strcmp(v, "0")) tc.think = 0;
                    else { printf("[用法] ::tool think low|medium|high（当前 max_tokens=%d）\n", tool_think_tokens(tc.think)); continue; }
                    tool_save(&tc);
                    printf("[思考强度 = %s]（max_tokens=%d，已写 %s）\n",
                           tc.think >= 2 ? "高" : tc.think == 1 ? "中" : "低", tool_think_tokens(tc.think), TOOL_CFG);
                    continue;
                }
                if (!strncmp(arg, "escalate", 8) && (arg[8] == 0 || arg[8] == ' ')) {
                    /* §6.915 升级链路：先搜索，搜不到再问外部大模型（默认关的层照旧不动）。 */
                    const char *q = arg + 8;
                    while (*q == ' ') q++;
                    if (!*q) { printf("[用法] ::tool escalate <问题>（先搜索，搜不到再问外部大模型）\n"); continue; }
                    tool_escalate_once(&tc, q);
                    continue;
                }
                if (!strncmp(arg, "log", 3) && (arg[3] == 0 || arg[3] == ' ')) {
                    FILE *lf = fopen(TOOL_LOG, "r");
                    if (!lf) { printf("[外部工具] 还没有账（%s 不存在）\n", TOOL_LOG); continue; }
                    char l[512];
                    int shown = 0;
                    printf("[外部工具] 账（%s，最近 20 行）：\n", TOOL_LOG);
                    while (fgets(l, sizeof l, lf) && shown < 20) { printf("  %s", l); shown++; }
                    fclose(lf);
                    continue;
                }
                if (!strncmp(arg, "ask", 3) && (arg[3] == 0 || arg[3] == ' ')) {
                    const char *q = arg + 3;
                    while (*q == ' ') q++;
                    if (!*q) { printf("[用法] ::tool ask <问题>\n"); continue; }
                    char ans[4096], err[512];
                    long t0 = tool_now_ms();
                    if (tool_ask(&tc, q, ans, sizeof ans, err, sizeof err)) {
                        printf("[外部工具 %s] 答（%ld ms，**不是我的知识**）：\n%s\n",
                               tc.model[0] ? tc.model : "?", tool_now_ms() - t0, ans);
                    } else {
                        printf("[外部工具] 没答上来：%s\n", err[0] ? err : "（没原因）");
                    }
                    continue;
                }
                printf("[用法] ::tool on|off ｜ ::tool set <url> <key> <model> ｜ ::tool auto on|off ｜ ::tool think low|medium|high ｜ ::tool ask <问题> ｜ ::tool escalate <问题> ｜ ::tool log\n");
                continue;
            }
            case CMD_NET: {
                /* §6.680 联网检索（默认关）。命令面只有四件事：看状态 / 开关 / 搜 / 抓。
                 * 抓回来的东西**不进知识**：先落 papers/cache/，再走 paper_ingest ⇒ 待证。 */
                const char *r = carg ? carg : "";
                while (*r == ' ' || *r == '\t') r++;
                if (!*r || !strncmp(r, "status", 6)) {
                    if (g_net.nhost == 0) net_load_allow();
                    printf("[联网] 现在是 **%s**%s\n", g_net.on ? "开" : "关",
                           g_net.on ? "" : "（默认就是关：::net on 才出去）");
                    printf("  白名单 %zu 个主机（%s）：", g_net.nhost, NET_ALLOW_FILE);
                    for (size_t i = 0; i < g_net.nhost; ++i) printf(" %s", g_net.host[i]);
                    printf("\n");
                    printf("  上限：每次 ≤ %u KB、≤ %d s、每次会话 ≤ %d 次；只走 https、不跟重定向\n",
                           NET_MAX_BYTES / 1024, NET_TIMEOUT_S, NET_MAX_FETCH);
                    printf("  本次：抓 %d 次（成功 %d / 失败 %d / 被拒 %d），共 %zu KB\n",
                           g_net.n_fetch, g_net.n_ok, g_net.n_fail, g_net.n_refused, g_net.bytes / 1024);
                    printf("  账本：%s（每次抓取/被拒一行，含理由）\n", NET_AUDIT);
                    printf("  用法：::net on|off ｜ ::net search <关键词> ｜ ::net get <1-5|网址> ｜ ::net log\n");
                    continue;
                }
                if (!strncmp(r, "on", 2) && (r[2] == 0 || r[2] == ' ')) {
                    g_net.on = 1;
                    net_load_allow();
                    printf("[联网] 打开。白名单 %zu 个主机；一次 ≤%u KB / ≤%ds / ≤%d 次。\n",
                           g_net.nhost, NET_MAX_BYTES / 1024, NET_TIMEOUT_S, NET_MAX_FETCH);
                    printf("  ⚠ 网上说的**一律算待证**（::claim 里确认过才算数）\n");
                    continue;
                }
                if (!strncmp(r, "off", 3)) {
                    g_net.on = 0;
                    printf("[联网] 关掉（已经抓到的东西还在 papers/cache/ 里）\n");
                    continue;
                }
                if (!strncmp(r, "log", 3)) {
                    /* 只留最后 10 行（账本可能很长；全量自己看文件） */
                    FILE *lf = fopen(NET_AUDIT, "rb");
                    if (!lf) { printf("[联网] 还没有账（一次都没抓过）\n"); continue; }
                    char ring[10][256];
                    int nr = 0;
                    char line[256];
                    while (fgets(line, sizeof line, lf)) {
                        size_t ll = strlen(line);
                        while (ll && (line[ll - 1] == '\n' || line[ll - 1] == '\r')) line[--ll] = 0;
                        snprintf(ring[nr % 10], sizeof ring[0], "%s", line);
                        nr++;
                    }
                    fclose(lf);
                    printf("[联网] 账本最后 %d 行（%s）：\n", nr < 10 ? nr : 10, NET_AUDIT);
                    int from = nr > 10 ? nr - 10 : 0;
                    for (int i = from; i < nr; ++i) printf("   %s\n", ring[i % 10]);
                    continue;
                }
                if (!strncmp(r, "search", 6)) {
                    const char *q = r + 6;
                    while (*q == ' ' || *q == '\t') q++;
                    if (!*q) { printf("[联网] 用法：::net search <关键词>\n"); continue; }
                    if (!g_net.on) {
                        printf("[联网] 关着（这一层默认关）—— 先 ::net on，不然一步都不往外走\n");
                        continue;
                    }
                    printf("[联网] 在 arXiv 上搜「%.80s」…\n", q);
                    int n = net_search_arxiv(q);
                    if (n <= 0) {
                        printf("[联网] 没搜到/没抓成：%s\n", g_net.last_reason);
                        continue;
                    }
                    for (int i = 0; i < n; ++i)
                        printf("   %d) %s  %s\n", i + 1, g_net.hit_id[i], g_net.hit_title[i]);
                    printf("[联网] 抓正文：::net get <1-%d>（抓下来先进 papers/cache/ ⇒ 抽断言 ⇒ 待证）\n", n);
                    continue;
                }
                if (!strncmp(r, "get", 3)) {
                    const char *arg = r + 3;
                    while (*arg == ' ' || *arg == '\t') arg++;
                    char url[512], name[256];
                    if (net_resolve_target(arg, url, sizeof url, name, sizeof name) != 0) {
                        printf("[联网] 用法：::net get <1-5|https://…>（1-5 是上次 ::net search 的编号）\n");
                        if (g_net.n_hit == 0) printf("       现在没有检索结果：先 ::net search <关键词>\n");
                        continue;
                    }
                    if (!g_net.on) {
                        printf("[联网] 关着（这一层默认关）—— 先 ::net on\n");
                        continue;
                    }
                    printf("[联网] 抓 %.200s …\n", url);
                    unsigned char *buf = NULL;
                    size_t nb = 0;
                    if (net_fetch(url, &buf, &nb) != 0) {
                        printf("[联网] 没抓成：%s\n", g_net.last_reason);
                        continue;
                    }
                    mkdir(NET_CACHE_DIR, 0755);
                    char path[512];
                    snprintf(path, sizeof path, "%s/%s", NET_CACHE_DIR, name);
                    FILE *of = fopen(path, "wb");
                    if (!of) {
                        printf("[联网] 存不下去：%s（写不开）\n", path);
                        free(buf);
                        continue;
                    }
                    size_t wr = fwrite(buf, 1, nb, of);
                    fclose(of);
                    printf("[联网] 存到 %s（%zu 字节，写进去 %zu）\n", path, nb, wr);
                    free(buf);
                    char nb2[2048] = {0};
                    size_t made = 0;
                    (void)paper_ingest(a ? a->brain : NULL, path, &made, nb2, sizeof nb2);
                    printf("%s\n", nb2[0] ? nb2 : "（没抽到）");
                    printf("  确认：::claim accept N    丢掉：::claim reject N\n");
                    continue;
                }
                printf("[联网] 用法：::net status | on | off | search <关键词> | get <1-5|网址> | log\n");
                continue;
            }
            case CMD_CLAIM: {
                /* §6.636 待证：list / accept N / reject N */
                const char *r = carg ? carg : "";
                while (*r == ' ' || *r == '\t') r++;
                Claim cl[64];
                size_t n = claim_list(a->brain, cl, 64);
                if (!strncmp(r, "accept", 6) || !strncmp(r, "reject", 6)) {
                    int acc = !strncmp(r, "accept", 6);
                    const char *p = r + 6;
                    while (*p == ' ' || *p == '\t') p++;
                    int idx = (*p >= '0' && *p <= '9') ? atoi(p) - 1 : -1;
                    if (idx < 0 || (size_t)idx >= n) {
                        printf("[待证] 没有第 %d 条（现在一共 %zu 条）\n", idx + 1, n);
                        continue;
                    }
                    if (acc) {
                        char line[160];
                        if (claim_accept(a->brain, cl[idx].node, line, sizeof line))
                            printf("[待证] 好，按你说的算数：%s（记成「是你教的」）\n", line);
                        else
                            printf("[待证] 升不上去（那条的关系/词现在对不上）\n");
                    } else {
                        claim_reject(a->brain, cl[idx].node);
                        printf("[待证] 丢掉了：%s %s %s（来源：%s）\n", cl[idx].a, cl[idx].r,
                               cl[idx].b, cl[idx].src);
                    }
                    continue;
                }
                if (!strncmp(r, "ingest", 6)) {
                    /* `::claim ingest <文件>`：把**蒸馏/外部**提议的事实收进待证。
                     * 一行一条 `<主语> <关系> <宾语>`，`#` 注释。收进来**不算数** ——
                     * 结构门只能挡自环/重复/池外，语义真假没人验过；要 `::claim accept N` 才进事实层。 */
                    const char *pth = r + 6;
                    while (*pth == ' ' || *pth == '\t') pth++;
                    if (!*pth) { printf("[用法] ::claim ingest <文件>\n"); continue; }
                    FILE *cf = fopen(pth, "r");
                    if (!cf) { printf("[待证] 读不到 %s\n", pth); continue; }
                    char cl_line[512];
                    size_t added = 0, skipped = 0;
                    while (fgets(cl_line, sizeof cl_line, cf)) {
                        char *h = strchr(cl_line, '#');
                        if (h) *h = 0;
                        char *wv[3];
                        int nw = 0;
                        char *q = cl_line;
                        while (*q && nw < 3) {
                            while (*q == ' ' || *q == '\t') q++;
                            if (!*q || *q == '\n' || *q == '\r') break;
                            char *st = q;
                            while (*q && *q != ' ' && *q != '\t' && *q != '\n' && *q != '\r') q++;
                            char save = *q;
                            *q = 0;
                            wv[nw++] = st;
                            if (save) q++;
                        }
                        if (nw != 3) { skipped++; continue; }
                        if (claim_add(a->brain, "教师", wv[0], wv[1], wv[2])) added++;
                        else skipped++;
                    }
                    fclose(cf);
                    printf("[待证] 从 %s 收进 %zu 条（来源「教师」，跳过 %zu 行）—— **都还不算数**，"
                           "`::claim accept N` 才进事实层\n", pth, added, skipped);
                    continue;
                }
                if (n == 0) { printf("[待证] 没有待证的说法（带「听说/据说/论文…」的话才会进这里）\n"); continue; }
                printf("[待证] 共 %zu 条（**都不算数**，等你确认）：\n", n);
                for (size_t i = 0; i < n; ++i)
                    printf("  %2zu. %s %s %s   （来源：%s，可信度 %d/100）\n", i + 1, cl[i].a,
                           cl[i].r, cl[i].b, cl[i].src, claim_source_tier(a->brain, cl[i].src));
                printf("      确认：::claim accept N    丢掉：::claim reject N\n");
                continue;
            }
            case CMD_RULE: {
                /* §6.635 `::rule list` / `::rule add 祖先($x,$z) :- 父($x,$y), 祖先($y,$z)` */
                const char *r = carg ? carg : "";
                while (*r == ' ' || *r == '\t') r++;
                if (!strncmp(r, "list", 4) || r[0] == 0) {
                    Token *rs[64];
                    size_t n = rule_list(a->brain, rs, 64);
                    if (n == 0) { printf("[规则] 还没有（::rule add 结论($x) :- 前提($x)）\n"); continue; }
                    printf("[规则] 共 %zu 条：\n", n);
                    for (size_t i = 0; i < n; ++i) {
                        Token *h = rule_head(a->brain, rs[i]);
                        size_t np = rule_npremise(a->brain, rs[i]);
                        printf("  %s  %s\n", rs[i]->name ? rs[i]->name : "?",
                               h && h->name ? h->name : "?");
                        for (size_t k = 1; k <= np; ++k) {
                            Token *pp = rule_part(a->brain, rs[i], "前提", k);
                            if (!pp || !pp->name) continue;
                            /* 否定前提在谓词名里带「不」前缀：显示时照原样，读者看得出是 NAF */
                            printf("     %s %s\n", k == 1 ? "←" : " ", pp->name);
                        }
                    }
                } else if (!strncmp(r, "apply", 5)) {
                    RuleForward fs;
                    memset(&fs, 0, sizeof fs);
                    int got = rule_apply_fixpoint(a->brain, 200, 5, &fs);
                    printf("[前向链] 推出 %d 条新事实（检查了 %zu 个候选，最多 5 遍%s）\n", got,
                           fs.checked, fs.truncated ? "，**已截断**（上限 200/5 遍）" : "");
                    if (got) printf("       落进去的带 `[推:…]` 留痕（和 `[教:…]` 分开）\n");
                    continue;
                } else if (!strncmp(r, "check", 5)) {
                    char cb[2048] = {0};
                    int bad = rule_check(a->brain, cb, sizeof cb);
                    if (bad == 0) printf("[规则体检] 没有硬问题（安全条件 / 重复规则两项都过）\n");
                    else printf("[规则体检] %d 处问题：\n%s", bad, cb);
                    if (bad == 0 && cb[0]) printf("%s", cb);   /* §6.671 提示类（循环依赖） */
                    continue;
                } else if (!strncmp(r, "add", 3)) {
                    const char *body = r + 3;
                    while (*body == ' ' || *body == '\t') body++;
                    static char buf[600];
                    snprintf(buf, sizeof buf, "%s", body);
                    char *sep = strstr(buf, ":-");
                    if (!sep) { printf("[用法] ::rule add 结论($x,$y) :- 前提($x,$y), 前提2($y)\n"); continue; }
                    *sep = 0;
                    char *hs = buf;
                    while (*hs == ' ' || *hs == '\t') hs++;
                    static char hname[64];
                    static char habuf[PRED_MAX_ARGS][64];
                    char *hargs[PRED_MAX_ARGS]; size_t hn = 0;
                    if (!rule_parse_atom(hs, hname, sizeof hname, hargs, &hn)) {
                        printf("[规则] 结论那半句看不懂（要写 名字(参数,…)）\n"); continue;
                    }
                    for (size_t i = 0; i < hn; ++i) { snprintf(habuf[i], sizeof habuf[i], "%s", hargs[i]); hargs[i] = habuf[i]; }
                    static char pnames[RULE_MAX_PREMISE][64];
                    static char pabuf[RULE_MAX_PREMISE][PRED_MAX_ARGS][64];
                    const char *pnptr[RULE_MAX_PREMISE];
                    char *pargptr[RULE_MAX_PREMISE][PRED_MAX_ARGS];
                    size_t pns[RULE_MAX_PREMISE];
                    size_t np = 0;
                    char *p = sep + 2;
                    while (*p && np < RULE_MAX_PREMISE) {
                        while (*p == ' ' || *p == '\t' || *p == ',') p++;
                        if (!*p) break;
                        char *st = p;
                        int depth = 0;
                        while (*p) {
                            if (*p == '(') depth++;
                            else if (*p == ')') { depth--; if (depth <= 0) { p++; break; } }
                            else if (*p == ',' && depth == 0) break;
                            p++;
                        }
                        char save = *p;
                        *p = 0;
                        char pn[64]; char *pa[PRED_MAX_ARGS]; size_t pan = 0;
                        if (!rule_parse_atom(st, pn, sizeof pn, pa, &pan)) {
                            printf("[规则] 前提看不懂：%.60s\n", st); np = 0; break;
                        }
                        snprintf(pnames[np], sizeof pnames[0], "%s", pn);
                        for (size_t i = 0; i < pan; ++i) {
                            snprintf(pabuf[np][i], sizeof pabuf[0][0], "%s", pa[i]);
                            pargptr[np][i] = pabuf[np][i];
                        }
                        pns[np] = pan;
                        np++;
                        *p = save;
                        if (*p == ',') p++;
                    }
                    if (np == 0) { printf("[规则] 前提至少要一条（Horn 规则：没有空体规则）\n"); continue; }
                    for (size_t i = 0; i < np; ++i) pnptr[i] = pnames[i];
                    Token *rr = rule_add(a->brain, hname, hargs, hn, pnptr, pargptr, pns, np);
                    if (!rr) { printf("[规则] 加不进去：参数 1..%d、前提 ≤%d；变量写成 $x\n",
                                     PRED_MAX_ARGS, RULE_MAX_PREMISE); continue; }
                    printf("[规则] 记下：%s（%zu 条前提）\n", rr->name, np);
                } else {
                    printf("[用法] ::rule list | ::rule add 结论($x) :- 前提($x)\n");
                }
                continue;
            }
            case CMD_PROVE: {
                /* §6.635 `::prove <名字> <参数…>` */
                const char *r = carg ? carg : "";
                while (*r == ' ' || *r == '\t') r++;
                char nm[64]; char abuf[PRED_MAX_ARGS][64]; char *args[PRED_MAX_ARGS]; size_t na = 0;
                const char *p = r;
                if (sscanf(p, "%63s", nm) != 1 || !nm[0]) { printf("[用法] ::prove <名字> <参数…>\n"); continue; }
                p += strlen(nm);
                while (na < PRED_MAX_ARGS) {
                    while (*p == ' ' || *p == '\t') p++;
                    if (!*p) break;
                    size_t L = 0;
                    while (p[L] && p[L] != ' ' && p[L] != '\t' && L + 1 < sizeof abuf[0]) L++;
                    memcpy(abuf[na], p, L); abuf[na][L] = 0;
                    args[na] = abuf[na]; na++;
                    p += L;
                }
                /* §6.667 也认**括号形式**：`::prove 祖先(甲,乙)`（和 ::pred 的写法一致） */
                if (na == 0 && strchr(nm, '(')) {   /* 括号形式：空格切不出参数 ⇒ na 仍为 0 */
                    char buf2[256];
                    snprintf(buf2, sizeof buf2, "%s", nm);
                    char *lp = strchr(buf2, '(');
                    char *rp = strrchr(buf2, ')');
                    if (lp && rp && rp > lp) {
                        *lp = 0;
                        *rp = 0;
                        snprintf(nm, sizeof nm, "%.63s", buf2);
                        char *q2 = lp + 1;
                        na = 0;
                        while (*q2 && na < PRED_MAX_ARGS) {
                            while (*q2 == ' ' || *q2 == '\t' || *q2 == ',') q2++;
                            if (!*q2) break;
                            char *st2 = q2;
                            while (*q2 && *q2 != ',' && *q2 != ' ') q2++;
                            char sv = *q2;
                            *q2 = 0;
                            snprintf(abuf[na], sizeof abuf[0], "%s", st2);
                            args[na] = abuf[na];
                            na++;
                            if (!sv) break;
                            q2++;
                        }
                    }
                }
                if (na == 0) { printf("[用法] ::prove <名字> <参数…> 或 <名字>(<参数,…>)（参数要具体值，不能是变量）\n"); continue; }
                char out[4096];
                int rc = rule_prove(a->brain, nm, args, na, out, sizeof out);
                if (rc == 1) {
                    printf("[证明] %s(%s", nm, args[0]);
                    for (size_t i = 1; i < na; ++i) printf(",%s", args[i]);
                    printf(") ⇒ **成立**\n%s", out);
                } else if (rc == 0) {
                    printf("[证明] %s(%s", nm, args[0]);
                    for (size_t i = 1; i < na; ++i) printf(",%s", args[i]);
                    printf(") ⇒ **推不出来**（未知，不是假）\n");
                    if (out[0]) printf("  缺口：\n%s", out);
                    /* 第 3 步：缺口 → 过程记号 → `::proc run`（证不出来才有东西可拆） */
                    {
                        char pbare[PRED_NAME_CAP];
                        size_t psteps = proc_build_from_prove(a->brain, nm, args, na, out,
                                                             pbare, sizeof pbare);
                        if (psteps)
                            printf("[过程] 缺口已记成过程 [过程:%s]（%zu 步）"
                                   "—— `::proc run %s` 跑一遍\n", pbare, psteps, pbare);
                    }
                } else if (out[0]) {
                    /* §7.086 规则集非分层/结构坏：**不是用法错**，必须说清楚 */
                    printf("[证明] %s(%s", nm, args[0]);
                    for (size_t i = 1; i < na; ++i) printf(",%s", args[i]);
                    printf(") ⇒ **结构坏了（不猜、不算假）**\n  %s\n", out);
                } else {
                    printf("[用法] 参数要具体（不能是 $变量）；最多 %d 个\n", PRED_MAX_ARGS);
                }
                continue;
            }
            case CMD_PATHSIM: {
                path_sim_cmd(a->brain, carg ? carg : "");
                continue;
            }
            case CMD_PATHSIG: {
                const char *nm = carg ? carg : "";
                while (*nm == ' ') nm++;
                Token *t = *nm ? pool_find(a->brain->pool, nm) : NULL;
                if (!t) { printf("[路径] 图里没有「%s」\n", nm); continue; }
                path_print(a->brain, t, 40);
                continue;
            }
            case CMD_CMP: {
                cmp_cmd(carg ? carg : "");
                continue;
            }
            case CMD_SEARCH: {
                const char *r = carg ? carg : "";
                char nm[64] = {0}; char abuf[PRED_MAX_ARGS][64];
                char *args[PRED_MAX_ARGS]; size_t na = 0;
                if (!parse_atom_cmd(r, nm, sizeof nm, abuf, args, &na)) {
                    printf("[搜索] 用法：::search <名字>(<参数,…>) 或 ::search <名字> <参数…>\n");
                    continue;
                }
                int steps = 0, cost = 0, dlim = 0, blim = 0;
                char out[4096];
                int rc = rule_search(a->brain, nm, args, na, out, sizeof out,
                                     &steps, &cost, &dlim, &blim);
                printf("[搜索] %s(%s", nm, args[0]);
                for (size_t i = 1; i < na; ++i) printf(",%s", args[i]);
                printf(") ⇒ ");
                if (rc == 1) printf("**成立**（步数 %d、代价 %d）\n", steps, cost);
                else if (rc == 2) printf("**超出步数/代价上限**（步数 %d、代价 %d；不猜、不算假）\n", steps, cost);
                else if (rc == 3) printf("**超出深度上限**（步数 %d、代价 %d；不猜、不算假）\n", steps, cost);
                else if (rc == -1) printf("**结构坏了（不猜、不算假）**\n");
                else printf("**推不出来**（未知，不是假；步数 %d、代价 %d）\n", steps, cost);
                if (out[0]) printf("%s", out);
                continue;
            }
            case CMD_REWARD: {
                /* §6.634 奖励：看 / reset / on|off（on 只是"更谨慎"的一个口子，默认关） */
                const char *r = carg ? carg : "";
                while (*r == ' ' || *r == '\t') r++;
                AI *B = a->brain;
                if (!strncmp(r, "reset", 5)) {
                    B->reward = B->reward_cum = 0.0f;
                    B->reward_n = 0; B->rhead = 0;
                    memset(B->rlog, 0, sizeof B->rlog);
                    printf("[奖励] 已清零\n");
                } else if (!strncmp(r, "on", 2) || !strncmp(r, "off", 3)) {
                    B->reward_gate = !strncmp(r, "on", 2) ? 1 : 0;
                    printf("[奖励] 调节口 = %s（%s）\n", B->reward_gate ? "on" : "off",
                           B->reward_gate ? "最近错得多（≤−1）时会**多问一句要不要改**"
                                          : "只计量，不改行为");
                } else {
                    printf("[奖励] 短期 = %+.2f   会话累计 = %+.2f   事件 = %d   调节口 = %s\n",
                           (double)B->reward, (double)B->reward_cum, B->reward_n,
                           B->reward_gate ? "on" : "off");
                    size_t n = (size_t)B->reward_n < 8 ? (size_t)B->reward_n : 8;
                    for (size_t i = 0; i < n; ++i) {
                        size_t k = (B->rhead + 8 - 1 - i) % 8;
                        printf("  %+.1f  %s\n", (double)B->rlog[k].d, B->rlog[k].what);
                    }
                    printf("  口径：学到一条 +1；改口确认 +0.5；改口被拒 −0.5；每轮 ×0.9 衰减\n");
                }
                continue;
            }
            case CMD_PRED: {
                /* §6.633 谓词（多元关系）：list / make / show <名字> */
                char sub[32] = "";
                const char *parg = carg ? carg : "";
                if (sscanf(parg, "%31s", sub) != 1 || !sub[0]) sub[0] = 0;
                if (!sub[0] || !strcmp(sub, "list")) {
                    char names[64][64];
                    size_t n = pred_list_names(a->brain, names, 64);
                    if (n == 0) { printf("[谓词] 还没有记过任何谓词（::pred make <名字> <参数1> <参数2>…）\n"); continue; }
                    printf("[谓词] 共 %zu 个名字：\n", n);
                    for (size_t i = 0; i < n; ++i) {
                        Token *ins[16];
                        size_t m = pred_instances(a->brain, names[i], ins, 16);
                        printf("  %s  （%zu 条实例）\n", names[i], m);
                    }
                } else if (!strcmp(sub, "make")) {
                    char nm[64];
                    const char *p2 = parg + (int)strlen(sub);
                    while (*p2 == ' ' || *p2 == '\t') p2++;
                    if (sscanf(p2, "%63s", nm) != 1 || !nm[0]) { printf("[用法] ::pred make <名字> <参数1> <参数2> …\n"); continue; }
                    p2 += strlen(nm);
                    /* 参数一个个切出来（拷进自己的缓冲，别去改命令行那块只读内存） */
                    char abuf[PRED_MAX_ARGS][96];
                    char *args[PRED_MAX_ARGS]; size_t na = 0;
                    while (na < PRED_MAX_ARGS) {
                        while (*p2 == ' ' || *p2 == '\t') p2++;
                        if (!*p2) break;          /* ⚠ 这里是 break（退出 while）；写成 continue 会死循环 */
                        size_t L = 0;
                        while (p2[L] && p2[L] != ' ' && p2[L] != '\t' && L + 1 < sizeof abuf[0]) L++;
                        memcpy(abuf[na], p2, L); abuf[na][L] = 0;
                        args[na] = abuf[na];
                        na++;
                        p2 += L;
                        while (*p2 == ' ' || *p2 == '\t') p2++;
                    }
                    if (na == 0) { printf("[用法] ::pred make <名字> <参数1> <参数2> …（至少一个参数）\n"); continue; }
                    /* §6.633 **超过 8 个参数要拒绝，不能悄悄截断**（第一版就是截断成 8 个还报"记下"，
                     * 这是"造假事实"的一种）——看后面还有没有剩的词。 */
                    {
                        const char *rest = p2;
                        while (rest && (*rest == ' ' || *rest == '\t')) rest++;
                        if (rest && *rest) {
                            printf("[谓词] 不记：参数最多 %d 个，你给了 %d 个以上（不截断、不猜）\n",
                                   PRED_MAX_ARGS, PRED_MAX_ARGS);
                            continue;
                        }
                    }
                    Token *pp = pred_make(a->brain, nm, args, na);
                    if (!pp) { printf("[谓词] 造不出来：参数 1..%d 个、值里不能有括号/逗号、名字不能是「参数N」\n", PRED_MAX_ARGS); continue; }
                    printf("[谓词] 记下：%s\n", pp->name);
                } else if (!strcmp(sub, "show")) {
                    char nm[64];
                    const char *p2 = parg + (int)strlen(sub);
                    while (*p2 == ' ' || *p2 == '\t') p2++;
                    if (sscanf(p2, "%63s", nm) != 1 || !nm[0]) { printf("[用法] ::pred show <名字>\n"); continue; }
                    Token *ins[16];
                    size_t m = pred_instances(a->brain, nm, ins, 16);
                    if (m == 0) { printf("[谓词] 没记过「%s」\n", nm); continue; }
                    printf("[谓词] 「%s」共 %zu 条实例：\n", nm, m);
                    for (size_t i = 0; i < m; ++i) {
                        int aok = 0;
                        size_t ar = pred_arity(a->brain, ins[i], &aok);
                        printf("  %s", ins[i]->name);
                        if (!aok) printf("   ⚠ 结构不全（名字说有 %zu 个参数，边上缺）", ar);
                        else {
                            printf("   ");
                            for (size_t k = 1; k <= ar; ++k) {
                                Token *v = pred_arg(a->brain, ins[i], k);
                                printf("%s%s", v && v->name ? v->name : "?", (k == ar) ? "" : ", ");
                            }
                        }
                        printf("\n");
                    }
                } else {
                    printf("[用法] ::pred list | ::pred make <名字> <参数…> | ::pred show <名字>\n");
                }
                continue;
            }
            case CMD_TRUST: {
                const char *arg = (cmd[5] == ' ') ? cmd + 6 : NULL;
                while (arg && *arg == ' ') arg++;
                Think *t = think_of(a->brain);
                if (arg && *arg) {
                    if (!strcmp(arg, "on"))       t->trust_on = 1;
                    else if (!strcmp(arg, "off")) t->trust_on = 0;
                    else { printf("[用法] ::trust on|off\n"); continue; }
                }
                printf("[可信度参与判定 = %s]\n", t->trust_on ? "开" : "关（默认）");
                printf("  可信度是**从已有字段算的**（来源档 + 命中 + 新近），不是存下来的字段；\n");
                printf("  %s\n", t->trust_on
                       ? "两边差 ≥20 时按更可信的那边答（会改行为 —— 已 A/B）"
                       : "只在 ::src / ::delib 里说清「我更信哪一条」，不改判定");
                continue;
            }
            case CMD_TRIGGERS: {
                /* `::triggers` = 看所有说法；`::triggers norm on|off` = 切匹配器（新/老） */
                const char *arg = cmd[8] == ' ' ? cmd + 9 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && !strncmp(arg, "norm", 4)) {
                    const char *v = arg + 4;
                    while (*v == ' ') v++;
                    if (!strcmp(v, "on"))       a->brain->trigger_norm = 1;
                    else if (!strcmp(v, "off")) a->brain->trigger_norm = 0;
                    else { printf("[用法] ::triggers [norm on|off]\n"); continue; }
                    printf("[对话触发匹配器 = %s]\n",
                           a->brain->trigger_norm ? "说法归一表 + 槽位（新）"
                                                  : "关键词表 + 位置算术（老）");
                }
                dialog_trigger_norm_note(a->brain->trigger_norm);
                dialog_trigger_list();
                continue;
            }
            case CMD_SRC: {
                /* **来源监控（谁说的）**：一条知识摆出来，先问它是哪来的。
                 * 五档分得开：我的图（基准/观测/推论）、推出来的（求解器 + 证据档）、
                 * 他说的（他的表，不进我的图）、假设层（只在提问里成立）。 */
                const char *arg = (cmd[3] == ' ') ? cmd + 4 : NULL;
                while (arg && *arg == ' ') arg++;
                char w1[48] = {0}, w2[48] = {0}, w3[48] = {0};
                if (!arg || sscanf(arg, "%47s %47s %47s", w1, w2, w3) != 3) {
                    printf("[用法] ::src <A> <关系> <B>（例：::src 猫 会 飞）\n");
                    continue;
                }
                Token *A = pool_find(a->brain->pool, w1);
                Token *B = pool_find(a->brain->pool, w3);
                if (!A || !B) { printf("[找不到词：%s %s]\n", w1, w3); continue; }
                RelId rid = rel_id_of(a->brain, w2, 0);   /* 只认表里已有的谓语（读操作不改表） */
                if (!rid) { printf("[不认识的谓语：%s]\n", w2); continue; }
                printf("[来源账] %s %s %s\n", w1, w2, w3);
                /* §6.595 **教学留痕**：图里有没有 `[教:A_关系B]` —— 它随图存盘，
                 * 所以"这条是你教的"跨会话认得出（修改账只进内存，重开就没了）。 */
                {
                    char mk[160];
                    int is_neg = (strncmp(w2, "不", 3) == 0 && w2[3] == ' ');
                    agent_teach_name(mk, sizeof mk, w1, is_neg,
                                     is_neg ? w2 + 4 : w2, w3);
                    if (pool_find(a->brain->pool, mk))
                        printf("  **教学留痕：有**（%s）—— 这条是用户教的，随图存盘\n", mk);
                }
                /* ① 我的图里这条边在不在、是哪一档、命中多少 */
                long ei = micro_edge_index(A, B);
                if (ei >= 0) {
                    const AssocEntry *e = &token_assocs_ro(A)[ei];
                    int pos = (e->rel & REL_BIT(rid)) != 0;
                    int negb = (e->nrel & REL_BIT(rid)) != 0;
                    printf("  我的图：%s（来源=%s，命中=%u，首次 seq=%u，**可信度=%d**）\n",
                           pos ? "是" : (negb ? "不是" : "有连结但没这个关系"),
                           assoc_role_name(e->role), e->hits, e->seq,
                           ai_credibility(a->brain, e));
                } else {
                    printf("  我的图：没有这条连结\n");
                }
                /* ② 推得出来吗（求解器 + 链上的证据档） */
                {
                    Proof pf2;
                    rel_solve(a->brain, A, rid, B, 0, &pf2);
                    char ch[256];
                    proof_text(a->brain, &pf2, ch, sizeof ch);
                    if (pf2.status == 0) {
                        printf("  推得出来吗：推不出来\n");
                    } else {
                        Derivation d2;
                        der_reset(&d2);
                        der_from_proof(a->brain, &d2, A, rid, B, &pf2);
                        int gaps2 = der_verify(a->brain, &d2);
                        int cls2 = think_evidence_class(&d2);
                        int cache2 = think_evidence_is_cache(&d2);
                        printf("  推得出来吗：%s（依据档 %s%s；验证器 %s）\n",
                               pf2.status > 0 ? "成立" : "不成立",
                               think_evidence_name(cls2, cache2),
                               cache2 ? "·推论缓存" : "",
                               gaps2 ? "有缺口" : "通过");
                        if (ch[0]) printf("      链：%s\n", ch);
                    }
                }
                /* ③ 他说的（他的表里有没有、跟我同向还是相反） */
                size_t shown = 0;
                int my_pos = rel_direct(A, rid, B), my_neg = rel_direct_neg(A, rid, B);
                for (size_t i = 0; i < a->brain->others_n; ++i) {
                    const OtherModel *om = &a->brain->others[i];
                    const HypoFact *f = other_belief_find(om, A, rid, B);
                    if (!f) continue;
                    int his_pos = !f->neg;
                    const char *cmp = (my_pos == 0 && my_neg == 0) ? "（我这边没表过态）"
                                    : ((his_pos && my_neg) || (!his_pos && my_pos))
                                        ? " —— **和我的图相反**" : " —— 和我的图一致";
                    printf("  他说的：%s 说「%s%s %s」（他的表，不进我的图；**可信度=%d**）%s\n",
                           om->who && om->who->name ? om->who->name : "他",
                           f->neg ? "不 " : "", w2, w3, (int)(om->trust * 100.0f), cmp);
                    shown++;
                }
                if (shown == 0) {
                    /* 精确匹配没有 → 按**类别**再找一遍（`猫` vs `猫科`、`鱼` vs `鱼缸` 这类）。
                     * 只影响**呈现**：不改"他信什么"的判定，也不动我的图。 */
                    for (size_t i = 0; i < a->brain->others_n && shown == 0; ++i) {
                        const OtherModel *om = &a->brain->others[i];
                        for (size_t k = 0; k < om->n_bel; ++k) {
                            const HypoFact *f = &om->bel[k];
                            if (f->rid != rid) continue;
                            int a_ok = (f->a == A) || token_is_descendant(A, f->a) ||
                                       token_is_descendant(f->a, A);
                            int b_ok = (f->b == B) || token_is_descendant(B, f->b) ||
                                       token_is_descendant(f->b, B);
                            if (!a_ok || !b_ok) continue;
                            printf("  他说的：%s 说过「%s %s %s」（**按类别**对上的：%s vs %s）\n",
                                   om->who && om->who->name ? om->who->name : "他",
                                   f->a && f->a->name ? f->a->name : "?",
                                   w2,
                                   f->b && f->b->name ? f->b->name : "?",
                                   w1, w3);
                            shown++;
                            break;
                        }
                    }
                    if (shown == 0) printf("  他说的：没听谁说过这条\n");
                }
                /* ③a 租约（TTL）：这条依据现在算稳定/减弱/过期 —— 降级只改状态，不改记录 */
                if (ei >= 0)
                    printf("  租约：%s（TTL %u tick，弱阈值 可信度<%d；**降级不删记录**）\n",
                           ai_lease_name(ai_edge_lease(a->brain, &token_assocs_ro(A)[ei])),
                           (unsigned)AI_LEASE_TTL_TICKS, AI_LEASE_WEAK_CRED);
                /* ③b **反向也报一句**（来源账要能双向问：A→B 有，B→A 未必） */
                {
                    long ei2 = micro_edge_index(B, A);
                    int r2 = rel_direct(B, rid, A), n2 = rel_direct_neg(B, rid, A);
                    printf("  反向（%s %s %s）：%s\n", w3, w2, w1,
                           (r2 || n2) ? (ei2 >= 0 ? "有（连结 + 关系）" : "有关系、没有共现边")
                                      : (ei2 >= 0 ? "只有共现边、没有这个关系" : "没有"));
                }
                /* ④ 假设层（只在提问里成立的那些）—— **说清在第几层**：
                 * 假设本来就是**一个栈**（`Hypo.fr[]` + depth），"他以为我以为…"是两层；
                 * 以前只报"有/没有"，看不出嵌套关系。 */
                {
                    const HypoFact *hf = hypo_find(&a->brain->hypo,
                                                   a->brain->view_who, A, rid, B, NULL);
                    size_t layer = 0;
                    if (hf) {
                        for (size_t k = a->brain->hypo.depth; k-- > 0; ) {
                            const HypoFrame *fr = &a->brain->hypo.fr[k];
                            if (!hypo_frame_visible(fr, a->brain->view_who)) continue;
                            int hit = 0;
                            for (size_t i = 0; i < fr->n; ++i)
                                if (fr->f[i].a == A && fr->f[i].b == B && fr->f[i].rid == rid) { hit = 1; break; }
                            if (hit) { layer = k + 1; break; }
                        }
                        printf("  假设层：第 %zu 层（共 %zu 层，%s）成立\n",
                               layer, a->brain->hypo.depth, hf->neg ? "否定式" : "肯定式");
                    } else {
                        printf("  假设层：没有（当前 %zu 层）\n", a->brain->hypo.depth);
                    }
                }
                continue;
            }
            case CMD_EDGES: {
                const char *arg = (cmd[5] == ' ') ? cmd + 6 : NULL;
                while (arg && *arg == ' ') arg++;
                /* 目标（统计边的命中率、砍死边）：`stats` / `reset` / `prune` 三个子命令；
                 * 其它参数保留老行为（列出某个词的所有边）。 */
                if (arg && !strncmp(arg, "stats", 5) && (arg[5] == 0 || arg[5] == ' ')) {
                    if (!edgeuse_is_on()) {
                        if (edgeuse_init(a->brain->pool)) { printf("[边命中] 建表失败\n"); continue; }
                        printf("[边命中] 表建好：%zu 条边进统计范围（从现在开始记账；先跑工作负载再看）\n",
                               edgeuse_total());
                        continue;
                    }
                    size_t hit = 0, dead = 0, scanned = 0;
                    size_t rhit = 0, rdead = 0, plain_hit = 0, plain_dead = 0;
                    struct { const char *name; size_t dead; } byrel[24];
                    size_t nb = 0;
                    size_t dead_role[8] = {0}, all_role[8] = {0};
                    for (size_t ti = 0; ti < a->brain->pool->count; ++ti) {
                        Token *t = a->brain->pool->tokens[ti];
                        if (!t || !t->name) continue;
                        for (size_t i = 0; i < t->count; ++i) {
                            if (t->id >= g_eu_ntok) break;
                            size_t g = (size_t)g_eu_base[t->id] + i;
                            if (g >= edgeuse_total()) break;
                            scanned++;
                            int used = g_eu_hit[g] != 0;
                            if (used) hit++; else dead++;
                            const AssocEntry *e = &token_assocs_ro(t)[i];
                            int has_rel = (e->rel != 0 || e->nrel != 0 || e->dyn != 0);
                            if (has_rel) { if (used) rhit++; else rdead++; }
                            else { if (used) plain_hit++; else plain_dead++; }
                            size_t ri = (size_t)(e->role & 7);
                            all_role[ri]++; if (!used) dead_role[ri]++;
                            if (used) continue;
                            const char *rn = NULL;
                            if (e->dyn) rn = rel_dyn_name(a->brain, (RelId)(REL_DYN_BASE + e->dyn - 1));
                            else {
                                for (size_t k = 0; AI_RELS[k].name; ++k)
                                    if (e->rel & REL_BIT(AI_RELS[k].id)) { rn = AI_RELS[k].name; break; }
                            }
                            if (!rn) rn = "（无关系位）";
                            size_t j = 0;
                            for (; j < nb; ++j) if (!strcmp(byrel[j].name, rn)) break;
                            if (j == nb && nb < 24) { byrel[nb].name = rn; byrel[nb].dead = 0; nb++; }
                            if (j < nb) byrel[j].dead++;
                        }
                    }
                    printf("[边命中] 范围 %zu 条｜**被读过 %zu**｜**0 命中 %zu**（命中率 %.1f%%）\n",
                           scanned, hit, dead, scanned ? 100.0 * (double)hit / (double)scanned : 0.0);
                    printf("  有关系位（关系事实）：%zu 条，被读过 %zu，**0 命中 %zu**（%.1f%% 读过）\n",
                           rhit + rdead, rhit, rdead,
                           (rhit + rdead) ? 100.0 * (double)rhit / (double)(rhit + rdead) : 0.0);
                    printf("  无关系位（共现/回复）：%zu 条，被读过 %zu，0 命中 %zu\n",
                           plain_hit + plain_dead, plain_hit, plain_dead);
                    for (size_t k = 0; k < 8; ++k)
                        if (all_role[k])
                            printf("  角色 %-6s %zu 条，0 命中 %zu\n", assoc_role_name((uint8_t)k),
                                   all_role[k], dead_role[k]);
                    for (size_t i2 = 0; i2 < nb; ++i2)
                        for (size_t j2 = i2 + 1; j2 < nb; ++j2)
                            if (byrel[j2].dead > byrel[i2].dead) {
                                const char *tn = byrel[i2].name; size_t td = byrel[i2].dead;
                                byrel[i2].name = byrel[j2].name; byrel[i2].dead = byrel[j2].dead;
                                byrel[j2].name = tn; byrel[j2].dead = td;
                            }
                    printf("  0 命中按关系（前 12）：");
                    for (size_t k = 0; k < nb && k < 12; ++k) printf("%s%s %zu", k ? "、" : "", byrel[k].name, byrel[k].dead);
                    printf("\n");
                    continue;
                }
                if (arg && !strncmp(arg, "dead", 4)) {
                    /* 列出**有关系位**的 0 命中边（砍之前先看它们是什么） */
                    if (!edgeuse_is_on()) { printf("[边命中] 先 `::edges stats` 建表并跑工作负载\n"); continue; }
                    const char *lim = arg + 4;
                    while (*lim == ' ') lim++;
                    size_t maxn = *lim ? (size_t)atoi(lim) : 40;
                    size_t shown = 0, total = 0;
                    for (size_t ti = 0; ti < a->brain->pool->count; ++ti) {
                        Token *t = a->brain->pool->tokens[ti];
                        if (!t || !t->name) continue;
                        for (size_t i = 0; i < t->count; ++i) {
                            if (t->id >= g_eu_ntok) break;
                            size_t g = (size_t)g_eu_base[t->id] + i;
                            if (g >= edgeuse_total()) break;
                            if (g_eu_hit[g]) continue;
                            const AssocEntry *e = &token_assocs_ro(t)[i];
                            if (!e->main || !e->main->name) continue;
                            if (!(e->rel || e->nrel || e->dyn)) continue;
                            total++;
                            if (shown >= maxn) continue;
                            const char *rn = NULL;
                            int neg = 0;
                            if (e->dyn) {
                                rn = rel_dyn_name(a->brain, (RelId)(REL_DYN_BASE + e->dyn - 1));
                                neg = edge_dyn_neg(e);
                            } else {
                                for (size_t k = 0; AI_RELS[k].name; ++k)
                                    if (e->nrel & REL_BIT(AI_RELS[k].id)) { rn = AI_RELS[k].name; neg = 1; break; }
                                if (!rn)
                                    for (size_t k = 0; AI_RELS[k].name; ++k)
                                        if (e->rel & REL_BIT(AI_RELS[k].id)) { rn = AI_RELS[k].name; break; }
                            }
                            printf("  %s %s%s %s\t[%s]%s\n", t->name, neg ? "不 " : "", rn ? rn : "?",
                                   e->main->name, assoc_role_name(e->role),
                                   e->dyn ? "\t(动态)" : "");
                            shown++;
                        }
                    }
                    printf("[死边] 有关系位的 0 命中边共 %zu 条（列了 %zu 条）\n", total, shown);
                    continue;
                }
                if (arg && !strncmp(arg, "dump", 4)) {
                    /* 把命中位图写到文件：工作负载会在子进程里跑（会改图），
                     * 剪枝在**新进程**里用同样的模型 + 这份位图做 ⇒ 图是干净的。 */
                    const char *path = arg + 4;
                    while (*path == ' ') path++;
                    if (!*path) { printf("[用法] ::edges dump <文件>\n"); continue; }
                    if (!edgeuse_is_on()) { printf("[边命中] 还没建表\n"); continue; }
                    FILE *f = fopen(path, "wb");
                    if (!f) { printf("[边命中] 写不了 %s\n", path); continue; }
                    uint64_t magic = 0x4149504544474553ull;   /* "AIPEDGES" */
                    uint64_t total = (uint64_t)edgeuse_total();
                    fwrite(&magic, sizeof magic, 1, f);
                    fwrite(&total, sizeof total, 1, f);
                    fwrite(g_eu_hit, 1, g_eu_total, f);
                    fclose(f);
                    printf("[边命中] 位图已写 %s（%zu 字节）\n", path, g_eu_total);
                    continue;
                }
                if (arg && !strncmp(arg, "hitload", 7)) {
                    const char *path = arg + 7;
                    while (*path == ' ') path++;
                    if (!*path) { printf("[用法] ::edges hitload <文件>\n"); continue; }
                    if (!edgeuse_is_on() && edgeuse_init(a->brain->pool)) { printf("[边命中] 建表失败\n"); continue; }
                    FILE *f = fopen(path, "rb");
                    if (!f) { printf("[边命中] 读不了 %s\n", path); continue; }
                    uint64_t magic = 0, total = 0;
                    if (fread(&magic, sizeof magic, 1, f) != 1 || fread(&total, sizeof total, 1, f) != 1 ||
                        magic != 0x4149504544474553ull || total != (uint64_t)edgeuse_total()) {
                        fclose(f);
                        printf("[边命中] 位图和当前模型对不上（模型不同？），拒绝使用\n");
                        continue;
                    }
                    /* **并集**（OR）：多份位图叠加，不会互相覆盖 */
                    uint8_t *tmp = (uint8_t *)malloc(g_eu_total ? g_eu_total : 1);
                    if (!tmp) { fclose(f); printf("[边命中] 内存不够\n"); continue; }
                    size_t rd = fread(tmp, 1, g_eu_total, f);
                    fclose(f);
                    for (size_t i = 0; i < rd && i < g_eu_total; ++i) if (tmp[i]) g_eu_hit[i] = 1;
                    free(tmp);
                    size_t hit = 0;
                    for (size_t i = 0; i < g_eu_total; ++i) if (g_eu_hit[i]) hit++;
                    printf("[边命中] 并入 %zu 字节位图（累计读过 %zu 条边）\n", rd, hit);
                    continue;
                }
                if (arg && !strncmp(arg, "drop", 4)) {
                    /* 诊断用：`::edges drop <主语> <关系> <宾语>` 删一条边，再问一句话看行为变不变。
                     * 用途：定位"剪掉哪条边导致行为变化"（本轮就是这么查 猫有翅膀吗 的）。
                     * 只改内存，不存盘；退出即复原。 */
                    const char *a1 = arg + 4;
                    while (*a1 == ' ') a1++;
                    char parts[3][96]; size_t np = 0;
                    char buf[300];
                    snprintf(buf, sizeof buf, "%s", a1);
                    for (char *q = buf; *q && np < 3; ) {
                        while (*q == ' ') q++;
                        if (!*q) break;
                        size_t k = 0;
                        while (*q && *q != ' ' && k + 1 < sizeof parts[0]) parts[np][k++] = *q++;
                        parts[np][k] = 0;
                        if (k) np++;
                    }
                    if (np < 3) { printf("[用法] ::edges drop <主语> <关系> <宾语>\n"); continue; }
                    Token *A = pool_find(a->brain->pool, parts[0]);
                    Token *B = pool_find(a->brain->pool, parts[2]);
                    RelId rid = rel_id_of(a->brain, parts[1], 0);
                    if (!A || !B || !rid) { printf("[边命中] 词或关系不在图里\n"); continue; }
                    uint8_t d = (rid >= REL_DYN_BASE) ? (uint32_t)(rid - REL_DYN_BASE + 1) : 0;
                    size_t w = 0, del = 0;
                    for (size_t i = 0; i < A->count; ++i) {
                        const AssocEntry *e = &token_assocs_ro(A)[i];
                        int is_it = (e->main == B) && (d ? (e->dyn == d)
                                                        : ((e->rel | e->nrel) & REL_BIT(rid)));
                        if (is_it) { del++; continue; }
                        token_assocs(A)[w++] = *e;
                    }
                    A->count = w; A->edges_dirty = 1;
                    printf("[边命中] 删了 %zu 条（%s %s %s）；只改内存，未存盘\n", del, parts[0], parts[1], parts[2]);
                    continue;
                }
                if (arg && !strncmp(arg, "reset", 5)) {
                    if (edgeuse_init(a->brain->pool) == 0)
                        printf("[边命中] 已清零：%zu 条边重新开始记账\n", edgeuse_total());
                    else printf("[边命中] 清零失败\n");
                    continue;
                }
                if (arg && !strncmp(arg, "prune", 5)) {
                    const char *path = arg + 5;
                    while (*path == ' ') path++;
                    /* ⚠ 实测（2026-11-08）：按当前负载统计出的 0 命中边**砍了会掉分**
                     * （45 条 ⇒ 电池 67→56；扩负载后 21 条 ⇒ 65/70）。所以默认拒绝执行，
                     * 必须显式写 --yes（表示"我知道这不安全，只是做实验"）。 */
                    int yes = 0, plain = 0;
                    {
                        /* ⚠ 先摘 --plain 再摘 --yes：反过来的话 --yes 处的 NUL 会把 --plain 一起截掉
                         * （踩过：传 `--yes --plain` 时 plain 永远解析不到） */
                        const char *plainflag = "--plain";  /* 连共现/回复边一起砍（默认只砍关系边） */
                        char *sp = strstr((char *)path, plainflag);
                        if (sp) { plain = 1; *sp = 0; }
                        const char *yesflag = "--yes";      /* 也便于 cmdtable 的"开关脱节"检查 */
                        sp = strstr((char *)path, yesflag);
                        if (sp) { yes = 1; *sp = 0; }
                        /* 去掉 --yes 留下的尾空格（否则会写成 "pruned.bin " 这种带空格的文件名） */
                        char *pe = (char *)path + strlen(path);
                        while (pe > path && (pe[-1] == ' ' || pe[-1] == '\t')) *--pe = 0;
                    }
                    if (!*path) { printf("[用法] ::edges prune <模型路径> --yes（实验性；当前判据会掉分）\n"); continue; }
                    if (!yes) {
                        printf("[边命中] 拒绝执行：实测砍 0 命中边会掉分（电池 67→56/65），"
                               "说明读路径统计还不全。要实验请加 --yes。\n");
                        continue;
                    }
                    if (!edgeuse_is_on()) { printf("[边命中] 先 `::edges stats` 建表并跑工作负载\n"); continue; }
                    /* ⚠ 必须在**当前这张图**上砍：另存再读回来时池子会重排 token id，
                     * `(token id, 边下标)` 的映射就对不上（踩过：报告"砍掉 1 条"，读回来那条还在）。
                     * 所以直接改内存图 → 再另存；存完这张图也是砍过的（会明说）。 */
                    size_t dropped = 0, kept = 0;
                    for (size_t ti = 0; ti < a->brain->pool->count; ++ti) {
                        Token *t = a->brain->pool->tokens[ti];
                        if (!t || !t->name) continue;
                        if (t->id >= g_eu_ntok) continue;
                        size_t w = 0;
                        for (size_t i = 0; i < t->count; ++i) {
                            const AssocEntry *e = &token_assocs_ro(t)[i];
                            size_t g = (size_t)g_eu_base[t->id] + i;
                            int used = (g < edgeuse_total()) ? (g_eu_hit[g] != 0) : 1;
                            int has_rel = (e->rel != 0 || e->nrel != 0 || e->dyn != 0);
                            if (!used && (has_rel || plain) && e->main) { dropped++; continue; }
                            token_assocs(t)[w++] = *e;
                        }
                        t->count = w; kept += w; t->edges_dirty = 1;
                    }
                    if (!ai_save_file(a->brain, path)) printf("[边命中] 另存失败：%s\n", path);
                    else printf("[边命中] 砍掉 %zu 条 0 命中的边，保留 %zu 条 ⇒ %s（**当前内存图也已砍**）\n",
                                dropped, kept, path);
                    continue;
                }
                if (!arg || !*arg) { printf("[用法] ::edges <词> | ::edges stats|reset|prune <模型路径>\n"); continue; }
                cmd_edges(a->brain, arg);
                continue;
            }
            case CMD_ASM: {
                const char *src = (cmd[3] == ' ') ? cmd + 4 : NULL;
                while (src && *src == ' ') src++;
                /* `::asm check on|off` 是**开关**（不给参数看状态）；别的都当原语序列跑 */
                if (src && strncmp(src, "check", 5) == 0 && (src[5] == 0 || src[5] == ' ')) {
                    const char *v = src + 5;
                    while (*v == ' ') v++;
                    cmd_asm_check(a->brain, *v ? v : NULL);
                    continue;
                }
                cmd_asm(a->brain, src);
                continue;
            }
            case CMD_LEX: {
                const char *src = (cmd[3] == ' ') ? cmd + 4 : NULL;
                while (src && *src == ' ') src++;
                if (!src || !*src) { printf("[用法] ::lex <代码文本>\n"); continue; }
                lex_print(src);
                printf("  （这一层接没接进代码通道：%s —— `::ascii on|off` / AIP_ASCII=1 控制）\n",
                       a->brain->lex_ascii ? "接着（`::code` 痕里有往返一行）" : "没接（默认关）");
                continue;
            }
            case CMD_ASCII: {
                const char *arg = (cmd[5] == ' ') ? cmd + 6 : NULL;
                while (arg && *arg == ' ') arg++;
                if (arg && !strcmp(arg, "on"))       a->brain->lex_ascii = 1;
                else if (arg && !strcmp(arg, "off")) a->brain->lex_ascii = 0;
                else if (arg && *arg) { printf("[用法] ::ascii on|off\n"); continue; }
                printf("[ASCII 代码词法接进代码通道 = %s]（默认关；AIP_ASCII=1）\n",
                       a->brain->lex_ascii ? "开" : "关");
                printf("  开着：`::code try` 读进来的源码先过一遍**逐字保留**判据"
                       "（lex.h 的 lex_roundtrip，判据只有那一处），痕里多一行「词法：…」。\n");
                printf("  关着：`::code` 的输出与今天逐字节相同；`::lex <文本>` 是「看一眼」的命令，"
                       "任何时候都能用。\n");
                continue;
            }
            case CMD_CONTRADICT: {
                /* §6.602 **全局矛盾清单**（以前只有 `::rel <A>` 一个词能看到 ⚠）*/
                char first[512];
                AipExclConflict recs[8];
                memset(recs, 0, sizeof recs);
                /* 一次扫描：既要条数，也要前 8 条的结构化记录（§6.603 的裁决建议要用）*/
                /* §6.687 图上有没有"以属于为结论"的规则？没有就关掉证明式判定，
                 * 用沿直接 属于 边上溯的 walk（等价、便宜几个数量级）。 */
                {
                    Token *rs[64];
                    size_t nr = rule_list(a->brain, rs, 64);
                    int is_a_rule = 0;
                    for (size_t ri = 0; ri < nr && !is_a_rule; ++ri) {
                        Token *hd = rule_head(a->brain, rs[ri]);
                        RuleAtom ha;
                        if (!hd || !rule_node_to_atom(a->brain, hd, &ha)) continue;
                        if (!strcmp(ha.name, "属于")) is_a_rule = 1;
                    }
                    aip_excl_allow_proof(is_a_rule);
                }
                /* §6.795 **极性矛盾**：同一对词同时挂着「R」和「不 R」。
                 * 以前只找"同一个词属于两个互不包含的类"，于是 `::revise off` 之后
                 * 教进去的「矛盾兽 属于 动物」+「矛盾兽 不 属于 动物」被报成 0 条 —— 账实不符。
                 * 这里独立扫一遍（只报不改，和独占矛盾同一套处置：显式说不 / 改口）。 */
                size_t npol = 0;
                for (size_t i = 0; i < a->brain->pool->count; ++i) {
                    Token *tk = a->brain->pool->tokens[i];
                    if (!tk || tk->is_garbage || !tk->name) continue;
                    for (size_t j = 0; j < tk->count; ++j) {
                        const AssocEntry *e = &token_assocs_ro(tk)[j];
                        if (!e->main || edge_is_guess(e)) continue;
                        uint16_t both = (uint16_t)(e->rel & e->nrel);
                        if (!both) continue;
                        for (size_t k = 0; AI_RELS[k].name; ++k) {
                            if (!(both & REL_BIT(AI_RELS[k].id))) continue;
                            int dup = 0;
                            for (size_t q = 0; q < k; ++q)
                                if (AI_RELS[q].id == AI_RELS[k].id) { dup = 1; break; }
                            if (dup) continue;
                            if (npol < 8)
                                printf("[极性矛盾] %s %s %s 与 %s 不 %s %s **同时存在**\n",
                                       tk->name, AI_RELS[k].name, e->main->name,
                                       tk->name, AI_RELS[k].name, e->main->name);
                            npol++;
                        }
                    }
                }
                if (npol) printf("[极性矛盾] 共 %zu 条（同一对词既有肯定又有否定；处置：说「X 不 R Y」改口）\n", npol);
                long _tt = (long)time(NULL);
                size_t n = aip_check_excl_conflicts_rec(a->brain, first, sizeof first, 8, recs, 8);
                if (getenv("AIP_EXCLDBG")) fprintf(stderr, "[contradict] 扫描完成 n=%zu 跳过词=%zu 用时 %ld s\n",
                                                   n, aip_excl_skipped_words(), (long)time(NULL) - _tt);
                if (n == 0 && !aip_excl_truncated())
                    printf("[独占矛盾] 0 条 —— 图上没有「同时属于两个互不包含的类」的词\n");
                else if (n == 0)
                    printf("[独占矛盾] 0 条（但**比较到 30 万对就停了**，真值可能更多，见 §6.687）\n");
                else {
                    printf("[独占矛盾] %zu 条%s%s\n", n, n > 8 ? "（只列前 8 条）" : "",
                           aip_excl_truncated() ? "  ⚠ **统计到上限就停了**（30 万对，见 §6.687）" : "");
                    size_t sk = aip_excl_skipped_words();
                    if (sk) printf("  （另有 %zu 个词的独占值 >64 个，没两两比较 —— 见 §6.687）\n", sk);
                    /* §6.603 逐条给**裁决建议**（只建议，不下手）*/
                    for (size_t i = 0; i < 8 && i < n; ++i) {
                        if (!recs[i].a_id) break;
                        Token *A = pool_token_by_id(a->brain->pool, recs[i].a_id);
                        Token *B1 = pool_token_by_id(a->brain->pool, recs[i].b1_id);
                        Token *B2 = pool_token_by_id(a->brain->pool, recs[i].b2_id);
                        if (!A || !B1 || !B2) continue;
                        char why[160];
                        Token *drop = contradict_verdict(a->brain, &recs[i], why, sizeof why);
                        printf("  %s %s %s ／ %s\n", A->name, rel_name_of(a->brain, recs[i].rid),
                               B1->name, B2->name);
                        if (drop) printf("      → 建议撤「%s」：%s\n", drop->name, why);
                        else      printf("      → %s\n", why);
                    }
                    if (n > 8) printf("  （还有 %zu 条没列）\n", n - 8);
                    printf("  裁决方式：说「不对」走追问式改口，或显式说「X 不 R Y」（只撤关系位，共现留着）\n");
                }
                continue;
            }
            case CMD_LEARN: {
                const char *src = (cmd[5] == ' ') ? cmd + 6 : NULL;
                while (src && *src == ' ') src++;
                if (!src || !*src) {
                    /* §6.596 不带参数 = **学习总览**（六个开关 + 这一会话学到的）；
                     * 带参数 = 原来的"按共现学一句普通文本"。 */
                    AI *b = a->brain;
                    size_t marks = 0;
                    /* 只数**活着的**留痕：超过上限会被软删（§6.597），删掉的不该计数。
                     * ⚠ 前缀长度别写死：`[教:` 是 5 字节（`[` 1 + `教` 3 + `:` 1）——
                     * 写成 9 会把整段名字都比一遍 ⇒ 永远数出 0（实测栽过）。 */
                    marks = ai_teach_marks_live(b);
                    printf("[学习设置]\n");
                    printf("  自然说法里的新词（造词）   = %s   ::natcoin on|off\n", b->nat_coin ? "开" : "关");
                    printf("  自然说法归一（定义句）     = %s   ::relnat on|off\n", b->rel_nat ? "开" : "关");
                    printf("  地点学习（A V 在 B）       = %s   ::locative on|off\n", b->locative ? "开" : "关");
                    printf("  追问回话（没把握时回一句） = %s   ::askback on|off\n", b->askback ? "开" : "关");
                    printf("  冲突时追问「要改吗」       = %s   ::askconflict on|off\n",
                           b->ask_conflict ? "开" : "关");
                    printf("  改口语义（后说的替先说的） = %s   ::revise on|off\n",
                           AIP_LD(g_obs_revise) ? "开" : "关");
                    printf("[这一会话学到的]\n");
                    printf("  关系事实 %zu 条（其中改口 %zu 次、冲突提示 %zu 次）\n",
                           b->n_rel_learned, b->n_revised, b->n_conflict_shown);
                    printf("  教学留痕 %zu 个（`[教:…]`，随图存盘 ⇒ 出处能跨会话认）\n", marks);
                    printf("  问「我刚才教了你什么」可以列出来；`::src <A> <关系> <B>` 看单条出处\n");
                    continue;
                }
                ai_learn_text(a->brain, src);
                printf("[学了一句]\n");
                continue;
            }
            case CMD_INGEST: {
                /* §6.699 **批量导入**（阶段四 M1：代码知识进图）。
                 * 格式：每行 `主体<TAB>关系<TAB>客体`；`#` 开头注释；空行跳过。
                 * 走的是和 `::teach` **同一条写入路径**（`ai_write_rel`），所以反查表、独占判定、
                 * 布隆、候选表都照旧维护 —— 批处理只是省掉 n 次交互，不改语义。
                 * 客体允许含空格（代码片段必须允许），所以分隔符必须是 TAB 而不是空格。 */
                const char *path = (cmd[6] == ' ') ? cmd + 7 : NULL;
                while (path && *path == ' ') path++;
                int cmd_esc = 0;
                if (path && !strncmp(path, "--esc", 5) && (path[5] == ' ' || path[5] == 0)) {
                    cmd_esc = 1; path += 5; while (*path == ' ') path++;
                }
                /* `::ingest --records <文件>`：NUL 分隔的逻辑记录（`--keep-code` 导出用） */
                int cmd_nul = 0;
                if (path && !strncmp(path, "--records", 9) && (path[9] == ' ' || path[9] == 0)) {
                    cmd_nul = 1; path += 9; while (*path == ' ') path++;
                    cmd_esc = 1;
                }
                if (!path || !*path) { printf("[用法] ::ingest <相对路径>（每行：主体<TAB>关系<TAB>客体）\n"); continue; }
                if (!a->brain) { printf("[导入] 没有脑子\n"); continue; }
                FILE *in = fopen(path, "rb");
                if (!in) { printf("[导入] 读不开 %s\n", path); continue; }
                /* `AIP_INGEST_ESC=1`（或 `::ingest --esc <文件>`）：
                 * 行尾连续 k 个 `\` 里，偶数个=字面量（每两个还原成一个），奇数个=去掉 1 个后续行；
                 * 默认关（保持老行为：任意一个尾 `\` 都当续行，兼容旧三元组）。
                 * 为什么要 opt-in：旧规则会把代码里合法的行尾 `\`（如宏续行）吃掉下一行；
                 * 显式规则才能让 `c7b2dump --records` 无损往返。 */
                const char *escenv = getenv("AIP_INGEST_ESC");
                int esc_mode = (escenv && escenv[0] == '1') || cmd_esc;
                size_t n_ok = 0, n_dup = 0, n_bad = 0, n_newtok = 0, n_newrel = 0;
                size_t tok0 = a->brain->pool->count, rel0 = a->brain->dynrel_n;
                char *line = NULL;
                size_t lcap = 0;
                ssize_t got;
                char *rec = NULL;
                size_t rlen = 0, rcap = 0;
                if (cmd_nul) {
                    /* NUL 分隔：一条记录可能跨多行（代码里的换行原样保留，不靠 `\` 续行）。 */
                    size_t nr = 0;
                    int ch;
                    while ((ch = fgetc(in)) != EOF) {
                        if (ch == 0) {
                            if (nr) {
                                if (rlen + nr + 1 > rcap) {
                                    size_t need = rlen + nr + 1;
                                    char *p = (char *)realloc(rec, need);
                                    if (!p) { n_bad++; break; }
                                    rec = p; rcap = need;
                                }
                                memcpy(rec + rlen, line, nr);
                                rlen += nr;
                                rec[rlen] = 0;
                            }
                            aip_ingest_record(a->brain, rec, &n_ok, &n_dup, &n_bad);
                            rlen = 0; nr = 0;
                        } else {
                            if (nr + 2 > lcap) {
                                size_t nc = lcap ? lcap * 2 : 4096;
                                char *p = (char *)realloc(line, nc);
                                if (!p) { n_bad++; break; }
                                line = p; lcap = nc;
                            }
                            line[nr++] = (char)ch;
                        }
                    }
                    if (rlen || nr) {
                        if (rlen + nr + 1 > rcap) {
                            char *p = (char *)realloc(rec, rlen + nr + 1);
                            if (p) { rec = p; rcap = rlen + nr + 1; }
                        }
                        if (rlen + nr + 1 <= rcap) {
                            memcpy(rec + rlen, line, nr);
                            rlen += nr;
                            rec[rlen] = 0;
                        }
                        aip_ingest_record(a->brain, rec, &n_ok, &n_dup, &n_bad);
                    }
                    free(rec); free(line); fclose(in);
                    goto ingest_done;
                }
                while ((got = getline(&line, &lcap, in)) > 0) {
                    while (got > 0 && (line[got - 1] == '\n' || line[got - 1] == '\r')) line[--got] = 0;
                    if (!esc_mode) {
                        /* 默认：保持旧行为 —— 行尾只要有一个 `\` 就吃掉下一行（可连续多行）。 */
                        while (got > 0 && line[got - 1] == '\\') {
                            line[got - 1] = '\n';
                            char *more = NULL;
                            size_t mcap = 0;
                            ssize_t g2 = getline(&more, &mcap, in);
                            if (g2 <= 0) { free(more); break; }
                            while (g2 > 0 && (more[g2 - 1] == '\n' || more[g2 - 1] == '\r')) more[--g2] = 0;
                            size_t need = (size_t)got + (size_t)g2 + 2;
                            if (need > lcap) {
                                char *nl = (char *)realloc(line, need);
                                if (!nl) { free(more); n_bad++; break; }
                                line = nl; lcap = need;
                            }
                            memcpy(line + got, more, (size_t)g2 + 1);
                            got += g2;
                            free(more);
                        }
                        aip_ingest_record(a->brain, line, &n_ok, &n_dup, &n_bad);
                        continue;
                    }
                    /* 显式转义：连续 k 个尾 `\`，偶数=字面量（每两个还原成一个），奇数=续行。 */
                    size_t k = 0;
                    while (k < (size_t)got && line[got - 1 - (ssize_t)k] == '\\') k++;
                    got -= (ssize_t)k;
                    for (size_t q = 0; q < k / 2; ++q) line[got++] = '\\';
                    int cont = (int)(k & 1);
                    if (cont) line[got++] = '\n';
                    size_t need = rlen + (size_t)got + 2;
                    if (need > rcap) {
                        char *nr = (char *)realloc(rec, need);
                        if (!nr) { n_bad++; break; }
                        rec = nr; rcap = need;
                    }
                    memcpy(rec + rlen, line, (size_t)got);
                    rlen += (size_t)got;
                    rec[rlen] = 0;
                    if (!cont) {
                        aip_ingest_record(a->brain, rec, &n_ok, &n_dup, &n_bad);
                        rlen = 0;
                    }
                }
                if (rlen) aip_ingest_record(a->brain, rec, &n_ok, &n_dup, &n_bad);
                free(rec);
                free(line);
                fclose(in);
              ingest_done:
                n_newtok = a->brain->pool->count - tok0;
                n_newrel = a->brain->dynrel_n - rel0;
                a->brain->n_rel_learned += n_ok;
                printf("[导入] %s：写进去 %zu 条；重复 %zu；坏行 %zu；新造词 %zu；新关系 %zu\n",
                       path, n_ok, n_dup, n_bad, n_newtok, n_newrel);
                printf("       现在：符号节点 %zu；动态关系 %zu\n",
                       a->brain->pool->count, a->brain->dynrel_n);
                continue;
            }
            case CMD_TEACH: {
                /* §6.159 **显式教学**：比"直接说一句 A R B"多两件事 ——
                 * ① 词不在词表里就当场造（`pool_token_intern`），造出来的词立刻能整词识别
                 *    （分词器是"池内最长匹配"），并随模型存盘；
                 * ② 关系词不认识就登记成动态关系（`rel_id_of(..., allow_new=1)`）。
                 * 为什么需要它：实测「麒麟 属于 神兽」这类**含新词**的教法整句掉降级答复 ——
                 * 分词把新词切碎，关系层就没法成事实。 */
                const char *src = (cmd[5] == ' ') ? cmd + 6 : NULL;
                while (src && *src == ' ') src++;
                char t[4][64];
                int nt = 0, neg = 0;
                for (const char *q = src; q && *q && nt < 4; ) {
                    while (*q == ' ') q++;
                    if (!*q) break;
                    size_t k = 0;
                    while (*q && *q != ' ' && k + 1 < sizeof t[0]) t[nt][k++] = *q++;
                    t[nt][k] = 0;
                    if (k) nt++;
                }
                const char *A = NULL, *R = NULL, *B = NULL;
                if (nt == 3) { A = t[0]; R = t[1]; B = t[2]; }
                else if (nt == 4 && strcmp(t[1], "不") == 0) { A = t[0]; R = t[2]; B = t[3]; neg = 1; }
                if (!A || !*A || !R || !*R || !B || !*B) {
                    printf("[用法] ::teach <主语> <关系词> <宾语>（否定：<主语> 不 <关系词> <宾语>）\n");
                    continue;
                }
                if (!a->brain) { printf("[教 不了] 没有脑子\n"); continue; }
                size_t before = a->brain->pool->count;
                Token *ta = pool_token_intern(a->brain->pool, A);
                Token *tb = pool_token_intern(a->brain->pool, B);
                if (!ta || !tb) { printf("[教 不了] 造词失败（词太长或池满）\n"); continue; }
                RelId rid = rel_id_of(a->brain, R, 1);
                if (rid == 0) { printf("[教 不了] 认不出关系词：%s\n", R); continue; }
                /* §6.585 教一条独占关系的新值时，先看有没有**互不包含**的旧值（只看不撤）*/
                Token *conflict = NULL;
                if (!neg && rel_is_excl(a->brain, rid))
                    conflict = rel_excl_witness(a->brain, ta, rid, tb, 0);
                /* §6.796 动态关系是**一条边一个极性**：教相反极性会覆盖旧值（和核心关系"两条都留"不同）。
                 * 这种覆盖不能静默 —— 先在写之前看一眼旧极性，写完了说清楚。 */
                int dyn_flipped = 0;
                if (rid >= REL_DYN_BASE) {
                    uint8_t d = (uint32_t)(rid - REL_DYN_BASE + 1);
                    for (size_t j = 0; j < ta->count; ++j) {
                        const AssocEntry *e = &token_assocs_ro(ta)[j];
                        if (e->main != tb || e->dyn != d || edge_is_guess(e)) continue;
                        if ((edge_dyn_neg(e) ? 1 : 0) != (neg ? 1 : 0)) dyn_flipped = 1;
                        break;
                    }
                }
                int w = ai_write_rel(a->brain, ta, tb, rid, neg, AI_WSRC_RELATION);
                if (w != 0) { printf("[教 不了] 写入被拦（::safe 里能看理由）\n"); continue; }
                size_t made = a->brain->pool->count - before;
                a->brain->n_rel_learned++;
                printf("[教 会 了] %s %s%s %s\n", ta->name, neg ? "不 " : "",
                       rel_name_of(a->brain, rid), tb->name);
                if (conflict) {
                    /* §6.585 冲突**不静默**：说清跟哪条冲突 + 怎么撤（撤 = 显式说不属于）；
                     * §6.586 同时挂上"待确认改口"（下一轮回「对」也能撤）。 */
                    a->brain->n_conflict_shown++;
                    agent_retract_arm(a->brain, ta, conflict, rid);
                    printf("            跟 以前 记 的「%s %s %s」冲突（两 条 都 在；回「对」= 撤旧 的，或 ::teach %s 不 %s %s）\n",
                           ta->name, rel_name_of(a->brain, rid),
                           conflict->name ? conflict->name : "?", ta->name,
                           rel_name_of(a->brain, rid), conflict->name ? conflict->name : "?");
                }
                if (dyn_flipped)
                    printf("            [注意] 动态关系一条边只存一个极性：已用「%s」覆盖旧值"
                           "（要两条都留，请换一个关系名，如 `不%s`）\n",
                           neg ? "不" : "肯定", R);
                if (made)
                    printf("            当场造词 %zu 个（已进词表：以后能整词识别，也会随模型存盘）\n", made);
                /* §6.595 留痕放**打印之后**：标记不是"教出来的词"，不该算进"当场造词 N 个" */
                agent_teach_mark(a->brain, ta, rid, tb, neg);
                aip_graph_patterns_merge(a->brain);   /* §6.797 教了引导语/没听懂 ⇒ 立刻生效 */
                unit_apply_graph(a->brain);           /* §6.800 教了单位系数 ⇒ 立刻生效（改图不改代码） */
                continue;
            }
            case CMD_ASKCONFLICT: {
                /* §6.594 学习控制：冲突时问不问"要 我 改 掉 旧 的 吗" */
                const char *arg = cmd;
                while (*arg && *arg != ' ') arg++;
                while (*arg == ' ') arg++;
                if (*arg) {
                    if (strcmp(arg, "on") == 0) a->brain->ask_conflict = 1;
                    else if (strcmp(arg, "off") == 0) a->brain->ask_conflict = 0;
                    else { printf("[用法] ::askconflict on|off\n"); continue; }
                }
                printf("[冲突时追问「要 我 改 掉 旧 的 吗」= %s]\n", a->brain->ask_conflict ? "开（默认）" : "关");
                printf("  关掉之后：冲突照样**说清**（不静默），只是不挂待确认、不追问；\n");
                printf("  撤旧值仍可说「X 不 R Y」（显式、可追溯）。\n");
                continue;
            }
            case CMD_LOCATIVE: {
                /* §6.596 地点块学习开关（和 `::natcoin`/`::askconflict` 同一个形状）*/
                const char *arg = cmd;
                while (*arg && *arg != ' ') arg++;
                while (*arg == ' ') arg++;
                if (*arg) {
                    if (strcmp(arg, "on") == 0) a->brain->locative = 1;
                    else if (strcmp(arg, "off") == 0) a->brain->locative = 0;
                    else { printf("[用法] ::locative on|off\n"); continue; }
                }
                printf("[地点块学习（A V 在 B ⇒ A 在 B）= %s]\n", a->brain->locative ? "开（默认）" : "关");
                printf("  关掉之后 `我 住 在 北京` 不会被学成 `我 在 北京`（整句走普通流水线）。\n");
                continue;
            }
            case CMD_QUIT: {
                /* 退出不自动存盘：要存就显式 ::save。
                 * （自动存盘会在测试/脚本里悄悄覆盖掉别人的 model.bin）
                 * 注意别在这里写 `break` —— 那在 switch 里只跳出一层，
                 * 循环会接着跑（实测：退出后又读一行、还答了一句）。
                 * 所以用标志，由循环自己 break。 */
                printf("[退出（未自动存盘；'::save' 显式保存）]\n");
                want_quit = 1;
                continue;
            }
            /* 走到这儿说明表里有这一条、但 switch 里没有实现 —— 那是 bug，
             * 不是用户输入问题（tests/cmdtable.sh 会逐条打一遍来逮它）。 */
            case CMD_NONE:
            default:
                printf("[命令表里有 %s（%s）但没有实现 —— 这是个 bug，请记下来]\n",
                       cname, cd->name);
                continue;
            }
        }

        char out[4096];
        /* §6.798 **算术能力**：句子里有算式就直接算（精确有理数），认不出再走对话流水线。
         * 为什么在 REPL 这一层：`calc.h` 要排在 `ai.h` 之后（ai.h 里 _POSIX_C_SOURCE 的事），
         * 而 agent.h 在 ai.h 之后才 include —— 放这里两头都不冲突，且 `::` 命令不受影响。 */
        /* `::` 命令**不许**被这些"抢答"路径截走（踩过：`::teach 厘米 倍数 1/2`
         * 被算式路径当成 `1/2` 算掉了，命令根本没执行）。 */
        /* 纯英文问句（含 `?`）：**不走中文流水线**。
         * 理由：流水线会把英文句当陈述去学（实测把 `a` 登记成了动态关系，第三轮就答崩），
         * 而英文问句本来就不需要中文答复 —— 交给 english.h 用 rel_solve 直接算。 */
        int en_ascii_q = en_ascii_only(input) && strchr(input, '?') != NULL;
        /* §7.037 英文**陈述句**在中文流水线**之前**处理：否则会被当陈述学一遍
         * （把 a/can/fly 登记成动态关系，还静默覆盖旧否定边），冲突就看不见了。 */
        int en_taught = 0;
        if (input[0] != ':' && en_ascii_only(input)) {
            int wr = adapter_answer_en_math(a->brain, input, out, sizeof out);   /* §7.050/§7.115 含问号也先试算术 */
            if (wr == 2) {
                snprintf(out, sizeof out,
                         "I can't solve this word problem reliably yet - it is outside my "
                         "supported templates. I won't guess.");
                en_taught = 1;
            } else if (wr == 1) en_taught = 1;
        }
        if (!en_taught && input[0] != ':' && en_ascii_only(input))
            en_taught = adapter_answer_en(a->brain, input, out, sizeof out);
        if (!en_taught && input[0] != ':' && !en_ascii_q && en_ascii_only(input))
            en_taught = english_teach(a->brain, input, out, sizeof out);
        if (!en_taught && (input[0] == ':' ||
            (!en_ascii_q &&
             !date_answer(input, out, sizeof out) &&       /* 日期运算排最前：句子里全是数字，别被算式抢走 */
             !speed_answer(input, out, sizeof out) &&      /* 速率/单价：量纲的乘除，排在换算前面 */
             !price_answer(input, out, sizeof out) &&
             !pct_chain_answer(input, out, sizeof out) &&  /* 涨10%再降10%：连乘，不是加总 */
             !discount_answer(input, out, sizeof out) &&   /* 折扣/平均/百分比差都排在换算前面 */
             !average_answer(input, out, sizeof out) &&
             !percent_diff_answer(input, out, sizeof out) &&
             !units_compare(input, out, sizeof out) &&     /* 比较/相加要排在单纯换算前面： */
             !units_sum(input, out, sizeof out) &&         /* 「3 米 + 20 厘米」不能被当成"换算成厘米" */
             !units_answer(input, out, sizeof out) &&
             !percent_answer(input, out, sizeof out) &&
             !calc_answer(input, out, sizeof out))))
            agent_step(a, input, out, sizeof out);
        if (input[0] != ':' && out[0]) introspect_record(IN_SAY, input, out, "agent");
        /* §6.421 `AIP_SRC_ECHO=1`：把这一轮答复的**来源标签**打到 stderr，
         * 供 shell 断言检查（答案本身照常走 stdout）。*/
        /* ① **教学入口接上规则引擎**：从**这一轮的确认行**里取刚学会的三元组
         * （`记下 了 ： 甲 父 乙`），动态谓语再补一个 `[谓词:父(甲,乙)]` 节点。
         * 为什么从答复里取而不是查 `lf_*`：上一轮实测 `lf_*` 只在部分轮次被写
         * （两句话只建出一个谓词节点），确认行是**每轮都有**的、且就是学会的那一条。 */
        if (input[0] != ':') {
            static const char tag[] = "记下 了 ： ";
            const char *hit = strstr(out, tag);
            if (hit) {
                char buf[256];
                snprintf(buf, sizeof buf, "%s", hit + sizeof tag - 1);
                char *w[3];
                int nw = 0;
                char *p = buf;
                while (*p && nw < 3) {
                    while (*p == ' ') p++;
                    if (!*p || *p == '(' || *p == '\xef') break;
                    char *st = p;
                    while (*p && *p != ' ' && *p != '(' && *p != '\xef') p++;
                    char sv = *p;
                    *p = 0;
                    w[nw++] = st;
                    if (sv) p++;
                }
                if (nw == 3) {
                    RelId rid = rel_id_of(a->brain, w[1], 0);
                    if (rid >= REL_DYN_BASE) {      /* 只给动态谓语建：核心关系走 rel_solve */
                        char *pa[2] = { w[0], w[2] };
                        pred_make_fact(a->brain, w[1], pa, 2);
                    }
                }
            }
        }
        /* **英语问 ⇒ 英语答**：只对"是非问"生效（en_ascii_only 挡住所有中文输入）。
         * "读"已经由 `[syn]` 数据解决（`cat`→`猫`），这里只把答复换成英文。 */
        if (input[0] != ':' && !en_taught && aip_policy_int("adapter_en", 1)) {
            int er = english_rewrite(a->brain, input, out, sizeof out);
            if (er != 1) {
                char uw[64];
                if (er == -1 && english_unknown_word(a->brain, input, uw, sizeof uw))
                    snprintf(out, sizeof out,
                             "I don't have a Chinese mapping for \"%s\" yet (no [syn] entry). "
                             "I won't guess - add a mapping and ask again.", uw);
                else
                    (void)english_hint(a->brain, input, out, sizeof out);
            }
            /* **语言镜像**：用户说英文就答英文。上面两条都没接住（比如 `hello`）时，
             * 中文流水线可能答了中文 —— 一律换成英文说明，不出现"英文问、中文答"。 */
            int en_in = en_ascii_only(input) &&
                        strpbrk(input, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") != NULL;
            int cjk = 0;
            for (const unsigned char *q = (const unsigned char *)out; *q; ++q)
                if (*q >= 0x80) { cjk = 1; break; }
            if (en_in && cjk)
                snprintf(out, sizeof out,
                         "Sorry, I only answer yes/no questions in English. "
                         "Try: \"Is a cat an animal?\" or \"Can a bird fly?\"");
        }
        /* §6.421 `AIP_SRC_ECHO=1`：把这一轮答复的**来源标签**打到 stderr，
         * 供 shell 断言检查（答案本身照常走 stdout）。*/
        if (getenv("AIP_SRC_ECHO")) fprintf(stderr, "[src] %s\n", ai_src_name(g_last_src));
        stdout_act(out, NULL);
        /* §6.916 不会自动升级（默认关）：答复是“不会”且 auto=1 时才先搜索再问；外部答复不进图。
         * 答复会被排版成“我 不 太 懂”这种带空格的字，判据先去空格再比。 */
        if (!en_ascii_q && input[0] != ':') {
            static char flat[4096];
            size_t fi = 0;
            for (const char *p = out; *p && fi + 1 < sizeof flat; ++p)
                if (*p != ' ' && *p != '\n' && *p != '\t') flat[fi++] = *p;
            flat[fi] = 0;
            if (strstr(flat, "不太懂") || strstr(flat, "没有依据") || strstr(flat, "推不出来") ||
                strstr(flat, "没学过") || strstr(flat, "答不上")) {
                ToolCfg ta; tool_load(&ta);
                if (ta.on && ta.auto_escalate) {
                    printf("[升级] 这题本地没有依据（不会），按配置先搜索再问外部大模型…\n");
                    tool_escalate_once(&ta, input);
                }
            }
        }
    }

    printf("\n");
    ai_stats(a->brain);
    /* §6.571 退出时把**所有**脑都放掉（`::brain new` 开的不算"漏" —— 那是真占着内存的）。
     * 注意 `a` 可能只是其中一个（当前那个），别重复 free。 */
    /* §6.600 **顺序要紧**：先把每个脑的 parts 上下文关掉（`aip_parts_close` 要读池子里的词），
     * 再释放脑。以前反过来 —— 关的时候池子已经 free 了，那是 use-after-free。 */
    for (size_t i = 0; i < g_nbrains; ++i) {
        if (!g_brains[i]) continue;
        if (g_brains[i]->parts) {
            (void)aip_parts_close((AIParts *)g_brains[i]->parts);
            g_brains[i]->parts = NULL;
        }
    }
    /* §7.154 大图正常退出时跳过逐节点释放（OS 回收内存；5.65M 节点实测 6 s+）。
     * 只有**正常退出**才走这里（所有输出已完成）；ASan/LSan 或 AIP_FREE_AT_EXIT=1
     * 强制完整释放。小图阈值内仍逐节点释放，行为不变。 */
    {
        long cap = aip_exit_free_limit();
        int skip = 0;
        if (!aip_exit_free_forced() && cap > 0) {
            for (size_t i = 0; i < g_nbrains; ++i)
                if (g_brains[i] && g_brains[i]->brain && g_brains[i]->brain->pool &&
                    (long)g_brains[i]->brain->pool->count > cap) skip = 1;
        }
        if (skip) {
            for (size_t i = 0; i < g_nbrains; ++i) g_brains[i] = NULL;
            if (g_nbrains) a = NULL;
        } else {
            for (size_t i = 0; i < g_nbrains; ++i) {
                if (g_brains[i]) { agent_free(g_brains[i]); g_brains[i] = NULL; }
            }
            if (!g_nbrains) agent_free(a);
        }
    }
    return 0;
}
