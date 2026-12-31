/* aip_exec.h — 本地真实执行器（shell / 写文件 / 编译）
 *
 * 纯 C11 + POSIX，无外部依赖。所有命令在 AipExec.dir 下以 `/bin/sh -c` 运行：
 *   - 子进程 setsid()，stdin=/dev/null，stdout+stderr 合并到同一管道
 *   - 清环境，只保留 PATH/HOME/TMPDIR/LANG
 *   - RLIMIT_CPU=timeout+1、RLIMIT_AS=mem_mb MB、RLIMIT_FSIZE=64MB、RLIMIT_CORE=0
 *   - 父进程 poll 读取并设总超时，超时 kill(-pid, SIGKILL) 后回收
 *   - 输出末尾总是带 `[exit code N]` 或 `[timeout after Ns]`
 *
 * 注意：这是“沙箱目录 + 资源上限”，不是 chroot/容器；shell 命令本身仍以当前
 * 用户权限运行，只应通过 --exec 显式开启。aip_exec_write_file 不创建 path 中的
 * 子目录；aip_exec_compile 的 flags 只允许安全字符，不能含 shell 元字符。
 */
#if !defined(_POSIX_C_SOURCE) && !defined(_DEFAULT_SOURCE) && \
    !defined(_GNU_SOURCE) && !defined(_XOPEN_SOURCE) && !defined(_BSD_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#ifndef AIP_EXEC_H
#define AIP_EXEC_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <poll.h>

typedef struct {
    char dir[512];      /* 执行目录（默认 "_t/srv_exec"） */
    int  timeout_sec;   /* 默认 10，夹到 1..120 */
    long mem_mb;        /* 默认 512，夹到 64..4096；0 表示用默认 */
    int  enabled;       /* 1=允许执行，0=拒绝（由调用方设） */
    long calls;         /* 已执行次数 */
    long timed_out;     /* 超时次数 */
} AipExec;

/* 把字符串有界拷贝进 out（总以 NUL 结尾）。 */
static inline void aip_exec_put(char *out, size_t cap, const char *s) {
    if (!out || cap == 0 || !s) return;
    size_t n = strlen(s);
    if (n >= cap) n = cap - 1;
    if (n) memcpy(out, s, n);
    out[n] = 0;
}

/* 相对路径、不含 ".."、非空、长度<400。 */
static inline int aip_exec_path_ok(const char *path) {
    if (!path || !*path) return 0;
    if (path[0] == '/') return 0;
    if (strlen(path) >= 400) return 0;
    if (strstr(path, "..") != NULL) return 0;
    return 1;
}

/* mkdir -p（按组件逐级创建；已存在则继续，最终必须是目录）。 */
static inline int aip_exec_mkdir_p(const char *dir) {
    char buf[512];
    if (!dir || !*dir) return 0;
    size_t n = strlen(dir);
    if (n >= sizeof buf) return 0;
    memcpy(buf, dir, n + 1);
    while (n > 1 && buf[n - 1] == '/') buf[--n] = 0;
    for (char *p = buf + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            if (mkdir(buf, 0700) != 0 && errno != EEXIST) return 0;
            *p = '/';
        }
    }
    if (mkdir(buf, 0700) != 0 && errno != EEXIST) return 0;
    struct stat st;
    if (stat(buf, &st) != 0 || !S_ISDIR(st.st_mode)) return 0;
    return 1;
}

static inline long long aip_exec_elapsed_ms(const struct timespec *t0) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0;
    long long s = (long long)(now.tv_sec - t0->tv_sec);
    long long ns = (long long)(now.tv_nsec - t0->tv_nsec);
    return s * 1000 + ns / 1000000;
}

static inline void aip_exec_init(AipExec *ex, const char *dir, int timeout_sec,
                                 long mem_mb, int enabled) {
    if (!ex) return;
    memset(ex, 0, sizeof *ex);
    const char *d = (dir && *dir) ? dir : "_t/srv_exec";
    size_t n = strlen(d);
    if (n >= sizeof ex->dir) n = sizeof ex->dir - 1;
    memcpy(ex->dir, d, n);
    ex->dir[n] = 0;
    if (timeout_sec <= 0) timeout_sec = 10;
    if (timeout_sec < 1) timeout_sec = 1;
    if (timeout_sec > 120) timeout_sec = 120;
    ex->timeout_sec = timeout_sec;
    if (mem_mb <= 0) mem_mb = 512;
    if (mem_mb < 64) mem_mb = 64;
    if (mem_mb > 4096) mem_mb = 4096;
    ex->mem_mb = mem_mb;
    ex->enabled = enabled ? 1 : 0;
    ex->calls = 0;
    ex->timed_out = 0;
}

