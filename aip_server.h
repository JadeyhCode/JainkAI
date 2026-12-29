/* aip_server.h — v0.17a：本地 OpenAI 兼容 HTTP 服务（--serve <port>）。
 *
 * 目的：让 TlndbCompleter 能以「模型端点」的形态被外部评测/工具调用。
 *   - GET  /v1/models            → 模型列表
 *   - POST /v1/chat/completions  → OpenAI Chat Completions 兼容（非流式 / 简单 SSE）
 *   - POST /v1/completions       → 旧式文本补全
 *   - POST /v1/messages          → Anthropic 兼容
 *   - POST /v1/files             → 上传/登记文件（文本或 PDF），返回 id
 *   - POST /v1/tools/execute     → 工具调用入口（只读白名单 + 可选真实执行器）
 *   - POST /v1/agent/run         → 多轮代理循环：任务 → 工具调用 → 结果反馈 → 最终回答
 *
 * 长上下文：/v1/files 登记的文件在请求里用 "files":[id,...] 或 messages content 数组引用；
 *   服务器抽取文本（PDF 走 pdf.h），长文按查询词检索相关片段后拼进 prompt，而不是整篇硬塞。
 * 工具协议：请求带 "tools" 时，模型可用 `TOOL_CALL <name> <args>` 形式发起调用；
 *   服务器把它翻译成 OpenAI 的 tool_calls（或由 /v1/agent/run 直接执行并回灌结果）。
 *
 * 真实执行器：默认关；启动加 `--exec` 才开放 shell/write_file/compile，全部在
 *   `_t/srv_exec` 下以 /bin/sh -c 运行（setsid、清环境、10s 超时、512MB 地址空间、
 *   64MB 文件大小、无 core），并由 AipExec 统一记账。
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
#include <ctype.h>
#include <stdarg.h>
#include "aip_exec.h"

#define AIPSRV_MAXBODY (1024 * 1024)
#define AIPSRV_MAXPROMPT (256 * 1024)
#define AIPSRV_MAXREPLY (64 * 1024)
#define AIPSRV_MAXFILES 16
#define AIPSRV_MAXCHUNK 3
#define AIPSRV_CHUNK 1200
#define AIPSRV_MAXTURNS 6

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
            case 'u': {
                /* \uXXXX → UTF-8（BMP；代理对按单个码点处理即可） */
                unsigned cp = 0;
                for (int k = 0; k < 4 && p[1]; ++k) {
                    char h = *++p;
                    cp <<= 4;
                    if (h >= '0' && h <= '9') cp |= (unsigned)(h - '0');
                    else if (h >= 'a' && h <= 'f') cp |= (unsigned)(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') cp |= (unsigned)(h - 'A' + 10);
                }
                if (cp < 0x80) c = (char)cp;
                else if (cp < 0x800) {
                    if (n + 2 < cap) {
                        out[n++] = (char)(0xC0 | (cp >> 6));
                        out[n++] = (char)(0x80 | (cp & 0x3F));
                    }
                    p++;
                    continue;
                } else {
                    if (n + 3 < cap) {
                        out[n++] = (char)(0xE0 | (cp >> 12));
                        out[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                        out[n++] = (char)(0x80 | (cp & 0x3F));
                    }
                    p++;
                    continue;
                }
                break;
            }
            default: c = *p; break;
            }
        }
        if (n + 1 < cap) out[n++] = c;
        p++;
    }
    out[n] = 0;
    return 1;
}

/* 从数组字段（如 "files":["a","b"]）里逐个取字符串。返回个数。 */
static inline int aipsrv_json_get_str_array(const char *json, const char *key,
                                            char out[][128], int maxout) {
    if (!json || !key || !out || maxout <= 0) return 0;
    const char *p = strstr(json, key);
    if (!p) return 0;
    p = strchr(p + strlen(key), '[');
    if (!p) return 0;
    p++;
    int n = 0;
    while (*p && *p != ']' && n < maxout) {
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == ',') p++;
        if (*p == ']') break;
        if (*p == '{') {
            /* 对象元素：找 content/name 字段 */
            const char *e = strchr(p, '}');
            if (!e) break;
            char tmp[256] = {0};
            char obj[512] = {0};
            size_t ol = (size_t)(e - p) + 1;
            if (ol >= sizeof obj) ol = sizeof obj - 1;
            memcpy(obj, p, ol); obj[ol] = 0;
            if (!aipsrv_json_get_str(obj, "\"name\"", tmp, sizeof tmp) &&
                !aipsrv_json_get_str(obj, "\"id\"", tmp, sizeof tmp)) tmp[0] = 0;
            if (tmp[0]) { snprintf(out[n], 128, "%s", tmp); n++; }
            p = e + 1;
            continue;
        }
        if (*p != '"') { p++; continue; }
        p++;
        size_t k = 0;
        while (*p && *p != '"') {
            if (*p == '\\' && p[1]) p++;
            if (k + 1 < 128) out[n][k++] = *p;
            p++;
        }
        out[n][k] = 0;
        if (*p == '"') p++;
        n++;
    }
    return n;
}

/* 从 messages 数组里取最后一条 user 消息的 content（支持字符串或 content 数组）。 */
static inline int aipsrv_json_last_user(const char *json, char *out, size_t cap) {
    if (!json || !out || cap == 0) return 0;
    out[0] = 0;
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
    const char *c = strchr(best, ':');
    if (!c) return 0;
    c++;
    while (*c == ' ' || *c == '\t' || *c == '\n' || *c == '\r') c++;
    if (*c == '"') return aipsrv_json_get_str(best, "\"content\"", out, cap);
    if (*c == '[') {
        /* content 数组：把每个 {"type":"text","text":"..."} 拼起来 */
        size_t n = 0;
        const char *q = c;
        const char *end = strchr(c, ']');
        while ((q = strstr(q, "\"text\":")) != NULL && (!end || q < end)) {
            char part[4096] = {0};
            if (aipsrv_json_get_str(q, "\"text\"", part, sizeof part)) {
                size_t l = strlen(part);
                if (n + l + 2 < cap) { memcpy(out + n, part, l); n += l; out[n++] = '\n'; out[n] = 0; }
            }
            q += 6;
        }
        return n > 0;
    }
    return 0;
}

/* 取整型字段（如 max_turns、stream），默认 def。 */
static inline int aipsrv_json_get_int(const char *json, const char *key, int def) {
    if (!json || !key) return def;
    const char *p = strstr(json, key);
    if (!p) return def;
    p = strchr(p + strlen(key), ':');
    if (!p) return def;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    if (!strncmp(p, "true", 4)) return 1;
    if (!strncmp(p, "false", 5)) return 0;
    if (*p == '"') return def;
    return atoi(p);
}

