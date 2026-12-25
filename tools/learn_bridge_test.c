/* v0.16c: learned rule -> Horn forward chaining -> graph provenance.
 * Independent check: facts come from observations, the conclusion must follow
 * from the Horn rule, and the graph must link task, rule and bits.
 * 编译：gcc -std=c11 -O2 -Wall -Wextra -Werror -o lb tools/learn_bridge_test.c -lm */
#include "../agent.h"  /* 完整头链：ugraph.h 依赖 RsClause/GProof 等；必须最先 include（POSIX 特性宏） */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int pass_count = 0, fail_count = 0;
static void check(int ok, const char *what) {
    if (ok) { printf("  [OK]   %s\n", what); pass_count++; }
    else { printf("  [FAIL] %s\n", what); fail_count++; }
}

static IlSession *task_by_name(const char *name) {
    for (size_t i = 0; i < sizeof il_tasks / sizeof il_tasks[0]; ++i)
        if (il_tasks[i].nf && !strcmp(il_tasks[i].name, name)) return &il_tasks[i];
    return NULL;
}

static int has_fact(const char *pred, const char *arg) {
    for (int i = 0; i < g_hn.nf; ++i)
        if (!strcmp(g_hn.facts[i].pred, pred) && g_hn.facts[i].nargs >= 1 &&
            !strcmp(g_hn.facts[i].arg[0], arg)) return 1;
    return 0;
}