/* 在 ex->dir 下用 /bin/sh -c 执行 cmd。返回 1=命令已执行（非零退出也算），
 * 0=拒绝/启动失败。out 末尾始终带 [exit code N] 或 [timeout after Ns]。 */
static inline int aip_exec_run(AipExec *ex, const char *cmd, char *out, size_t cap,
                               int *exit_code) {
    if (exit_code) *exit_code = -1;
    if (out && cap > 0) out[0] = 0;
    if (!ex) {
        aip_exec_put(out, cap, "exec unavailable");
        return 0;
    }
    if (!ex->enabled) {
        aip_exec_put(out, cap, "exec disabled");
        return 0;
    }
    if (!cmd || !*cmd) {
        aip_exec_put(out, cap, "empty command");
        return 0;
    }
    if (!aip_exec_mkdir_p(ex->dir)) {
        aip_exec_put(out, cap, "exec: cannot create work dir");
        return 0;
    }

    int pfd[2];
    if (pipe(pfd) != 0) {
        aip_exec_put(out, cap, "exec: pipe failed");
        return 0;
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        aip_exec_put(out, cap, "exec: fork failed");
        return 0;
    }

    if (pid == 0) {
        /* 子进程：独立会话、重定向、资源限制、清环境后 exec /bin/sh */
        close(pfd[0]);
        if (setsid() < 0) _exit(126);
        int dn = open("/dev/null", O_RDONLY);
        if (dn >= 0) {
            if (dup2(dn, STDIN_FILENO) < 0) _exit(126);
            if (dn > 2) close(dn);
        }
        if (dup2(pfd[1], STDOUT_FILENO) < 0) _exit(126);
        if (dup2(pfd[1], STDERR_FILENO) < 0) _exit(126);
        if (pfd[1] > 2) close(pfd[1]);
        if (chdir(ex->dir) != 0) {
            const char msg[] = "aip_exec: chdir failed\n";
            ssize_t wr = write(STDERR_FILENO, msg, sizeof msg - 1);
            (void)wr;
            _exit(126);
        }
        struct rlimit rl;
        rl.rlim_cur = rl.rlim_max = (rlim_t)(ex->timeout_sec + 1);
        (void)setrlimit(RLIMIT_CPU, &rl);
        rl.rlim_cur = rl.rlim_max = (rlim_t)ex->mem_mb * (rlim_t)1024 * (rlim_t)1024;
        (void)setrlimit(RLIMIT_AS, &rl);
        rl.rlim_cur = rl.rlim_max = (rlim_t)64 * (rlim_t)1024 * (rlim_t)1024;
        (void)setrlimit(RLIMIT_FSIZE, &rl);
        rl.rlim_cur = rl.rlim_max = 0;
        (void)setrlimit(RLIMIT_CORE, &rl);

        char home[600], tmp[600];
        (void)snprintf(home, sizeof home, "HOME=%.511s", ex->dir);
        (void)snprintf(tmp, sizeof tmp, "TMPDIR=%.511s", ex->dir);
        char *const envp[] = {
            "PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin",
            home, tmp, "LANG=C.UTF-8", NULL
        };
        char *const argv[] = { "sh", "-c", (char *)cmd, NULL };
        execve("/bin/sh", argv, envp);
        const char msg[] = "aip_exec: execve /bin/sh failed\n";
        ssize_t wr = write(STDERR_FILENO, msg, sizeof msg - 1);
        (void)wr;
        _exit(127);
    }

    /* 父进程 */
    close(pfd[1]);
    ex->calls++;

    char buf[4096];
    size_t used = 0;
    int status = 0;
    int timedout = 0;
    int reaped = 0;
    int pipe_open = 1;
    struct timespec t0;
    if (clock_gettime(CLOCK_MONOTONIC, &t0) != 0) {
        t0.tv_sec = 0;
        t0.tv_nsec = 0;
    }
    long long deadline = (long long)ex->timeout_sec * 1000;

    while (!reaped) {
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid) {
            reaped = 1;
            break;
        }
        if (r < 0) {
            if (errno == EINTR) continue;
            break;
        }
        long long remain = deadline - aip_exec_elapsed_ms(&t0);
        if (remain <= 0) {
            timedout = 1;
            break;
        }
        if (pipe_open) {
            struct pollfd pf;
            pf.fd = pfd[0];
            pf.events = POLLIN;
            pf.revents = 0;
            int wait_ms = remain > 50 ? 50 : (int)remain;
            int pr = poll(&pf, 1, wait_ms);
            if (pr > 0) {
                if (pf.revents & (POLLIN | POLLHUP | POLLERR)) {
                    ssize_t n = read(pfd[0], buf, sizeof buf);
                    if (n > 0) {
                        if (out && cap > 1 && used < cap - 1) {
                            size_t room = cap - 1 - used;
                            size_t take = (size_t)n < room ? (size_t)n : room;
                            memcpy(out + used, buf, take);
                            used += take;
                            out[used] = 0;
                        }
                    } else if (n == 0) {
                        close(pfd[0]);
                        pipe_open = 0;
                    } else if (errno != EINTR && errno != EAGAIN) {
                        close(pfd[0]);
                        pipe_open = 0;
                    }
                }
            } else if (pr < 0 && errno != EINTR) {
                close(pfd[0]);
                pipe_open = 0;
            }
        } else {
            struct timespec ts;
            ts.tv_sec = 0;
            ts.tv_nsec = 20 * 1000 * 1000;
            (void)nanosleep(&ts, NULL);
        }
    }

    if (timedout) {
        (void)kill(-pid, SIGKILL);
        (void)kill(pid, SIGKILL);
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) { }
        reaped = 1;
    }

    /* 子进程退出后把管道里剩余数据读干净（非阻塞，避免后台孙进程占住管道）。 */
    if (pipe_open) {
        int fl = fcntl(pfd[0], F_GETFL, 0);
        if (fl >= 0) (void)fcntl(pfd[0], F_SETFL, fl | O_NONBLOCK);
        for (;;) {
            ssize_t n = read(pfd[0], buf, sizeof buf);
            if (n <= 0) break;
            if (out && cap > 1 && used < cap - 1) {
                size_t room = cap - 1 - used;
                size_t take = (size_t)n < room ? (size_t)n : room;
                memcpy(out + used, buf, take);
                used += take;
                out[used] = 0;
            }
        }
        close(pfd[0]);
        pipe_open = 0;
    }

    int code;
    if (timedout) {
        code = 124;
        ex->timed_out++;
    } else if (reaped) {
        if (WIFEXITED(status)) code = WEXITSTATUS(status);
        else if (WIFSIGNALED(status)) code = 128 + WTERMSIG(status);
        else code = 1;
    } else {
        code = 0;
    }
    if (exit_code) *exit_code = code;

    /* 末尾标记：为标记预留空间；若 cap 连标记都装不下，尽量保留标记前缀。 */
    char marker[64];
    int lead = (used > 0 && out && out[used - 1] != '\n');
    if (timedout) {
        (void)snprintf(marker, sizeof marker, "%s[timeout after %ds]",
                       lead ? "\n" : "", ex->timeout_sec);
    } else {
        (void)snprintf(marker, sizeof marker, "%s[exit code %d]",
                       lead ? "\n" : "", code);
    }
    size_t mlen = strlen(marker);
    if (out && cap > 0) {
        size_t avail = cap - 1;
        if (mlen > avail) {
            memcpy(out, marker, avail);
            out[avail] = 0;
        } else {
            if (used > avail - mlen) used = avail - mlen;
            memcpy(out + used, marker, mlen);
            used += mlen;
            out[used] = 0;
        }
    }
    return 1;
}