/* JSON 字符串转义（写回包用） */
static inline void aipsrv_json_escape(const char *in, char *out, size_t cap) {
    if (!out || cap == 0) return;
    size_t n = 0;
    for (const char *p = in ? in : ""; *p && n + 8 < cap; ) {
        unsigned char c = (unsigned char)*p;
        if (c == '"' || c == '\\') { out[n++] = '\\'; out[n++] = (char)c; p++; }
        else if (c == '\n') { out[n++] = '\\'; out[n++] = 'n'; p++; }
        else if (c == '\r') { out[n++] = '\\'; out[n++] = 'r'; p++; }
        else if (c == '\t') { out[n++] = '\\'; out[n++] = 't'; p++; }
        else if (c < 0x20) { n += (size_t)snprintf(out + n, cap - n, "\\u%04x", c); p++; }
        else if (c < 0x80) { out[n++] = (char)c; p++; }
        else {
            int need = 0;
            if ((c & 0xE0) == 0xC0) need = 2;
            else if ((c & 0xF0) == 0xE0) need = 3;
            else if ((c & 0xF8) == 0xF0) need = 4;
            int ok = need > 0;
            for (int k = 1; ok && k < need; ++k) {
                if (((unsigned char)p[k] & 0xC0) != 0x80) ok = 0;
            }
            if (ok) { for (int k = 0; k < need; ++k) out[n++] = *p++; }
            else { out[n++] = '?'; p++; }
        }
    }
    out[n] = 0;
}


/* 取 OpenAI tools 数组里的函数名（找 "tools" 后的方括号，深度扫描 "name"）。 */
static inline int aipsrv_json_tool_names(const char *json, char out[][64], int maxout) {
    if (!json || !out || maxout <= 0) return 0;
    const char *p = strstr(json, "\"tools\"");
    if (!p) return 0;
    p = strchr(p + 7, '[');
    if (!p) return 0;
    int depth = 0, n = 0, instr = 0;
    for (const char *q = p; *q && n < maxout; ++q) {
        if (instr) {
            if (*q == '\\' && q[1]) { q++; continue; }
            if (*q == '"') instr = 0;
            continue;
        }
        if (depth >= 2 && strncmp(q, "\"name\"", 6) == 0) {
            const char *c = strchr(q + 6, ':');
            if (!c) break;
            c++;
            while (*c == ' ' || *c == '\t' || *c == '\n' || *c == '\r') c++;
            if (*c == '"') {
                c++;
                int k = 0;
                while (*c && *c != '"' && k < 63) out[n][k++] = *c++;
                out[n][k] = 0;
                if (k) n++;
            }
            q = c;
            continue;
        }
        if (*q == '"') { instr = 1; continue; }
        if (*q == '[' || *q == '{') { depth++; continue; }
        if (*q == ']' || *q == '}') {
            depth--;
            if (depth == 0) break;
            continue;
        }
    }
    return n;
}

/* 取最后一条 role=tool 消息的 content。 */
static inline int aipsrv_json_last_tool(const char *json, char *out, size_t cap) {
    if (!json || !out || cap == 0) return 0;
    out[0] = 0;
    const char *p = json, *best = NULL;
    while ((p = strstr(p, "\"role\"")) != NULL) {
        const char *r = strchr(p + 6, ':');
        if (!r) break;
        r++;
        while (*r == ' ' || *r == '\t' || *r == '\n' || *r == '\r') r++;
        if (strncmp(r, "\"tool\"", 6) == 0) {
            const char *c = strstr(r, "\"content\"");
            if (c) best = c;
        }
        p = r;
    }
    if (!best) return 0;
    return aipsrv_json_get_str(best, "\"content\"", out, cap);
}

/* 从 messages content 数组里取文件引用（type=file 或 file 字段的 filename）。 */
static inline int aipsrv_json_file_refs(const char *json, char out[][128], int maxout) {
    if (!json || !out || maxout <= 0) return 0;
    int n = 0;
    const char *p = json;
    while ((p = strstr(p, "\"type\"")) != NULL && n < maxout) {
        const char *r = strchr(p + 6, ':');
        if (!r) break;
        r++;
        while (*r == ' ' || *r == '\t' || *r == '\n' || *r == '\r') r++;
        if (strncmp(r, "\"file\"", 6) == 0) {
            const char *f = strstr(r, "\"filename\"");
            if (!f) f = strstr(r, "\"name\"");
            if (f && aipsrv_json_get_str(f, "\"filename\"", out[n], 128)) n++;
            else if (f && aipsrv_json_get_str(f, "\"name\"", out[n], 128)) n++;
        }
        p = r + 1;
    }
    return n;
}

/* 简单 base64 解码（给 /v1/files 的 data 字段）。返回解出的字节数。 */
static inline int aipsrv_b64val(unsigned char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}
static inline size_t aipsrv_b64decode(const char *in, unsigned char *out, size_t cap) {
    size_t o = 0, buf = 0; int bits = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p && *p != '='; ++p) {
        int v = aipsrv_b64val(*p);
        if (v < 0) continue;
        buf = (buf << 6) | (size_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (o < cap) out[o++] = (unsigned char)((buf >> bits) & 0xFF);
        }
    }
    return o;
}


/* 截断到合法 UTF-8 边界：snprintf 截断可能留下半个多字节字符。 */
static inline void aipsrv_trim_utf8(char *s) {
    if (!s) return;
    size_t n = strlen(s);
    if (n == 0) return;
    /* 找最后一个首字节 */
    size_t i = n;
    int cont = 0;
    while (i > 0 && (((unsigned char)s[i-1] & 0xC0) == 0x80)) { i--; cont++; }
    if (i == 0) { s[0] = 0; return; }
    unsigned char lead = (unsigned char)s[i-1];
    int need = 0;
    if ((lead & 0x80) == 0) need = 1;
    else if ((lead & 0xE0) == 0xC0) need = 2;
    else if ((lead & 0xF0) == 0xE0) need = 3;
    else if ((lead & 0xF8) == 0xF0) need = 4;
    else need = 1;
    if (cont + 1 < need) s[i-1] = 0;   /* 不完整：砍掉这个首字节 */
}

