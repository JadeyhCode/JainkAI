/* tools/c7b2dump.c — 把 `.c7b` v2 分片**导出成三元组文本**（后训练用）§6.751
 *
 * 为什么：分片只能被 `::parts corpus` 查询，不能回灌进模型。要"把真知识灌进模型再测"，
 * 得先能把片里的边倒出来成 `主体<TAB>关系<TAB>客体`（`::batch` 吃的格式）。
 *
 * 用法：zcat shard.c7b2.gz > /tmp/s.c7b2
 *       c7b2dump /tmp/s.c7b2 [最多条数] [选项] > facts.triples
 *
 * 选项：
 *   --names                 只列节点名（建跨片名字索引）
 *   --clean                 过滤成短事实：中文关系 + 非空 + 合法 UTF-8 + 无 TAB/CR/LF
 *   --keep-code             保留 `代码` 关系（多行函数体；隐含 --clean）
 *   --allow-ascii-rel       允许**合法**非中文关系：`命名空间:本地名`（如 `wd:P31`）
 *   --ascii-rel-file <文件> 追加允许的非中文关系名（一行一个，`#` 注释）
 *   --full                  = --clean --keep-code --allow-ascii-rel
 *   --records               以 NUL 分隔**逻辑记录**（多行代码不会被拆散，换行原样保留；
 *                           消费方用 `::ingest --records`）
 *
 * ⚠ 多行 `代码` 记录：只有第一行带 `主体<TAB>关系<TAB>` 前缀，后续是裸续行；
 *   续行可以含 TAB。因此不能用"有没有 TAB"判断记录边界 —— 必须用 NUL 分隔逻辑记录，
 *   并在 `::ingest` 里用 `AIP_INGEST_ESC=1` 解码行尾反斜杠（偶数个=字面量，奇数个=续行）。
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>


/* 校验 UTF-8（--clean 用）：坏字节串（如截断的多字节）不许进三元组。 */
static int utf8_ok(const char *s, int n) {
    int i = 0;
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        int l;
        if (c < 0x80) l = 1;
        else if ((c & 0xE0) == 0xC0) l = 2;
        else if ((c & 0xF0) == 0xE0) l = 3;
        else if ((c & 0xF8) == 0xF0) l = 4;
        else return 0;
        if (i + l > n) return 0;
        for (int k = 1; k < l; ++k)
            if (((unsigned char)s[i + k] & 0xC0) != 0x80) return 0;
        i += l;
    }
    return 1;
}

static int has_cjk(const char *s, int n) {
    for (int q = 0; q + 2 < n; ++q) {
        unsigned char c0 = (unsigned char)s[q];
        if (c0 >= 0xE4 && c0 <= 0xE9) return 1;
    }
    return 0;
}

static int is_code_rel(const char *s, int n) {
    return n == 6 && memcmp(s, "\xe4\xbb\xa3\xe7\xa0\x81", 6) == 0;
}

/* 短事实字段：非空、有非空白、合法 UTF-8、无控制字符（TAB/CR/LF）。
 * `records` 模式下允许行尾反斜杠（会转义），否则拒绝（默认 ::ingest 会把行尾 `\` 当续行）。 */
static int short_field_ok(const char *s, int n, int records) {
    if (n <= 0 || n > 8192 || !utf8_ok(s, n)) return 0;
    int nonspace = 0, end_bs = (s[n - 1] == '\\');
    for (int i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c == '\n' || c == '\r' || c == '\t' || c < 0x20) return 0;
        if (c != ' ') nonspace = 1;
    }
    if (!nonspace) return 0;
    if (!records && end_bs) return 0;
    return 1;
}

/* 非中文关系的“合法”口径（保守）：
 *   ① 命名空间形式 `wd:P31` / `schema:field`（两段都是标识符）；或
 *   ② 显式允许名单里的名字（--ascii-rel-file）。
 * 为什么不是“只要匹配标识符”：抽样里 ASCII 关系绝大多数是 `int` / `char` /
 * `struct` / `#ifdef` 这类 C 解析噪声，不能无条件放开。 */