/* 在 ex->dir 下写文件。只接受 aip_exec_path_ok 的相对路径；不自动建子目录。 */
static inline int aip_exec_write_file(AipExec *ex, const char *path, const char *content,
                                      char *out, size_t cap) {
    if (out && cap > 0) out[0] = 0;
    if (!ex || !ex->enabled) {
        aip_exec_put(out, cap, "exec disabled");
        return 0;
    }
    if (!aip_exec_path_ok(path)) {
        aip_exec_put(out, cap, "write_file: path must be relative and safe");
        return 0;
    }
    if (!content) content = "";
    if (!aip_exec_mkdir_p(ex->dir)) {
        aip_exec_put(out, cap, "write_file: cannot create work dir");
        return 0;
    }
    char full[1024];
    int n = snprintf(full, sizeof full, "%.511s/%.399s", ex->dir, path);
    if (n < 0 || (size_t)n >= sizeof full) {
        aip_exec_put(out, cap, "write_file: path too long");
        return 0;
    }
    FILE *f = fopen(full, "wb");
    if (!f) {
        char msg[160];
        (void)snprintf(msg, sizeof msg, "write_file: cannot open file: %.100s",
                       strerror(errno));
        aip_exec_put(out, cap, msg);
        return 0;
    }
    size_t len = strlen(content);
    size_t w = fwrite(content, 1, len, f);
    int ferr = ferror(f);
    int c = fclose(f);
    if (w != len || ferr || c != 0) {
        aip_exec_put(out, cap, "write_file: write failed");
        return 0;
    }
    char msg[600];
    (void)snprintf(msg, sizeof msg, "wrote %zu bytes to %.399s", len, path);
    aip_exec_put(out, cap, msg);
    return 1;
}