/* 有界追加：返回 1 表示完整追加，0 表示被截断（已修到 UTF-8 边界）。 */
static inline int aipsrv_appendf(char *dst, size_t cap, const char *fmt, ...) {
    if (!dst || cap == 0 || !fmt) return 0;
    size_t o = strlen(dst);
    if (o + 1 >= cap) return 0;
    va_list ap;
    va_start(ap, fmt);
    int w = vsnprintf(dst + o, cap - o, fmt, ap);
    va_end(ap);
    if (w < 0) { dst[o] = 0; return 0; }
    if ((size_t)w >= cap - o) { aipsrv_trim_utf8(dst); return 0; }
    return 1;
}

typedef struct AipServer {
    Agent *agent;
    AI *ai;
    int port;
    int running;
    int requests;
    char model_name[64];
    AipExec exec;          /* 真实执行器（shell/写文件/编译）；默认关，--exec 开 */
} AipServer;

/* 工具执行（只读白名单 + 可选真实执行器）。返回 1 表示已写 out。 */
static inline int aipsrv_tool_exec(AipServer *s, const char *name, const char *args,
                                   char *out, size_t cap) {
    Agent *agent = s ? s->agent : NULL;
    if (!agent || !agent->brain || !name || !out || cap == 0) return 0;
    AI *ai = agent->brain;
    out[0] = 0;
    /* 真实执行器：shell / write_file / compile（默认关，--exec 开） */
    if (!strcmp(name, "shell") || !strcmp(name, "run") || !strcmp(name, "compile") ||
        !strcmp(name, "write_file")) {
        if (!s->exec.enabled) { snprintf(out, cap, "exec disabled (start server with --exec)"); return 1; }
        if (!args || !*args) { snprintf(out, cap, "missing args"); return 1; }
        if (!strcmp(name, "shell") || !strcmp(name, "run")) {
            int rc = 0;
            if (!aip_exec_run(&s->exec, args, out, cap, &rc)) {
                if (!out[0]) snprintf(out, cap, "shell: failed to start");
            }
            return 1;
        }
        if (!strcmp(name, "write_file")) {
            /* args 形如 `path
content` 或 `path content`：取第一个空白前的路径，其余为内容 */
            char path[512] = {0};
            const char *p = args;
            while (*p == ' ' || *p == '\t') p++;
            size_t k = 0;
            while (*p && *p != ' ' && *p != '\t' && *p != '\n' && k + 1 < sizeof path) path[k++] = *p++;
            path[k] = 0;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '\n') p++;
            aip_exec_write_file(&s->exec, path, p, out, cap);
            return 1;
        }
        /* compile：args 形如 `src.c [out.bin] [flags...]` */
        char src[256] = {0}, bin[256] = {0}, flags[512] = {0};
        if (sscanf(args, "%255s %255s %511[^\n]", src, bin, flags) < 1) {
            snprintf(out, cap, "compile: usage: compile <src.c> [out.bin] [flags]");
            return 1;
        }
        if (!bin[0]) snprintf(bin, sizeof bin, "%s.bin", src);
        int rc = 0;
        if (!aip_exec_compile(&s->exec, src, bin, flags, out, cap, &rc)) {
            if (!out[0]) snprintf(out, cap, "compile: failed to start");
        }
        return 1;
    }
    if (!strcmp(name, "sym")) {
        if (!args || !*args) { snprintf(out, cap, "missing args"); return 1; }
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
        char reply[4096] = {0};
        (void)agent_step(agent, args, reply, sizeof reply);
        snprintf(out, cap, "%s", reply);
        return 1;
    }
    if (!strcmp(name, "read_file")) {
        if (!args || !*args) { snprintf(out, cap, "missing args"); return 1; }
        if (args[0] == '/' || strstr(args, "..")) {
            snprintf(out, cap, "read_file: path must be relative and inside workspace");
            return 1;
        }
        FILE *f = fopen(args, "rb");
        if (!f) { snprintf(out, cap, "read_file: cannot open %s", args); return 1; }
        unsigned char hd[6] = {0};
        size_t hg = fread(hd, 1, 5, f);
        fclose(f);
        if (hg == 5 && memcmp(hd, "%PDF-", 5) == 0) {
            char *buf = (char *)malloc(1024 * 1024);
            if (!buf) { snprintf(out, cap, "read_file: out of memory"); return 1; }
            char note[128] = {0};
            size_t dec = 0, skip = 0;
            size_t n = pdf_extract_file(args, buf, 1024 * 1024, &dec, &skip, note, sizeof note);
            if (n == 0) snprintf(out, cap, "read_file: PDF text extraction failed (%s)", note);
            else snprintf(out, cap, "%s", buf);
            free(buf);
            return 1;
        }
        f = fopen(args, "rb");
        if (!f) { snprintf(out, cap, "read_file: cannot open %s", args); return 1; }
        size_t n = fread(out, 1, cap - 40, f);
        out[n] = 0;
        int truncated = (fgetc(f) != EOF);
        fclose(f);
        aipsrv_trim_utf8(out);
        if (truncated) {
            size_t o = strlen(out);
            snprintf(out + o, cap - o, "\n[read_file truncated at %zu bytes; file continues]", n);
        }
        return 1;
    }
    if (!strcmp(name, "list_files")) {
        const char *dir = (args && *args) ? args : ".";
        DIR *d = opendir(dir);
        if (!d) { snprintf(out, cap, "list_files: cannot open %s", dir); return 1; }
        size_t off = 0;
        struct dirent *de;
        while ((de = readdir(d)) != NULL && off + 80 < cap) {
            if (de->d_name[0] == '.') continue;
            off += (size_t)snprintf(out + off, cap - off, "%s%s", de->d_name, "\n");
        }
        closedir(d);
        return 1;
    }
    snprintf(out, cap, "unknown tool: %s", name);
    return 1;
}

/* —— 文件存储与长上下文检索 —— */
static inline int aipsrv_file_text(const char *id, char *out, size_t cap) {
    if (!id || !out || cap == 0) return 0;
    char path[512];
    snprintf(path, sizeof path, "_t/srv_files/%s", id);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    unsigned char hd[6] = {0};
    size_t hg = fread(hd, 1, 5, f);
    fclose(f);
    if (hg == 5 && memcmp(hd, "%PDF-", 5) == 0) {
        char *buf = (char *)malloc(1024 * 1024);
        if (!buf) return 0;
        char note[128] = {0};
        size_t dec = 0, skip = 0;
        size_t n = pdf_extract_file(path, buf, 1024 * 1024, &dec, &skip, note, sizeof note);
        if (n == 0) { free(buf); return 0; }
        snprintf(out, cap, "%s", buf);
        free(buf);
        return 1;
    }
    f = fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(out, 1, cap - 1, f);
    out[n] = 0;
    fclose(f);
    return 1;
}

