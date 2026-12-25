/* tools/v17rw_real.c — v0.16c（原 v0.17j：对） semdebug 找到的**真实补丁**执行 rw.h 重写
 *
 * 输入：v17patch_to_rw.py 生成的规格文件，每行 TAB 分隔：
 *   lhs \t rhs \t sentence \t expected \t cost
 * 逐行用 rw_apply(lhs, rhs, sentence, cost) 执行，核对 out == expected 且 status==ok。
 * 这样闭环的每一环都是真实的：semdebug 的补丁 → rw 规格 → C 引擎执行。
 *
 * 用法：gcc -std=c11 -O2 -Wall -Wextra -Werror -o build_v17rwreal tools/v17rw_real.c -lm
 *       ./build_v17rwreal <spec.tsv>
 */
#include "../agent.h"
#include <stdio.h>
#include <string.h>

#define LINE_MAX 1024

int main(int argc, char **argv) {
    if (argc < 2) { printf("[v17rwreal] 用法：%s <spec.tsv>\n", argv[0]); return 2; }
    FILE *f = fopen(argv[1], "r");
    if (!f) { printf("[v17rwreal] 读不开 %s\n", argv[1]); return 2; }
    char line[LINE_MAX];
    int pass = 0, fail = 0, n = 0;
    while (fgets(line, sizeof line, f)) {
        size_t L = strlen(line);
        while (L && (line[L-1] == '\n' || line[L-1] == '\r')) line[--L] = 0;
        if (!L || line[0] == '#') continue;
        char *c1 = strchr(line, '\t'); if (!c1) { fail++; continue; }
        *c1++ = 0;
        char *c2 = strchr(c1, '\t'); if (!c2) { fail++; continue; }
        *c2++ = 0;
        char *c3 = strchr(c2, '\t'); if (!c3) { fail++; continue; }
        *c3++ = 0;
        char *c4 = strchr(c3, '\t'); if (!c4) { fail++; continue; }
        *c4++ = 0;
        const char *lhs = line, *rhs = c1, *sent = c2, *expected = c3;
        int cost = atoi(c4);
        RwResult r = rw_apply(lhs, rhs, sent, cost);
        n++;
        if (r.status == RW_OK && strcmp(r.out, expected) == 0) {
            printf("  [OK]   #%d %s -> %s (cost=%d)\n", n, sent, r.out, cost);
            pass++;
        } else {
            printf("  [FAIL] #%d lhs=%s rhs=%s sent=%s out=%s want=%s status=%d\n",
                   n, lhs, rhs, sent, r.out, expected, r.status);
            fail++;
        }
    }
    fclose(f);
    printf("[v17rwreal] %d 过 / %d 红（共 %d 条真实补丁规格）\n", pass, fail, n);
    return (fail || n == 0) ? 1 : 0;
}
