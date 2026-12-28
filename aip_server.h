/* aip_server.h — v0.17a：本地 OpenAI 兼容 HTTP 服务（--serve <port>）。
 *
 * 目的：让 TlndbCompleter 能以「模型端点」的形态被外部评测/工具调用。
 *   - GET  /v1/models            → 模型列表
 *   - POST /v1/chat/completions  → OpenAI Chat Completions 兼容（非流式）
 *   - POST /v1/completions       → 旧式文本补全
 *   - POST /v1/messages          → Anthropic 兼容
 *   - POST /v1/tools/execute     → 简易工具调用入口（受控白名单：sym/rel 只读子命令）
 *
 * 约束：只监听 127.0.0.1；单请求体上限 1MB；无鉴权（本机）；不引入新依赖（POSIX socket）。
 * 纯 C11 + POSIX，无神经网络、无梯度。
 */
#ifndef AIP_SERVER_H
#define AIP_SERVER_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/stat.h>
#include <strings.h>

#define AIPSRV_MAXBODY (1024 * 1024)

/* 从 JSON 里取字符串字段（简单、非嵌套转义；够 OpenAI 兼容请求用）。
 * key 形如 "\"content\""；返回 1 成功，写入 out（已做 \n \t \" \\ 反转义）。 */
static inline int aipsrv_json_get_str(const char *json, const char *key, char *out, size_t cap) {
    if (!json || !key || !out || cap == 0) return 0;
    out[0] = 0;
    const char *p = strstr(json, key);
    if (!p) return 0;
    p = strchr(p + strlen(key), ':');
    if (!p) return 0;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    if (*p != '"') return 0;
    p++;
    size_t n = 0;
    while (*p && *p != '"') {
        char c = *p;
        if (c == '\\' && p[1]) {
            p++;
            switch (*p) {
            case 'n': c = '\n'; break;
            case 't': c = '\t'; break;
            case 'r': c = '\r'; break;
            case '"': c = '"'; break;
            case '\\': c = '\\'; break;
            case '/': c = '/'; break;
            default: c = *p; break;
            }
        }
        if (n + 1 < cap) out[n++] = c;
        p++;
    }
    out[n] = 0;
    return 1;
}

/* 从 messages 数组里取最后一条 user 消息的 content（简单扫描 "role":"user" 后最近的 "content"）。 */
static inline int aipsrv_json_last_user(const char *json, char *out, size_t cap) {
    if (!json || !out || cap == 0) return 0;
    const char *p = json, *best = NULL;
    while ((p = strstr(p, "\"role\"")) != NULL) {
        const char *r = strchr(p + 6, ':');
        if (!r) break;
        r++;
        while (*r == ' ' || *r == '\t' || *r == '\n' || *r == '\r') r++;
        if (strncmp(r, "\"user\"", 6) == 0) {
            const char *c = strstr(r, "\"content\"");
            if (c) best = c;
        }
        p = r;
    }
    if (!best) return 0;
    return aipsrv_json_get_str(best, "\"content\"", out, cap);
}

/* JSON 字符串转义（写回包用） */
static inline void aipsrv_json_escape(const char *in, char *out, size_t cap) {
    if (!out || cap == 0) return;
    size_t n = 0;
    for (const char *p = in ? in : ""; *p && n + 8 < cap; ++p) {
        unsigned char c = (unsigned char)*p;
        if (c == '"' || c == '\\') { out[n++] = '\\'; out[n++] = (char)c; }
        else if (c == '\n') { out[n++] = '\\'; out[n++] = 'n'; }
        else if (c == '\r') { out[n++] = '\\'; out[n++] = 'r'; }
        else if (c == '\t') { out[n++] = '\\'; out[n++] = 't'; }
        else if (c < 0x20) { n += (size_t)snprintf(out + n, cap - n, "\\u%04x", c); }
        else out[n++] = (char)c;
    }
    out[n] = 0;
}