/* 简单长文检索：把文本切成块，按查询的 2 字片段命中数挑 top-k 块拼起来。 */
static inline int aipsrv_retrieve_chunks(const char *text, const char *query,
                                         char *out, size_t cap, int max_chunks) {
    if (!text || !out || cap == 0) return 0;
    size_t len = strlen(text);
    if (len < AIPSRV_CHUNK * 2) { snprintf(out, cap, "%s", text); return 1; }
    int nch = (int)((len + AIPSRV_CHUNK - 1) / AIPSRV_CHUNK);
    if (nch > 512) nch = 512;
    int score[512];
    for (int i = 0; i < nch; ++i) score[i] = 0;
    size_t qlen = query ? strlen(query) : 0;
    for (size_t qi = 0; qi + 1 < qlen; ++qi) {
        if ((unsigned char)query[qi] < 0x80 || (unsigned char)query[qi+1] < 0x80) continue;
        for (int i = 0; i < nch; ++i) {
            size_t s = (size_t)i * AIPSRV_CHUNK;
            size_t e = s + AIPSRV_CHUNK;
            if (e > len) e = len;
            for (size_t p = s; p + 1 < e; ++p)
                if (text[p] == query[qi] && text[p+1] == query[qi+1]) { score[i]++; break; }
        }
    }
    int used[512];
    for (int i = 0; i < nch; ++i) used[i] = 0;
    size_t off = 0;
    for (int k = 0; k < max_chunks; ++k) {
        int best = -1;
        for (int i = 0; i < nch; ++i) {
            if (used[i]) continue;
            if (best < 0 || score[i] > score[best]) best = i;
        }
        if (best < 0) break;
        used[best] = 1;
        size_t s = (size_t)best * AIPSRV_CHUNK;
        size_t e = s + AIPSRV_CHUNK;
        if (e > len) e = len;
        size_t cl = e - s;
        if (off + cl + 32 >= cap) break;
        off += (size_t)snprintf(out + off, cap - off, "[chunk %d]\n", best);
        memcpy(out + off, text + s, cl); off += cl;
        out[off++] = '\n'; out[off] = 0;
    }
    return off > 0;
}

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
    char *esc = (char *)malloc(AIPSRV_MAXREPLY * 2);
    if (!esc) return;
    aipsrv_json_escape(reply, esc, AIPSRV_MAXREPLY * 2);
    char *body = (char *)malloc(AIPSRV_MAXREPLY * 2 + 2048);
    if (!body) { free(esc); return; }
    int n = snprintf(body, AIPSRV_MAXREPLY * 2 + 2048,
        "{\"id\":\"chatcmpl-aip\",\"object\":\"chat.completion\",\"created\":%ld,"
        "\"model\":\"%s\",\"choices\":[{\"index\":0,\"message\":{\"role\":\"assistant\","
        "\"content\":\"%s\"},\"finish_reason\":\"stop\"}],"
        "\"usage\":{\"prompt_tokens\":%d,\"completion_tokens\":%d,\"total_tokens\":%d}}",
        (long)time(NULL), model, esc, prompt_tokens, completion_tokens,
        prompt_tokens + completion_tokens);
    aipsrv_http(fd, "200 OK", "application/json", body, (size_t)n);
    free(esc);
    free(body);
}

/* 带 tool_calls 的 OpenAI 响应 */
static inline void aipsrv_tool_call_response(int fd, const char *model, const char *name,
                                             const char *args) {
    char en[256], ea[4096];
    aipsrv_json_escape(name, en, sizeof en);
    aipsrv_json_escape(args, ea, sizeof ea);
    char body[8192];
    int n = snprintf(body, sizeof body,
        "{\"id\":\"chatcmpl-aip\",\"object\":\"chat.completion\",\"created\":%ld,"
        "\"model\":\"%s\",\"choices\":[{\"index\":0,\"message\":{\"role\":\"assistant\","
        "\"content\":null,\"tool_calls\":[{\"id\":\"call_aip\",\"type\":\"function\","
        "\"function\":{\"name\":\"%s\",\"arguments\":\"%s\"}}]},"
        "\"finish_reason\":\"tool_calls\"}],"
        "\"usage\":{\"prompt_tokens\":1,\"completion_tokens\":1,\"total_tokens\":2}}",
        (long)time(NULL), model, en, ea);
    aipsrv_http(fd, "200 OK", "application/json", body, (size_t)n);
}

static inline void aipsrv_sse_response(int fd, const char *model, const char *reply) {
    char esc[AIPSRV_MAXREPLY];
    aipsrv_json_escape(reply, esc, sizeof esc);
    char chunk[8192];
    int n = snprintf(chunk, sizeof chunk,
        "data: {\"id\":\"chatcmpl-aip\",\"object\":\"chat.completion.chunk\",\"created\":%ld,"
        "\"model\":\"%s\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"%s\"},"
        "\"finish_reason\":null}]}\n\ndata: [DONE]\n\n",
        (long)time(NULL), model, esc);
    char hdr[256];
    int hn = snprintf(hdr, sizeof hdr,
        "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
        "Cache-Control: no-cache\r\nConnection: close\r\nAccess-Control-Allow-Origin: *\r\n\r\n");
    aipsrv_write_all(fd, hdr, (size_t)hn);
    aipsrv_write_all(fd, chunk, (size_t)n);
}

static inline void aipsrv_tools_response(int fd, const char *name, const char *output) {
    char esc[AIPSRV_MAXREPLY];
    aipsrv_json_escape(output, esc, sizeof esc);
    char body[AIPSRV_MAXREPLY + 512];
    int n = snprintf(body, sizeof body,
        "{\"name\":\"%s\",\"output\":\"%s\"}", name, esc);
    aipsrv_http(fd, "200 OK", "application/json", body, (size_t)n);
}

/* 解析模型回复里的工具调用：`TOOL_CALL name args` 或 `工具 name args`。
 * 返回 1 表示是工具调用。 */
