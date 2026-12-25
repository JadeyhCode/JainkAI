/* ulab.h — v0.17a：代码实验室图 IR。
 * 只建 task/code/test/run/failure/patch 节点/边；执行器单独受限，不直接 system()。 */
#ifndef ULAB_H
#define ULAB_H

static int g_labn = 0;
static inline void lab_cmd(const char *arg) {
    if (!arg) { printf("[ulab] 用法：task|code|test|run|failure|patch|show|audit\n"); return; }
    if (strncmp(arg, "task ", 5) == 0) {
        const char *name = arg + 5; while (*name == ' ') name++;
        char id[32]; snprintf(id, sizeof id, "labtask%d", g_labn++);
        ug_add_node(id, "lab_task", name);
        printf("[ulab] task=%s node=%s\n", name, id); return;
    }
    if (strncmp(arg, "code ", 5) == 0) {
        const char *path = arg + 5; while (*path == ' ') path++;
        char id[32]; snprintf(id, sizeof id, "labcode%d", g_labn++);
        ug_add_node(id, "lab_code", path);
        printf("[ulab] code=%s node=%s\n", path, id); return;
    }
    if (strncmp(arg, "test ", 5) == 0) {
        char task[32], expect[64];
        if (sscanf(arg + 5, "%31s %63[^\n]", task, expect) != 2) { printf("[ulab] test=bad\n"); return; }
        if (!ug_node(task)) { printf("[ulab] test=%s status=missing_task\n", task); return; }
        char id[32]; snprintf(id, sizeof id, "labtest%d", g_labn++);
        ug_add_node(id, "lab_test", expect);
        ug_add_edge(task, id, "tested_by");
        printf("[ulab] test=%s task=%s node=%s\n", expect, task, id); return;
    }
    if (strncmp(arg, "run ", 4) == 0) {
        const char *code = arg + 4; while (*code == ' ') code++;
        if (!ug_node(code)) { printf("[ulab] run=%s status=missing_code\n", code); return; }
        char id[32]; snprintf(id, sizeof id, "labrun%d", g_labn++);
        ug_add_node(id, "lab_run", "pending");
        ug_add_edge(code, id, "ran");
        printf("[ulab] run=%s node=%s status=pending\n", code, id); return;
    }
    if (strncmp(arg, "failure ", 8) == 0) {
        char run[32], msg[64];
        if (sscanf(arg + 8, "%31s %63[^\n]", run, msg) != 2) { printf("[ulab] failure=bad\n"); return; }
        if (!ug_node(run)) { printf("[ulab] failure=%s status=missing_run\n", run); return; }
        char id[32]; snprintf(id, sizeof id, "labfail%d", g_labn++);
        ug_add_node(id, "lab_failure", msg);
        ug_add_edge(run, id, "failed_with");
        printf("[ulab] failure=%s run=%s node=%s\n", msg, run, id); return;
    }
    if (strncmp(arg, "patch ", 6) == 0) {
        char fail[32], desc[64];
        if (sscanf(arg + 6, "%31s %63[^\n]", fail, desc) != 2) { printf("[ulab] patch=bad\n"); return; }
        if (!ug_node(fail)) { printf("[ulab] patch=%s status=missing_failure\n", fail); return; }
        char id[32]; snprintf(id, sizeof id, "labpatch%d", g_labn++);
        ug_add_node(id, "lab_patch", desc);
        ug_add_edge(fail, id, "patched_by");
        printf("[ulab] patch=%s failure=%s node=%s\n", desc, fail, id); return;
    }
    if (strcmp(arg, "show") == 0) { ug_cmd("show"); return; }
    if (strcmp(arg, "audit") == 0) { ug_cmd("audit"); return; }
    printf("[ulab] 未知子命令\n");
}
#endif
