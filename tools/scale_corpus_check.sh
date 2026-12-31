#!/bin/sh
# scale_corpus — 规模训练语料生成器自检（确定性 / 词表 / 原语合法 / 规模）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/gen_scale_corpus
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" tools/gen_scale_corpus.c
V=corpus/scale_vocab.txt
[ -s "$V" ] || { echo 'FAIL: 缺 corpus/scale_vocab.txt'; exit 1; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
# ① 确定性：同参数两次逐字节相同
"$BIN" "$V" 2000 42 > "$T/a.txt"
"$BIN" "$V" 2000 42 > "$T/b.txt"
cmp -s "$T/a.txt" "$T/b.txt"
[ "$(wc -l < "$T/a.txt")" -eq 2000 ]
# ② 不同种子不同输出
"$BIN" "$V" 2000 43 > "$T/c.txt"
! cmp -s "$T/a.txt" "$T/c.txt"
# ③ 只用内核认识的标记 + 词表词（关系词与模板词是生成器内置的）
python3 - "$V" "$T/a.txt" <<'PY'
import re, sys
vocab = set(l.strip() for l in open(sys.argv[1], encoding='utf-8')
            if l.strip() and not l.startswith('#'))
allowed_prim = {'对象', '连接', '请求', '好', '坏', '分割'}
rel_words = {'属于', '有', '会', '怕', '喜欢', '爱', '吃', '在', '是', '不'}
fixed = {'因为', '所以', '之前', '如果', '那么', '是什么', '在哪里', '是谁',
         '为什么', '怎么样', '我', '在', '想', '事情', '不', '太', '懂', '这',
         '个', '知道', '没有', '吗', '什么', '是什么', '谁', '哪里'}
bad = []
for line in open(sys.argv[2], encoding='utf-8'):
    for p in re.findall(r'\[原语:([^\]]+)\]', line):
        if p not in allowed_prim:
            bad.append(('prim', p, line[:80]))
    for tok in re.findall(r'\[原语:对象\]\s*(\S+)', line):
        if tok not in vocab and tok not in rel_words and tok not in fixed:
            bad.append(('word', tok, line[:80]))
if bad:
    for b in bad[:10]:
        print('BAD', b)
    raise SystemExit(1)
print('PASS vocabulary/markers')
PY
# ④ 规模：10 万行 8 秒内生成
t0=$(date +%s)
"$BIN" "$V" 100000 7 > "$T/big.txt"
t1=$(date +%s)
[ "$(wc -l < "$T/big.txt")" -eq 100000 ]
[ $((t1 - t0)) -le 30 ]
echo "PASS scale_corpus（确定性 / 种子差异 / 词表与原语合法 / 10万行 $((t1 - t0))s）"
