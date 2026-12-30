#!/bin/sh
# c7b2_export_check.sh — c7b2 全量导出链路自检（流式去重 / 代码续行 / 合法非中文关系）
#
# 覆盖：
#   ① c7b2dump --clean 仍只出短事实（代码与非中文关系默认被过滤）；
#   ② --keep-code/--records 保留多行 `代码` 逻辑记录（含续行 TAB 与行尾 `\`）；
#   ③ --allow-ascii-rel 只放行 `wd:` 命名空间；--ascii-rel-file 只放行名单里的名字；
#   ④ 非法 UTF-8 / 空字段 / 含 TAB 或 CR 的字段被拒；
#   ⑤ 导出脚本不再写无界 raw：FIFO + sort -u（--records 时 sort -z -u），跨片去重；
#   ⑥ `::ingest --records` 能把多行代码写进图并查回；
#   ⑦ 训练收尾护栏：AIP_TRAIN_ABS_MAX_NODES / AIP_TRAIN_EMB_MAX_NODES 超限时跳过；
#   ⑧ 显式 --model + 语料 = 从该模型继续训练（不是从空白脑重训）。
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
T=$(mktemp -d "${TMPDIR:-/tmp}/c7b2export.XXXXXX")
trap 'rm -rf "$T"' EXIT INT TERM
pass=0; fail=0
ok()  { printf '  [OK]   %s\n' "$1"; pass=$((pass + 1)); }
bad() { printf '  [FAIL] %s\n         证据: %s\n' "$1" "${2:-}"; fail=$((fail + 1)); }

gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$T/c7b2dump" tools/c7b2dump.c || { echo 'FAIL: c7b2dump 编不过'; exit 1; }
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$T/triples2c7b" tools/triples2c7b.c -lm || { echo 'FAIL: triples2c7b 编不过'; exit 1; }
AIP=./build_aip
if [ ! -x "$AIP" ]; then
    AIP="$T/build_aip"
    gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$AIP" main.c -lm || { echo 'FAIL: build_aip 编不过'; exit 1; }
fi

echo "== ① 造分片（多行代码 + 尾反斜杠 + 合法/非法非中文关系 + 坏 UTF-8）=="
python3 - "$T" <<'PY'
import sys, os
T = sys.argv[1]
# 代码记录：多行、续行含 1 个 TAB、末行以单个反斜杠结尾、中间行以两个反斜杠结尾
rec = [
    b"frag:f1\t\xe4\xbb\xa3\xe7\xa0\x81\tint f1(void) {\\",
    b"\treturn 1;",
    b"}",
]
# 用显式 \ 续行写出（triples2c7b 的普通模式）
with open(os.path.join(T, "in.triples"), "wb") as f:
    f.write(b"frag:f1\t" + "代码".encode() + b"\tint f1(void) {\\\n")
    f.write(b"\treturn 1;\\\n")
    f.write(b"}\n")
    f.write(b"frag:f2\t" + "代码".encode() + b"\tline1\\\n")
    f.write(b"line2\\\\\n")          # 末行两个反斜杠（字面量）
    f.write(b"frag:f3\t" + "代码".encode() + b"\tx\n")
    f.write(b"wd:Q1\twd:P31\twd:Q2\n")
    f.write(b"subj:1\tsoa_tuple\tx\n")                  # 合法但不在内置名单
    f.write(b"cat\tint\tmouse\n")                          # ASCII 代码噪声关系
    f.write(b"\t\xe5\xad\x97\xe6\xae\xb5\tx\n")            # 空主体
    f.write(b"bad\t\xe5\xad\x97\xe6\xae\xb5\t\n")          # 空客体
    f.write(b"bad2\t\xe5\xad\x97\xe6\xae\xb5\ty\tz\n")     # 客体含 TAB（第二 TAB 被当成新记录）
    f.write(b"badutf\t\xe5\xad\x97\xe6\xae\xb5\t\xff\xfe\n")  # 非法 UTF-8
PY
"$T/triples2c7b" "$T/in.triples" "$T/src" --max-edges 1000 > "$T/conv.log" 2>&1
SHARD=$(ls "$T/src".*.c7b2 2>/dev/null | head -1)
[ -n "$SHARD" ] && ok "分片已生成" || bad "没生成分片" "$(cat "$T/conv.log")"