static inline int aipsrv_parse_tool_call(const char *reply, char *name, size_t ncap,
                                         char *args, size_t acap) {
    if (!reply) return 0;
    const char *p = reply;
    while (*p == ' ' || *p == '\t' || *p == '\n') p++;
    if (strncasecmp(p, "TOOL_CALL", 9) == 0) p += 9;
    else if (strncmp(p, "工具", 6) == 0) p += 6;
    else return 0;
    while (*p == ' ' || *p == '\t' || *p == ':') p++;
    size_t k = 0;
    while (*p && *p != ' ' && *p != '\t' && *p != '\n' && k + 1 < ncap) name[k++] = *p++;
    name[k] = 0;
    while (*p == ' ' || *p == '\t') p++;
    size_t a = 0;
    while (*p && *p != '\n' && a + 1 < acap) args[a++] = *p++;
    args[a] = 0;
    /* 去掉外层引号 */
    if (a >= 2 && args[0] == '"' && args[a-1] == '"') {
        memmove(args, args + 1, a - 2);
        args[a-2] = 0;
    }
    return name[0] != 0;
}

/* 组装 prompt：任务 + 工具说明 + 文件上下文 */
static inline void aipsrv_build_prompt(const char *task, const char *tools,
                                       const char *file_ctx, char *out, size_t cap) {
    size_t o = 0;
    if (tools && *tools) {
        o += (size_t)snprintf(out + o, cap - o,
            "可用工具（需要调用时，只回复一行：TOOL_CALL <工具名> <参数>）：%s\n", tools);
    }
    if (file_ctx && *file_ctx) {
        o += (size_t)snprintf(out + o, cap - o, "文件上下文：\n%s\n", file_ctx);
    }
    o += (size_t)snprintf(out + o, cap - o, "任务：%s\n", task ? task : "");
    out[cap - 1] = 0;
}

/* 处理文件上传：content 或 path。返回 id（写入 out_id）。 */
static inline int aipsrv_save_file(const char *json, char *out_id, size_t idcap, char *out_msg, size_t mcap) {
    if (!json || !out_id || idcap == 0) return 0;
    out_id[0] = 0;
    mkdir("_t", 0755);
    mkdir("_t/srv_files", 0755);
    char name[128] = {0};
    aipsrv_json_get_str(json, "\"name\"", name, sizeof name);
    char *content = (char *)malloc(AIPSRV_MAXBODY + 1);
    if (!content) return 0;
    size_t clen = 0;
    int has_content = aipsrv_json_get_str(json, "\"content\"", content, AIPSRV_MAXBODY + 1);
    if (has_content) clen = strlen(content);
    char path[512] = {0};
    int has_path = aipsrv_json_get_str(json, "\"path\"", path, sizeof path);
    char *b64 = (char *)malloc(AIPSRV_MAXBODY * 2);
    if (!has_content && b64) {
        if (aipsrv_json_get_str(json, "\"data\"", b64, AIPSRV_MAXBODY * 2)) {
            size_t bn = aipsrv_b64decode(b64, (unsigned char *)content, AIPSRV_MAXBODY);
            content[bn] = 0;
            clen = bn;
            has_content = bn > 0;
        }
    }
    free(b64);
    if (!has_content && has_path) {
        /* 只读工作区内的相对路径（拒绝绝对路径与 ..） */
        if (path[0] == '/' || strstr(path, "..")) {
            if (out_msg && mcap) snprintf(out_msg, mcap, "path must be relative and inside workspace");
            free(content);
            return 0;
        }
        FILE *f = fopen(path, "rb");
        if (!f) { if (out_msg && mcap) snprintf(out_msg, mcap, "cannot open %s", path); free(content); return 0; }
        size_t n = fread(content, 1, AIPSRV_MAXBODY, f);
        fclose(f);
        content[n] = 0;
        clen = n;
        has_content = 1;
        if (!name[0]) {
            const char *b = strrchr(path, '/');
            snprintf(name, sizeof name, "%s", b ? b + 1 : path);
        }
    }
    if (!has_content) { if (out_msg && mcap) snprintf(out_msg, mcap, "missing content or path"); free(content); return 0; }
    if (!name[0]) snprintf(name, sizeof name, "file_%ld.txt", (long)time(NULL));
    /* 只保留安全文件名 */
    char safe[128];
    size_t sk = 0;
    for (const char *p = name; *p && sk + 1 < sizeof safe; ++p) {
        if (isalnum((unsigned char)*p) || *p == '.' || *p == '_' || *p == '-') safe[sk++] = *p;
        else safe[sk++] = '_';
    }
    safe[sk] = 0;
    if (!safe[0] || strstr(safe, "..")) snprintf(safe, sizeof safe, "file.txt");
    snprintf(out_id, idcap, "%s", safe);
    char dest[512];
    snprintf(dest, sizeof dest, "_t/srv_files/%s", safe);
    FILE *f = fopen(dest, "wb");
    if (!f) { if (out_msg && mcap) snprintf(out_msg, mcap, "cannot write %.200s", dest); free(content); return 0; }
    fwrite(content, 1, clen, f);
    fclose(f);
    if (out_msg && mcap) snprintf(out_msg, mcap, "stored %s (%zu bytes)", safe, clen);
    free(content);
    return 1;
}


/* 把文件文本里的陈述行喂给同一个 agent（学习路径不变），最多 max_lines 行。
 * 问句/空行/注释跳过；每行长度上限 400 字节（避免把整篇长文当一句话）。 */