/* flags 允许的字符：字母数字和空格 - _ . / = : , +；不允许 shell 元字符。 */
static inline int aip_exec_flags_ok(const char *flags) {
    if (!flags) return 1;
    size_t n = strlen(flags);
    if (n >= 512) return 0;
    if (strstr(flags, "..") != NULL) return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)flags[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9')) continue;
        if (c == ' ' || c == '-' || c == '_' || c == '.' || c == '/' ||
            c == '=' || c == ':' || c == ',' || c == '+') continue;
        return 0;
    }
    return 1;
}

/* 编译时拼进 shell 命令的路径：只允许安全字符，且不能以 '-' 开头。 */
static inline int aip_exec_shell_safe_path(const char *path) {
    if (!path || !*path) return 0;
    if (path[0] == '-') return 0;
    for (const unsigned char *p = (const unsigned char *)path; *p; p++) {
        unsigned char c = *p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9')) continue;
        if (c == '_' || c == '.' || c == '/' || c == '+' || c == '-' ||
            c == ':' || c == ',') continue;
        return 0;
    }
    return 1;
}

/* 在 ex->dir 下执行 gcc 编译；复用 aip_exec_run 的沙箱/超时/资源限制。 */
static inline int aip_exec_compile(AipExec *ex, const char *src, const char *outbin,
                                   const char *flags, char *out, size_t cap,
                                   int *exit_code) {
    if (exit_code) *exit_code = -1;
    if (out && cap > 0) out[0] = 0;
    if (!ex || !ex->enabled) {
        aip_exec_put(out, cap, "exec disabled");
        return 0;
    }
    if (!src || !outbin || !aip_exec_path_ok(src) || !aip_exec_path_ok(outbin) ||
        !aip_exec_shell_safe_path(src) || !aip_exec_shell_safe_path(outbin)) {
        aip_exec_put(out, cap, "compile: unsafe source/output path");
        return 0;
    }
    if (flags && !aip_exec_flags_ok(flags)) {
        aip_exec_put(out, cap, "compile: unsafe flags");
        return 0;
    }
    char cmd[2048];
    int n;
    if (flags && *flags) {
        n = snprintf(cmd, sizeof cmd,
                     "gcc -std=c11 -O2 -Wall -Wextra -Wpedantic %.*s -o %.*s %.*s",
                     511, flags, 399, outbin, 399, src);
    } else {
        n = snprintf(cmd, sizeof cmd,
                     "gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -o %.*s %.*s",
                     399, outbin, 399, src);
    }
    if (n < 0 || (size_t)n >= sizeof cmd) {
        aip_exec_put(out, cap, "compile: command too long");
        return 0;
    }
    return aip_exec_run(ex, cmd, out, cap, exit_code);
}

#endif /* AIP_EXEC_H */