/* 工具执行（只读白名单）：sym 子命令 / rel 查询；返回 1 表示已写 out。 */
static inline int aipsrv_tool_exec(AI *ai, const char *name, const char *args,
                                   char *out, size_t cap) {
    if (!ai || !name || !out || cap == 0) return 0;
    out[0] = 0;
    if (!strcmp(name, "sym")) {
        if (!args || !*args) { snprintf(out, cap, "missing args"); return 1; }
        /* 只允许只读子命令 */
        if (strncmp(args, "active", 6) != 0 && strncmp(args, "links", 5) != 0 &&
            strncmp(args, "stats", 5) != 0 && strncmp(args, "gate", 4) != 0 &&
            strncmp(args, "list", 4) != 0 && strncmp(args, "show", 4) != 0) {
            snprintf(out, cap, "tool sym: only read-only subcommands allowed (active|links|stats|gate|list|show)");
            return 1;
        }
        FILE *tmp = tmpfile();
        if (!tmp) { snprintf(out, cap, "tmpfile failed"); return 1; }
        FILE *old = g_sym_out;
        g_sym_out = tmp;
        sym_cmd(ai, args);
        g_sym_out = old;
        rewind(tmp);
        size_t got = fread(out, 1, cap - 1, tmp);
        out[got] = 0;
        fclose(tmp);
        while (got > 0 && (out[got-1] == '\n' || out[got-1] == '\r')) out[--got] = 0;
        return 1;
    }
    if (!strcmp(name, "rel")) {
        if (!args || !*args) { snprintf(out, cap, "missing args"); return 1; }
        FILE *tmp = tmpfile();
        if (!tmp) { snprintf(out, cap, "tmpfile failed"); return 1; }
        FILE *old = g_sym_out;
        g_sym_out = tmp;
        sym_cmd(ai, "links ");
        /* rel 查询走原有命令入口：直接用 agent 的同一套 ::rel 处理器不可得，这里退化为文本查询 */
        g_sym_out = old;
        fclose(tmp);
        snprintf(out, cap, "tool rel: use /v1/chat/completions with a question");
        return 1;
    }
    snprintf(out, cap, "unknown tool: %s", name);
    return 1;
}

typedef struct {
    Agent *agent;
    AI *ai;
    int port;
    int running;
    int requests;
    char model_name[64];
} AipServer;

static inline int aipsrv_write_all(int fd, const char *buf, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, buf + off, len - off);
        if (n <= 0) return 0;
        off += (size_t)n;
    }
    return 1;
}

static inline void aipsrv_http(int fd, const char *status, const char *ctype,
                               const char *body, size_t blen) {
    char hdr[512];
    int hn = snprintf(hdr, sizeof hdr,
        "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
        "Connection: close\r\nAccess-Control-Allow-Origin: *\r\n\r\n",
        status, ctype, blen);
    aipsrv_write_all(fd, hdr, (size_t)hn);
    aipsrv_write_all(fd, body, blen);
}

static inline void aipsrv_chat_response(int fd, const char *model, const char *reply,
                                        int prompt_tokens, int completion_tokens) {
    char esc[8192];
    aipsrv_json_escape(reply, esc, sizeof esc);
    char body[16384];
    int n = snprintf(body, sizeof body,
        "{\"id\":\"chatcmpl-aip\",\"object\":\"chat.completion\",\"created\":%ld,"
        "\"model\":\"%s\",\"choices\":[{\"index\":0,\"message\":{\"role\":\"assistant\","
        "\"content\":\"%s\"},\"finish_reason\":\"stop\"}],"
        "\"usage\":{\"prompt_tokens\":%d,\"completion_tokens\":%d,\"total_tokens\":%d}}",
        (long)time(NULL), model, esc, prompt_tokens, completion_tokens,
        prompt_tokens + completion_tokens);
    aipsrv_http(fd, "200 OK", "application/json", body, (size_t)n);
}

static inline void aipsrv_tools_response(int fd, const char *name, const char *output) {
    char esc[8192];
    aipsrv_json_escape(output, esc, sizeof esc);
    char body[12288];
    int n = snprintf(body, sizeof body,
        "{\"name\":\"%s\",\"output\":\"%s\"}", name, esc);
    aipsrv_http(fd, "200 OK", "application/json", body, (size_t)n);
}

