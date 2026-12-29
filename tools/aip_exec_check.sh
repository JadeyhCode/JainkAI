#!/bin/sh
# aip_exec — 真实执行器单元测试（aip_exec.h）
# 覆盖：echo / 非零退出码 / 超时 / 写文件+编译+运行 / 路径校验 / disabled
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
WORK=${TMPDIR:-/tmp}/aip_exec_test_$$
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT
SRC="$WORK/aip_exec_test.c"
BIN="$WORK/aip_exec_test"
cat > "$SRC" <<'EOF'
#include "aip_exec.h"

static int failures = 0;
#define CHECK(cond, name) do { \
    if (cond) { printf("PASS %s\n", name); } \
    else { printf("FAIL %s\n", name); failures++; } \
} while (0)

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s <workdir>\n", argv[0]); return 2; }
    const char *dir = argv[1];
    AipExec ex;
    char out[4096];
    int rc = -1;

    /* 1. echo hello */
    aip_exec_init(&ex, dir, 10, 512, 1);
    rc = -1;
    int ok = aip_exec_run(&ex, "echo hello", out, sizeof out, &rc);
    CHECK(ok == 1 && rc == 0 && strstr(out, "hello") != NULL &&
          strstr(out, "[exit code 0]") != NULL, "run echo hello");

    /* 2. exit 7 */
    rc = -1;
    ok = aip_exec_run(&ex, "exit 7", out, sizeof out, &rc);
    CHECK(ok == 1 && rc == 7 && strstr(out, "[exit code 7]") != NULL, "run exit 7");

    /* 3. 超时 */
    AipExec to;
    aip_exec_init(&to, dir, 1, 512, 1);
    rc = -1;
    ok = aip_exec_run(&to, "sleep 5", out, sizeof out, &rc);
    CHECK(ok == 1 && strstr(out, "timeout") != NULL && to.timed_out == 1 &&
          to.calls == 1 && strstr(out, "[timeout after 1s]") != NULL, "timeout sleep 5");

    /* 4. 写文件 + 编译 + 运行 */
    aip_exec_init(&ex, dir, 10, 512, 1);
    ok = aip_exec_write_file(&ex, "t.c",
        "#include <stdio.h>\n"
        "int main(void) { puts(\"from-aip-exec\"); return 0; }\n",
        out, sizeof out);
    CHECK(ok == 1, "write_file t.c");
    rc = -1;
    ok = aip_exec_compile(&ex, "t.c", "t.bin", "", out, sizeof out, &rc);
    CHECK(ok == 1 && rc == 0, "compile t.c -> t.bin");
    rc = -1;
    ok = aip_exec_run(&ex, "./t.bin", out, sizeof out, &rc);
    CHECK(ok == 1 && rc == 0 && strstr(out, "from-aip-exec") != NULL, "run ./t.bin");

    /* 5. 路径校验 */
    CHECK(aip_exec_path_ok("/etc/passwd") == 0, "path_ok absolute rejected");
    CHECK(aip_exec_path_ok("../x") == 0, "path_ok .. rejected");
    CHECK(aip_exec_path_ok("a.c") == 1, "path_ok a.c accepted");
    CHECK(aip_exec_path_ok("") == 0, "path_ok empty rejected");

    /* 6. disabled */
    AipExec off;
    aip_exec_init(&off, dir, 10, 512, 0);
    rc = -1;
    ok = aip_exec_run(&off, "echo nope", out, sizeof out, &rc);
    CHECK(ok == 0 && strstr(out, "exec disabled") != NULL && off.calls == 0,
          "disabled run");
    ok = aip_exec_write_file(&off, "x.c", "int main(void){return 0;}\n", out, sizeof out);
    CHECK(ok == 0 && strstr(out, "exec disabled") != NULL, "disabled write_file");
    ok = aip_exec_compile(&off, "t.c", "t2.bin", "", out, sizeof out, &rc);
    CHECK(ok == 0 && strstr(out, "exec disabled") != NULL, "disabled compile");

    /* 额外：非法路径写文件 / 编译 flags 注入 */
    aip_exec_init(&ex, dir, 10, 512, 1);
    ok = aip_exec_write_file(&ex, "../evil.c", "x", out, sizeof out);
    CHECK(ok == 0, "write_file rejects ..");
    ok = aip_exec_compile(&ex, "t.c", "t3.bin", "-DX=1; touch pwned", out, sizeof out, &rc);
    CHECK(ok == 0 && strstr(out, "unsafe flags") != NULL, "compile rejects shell metachar");

    if (failures == 0) { printf("ALL PASS\n"); return 0; }
    printf("%d FAILURE(S)\n", failures);
    return 1;
}
EOF
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -I. -o "$BIN" "$SRC"
mkdir -p "$WORK/exec"
"$BIN" "$WORK/exec"
echo 'PASS aip_exec (run / exit code / timeout / write+compile+run / path / disabled)'