static int ascii_ident(const char *s, int n, int allow_dot_dash) {
    if (n <= 0 || n > 63) return 0;
    unsigned char c0 = (unsigned char)s[0];
    if (!((c0 >= 'A' && c0 <= 'Z') || (c0 >= 'a' && c0 <= 'z') || c0 == '_')) return 0;
    for (int i = 1; i < n; ++i) {
        unsigned char c = (unsigned char)s[i];
        int ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                 (c >= '0' && c <= '9') || c == '_';
        if (allow_dot_dash && (c == '.' || c == '-')) ok = 1;
        if (!ok) return 0;
    }
    return 1;
}

/* 合法非中文关系名：
 *   ① 内置命名空间 `wd:P31`（wikidata2triples 用的动态关系命名）；
 *   ② 显式允许名单（--ascii-rel-file，一行一个；也接受命名空间形式）。
 * 为什么不是“匹配标识符就收”：抽样里 ASCII 关系绝大多数是 C 解析噪声
 * （int/char/struct/#ifdef/…），不能无条件放开。 */
static int ascii_rel_namespaced(const char *s, int n) {
    if (n > 64) return 0;
    const char *colon = memchr(s, ':', (size_t)n);
    if (!colon || colon == s || colon == s + n - 1) return 0;
    int a = (int)(colon - s), b = n - a - 1;
    if (a > 31 || b > 31) return 0;
    if (!(a == 2 && memcmp(s, "wd", 2) == 0)) return 0;
    return ascii_ident(s, a, 0) && ascii_ident(colon + 1, b, 1);
}

/* 非中文关系的客体/主体不能是代码噪声：拒绝 C 代码里最常见的标点。 */
static int ascii_field_ok(const char *s, int n) {
    static const char *bad = "=;{}[]()<>#\"'\\";
    for (int i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == 0x7F) return 0;
        if (strchr(bad, (int)c)) return 0;
    }
    return 1;
}

static int allow_has(char **allow, size_t nallow, const char *s, int n) {
    for (size_t i = 0; i < nallow; ++i)
        if ((int)strlen(allow[i]) == n && memcmp(allow[i], s, (size_t)n) == 0) return 1;
    return 0;
}

/* 以 NUL 结束一条逻辑记录：对象里的 `\n` 原样保留（记录边界由 NUL 给出，
 * 不需要续行转义；消费方用 `::ingest --records`）。 */