static inline int aipsrv_ingest_text(Agent *agent, const char *text, int max_lines) {
    if (!agent || !text || max_lines <= 0) return 0;
    int done = 0;
    const char *p = text;
    char line[512];
    while (*p && done < max_lines) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        while (len > 0 && (p[len-1] == '\r' || p[len-1] == ' ' || p[len-1] == '\t')) len--;
        if (len > 0 && len < 400) {
            size_t c = 0;
            for (size_t i = 0; i < len; ++i) {
                if ((unsigned char)p[i] < 0x80 && p[i] < 0x20) { c = 0; break; }
                line[c++] = p[i];
            }
            line[c] = 0;
            if (c > 2 && line[0] != '#' && !strstr(line, "?") && !strstr(line, "？") &&
                !strstr(line, "吗") && !strstr(line, "呢")) {
                char out[1024];
                (void)agent_step(agent, line, out, sizeof out);
                done++;
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    return done;
}



/* 从工具输出里按任务词检索相关片段，再喂给 agent（长输出不只看开头几行）。 */
static inline void aipsrv_learn_relevant(Agent *agent, const char *output, const char *task) {
    if (!agent || !output) return;
    if (strlen(output) < 600) { (void)aipsrv_ingest_text(agent, output, 16); return; }
    char *chunks = (char *)malloc(32768);
    if (!chunks) { (void)aipsrv_ingest_text(agent, output, 16); return; }
    if (aipsrv_retrieve_chunks(output, task, chunks, 32768, 4))
        (void)aipsrv_ingest_text(agent, chunks, 32);
    free(chunks);
}

/* 检查工具名是否在请求给定的 tools 列表里（若列表为空则允许默认只读集合）。 */
static inline int aipsrv_tool_allowed(const char *name, char names[][64], int n, int exec_on) {
    if (!name || !*name) return 0;
    int is_exec = !strcmp(name, "shell") || !strcmp(name, "run") ||
                  !strcmp(name, "compile") || !strcmp(name, "write_file");
    if (is_exec && !exec_on) return 0;
    if (n <= 0)
        return !strcmp(name, "sym") || !strcmp(name, "rel") ||
               !strcmp(name, "read_file") || !strcmp(name, "list_files") || is_exec;
    for (int i = 0; i < n; ++i)
        if (!strcmp(name, names[i])) return 1;
    return 0;
}

/* 从一行任务文本解析 `TOOL_CALL name args` 或 `工具 name args`。
 * 返回 1 表示是工具指令；out_rest 存去掉该行后的剩余文本。 */
static inline int aipsrv_take_tool_line(const char *task, char *name, size_t ncap,
                                        char *args, size_t acap, char *rest, size_t rcap) {
    if (!task || !name || !args || !rest || rcap == 0) return 0;
    const char *p = task;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    const char *tag = NULL;
    if (strncasecmp(p, "TOOL_CALL", 9) == 0) { tag = p + 9; }
    else if (strncmp(p, "工具", 6) == 0) { tag = p + 6; }
    if (!tag) return 0;
    while (*tag == ' ' || *tag == '\t' || *tag == ':') tag++;
    size_t k = 0;
    while (*tag && *tag != ' ' && *tag != '\t' && *tag != '\n' && k + 1 < ncap) name[k++] = *tag++;
    name[k] = 0;
    while (*tag == ' ' || *tag == '\t') tag++;
    const char *eol = strchr(tag, '\n');
    size_t al = eol ? (size_t)(eol - tag) : strlen(tag);
    while (al > 0 && (tag[al-1] == '\r' || tag[al-1] == ' ')) al--;
    if (al >= acap) al = acap - 1;
    memcpy(args, tag, al); args[al] = 0;
    const char *after = eol ? eol + 1 : tag + al;
    snprintf(rest, rcap, "%s", after);
    return name[0] != 0;
}

/* 把工具输出里的陈述行喂给 agent（复用同一学习路径），返回喂了几行。 */
static inline int aipsrv_learn_tool_output(Agent *agent, const char *text, int max_lines) {
    return aipsrv_ingest_text(agent, text, max_lines);
}

static inline void aipsrv_handle(AipServer *s, int fd) {
    char buf[8192];
    ssize_t n = read(fd, buf, sizeof buf - 1);
    if (n <= 0) return;
    buf[n] = 0;
    char method[16] = {0}, path[256] = {0};
    sscanf(buf, "%15s %255s", method, path);
    size_t content_len = 0;
    for (char *h = buf; (h = strchr(h, '\n')) != NULL; h++) {
        if ((h[1]=='C'||h[1]=='c') && (h[2]=='o'||h[2]=='O') && (h[3]=='n'||h[3]=='N') &&
            (h[4]=='t'||h[4]=='T') && (h[5]=='e'||h[5]=='E') && (h[6]=='n'||h[6]=='N') &&
            (h[7]=='t'||h[7]=='T') && h[8]=='-' &&
            (h[9]=='L'||h[9]=='l') && (h[10]=='e'||h[10]=='E') && (h[11]=='n'||h[11]=='N') &&
            (h[12]=='g'||h[12]=='G') && (h[13]=='t'||h[13]=='T') && (h[14]=='h'||h[14]=='H') && h[15]==':') {
            content_len = (size_t)strtoul(h + 16, NULL, 10);
            break;
        }
    }
    if (content_len > AIPSRV_MAXBODY) {
        const char *err = "{\"error\":{\"message\":\"request body too large (limit 1MB)\",\"type\":\"invalid_request_error\"}}";
        aipsrv_http(fd, "413 Payload Too Large", "application/json", err, strlen(err));
        return;
    }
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
    } else if (!strcmp(method, "POST") && !strcmp(path, "/v1/files")) {
        char id[128] = {0}, msg[256] = {0};
        int ok = aipsrv_save_file(body, id, sizeof id, msg, sizeof msg);
        char out[512];
        int m;
        if (ok) m = snprintf(out, sizeof out, "{\"id\":\"%s\",\"object\":\"file\",\"filename\":\"%s\"}", id, id);
        else m = snprintf(out, sizeof out, "{\"error\":\"%s\"}", msg);
        aipsrv_http(fd, ok ? "200 OK" : "400 Bad Request", "application/json", out, (size_t)m);
    } else if (!strcmp(method, "POST") && !strcmp(path, "/v1/chat/completions")) {
        char *prompt = (char *)malloc(AIPSRV_MAXPROMPT);
        char *reply = (char *)malloc(AIPSRV_MAXREPLY);
        if (!prompt || !reply) { free(prompt); free(reply); free(body); return; }
        prompt[0] = 0;
        if (!aipsrv_json_last_user(body, prompt, AIPSRV_MAXPROMPT)) {
            char *p2 = (char *)malloc(AIPSRV_MAXPROMPT);
            if (p2 && aipsrv_json_get_str(body, "\"prompt\"", p2, AIPSRV_MAXPROMPT))
                snprintf(prompt, AIPSRV_MAXPROMPT, "%s", p2);
            free(p2);
        }
        /* 文件上下文：files 数组 + messages content 里的 file 引用 */
        char files[AIPSRV_MAXFILES][128];
        int nf = aipsrv_json_get_str_array(body, "\"files\"", files, AIPSRV_MAXFILES);
        if (nf < AIPSRV_MAXFILES) {
            char refs[AIPSRV_MAXFILES][128];
            int nr = aipsrv_json_file_refs(body, refs, AIPSRV_MAXFILES);
            for (int i = 0; i < nr && nf < AIPSRV_MAXFILES; ++i) {
                memcpy(files[nf], refs[i], sizeof files[nf]);
                files[nf][sizeof files[nf] - 1] = 0;
                nf++;
            }
        }
        for (int i = 0; i < nf; ++i) {
            char *ft0 = (char *)malloc(AIPSRV_MAXPROMPT);
            if (ft0 && aipsrv_file_text(files[i], ft0, AIPSRV_MAXPROMPT))
                (void)aipsrv_ingest_text(s->agent, ft0, 24);
            free(ft0);
        }
        char *ctx = (char *)malloc(AIPSRV_MAXPROMPT);
        if (ctx) {
            ctx[0] = 0;
            for (int i = 0; i < nf; ++i) {
                char *ft = (char *)malloc(AIPSRV_MAXPROMPT);
                if (!ft) continue;
                if (aipsrv_file_text(files[i], ft, AIPSRV_MAXPROMPT)) {
                    char *chunks = (char *)malloc(AIPSRV_MAXPROMPT);
                    if (chunks && aipsrv_retrieve_chunks(ft, prompt, chunks, AIPSRV_MAXPROMPT, AIPSRV_MAXCHUNK)) {
                        size_t o = strlen(ctx);
                        snprintf(ctx + o, AIPSRV_MAXPROMPT - o, "[file:%s]\n%s\n", files[i], chunks);
                    }
                    free(chunks);
                }
                free(ft);
            }
            /* 检索到的片段只当学习材料逐行喂（长文不硬塞进 prompt，避免破坏关系解析）。 */
            if (ctx[0]) {
                (void)aipsrv_ingest_text(s->agent, ctx, 16);
            }
            free(ctx);
        }
        /* 标准 OpenAI 工具回合：上一条是 role=tool 的结果 ⇒ 把它当学习材料，再问原问题 */
        char tool_result[8192] = {0};
        if (aipsrv_json_last_tool(body, tool_result, sizeof tool_result) && tool_result[0]) {
            (void)aipsrv_learn_tool_output(s->agent, tool_result, 24);
        }
        /* 如果用户明确写 `TOOL_CALL name args`，按 OpenAI 协议回 tool_calls（不执行，等客户端回灌） */
        char tools_req[AIPSRV_MAXFILES][64];
        int ntools = aipsrv_json_tool_names(body, tools_req, AIPSRV_MAXFILES);
        int tool_choice_none = 0;
        {
            char tc[32] = {0};
            if (aipsrv_json_get_str(body, "\"tool_choice\"", tc, sizeof tc) &&
                !strcmp(tc, "none")) tool_choice_none = 1;
        }
        char req_name[64] = {0}, req_args[2048] = {0}, rest_task[AIPSRV_MAXPROMPT] = {0};
        int explicit_call = aipsrv_take_tool_line(prompt, req_name, sizeof req_name,
                                                  req_args, sizeof req_args,
                                                  rest_task, sizeof rest_task);
        if (explicit_call && !tool_choice_none && ntools > 0) {
            if (!aipsrv_tool_allowed(req_name, tools_req, ntools, s->exec.enabled)) {
                char *bad = (char *)malloc(2048);
                if (bad) {
                    int m = snprintf(bad, 2048,
                        "{\"error\":{\"message\":\"tool '%s' is not allowed by request tools\",\"type\":\"invalid_request_error\"}}",
                        req_name);
                    aipsrv_http(fd, "400 Bad Request", "application/json", bad, (size_t)m);
                    free(bad);
                }
                free(prompt); free(reply); free(body);
                return;
            }
            aipsrv_tool_call_response(fd, s->model_name, req_name, req_args);
            free(prompt); free(reply); free(body);
            return;
        }
        if (explicit_call && rest_task[0]) snprintf(prompt, AIPSRV_MAXPROMPT, "%s", rest_task);
        reply[0] = 0;
        if (prompt[0] && s->agent) {
            (void)agent_step(s->agent, prompt, reply, AIPSRV_MAXREPLY);
        }
        /* 工具调用翻译 */
        char tname[64] = {0}, targs[2048] = {0};
        int is_tool = aipsrv_parse_tool_call(reply, tname, sizeof tname, targs, sizeof targs);
        int stream = aipsrv_json_get_int(body, "\"stream\"", 0);
        if (stream) {
            aipsrv_sse_response(fd, s->model_name, reply);
        } else if (is_tool) {
            aipsrv_tool_call_response(fd, s->model_name, tname, targs);
        } else {
            int pt = (int)(strlen(prompt) / 4) + 1;
            int ct = (int)(strlen(reply) / 4) + 1;
            aipsrv_chat_response(fd, s->model_name, reply, pt, ct);
        }
        free(prompt); free(reply);
    } else if (!strcmp(method, "POST") && !strcmp(path, "/v1/completions")) {
        char *prompt = (char *)malloc(AIPSRV_MAXPROMPT);
        char *reply = (char *)malloc(AIPSRV_MAXREPLY);
        if (!prompt || !reply) { free(prompt); free(reply); free(body); return; }
        prompt[0] = 0; reply[0] = 0;
        if (!aipsrv_json_get_str(body, "\"prompt\"", prompt, AIPSRV_MAXPROMPT))
            prompt[0] = 0;
        if (prompt[0] && s->agent) (void)agent_step(s->agent, prompt, reply, AIPSRV_MAXREPLY);
        int pt = (int)(strlen(prompt) / 4) + 1;
        int ct = (int)(strlen(reply) / 4) + 1;
        aipsrv_chat_response(fd, s->model_name, reply, pt, ct);
        free(prompt); free(reply);
    } else if (!strcmp(method, "POST") && !strcmp(path, "/v1/messages")) {
        char *prompt = (char *)malloc(AIPSRV_MAXPROMPT);
        char *reply = (char *)malloc(AIPSRV_MAXREPLY);
        if (!prompt || !reply) { free(prompt); free(reply); free(body); return; }
        prompt[0] = 0; reply[0] = 0;
        if (!aipsrv_json_last_user(body, prompt, AIPSRV_MAXPROMPT))
            prompt[0] = 0;
        if (prompt[0] && s->agent) (void)agent_step(s->agent, prompt, reply, AIPSRV_MAXREPLY);
        char esc[AIPSRV_MAXREPLY];
        aipsrv_json_escape(reply, esc, sizeof esc);
        char *out = (char *)malloc(AIPSRV_MAXREPLY + 1024);
        if (out) {
            int m = snprintf(out, AIPSRV_MAXREPLY + 1024,
                "{\"id\":\"msg_aip\",\"type\":\"message\",\"role\":\"assistant\","
                "\"content\":[{\"type\":\"text\",\"text\":\"%s\"}],"
                "\"stop_reason\":\"end_turn\"}", esc);
            aipsrv_http(fd, "200 OK", "application/json", out, (size_t)m);
            free(out);
        }
        free(prompt); free(reply);
    } else if (!strcmp(method, "POST") && !strcmp(path, "/v1/tools/execute")) {
        char name[64] = {0}, args[2048] = {0}, out[8192] = {0};
        aipsrv_json_get_str(body, "\"name\"", name, sizeof name);
        aipsrv_json_get_str(body, "\"arguments\"", args, sizeof args);
        aipsrv_tool_exec(s, name, args, out, sizeof out);
        aipsrv_tools_response(fd, name, out);
    } else if (!strcmp(method, "POST") && !strcmp(path, "/v1/agent/run")) {
        /* 多轮代理循环：任务 → 模型 → 工具调用 → 结果回灌 → 最终回答 */
        char task[8192] = {0};
        char tools[1024] = {0};
        char files[AIPSRV_MAXFILES][128];
        if (!aipsrv_json_get_str(body, "\"task\"", task, sizeof task)) task[0] = 0;
        char tools_req[AIPSRV_MAXFILES][64];
        int ntools = aipsrv_json_tool_names(body, tools_req, AIPSRV_MAXFILES);
        if (!aipsrv_json_get_str(body, "\"tools\"", tools, sizeof tools)) {
            /* tools 是字符串数组时拼成清单 */
            if (ntools > 0) {
                size_t to = 0;
                for (int i = 0; i < ntools && to + 70 < sizeof tools; ++i)
                    to += (size_t)snprintf(tools + to, sizeof tools - to, "%s%s", i ? "," : "", tools_req[i]);
            } else tools[0] = 0;
        }
        int nf = aipsrv_json_get_str_array(body, "\"files\"", files, AIPSRV_MAXFILES);
        int max_turns = aipsrv_json_get_int(body, "\"max_turns\"", 4);
        if (max_turns < 1) max_turns = 1;
        if (max_turns > AIPSRV_MAXTURNS) max_turns = AIPSRV_MAXTURNS;
        char *ctx = (char *)malloc(AIPSRV_MAXPROMPT);
        if (ctx) {
            ctx[0] = 0;
            for (int i = 0; i < nf; ++i) {
                char *ft = (char *)malloc(AIPSRV_MAXPROMPT);
                if (ft && aipsrv_file_text(files[i], ft, AIPSRV_MAXPROMPT)) {
                    (void)aipsrv_ingest_text(s->agent, ft, 24);
                    char *ch = (char *)malloc(AIPSRV_MAXPROMPT);
                    if (ch && aipsrv_retrieve_chunks(ft, task, ch, AIPSRV_MAXPROMPT, AIPSRV_MAXCHUNK)) {
                        size_t o = strlen(ctx);
                        snprintf(ctx + o, AIPSRV_MAXPROMPT - o, "[file:%s]\n%s\n", files[i], ch);
                    }
                    free(ch);
                }
                free(ft);
            }
        }
        char *traj = (char *)malloc(AIPSRV_MAXPROMPT);
        char *answer = (char *)malloc(AIPSRV_MAXREPLY);
        char *prompt = (char *)malloc(AIPSRV_MAXPROMPT);
        if (traj && answer && prompt) {
            traj[0] = 0; answer[0] = 0;
            int used_turns = 0;
            for (int t = 0; t < max_turns; ++t) {
                used_turns = t + 1;
                char rest[AIPSRV_MAXPROMPT] = {0};
                char req_name[64] = {0}, req_args[2048] = {0};
                /* 任务本身可带 `TOOL_CALL name args` 行：先执行，再问剩下的 */
                while (aipsrv_take_tool_line(task, req_name, sizeof req_name,
                                             req_args, sizeof req_args,
                                             rest, sizeof rest)) {
                    char *out = (char *)malloc(8192);
                    if (out) {
                        if (!aipsrv_tool_allowed(req_name, tools_req, ntools, s->exec.enabled) && ntools > 0) {
                            snprintf(out, 8192, "tool '%s' is not allowed", req_name);
                        } else {
                            aipsrv_tool_exec(s, req_name, req_args, out, 8192);
                        }
                        aipsrv_learn_relevant(s->agent, out, task);
                        (void)aipsrv_appendf(traj, AIPSRV_MAXPROMPT,
                            "\n[turn %d] TOOL_CALL %s %s -> %s", t + 1, req_name, req_args, out);
                        free(out);
                    }
                    memcpy(task, rest, sizeof task);
                    task[sizeof task - 1] = 0;
                    t++;
                    if (t >= max_turns) break;
                }
                if (t >= max_turns) break;
                snprintf(prompt, AIPSRV_MAXPROMPT, "%s", task);
                char *reply = (char *)malloc(AIPSRV_MAXREPLY);
                if (!reply) break;
                reply[0] = 0;
                (void)agent_step(s->agent, prompt, reply, AIPSRV_MAXREPLY);
                char tname[64] = {0}, targs[2048] = {0};
                if (aipsrv_parse_tool_call(reply, tname, sizeof tname, targs, sizeof targs)) {
                    char *out = (char *)malloc(8192);
                    if (out) {
                        if (!aipsrv_tool_allowed(tname, tools_req, ntools, s->exec.enabled) && ntools > 0) {
                            snprintf(out, 8192, "tool '%s' is not allowed", tname);
                        } else {
                            aipsrv_tool_exec(s, tname, targs, out, 8192);
                        }
                        /* 工具结果当学习材料喂回同一个 agent，而不是拼进问题串 */
                        aipsrv_learn_relevant(s->agent, out, task);
                        (void)aipsrv_appendf(traj, AIPSRV_MAXPROMPT,
                            "\n[turn %d] TOOL_CALL %s %s -> %s", t + 1, tname, targs, out);
                        free(out);
                    }
                    free(reply);
                    continue;
                }
                snprintf(answer, AIPSRV_MAXREPLY, "%s", reply);
                free(reply);
                break;
            }
            char *et = (char *)malloc(AIPSRV_MAXPROMPT * 2);
            char *ea = (char *)malloc(AIPSRV_MAXREPLY * 2);
            if (et && ea) {
                aipsrv_json_escape(traj, et, AIPSRV_MAXPROMPT * 2);
                aipsrv_json_escape(answer, ea, AIPSRV_MAXREPLY * 2);
                size_t ocap = strlen(et) + strlen(ea) + 512;
                char *out = (char *)malloc(ocap);
                if (out) {
                    int m = snprintf(out, ocap,
                        "{\"answer\":\"%s\",\"trajectory\":\"%s\",\"turns\":%d}",
                        ea, et, used_turns);
                    aipsrv_http(fd, "200 OK", "application/json", out, (size_t)m);
                    free(out);
                }
                free(et); free(ea);
            }
        }
        free(ctx); free(traj); free(answer); free(prompt);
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