int main(void) {
    printf("== v0.16c 学习结果接回 Horn 与图引擎 ==\n");
    ilb_install();
    learn_cmd("active new rule1 3");
    for (unsigned x = 0; x < 8; ++x) {
        char cmd[64];
        snprintf(cmd, sizeof cmd, "active teach rule1 %u %c", x, (x == 3 || x == 7) ? '+' : '-');
        learn_cmd(cmd);
    }
    IlSession *s = task_by_name("rule1");
    check(s && s->count == 1, "rule1 已唯一识别");
    int predicts = 1;
    for (unsigned x = 0; x < 8; ++x)
        predicts &= il_votes(s, x) == (x == 3 || x == 7);
    check(predicts, "rule1 对全部 8 个输入预测正确");

    learn_cmd("active new rule2 2");
    learn_cmd("active teach rule2 0 +");
    learn_cmd("active teach rule2 1 -");
    IlSession *t = task_by_name("rule2");
    check(t && t->count > 1, "rule2 尚未唯一识别");
    learn_cmd("active export rule2");

    int facts_before = g_hn.nf, rules_before = g_hn.nr;
    learn_cmd("active export rule1");
    int positives = 0, bit_facts = 0;
    for (unsigned x = 0; x < 8; ++x) positives += s->label[x] > 0;
    for (int i = 0; i < g_hn.nf; ++i)
        if (!strncmp(g_hn.facts[i].pred, "bit_", 4)) bit_facts++;
    check(g_hn.nf > facts_before, "导出了 Horn 事实");
    check(g_hn.nr > rules_before, "导出了 Horn 规则");
    /* 观察到的正例各自成为一条 state 事实；位事实按取值去重。 */
    int state_facts = 0;
    for (int i = 0; i < g_hn.nf; ++i) if (!strcmp(g_hn.facts[i].pred, "state")) state_facts++;
    check(state_facts == positives, "state 事实数 = 正例数");
    check(bit_facts >= 2, "导出了位事实");
    check(has_fact("holds", "rule1"), "前向链推出结论 holds(rule1)");

    UGNode *tn = ug_node("lt_rule1");
    check(tn && !strcmp(tn->kind, "learned_task"), "图中有 learned_task 节点");
    int rule_nodes = 0, bit_nodes = 0, edges = 0, dangling = 0;
    for (int i = 0; i < g_ugn; ++i) {
        if (!strcmp(g_ug[i].kind, "learned_rule")) rule_nodes++;
        if (!strcmp(g_ug[i].kind, "learned_bit")) bit_nodes++;
    }
    for (int i = 0; i < g_ugen; ++i) {
        if (!strcmp(g_uge[i].kind, "has_rule") || !strcmp(g_uge[i].kind, "uses_bit") ||
            !strcmp(g_uge[i].kind, "supported_by")) edges++;
        if (!ug_node(g_uge[i].from) || !ug_node(g_uge[i].to)) dangling++;
    }
    check(rule_nodes == 1, "图中有 1 个 learned_rule 节点");
    check(bit_nodes == 2, "图中有 2 个 learned_bit 节点");
    check(edges >= 3, "图中有规则/位/事实三类边");
    check(dangling == 0, "没有悬空边");

    int facts = g_hn.nf, rules = g_hn.nr, nodes = g_ugn, ecount = g_ugen;
    learn_cmd("active export rule1");
    check(g_hn.nf == facts && g_hn.nr == rules && g_ugn == nodes && g_ugen == ecount,
          "重复导出是幂等的");

    ug_cmd("provenance lt_rule1");

    /* 领域命名：把位映射到引擎谓词，再对一个从未出现在训练里的对象求值。 */
    learn_cmd("active new bird 2");
    learn_cmd("active name bird 0 has_wings");
    learn_cmd("active name bird 1 can_fly");
    learn_cmd("active head bird flies");
    for (unsigned x = 0; x < 4; ++x) {
        char cmd[64];
        snprintf(cmd, sizeof cmd, "active teach bird %u %c", x, x == 3 ? '+' : '-');
        learn_cmd(cmd);
    }
    IlSession *b = task_by_name("bird");
    check(b && b->count == 1, "bird 规则已识别");
    learn_cmd("active export bird");
    int wing = 0;
    for (int i = 0; i < g_hn.nf; ++i) if (!strcmp(g_hn.facts[i].pred, "has_wings_1")) wing = 1;
    check(wing, "领域位事实 has_wings_1");
    check(has_fact("holds", "flies"), "领域结论 holds(flies) 由前向链推出");
    /* 新对象：有翅膀且会飞，但从未出现在 bird 的训练表里。 */
    HnAtom peng; memset(&peng, 0, sizeof peng);
    snprintf(peng.pred, HN_LEN, "has_wings_1"); peng.nargs = 0;
    HnAtom fly; memset(&fly, 0, sizeof fly);
    snprintf(fly.pred, HN_LEN, "can_fly_1"); fly.nargs = 0;
    hn_add_fact(&peng); hn_add_fact(&fly);
    hn_run();
    int novel = 0;
    for (int i = 0; i < g_hn.nf; ++i)
        if (!strcmp(g_hn.facts[i].pred, "holds") && g_hn.facts[i].nargs >= 1 &&
            !strcmp(g_hn.facts[i].arg[0], "flies")) novel = 1;
    check(novel, "新对象经领域规则推出 flies");

    /* 保存图 → 清空内存 → 重新加载 → 从图重建 Horn 规则 → 推理。 */
    const char *path = "/tmp/v17learn_bridge_graph.txt";
    char ug_cmd_buf[128];
    snprintf(ug_cmd_buf, sizeof ug_cmd_buf, "save %s", path);
    ug_cmd(ug_cmd_buf);
    int saved_nodes = g_ugn, saved_edges = g_ugen;
    g_ugn = g_ugen = 0;
    memset(&g_hn, 0, sizeof g_hn);
    snprintf(ug_cmd_buf, sizeof ug_cmd_buf, "load %s", path);
    ug_cmd(ug_cmd_buf);
    check(g_ugn == saved_nodes && g_ugen == saved_edges, "图的保存与加载保持节点边数");
    check(g_hn.nr == 0, "加载图本身不凭空产生 Horn 规则");
    int restored = ilb_restore("bird");
    check(restored == 1, "从图重建 1 条领域规则");
    HnAtom w1, f1;
    memset(&w1, 0, sizeof w1); memset(&f1, 0, sizeof f1);
    snprintf(w1.pred, HN_LEN, "has_wings_1");
    snprintf(f1.pred, HN_LEN, "can_fly_1");
    hn_add_fact(&w1); hn_add_fact(&f1);
    hn_run();
    int restored_proof = 0;
    for (int i = 0; i < g_hn.nf; ++i)
        if (!strcmp(g_hn.facts[i].pred, "holds") && g_hn.facts[i].nargs >= 1 &&
            !strcmp(g_hn.facts[i].arg[0], "flies")) restored_proof = 1;
    check(restored_proof, "重建的规则对新对象推出 flies");
    remove(path);

    /* 从图里的 learned_fact 重建学习会话，检查未教输入预测与冲突提示。 */
    learn_cmd("active ingest again bird");
    IlSession *again = task_by_name("again");
    check(again && again->nf == 2 && again->count == 1, "ingest 从图重建唯一规则");
    check(again && !strcmp(again->fname[0], "has_wings") &&
          !strcmp(again->fname[1], "can_fly"), "ingest 恢复特征名");
    int held = 1;
    for (unsigned x = 0; x < 4; ++x)
        held &= il_votes(again, x) == (x == 3);
    check(held, "ingest 后的规则对全部 4 个输入预测正确");
    learn_cmd("active teach again 3 -");
    learn_cmd("active ask again");
    check(again && again->count == 0, "ingest 后的反馈纠错产生冲突");

    /* 含否定前提的任务：公共位为 0，此时不得凭公共位推断负例。 */
    learn_cmd("active drop again");
    learn_cmd("active new notbird 2");
    learn_cmd("active name notbird 0 has_wings");
    learn_cmd("active name notbird 1 can_fly");
    learn_cmd("active head notbird grounded");
    learn_cmd("active teach notbird 1 +");
    learn_cmd("active teach notbird 0 -");
    learn_cmd("active teach notbird 2 -");
    learn_cmd("active teach notbird 3 -");
    learn_cmd("active export notbird");
    learn_cmd("active ingest back notbird");
    IlSession *back = task_by_name("back");
    check(back && back->nf == 2 && back->count == 1, "否定前提任务可从图重建");
    check(back && il_votes(back, 1) == 1 && il_votes(back, 3) == 0,
          "否定前提任务的预测一致");

    /* 从图里已有的 relation 节点自动构造学习任务，再导出回图。 */
    g_ugn = g_ugen = 0;
    ug_add_node("rel_likes", "relation", "likes");
    ug_add_node("sym_ann", "symbol", "ann");
    ug_add_node("sym_bob", "symbol", "bob");
    ug_add_node("sym_carol", "symbol", "carol");
    ug_add_edge("rel_likes", "sym_ann", "from");
    ug_add_edge("rel_likes", "sym_bob", "to");
    ug_add_node("rel_eats", "relation", "eats");
    ug_add_edge("rel_eats", "sym_bob", "from");
    ug_add_edge("rel_eats", "sym_carol", "to");
    memset(il_tasks, 0, sizeof il_tasks);
    learn_cmd("active fromgraph g1 likes");
    IlSession *g1 = task_by_name("g1");
    check(g1 && g1->nf == 3 && g1->count > 0, "fromgraph 从关系图抽取 3 个符号");
    check(g1 && !strcmp(g1->fname[0], "ann") && !strcmp(g1->hname, "likes"),
          "fromgraph 恢复符号名与关系名");
    /* 图里已有的两条正例：ann&bob(3) 与 bob&carol(6)。
     * 主动提问其余输入，给出与"只有 bob 与其余人相连"一致的答案。 */
    /* 使用与图里已有正例一致的封闭规则：ann&bob(3)、bob&carol(6) 为真，
     * 再补上三者同时为真(7)。先撤销 fromgraph 的初始标签再完整标注。 */
    for (unsigned x = 0; x < 8; ++x) {
        char cmd[64];
        snprintf(cmd, sizeof cmd, "active teach g1 %u ?", x);
        learn_cmd(cmd);
    }
    for (unsigned x = 0; x < 8; ++x) {
        char cmd[64];
        int want = (x == 3 || x == 6 || x == 7) ? 1 : 0;
        snprintf(cmd, sizeof cmd, "active teach g1 %u %c", x, want ? '+' : '-');
        learn_cmd(cmd);
        if (g1->count == 1) break;
    }
    learn_cmd("active export g1");
    check(ug_node("lt_g1") && ug_node("lr_g1_0"), "从图学得的规则导出回图");

    /* 概念体系写入图 → 清空内存 → 加载图 → 恢复概念注册表。 */
    il_nconcepts = 0; il_clock = 0;
    memset(il_concepts, 0, sizeof il_concepts);
    IlConcept *c1 = il_concept_register(0x6ull, 3);
    IlConcept *c2 = il_concept_register(0xa5a5a5a5a5a5a5a5ull, 6);
    check(c1 && c2 && il_nconcepts == 2, "概念体系登记 2 个概念");
    learn_cmd("active concepts-save");
    check(ug_node("ic_c1") && ug_node("ic_c2"), "概念节点写入图");
    const char *path2 = "/tmp/v17concept_graph.txt";
    char buf[128]; snprintf(buf, sizeof buf, "save %s", path2); ug_cmd(buf);
    il_nconcepts = 0; memset(il_concepts, 0, sizeof il_concepts);
    g_ugn = g_ugen = 0;
    snprintf(buf, sizeof buf, "load %s", path2); ug_cmd(buf);
    learn_cmd("active concepts-load");
    check(il_nconcepts == 2 && il_concept_find(0x6ull, 3) &&
          il_concept_find(0xa5a5a5a5a5a5a5a5ull, 6), "概念体系跨进程恢复");
    remove(path2);

    printf("[learnbridge] %d 过 / %d 红\n", pass_count, fail_count);
    return fail_count ? 1 : 0;
}