static void emit_record_nul(FILE *out, const char *s, size_t sl,
                            const char *r, size_t rl, const char *o, size_t ol) {
    fwrite(s, 1, sl, out);
    fputc('\t', out);
    fwrite(r, 1, rl, out);
    fputc('\t', out);
    fwrite(o, 1, ol, out);
    fputc('\0', out);
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "用法: %s <分片.c7b2> [最多条数] [选项]\n", argv[0]); return 2; }
    long maxn = 1000000;
    int argstart = 2;
    if (argc > 2 && argv[2][0] != '-') { maxn = strtol(argv[2], NULL, 10); argstart = 3; }
    int names_only = 0, clean = 0, keep_code = 0, allow_ascii = 0, records = 0, full = 0;
    const char *ascii_file = NULL;
    for (int i = argstart; i < argc; ++i) {
        if (!strcmp(argv[i], "--names")) names_only = 1;
        else if (!strcmp(argv[i], "--clean")) clean = 1;
        else if (!strcmp(argv[i], "--keep-code")) { keep_code = 1; clean = 1; }
        else if (!strcmp(argv[i], "--allow-ascii-rel")) { allow_ascii = 1; clean = 1; }
        else if (!strcmp(argv[i], "--full")) { full = 1; clean = 1; keep_code = 1; allow_ascii = 1; }
        else if (!strcmp(argv[i], "--records")) records = 1;
        else if (!strcmp(argv[i], "--ascii-rel-file") && i + 1 < argc) { ascii_file = argv[++i]; allow_ascii = 1; clean = 1; }
    }
    if (full) { clean = 1; keep_code = 1; allow_ascii = 1; }
    if (keep_code) records = 1;

    char **allow = NULL;
    size_t nallow = 0;
    if (ascii_file) {
        FILE *af = fopen(ascii_file, "rb");
        if (!af) { fprintf(stderr, "打不开允许名单 %s\n", ascii_file); return 1; }
        char abuf[256];
        while (fgets(abuf, sizeof abuf, af)) {
            size_t al = strlen(abuf);
            while (al > 0 && (abuf[al-1] == '\n' || abuf[al-1] == '\r')) abuf[--al] = 0;
            char *h = strchr(abuf, '#');
            if (h) *h = 0;
            char *p = abuf;
            while (*p == ' ' || *p == '\t') p++;
            char *e = p + strlen(p);
            while (e > p && (e[-1] == ' ' || e[-1] == '\t')) *--e = 0;
            if (!*p) continue;
            if (strlen(p) > 63) continue;
            char **na = (char **)realloc(allow, (nallow + 1) * sizeof *na);
            if (!na) { fclose(af); return 1; }
            allow = na;
            allow[nallow] = strdup(p);
            if (!allow[nallow]) { fclose(af); return 1; }
            nallow++;
        }
        fclose(af);
    }

    FILE *f = fopen(argv[1], "rb");
    if (!f) { fprintf(stderr, "打不开 %s\n", argv[1]); return 1; }
    char magic[4]; uint32_t ver, n_nodes, n_props, nseg, flags;
    uint64_t n_edges, names_off, names_len;
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "C7B2", 4) != 0) { fprintf(stderr, "不是 v2 分片\n"); return 1; }
    if (fread(&ver, 4, 1, f) != 1 || fread(&n_nodes, 4, 1, f) != 1 || fread(&n_props, 4, 1, f) != 1 ||
        fread(&n_edges, 8, 1, f) != 1 || fread(&nseg, 4, 1, f) != 1 || fread(&flags, 4, 1, f) != 1 ||
        fread(&names_off, 8, 1, f) != 1 || fread(&names_len, 8, 1, f) != 1) {
        fprintf(stderr, "头读失败\n"); return 1;
    }
    uint64_t props_off = 0, segs_off = 0;
    if (fread(&props_off, 8, 1, f) != 1 || fread(&segs_off, 8, 1, f) != 1) { fprintf(stderr, "头读失败2\n"); return 1; }
    if (ver != 2) { fprintf(stderr, "只支持 v2（这片的 ver=%u）\n", ver); return 1; }

    /* 名字池 */
    char *pool = (char *)malloc((size_t)names_len + 1);
    if (!pool) { fprintf(stderr, "内存不够\n"); return 1; }
    if (fseek(f, (long)names_off, SEEK_SET) != 0 || fread(pool, 1, (size_t)names_len, f) != names_len) {
        fprintf(stderr, "名字池读失败\n"); return 1;
    }
    pool[names_len] = 0;

    /* 节点名表 / 属性名表 / 段表 */
    uint32_t *noff = (uint32_t *)malloc(((size_t)n_nodes + 1) * sizeof(uint32_t));
    uint16_t *nlen = (uint16_t *)malloc(((size_t)n_nodes + 1) * sizeof(uint16_t));
    uint32_t *poff = (uint32_t *)malloc(((size_t)n_props + 1) * sizeof(uint32_t));
    uint16_t *plen = (uint16_t *)malloc(((size_t)n_props + 1) * sizeof(uint16_t));
    uint64_t *soff = (uint64_t *)malloc(((size_t)n_nodes + 1) * sizeof(uint64_t));
    uint32_t *scnt = (uint32_t *)malloc(((size_t)n_nodes + 1) * sizeof(uint32_t));
    if (!noff || !nlen || !poff || !plen || !soff || !scnt) { fprintf(stderr, "内存不够2\n"); return 1; }
    if (fseek(f, 64, SEEK_SET) != 0) return 1;
    for (uint32_t i = 0; i < n_nodes; ++i) {
        uint32_t o; uint16_t l, r;
        if (fread(&o, 4, 1, f) != 1 || fread(&l, 2, 1, f) != 1 || fread(&r, 2, 1, f) != 1) { fprintf(stderr, "节点名表坏\n"); return 1; }
        noff[i] = o; nlen[i] = l;
    }
    if (fseek(f, (long)props_off, SEEK_SET) != 0) return 1;
    for (uint32_t i = 0; i < n_props; ++i) {
        uint32_t o; uint16_t l, r;
        if (fread(&o, 4, 1, f) != 1 || fread(&l, 2, 1, f) != 1 || fread(&r, 2, 1, f) != 1) { fprintf(stderr, "属性表坏\n"); return 1; }
        poff[i] = o; plen[i] = l;
    }
    if (fseek(f, (long)segs_off, SEEK_SET) != 0) return 1;
    for (uint32_t i = 0; i < n_nodes; ++i) {
        uint64_t o; uint32_t c, r;
        if (fread(&o, 8, 1, f) != 1 || fread(&c, 4, 1, f) != 1 || fread(&r, 4, 1, f) != 1) { fprintf(stderr, "段表坏\n"); return 1; }
        soff[i] = o; scnt[i] = c;
    }

    long emitted = 0, skipped = 0;
    if (names_only) {   /* 只列节点名（建跨片名字索引用） */
        for (uint32_t i = 0; i < n_nodes; ++i) printf("%.*s\n", (int)nlen[i], pool + noff[i]);
        fclose(f);
        return 0;
    }
    for (uint32_t i = 0; i < n_nodes && emitted < maxn; ++i) {
        if (!scnt[i]) continue;
        if (fseek(f, (long)soff[i], SEEK_SET) != 0) continue;
        uint32_t b; uint16_t p, r;
        for (uint32_t k = 0; k < scnt[i] && emitted < maxn; ++k) {
            if (fread(&b, 4, 1, f) != 1 || fread(&p, 2, 1, f) != 1 || fread(&r, 2, 1, f) != 1) break;
            if (b >= n_nodes || p >= n_props) continue;
            const char *rn = pool + poff[p];
            int rl = (int)plen[p];
            const char *on = pool + noff[b];
            int ol = (int)nlen[b];
            const char *sn = pool + noff[i];
            int sl = (int)nlen[i];
            if (clean) {
                int code = is_code_rel(rn, rl);
                if (code && !keep_code) { skipped++; continue; }
                int rel_ok = 0;
                if (has_cjk(rn, rl)) rel_ok = 1;
                else if (allow_ascii) {
                    /* 没给名单 ⇒ 只认内置 `wd:` 命名空间；给了名单 ⇒ 名单里的名字（含 `wd:`） */
                    if (nallow == 0) {
                        if (ascii_rel_namespaced(rn, rl)) rel_ok = 1;
                    } else if (allow_has(allow, nallow, rn, rl)) rel_ok = 1;
                }
                if (!rel_ok || rl <= 0 || rl > 64) { skipped++; continue; }
                if (sl <= 0 || ol <= 0) { skipped++; continue; }
                if (!utf8_ok(rn, rl) || !utf8_ok(sn, sl) || !utf8_ok(on, ol)) { skipped++; continue; }
                /* 关系/主体不能带 TAB/CR/LF；对象在 `代码` 记录里允许换行与 TAB */
                int bad = 0;
                for (int q = 0; q < sl && !bad; ++q)
                    if (sn[q] == '\n' || sn[q] == '\r' || sn[q] == '\t') bad = 1;
                for (int q = 0; q < rl && !bad; ++q)
                    if (rn[q] == '\n' || rn[q] == '\r' || rn[q] == '\t') bad = 1;
                if (bad) { skipped++; continue; }
                if (code) {
                    for (int q = 0; q < ol; ++q)
                        if (on[q] == '\r') { bad = 1; break; }
                    if (bad) { skipped++; continue; }
                } else {
                    if (!short_field_ok(sn, sl, records) || !short_field_ok(on, ol, records)) { skipped++; continue; }
                    if (!has_cjk(rn, rl)) {
                        if (!ascii_field_ok(sn, sl) || !ascii_field_ok(on, ol)) { skipped++; continue; }
                    }
                }
            }
            if (records) {
                emit_record_nul(stdout, sn, (size_t)sl, rn, (size_t)rl, on, (size_t)ol);
            } else {
                printf("%.*s\t%.*s\t%.*s\n", sl, sn, rl, rn, ol, on);
            }
            emitted++;
        }
    }
    fclose(f);
    for (size_t i = 0; i < nallow; ++i) free(allow[i]);
    free(allow);
    fprintf(stderr, "导出 %ld 条（跳过 %ld；片内 %llu 条边 / %u 节点 / %u 属性）\n", emitted,
            skipped, (unsigned long long)n_edges, n_nodes, n_props);
    return 0;
}