static inline void aipsrv_handle(AipServer *s, int fd) {
    char buf[8192];
    ssize_t n = read(fd, buf, sizeof buf - 1);
    if (n <= 0) return;
    buf[n] = 0;
    /* 解析请求行 */
    char method[16] = {0}, path[256] = {0};
    sscanf(buf, "%15s %255s", method, path);
    /* 读 Content-Length 并补读 body */
    size_t content_len = 0;
    for (char *h = buf; (h = strchr(h, '\n')) != NULL; h++) {
        if (h[1] == 'C' || h[1] == 'c') {
            if ((h[1]=='C'||h[1]=='c') && (h[2]=='o'||h[2]=='O') && (h[3]=='n'||h[3]=='N') &&
                (h[4]=='t'||h[4]=='T') && (h[5]=='e'||h[5]=='E') && (h[6]=='n'||h[6]=='N') &&
                (h[7]=='t'||h[7]=='T') && h[8]=='-' &&
                (h[9]=='L'||h[9]=='l') && (h[10]=='e'||h[10]=='E') && (h[11]=='n'||h[11]=='N') &&
                (h[12]=='g'||h[12]=='G') && (h[13]=='t'||h[13]=='T') && (h[14]=='h'||h[14]=='H') && h[15]==':') {
                content_len = (size_t)strtoul(h + 16, NULL, 10);
                break;
            }
        }
    }
    if (content_len > AIPSRV_MAXBODY) content_len = AIPSRV_MAXBODY;
    char *body = (char *)malloc(AIPSRV_MAXBODY + 1);
    if (!body) return;
    size_t have = (size_t)n;
    char *hdr_end = strstr(buf, "\r\n\r\n");
    size_t body_off = hdr_end ? (size_t)(hdr_end - buf) + 4 : have;
    size_t copied = have > body_off ? have - body_off : 0;
    if (copied > content_len) copied = content_len;
    if (copied) memcpy(body, buf + body_off, copied);
    while (copied < content_len) {
        ssize_t r = read(fd, body + copied, content_len - copied);
        if (r <= 0) break;
        copied += (size_t)r;
    }
    body[copied] = 0;
    s->requests++;

    if (!strcmp(method, "GET") && !strcmp(path, "/v1/models")) {
        char out[512];
        int m = snprintf(out, sizeof out,
            "{\"object\":\"list\",\"data\":[{\"id\":\"%s\",\"object\":\"model\","
            "\"created\":%ld,\"owned_by\":\"tlndbcompleter\"}]}",
            s->model_name, (long)time(NULL));
        aipsrv_http(fd, "200 OK", "application/json", out, (size_t)m);
    } else if (!strcmp(method, "GET") && !strcmp(path, "/health")) {
        const char *out = "{\"status\":\"ok\",\"service\":\"tlndbcompleter\"}";
        aipsrv_http(fd, "200 OK", "application/json", out, strlen(out));
    } else if (!strcmp(method, "POST") && (!strcmp(path, "/v1/chat/completions") ||
                                           !strcmp(path, "/v1/completions") ||
                                           !strcmp(path, "/v1/messages"))) {
        char prompt[4096] = {0};
        if (!aipsrv_json_last_user(body, prompt, sizeof prompt)) {
            char p2[4096];
            if (aipsrv_json_get_str(body, "\"prompt\"", p2, sizeof p2))
                snprintf(prompt, sizeof prompt, "%s", p2);
        }
        char reply[8192] = {0};
        if (prompt[0] && s->agent) {
            (void)agent_step(s->agent, prompt, reply, sizeof reply);
        }
        int pt = (int)(strlen(prompt) / 4) + 1;
        int ct = (int)(strlen(reply) / 4) + 1;
        aipsrv_chat_response(fd, s->model_name, reply, pt, ct);
    } else if (!strcmp(method, "POST") && !strcmp(path, "/v1/tools/execute")) {
        char name[64] = {0}, args[2048] = {0}, out[8192] = {0};
        aipsrv_json_get_str(body, "\"name\"", name, sizeof name);
        aipsrv_json_get_str(body, "\"arguments\"", args, sizeof args);
        aipsrv_tool_exec(s->ai, name, args, out, sizeof out);
        aipsrv_tools_response(fd, name, out);
    } else if (!strcmp(method, "OPTIONS")) {
        aipsrv_http(fd, "204 No Content", "text/plain", "", 0);
    } else {
        const char *out = "{\"error\":\"not found\"}";
        aipsrv_http(fd, "404 Not Found", "application/json", out, strlen(out));
    }
    free(body);
}

/* 启动服务器（阻塞循环）。返回 0=正常退出，-1=失败。 */
static inline int aipsrv_run(AipServer *s) {
    int srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0) { perror("socket"); return -1; }
    int one = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)s->port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(srv, (struct sockaddr *)&addr, sizeof addr) < 0) { perror("bind"); close(srv); return -1; }
    if (listen(srv, 16) < 0) { perror("listen"); close(srv); return -1; }
    fprintf(stderr, "[serve] listening on http://127.0.0.1:%d/v1 (model=%s)\n", s->port, s->model_name);
    s->running = 1;
    while (s->running) {
        int fd = accept(srv, NULL, NULL);
        if (fd < 0) { if (errno == EINTR) continue; break; }
        aipsrv_handle(s, fd);
        close(fd);
    }
    close(srv);
    return 0;
}

#endif /* AIP_SERVER_H */