echo "== ② 默认 --clean 只出短事实 =="
"$T/c7b2dump" "$SHARD" 100000000 --clean > "$T/clean.txt" 2> "$T/clean.err"
grep -qa '^wd:Q1' "$T/clean.txt" && bad "默认放行了非中文关系" "$(cat "$T/clean.txt")" || ok "默认过滤非中文关系（wd: 不放行）"
grep -qa $'\t代码\t' "$T/clean.txt" && bad "默认放行了 代码" "" || ok "默认过滤 代码 关系"
grep -qa 'soa_tuple' "$T/clean.txt" && bad "默认放行了未授权 ASCII 关系" "" || ok "未授权 ASCII 关系被拒"
grep -qa $'\tint\t' "$T/clean.txt" && bad "代码噪声关系 int 被放行" "" || ok "代码噪声关系被拒"

echo "== ③ 合法非中文关系（wd: 内置 / 名单）=="
"$T/c7b2dump" "$SHARD" 100000000 --allow-ascii-rel > "$T/ascii.txt" 2> "$T/ascii.err"
grep -qa '^wd:Q1	wd:P31	wd:Q2$' "$T/ascii.txt" && ok "--allow-ascii-rel 放行 wd:P31" || bad "wd:P31 没放行" "$(cat "$T/ascii.txt")"
grep -qa 'soa_tuple' "$T/ascii.txt" && bad "名单外 soa_tuple 被放行" "" || ok "名单外 ASCII 关系仍被拒"
printf 'soa_tuple\n' > "$T/allow.txt"
"$T/c7b2dump" "$SHARD" 100000000 --allow-ascii-rel --ascii-rel-file "$T/allow.txt" > "$T/ascii2.txt" 2>/dev/null
grep -qa 'soa_tuple' "$T/ascii2.txt" && ok "--ascii-rel-file 放行名单里的 soa_tuple" || bad "名单没生效" "$(cat "$T/ascii2.txt")"
grep -qa $'\tint\t' "$T/ascii2.txt" && bad "噪声关系 int 仍被放行" "" || ok "噪声关系 int 仍被拒"

echo "== ④ 坏字段被拒 =="
grep -qa 'badutf' "$T/ascii2.txt" && bad "非法 UTF-8 被放行" "" || ok "非法 UTF-8 被拒"
grep -qa '^bad2' "$T/ascii2.txt" && bad "含 TAB 字段被放行" "" || ok "含 TAB 字段被拒"
grep -qa '^	' "$T/ascii2.txt" && bad "空主体被放行" "" || ok "空主体被拒"

echo "== ⑤ --keep-code / --records 保留多行代码 =="
"$T/c7b2dump" "$SHARD" 100000000 --keep-code 2>/dev/null > "$T/rec.nul"
python3 - "$T" <<'PY'
import sys, os
T = sys.argv[1]
recs = open(os.path.join(T, "rec.nul"), "rb").read().split(b"\0")
f1 = [r for r in recs if r.startswith(b"frag:f1\t")]
f2 = [r for r in recs if r.startswith(b"frag:f2\t")]
assert f1, "没导出 frag:f1"
assert f1[0] == b"frag:f1\t" + "代码".encode() + b"\tint f1(void) {\n\treturn 1;\n}", repr(f1[0])
assert f2 and f2[0].endswith(b"line2\\"), repr(f2)
print("records ok")
PY
[ $? -eq 0 ] && ok "逻辑记录含续行 TAB、换行与尾反斜杠原样保留" || bad "逻辑记录内容不对" ""

echo "== ⑥ 导出脚本流式去重（FIFO + sort -u / sort -z -u，无 raw 临时文件）=="
grep -qa 'TMP/raw' tools/c7b2_to_triples.sh && bad "脚本仍写无界 raw" "" || ok "脚本不再写无界 raw"
grep -qa 'sort -z -u' tools/c7b2_to_triples.sh && grep -qa 'mkfifo' tools/c7b2_to_triples.sh \
    && ok "脚本用 FIFO + sort -z -u 流式去重" || bad "脚本没走流式去重" ""
