#!/bin/sh
# v0.17pre ::sdr 命令端到端（真实二进制）
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/sdr_cmd_bin
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" main.c -lm
out=$(printf '::sdr stats\n::sdr learn cat animal\n::sdr recall cat\n::sdr bind cat dog\n::sdr teach a b\n::sdr predict a\n::sdr concepts\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q '\[sdr\] dim=8192 active=163'
printf '%s\n' "$out" | grep -q 'learn=cat->animal updates=1'
printf '%s\n' "$out" | grep -q 'recall=cat active=64'
printf '%s\n' "$out" | grep -q 'bind=cat+dog active=163'
printf '%s\n' "$out" | grep -q 'teach=a->b updates=2 concepts=1'
printf '%s\n' "$out" | grep -q 'predict=a active=64'
echo 'PASS sdr_cmd（::sdr encode/bind/learn/recall/concepts/stats）'
# 跨进程保存/加载：第二个进程加载后仍能召回
out=$(printf '::sdr learn cat animal\n::sdr save /tmp/sdr_cmd_state.bin\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'save=/tmp/sdr_cmd_state.bin rows=163'
out=$(printf '::sdr load /tmp/sdr_cmd_state.bin\n::sdr recall cat\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'load=/tmp/sdr_cmd_state.bin rows=163'
printf '%s\n' "$out" | grep -q 'recall=cat active=64'
rm -f /tmp/sdr_cmd_state.bin
echo 'PASS sdr_cmd（跨进程 save/load 后召回）'
# 旧 active 接口也可使用新的 SDR 主体
out=$(printf '::glearn active sdrteach cat animal\n::glearn active sdrpredict cat\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'sdrteach=cat->animal updates=1 concepts=1'
printf '%s\n' "$out" | grep -q 'sdrpredict=cat active=64'
echo 'PASS sdr_cmd（::glearn active sdrteach/sdrpredict）'
# ::sdr seq：第一次 0.5，第二次 1.0（跨命令累积学习）
out=$(printf '::sdr seq a b c d a b c d a b c d\n::sdr seq a b c d a b c d a b c d\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'seq tokens=8 accuracy=0.500'
printf '%s\n' "$out" | grep -q 'seq tokens=8 accuracy=1.000'
echo 'PASS sdr_cmd（::sdr seq 流式序列学习）'
# am2 后端可切换，与 am 并存
out=$(printf '::sdr backend am2\n::sdr learn cat animal\n::sdr recall cat\n::sdr backend am\n::sdr recall cat\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'backend=am2 entries=0'
printf '%s\n' "$out" | grep -q 'recall=cat active=163'
printf '%s\n' "$out" | grep -q 'backend=am'
echo 'PASS sdr_cmd（backend am2/am 可切换）'
# am2 稀疏保存/加载
out=$(printf '::sdr backend am2\n::sdr teach cat animal\n::sdr save /tmp/sdr_am2_state.bin\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'save=/tmp/sdr_am2_state.bin ok'
out=$(printf '::sdr backend am2\n::sdr load /tmp/sdr_am2_state.bin\n::sdr predict cat\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'load=/tmp/sdr_am2_state.bin ok'
printf '%s\n' "$out" | grep -q 'predict=cat active=163'
rm -f /tmp/sdr_am2_state.bin
echo 'PASS sdr_cmd（am2 稀疏 save/load）'
# 逻辑核心：::sdr logic 端到端（语言无关）
out=$(printf '::sdr logic rule parent(?x,?y) & parent(?y,?z) => grandparent(?x,?z)\n::sdr logic fact parent(tom,bob) & parent(bob,ann)\n::sdr logic derive grandparent(tom,ann)\n::sdr logic derive grandparent(tom,zzz)\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'logic rule id=0 premises=2 head=grandparent'
printf '%s\n' "$out" | grep -q 'logic derive=grandparent(tom,ann) derived=1 rule=0'
printf '%s\n' "$out" | grep -q 'logic derive=none'
echo 'PASS sdr_cmd（::sdr logic 规则/事实/推理）'
# 语言输出层：::sdr lang（逻辑结论 -> 句子，无模板退回逻辑写法）
out=$(printf '::sdr lang teach grandparent {1} 是 {2} 的祖父\n::sdr logic rule parent(?x,?y) & parent(?y,?z) => grandparent(?x,?z)\n::sdr logic fact parent(tom,bob) & parent(bob,ann)\n::sdr logic derive grandparent(tom,ann)\n::sdr lang say grandparent(tom,ann)\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'lang teach=grandparent id=0'
printf '%s\n' "$out" | grep -q 'logic derive=grandparent(tom,ann)'
printf '%s\n' "$out" | grep -q 'say=tom 是 ann 的祖父 template=1'
echo 'PASS sdr_cmd（::sdr lang 逻辑结论输出层）'
# 逻辑库跨进程保存/加载
out=$(printf '::sdr logic rule parent(?x,?y) & parent(?y,?z) => grandparent(?x,?z)\n::sdr logic fact parent(tom,bob) & parent(bob,ann)\n::sdr logicsave /tmp/sdr_logic_state.txt\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'logicsave=/tmp/sdr_logic_state.txt ok rules=1 facts=2'
out=$(printf '::sdr logicload /tmp/sdr_logic_state.txt\n::sdr logic derive grandparent(tom,ann)\n::sdr logic stats\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'logicload=/tmp/sdr_logic_state.txt ok'
printf '%s\n' "$out" | grep -q 'logic derive=grandparent(tom,ann)'
rm -f /tmp/sdr_logic_state.txt
echo 'PASS sdr_cmd（logic 跨进程 save/load）'
# 从实例归纳规则（反合一）
out=$(printf '::sdr logic induce parent(tom,bob) & parent(bob,ann) => grandparent(tom,ann) ; parent(a,b) & parent(b,c) => grandparent(a,c)\n::sdr logic derive grandparent(x,y)\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'logic induce id=0 rule=parent(?g0,?g1) & parent(?g1,?g2) => grandparent(?g0,?g2)'
echo 'PASS sdr_cmd（::sdr logic induce 归纳）'
# 逻辑查询枚举全部解
out=$(printf '::sdr logic rule parent(?x,?y) & parent(?y,?z) => grandparent(?x,?z)\n::sdr logic fact parent(tom,bob) & parent(bob,ann) & parent(ann,lee)\n::sdr logic findall grandparent(?who,ann)\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'logic findall n=1'
printf '%s\n' "$out" | grep -q 'logic solution 0 ?who=tom'
echo 'PASS sdr_cmd（::sdr logic findall）'
# 一致性检查
out=$(printf '::sdr logic fact parent(tom,bob) & ~parent(tom,bob)\n::sdr logic check\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'logic check conflicts=1'
printf '%s\n' "$out" | grep -q 'logic conflict parent(tom,bob)'
echo 'PASS sdr_cmd（::sdr logic check 矛盾检出）'
# 联想召回驱动推理（entail）
out=$(printf '::sdr entail learn parent(?x,?y) & parent(?y,?z) => grandparent(?x,?z)\n::sdr entail learn parent(?x,?y) & parent(?y,?z) => cousin(?x,?z)\n::sdr entail derive parent(tom,bob) & parent(bob,ann)\n::sdr entail stats\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'entail derive=grandparent(tom,ann)'
printf '%s\n' "$out" | grep -q 'entail derive=cousin(tom,ann)'
printf '%s\n' "$out" | grep -q 'calls=1 recalled=2 verified=2'
echo 'PASS sdr_cmd（::sdr entail 联想召回驱动）'
# 增量推理引擎（sdr_index.h）端到端编译与运行
out=$(printf '::sdr entail learn edge(?x,?y) => reach(?x,?y)\n::sdr entail learn edge(?x,?y) & reach(?y,?z) => reach(?x,?z)\n::sdr entail derive reach(p0,p1)\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'entail derive=none'
echo 'PASS sdr_cmd（尚无事实时不猜测）'
# 无标签自主发现 + 概念提升 + 动态学习（真实二进制端到端）
out=$(printf '::sdr discover observe R1(a,b) R1(b,c) R2(a,c) R7(b)\n::sdr discover observe R1(d,e) R1(e,f) R2(d,f) R8(d)\n::sdr discover observe R1(g,h) R1(h,i) R2(g,i) R7(i)\n::sdr discover build\n::sdr discover list\n::sdr discover observe R1(p,q) R1(q,r) R2(p,r)\n::sdr discover verify\n::sdr discover concepts\n::sdr discover stats\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'discover observe=ok id=0 windows=1'
printf '%s\n' "$out" | grep -q 'discover build created='
printf '%s\n' "$out" | grep -q 'R1(?g0,?g1) & R1(?g1,?g2) => R2(?g0,?g2)'
printf '%s\n' "$out" | grep -q 'discover verify changed='
printf '%s\n' "$out" | grep -q 'discover concepts promoted='
printf '%s\n' "$out" | grep -q 'discover windows=4 hypotheses='
echo 'PASS sdr_cmd（::sdr discover 无标签发现 + 概念提升）'
out=$(printf '::sdr dynamics learn at(A,x) & color(A,red) ; move(A,x,y) ; +at(A,y) ; -at(A,x)\n::sdr dynamics learn at(B,p) & color(B,blue) ; move(B,p,q) ; +at(B,q) ; -at(B,p)\n::sdr dynamics predict at(E,m) & color(E,green) ; move(E,m,n) ; +at(E,n) ; -at(E,m)\n::sdr dynamics predict at(E,m) & color(E,green) ; jump(E) ; +at(E,n) ; -at(E,m)\n::sdr dynamics stats\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'dynamics learn=ok id=0 events=1'
printf '%s\n' "$out" | grep -q 'dynamics predict=1.000'
printf '%s\n' "$out" | grep -q 'dynamics predict=0.000'
printf '%s\n' "$out" | grep -q 'dynamics events=2 entries=1 predictions=2 hits=1'
echo 'PASS sdr_cmd（::sdr dynamics 未见初态预测）'