mkdir -p "$T/srcdir/shards"
gzip -c "$SHARD" > "$T/srcdir/shards/a.000.c7b2.gz"
cp "$T/srcdir/shards/a.000.c7b2.gz" "$T/srcdir/shards/b.000.c7b2.gz"
TMP="$T/tmp" SORTBUF=16M sh tools/c7b2_to_triples.sh "$T/out.rec" 0 "$T/srcdir" --full > "$T/exp.log" 2> "$T/exp.err"
rc=$?
[ $rc -eq 0 ] && ok "导出脚本退出 0" || bad "导出脚本失败" "$(tail -3 "$T/exp.err")"
python3 - "$T" <<'PY'
import sys, os
T = sys.argv[1]
recs = open(os.path.join(T, "out.rec"), "rb").read().split(b"\0")
recs = [r for r in recs if r]
assert len(recs) == len(set(recs)), "跨片没去重"
assert any(r.startswith(b"wd:Q1\twd:P31\twd:Q2") for r in recs), "wd 关系丢了"
assert any(r.startswith(b"frag:f1\t") and b"\n\treturn 1;" in r for r in recs), "多行代码被拆散"
print("unique", len(recs))
PY
[ $? -eq 0 ] && ok "跨片去重且多行代码未被 sort 打散" || bad "导出结果不对" "$(cat "$T/exp.log")"
grep -qa 'unique=' "$T/exp.log" && ok "导出脚本报 shards/raw/unique" || bad "缺计数行" "$(cat "$T/exp.log")"

echo "== ⑦ ::ingest --records 把多行代码写进图并查回 =="
[ -s model.bin ] || { bad "缺 model.bin" ""; }
cp model.bin "$T/m.bin"
printf '::ingest --records %s/out.rec\n::save %s/after.bin\n::rel frag:f1\n::rel wd:Q1\n::quit\n' "$T" "$T" \
    | "$AIP" --model "$T/m.bin" > "$T/ing.log" 2>&1
grep -qa '写进去 [1-9]' "$T/ing.log" && ok "::ingest --records 写进去了" || bad "导入没写进去" "$(grep -a '导入' "$T/ing.log" | head -1)"
printf '::rel frag:f1\n::quit\n' | "$AIP" --model "$T/after.bin" 2>&1 | grep -qa 'return 1;' \
    && ok "多行代码可查回" || bad "多行代码没查回" ""

echo "== ⑧ 训练收尾护栏 + 显式 --model 继续训练 =="
printf '[原语:对象] 你 好 [原语:分割] [原语:对象] 你 好 [对话:结束]\n' > "$T/tiny.txt"
cp model.bin "$T/guard.bin"
AIP_TRAIN_ABS_MAX_NODES=1 AIP_TRAIN_EMB_MAX_NODES=1 "$AIP" --model "$T/guard.bin" "$T/tiny.txt" --batch --interval 1 --save "$T/guard_out.bin" > "$T/guard.log" 2>&1
grep -qa '跳过 stabilize_abstractions' "$T/guard.log" && ok "AIP_TRAIN_ABS_MAX_NODES 生效" || bad "抽象护栏没生效" "$(grep -a '训练收尾' "$T/guard.log" | head -2)"
grep -qa '跳过 emb' "$T/guard.log" && ok "AIP_TRAIN_EMB_MAX_NODES 生效" || bad "emb 护栏没生效" "$(grep -a '训练收尾' "$T/guard.log" | head -2)"
grep -qa '\[继续训练\] 已加载模型' "$T/guard.log" && ok "显式 --model 触发继续训练" || bad "没从模型继续训练" "$(grep -a '继续训练\|批量训练' "$T/guard.log" | head -2)"
cp model.bin "$T/cont.bin"
"$AIP" --model "$T/cont.bin" "$T/tiny.txt" --batch --interval 1 --save "$T/cont_out.bin" > "$T/cont.log" 2>&1
grep -qa '继续训练.*已加载模型' "$T/cont.log" && ok "小语料也走继续训练" || bad "继续训练日志缺失" ""
sz=$(stat -c %s "$T/cont_out.bin" 2>/dev/null || echo 0)
[ "$sz" -gt 100000 ] && ok "继续训练后模型保留了原图（$sz 字节）" || bad "继续训练后模型太小：$sz" ""

echo ""
if [ "$fail" -ne 0 ]; then echo "FAIL c7b2_export（$pass 过 / $fail 红）"; exit 1; fi
echo "PASS c7b2_export（$pass 过 / 0 红）"
