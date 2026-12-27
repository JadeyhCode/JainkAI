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
# 因果干预与多步规划命令端到端（::sdr causal / ::sdr plan）
out=$(printf '::sdr causal init 4 3\n::sdr causal do 1 1 0101\n::sdr causal do 1 0 0000\n::sdr causal do 1 1 0101\n::sdr causal do 1 0 0000\n::sdr causal do 1 1 0101\n::sdr causal do 1 0 0000\n::sdr causal check 1 1 1\n::sdr causal stats\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'causal init nvar=4 nact=3'
printf '%s\n' "$out" | grep -q 'causal check from=1 to=1 effect=1.000 causal=1'
printf '%s\n' "$out" | grep -q 'causal nvar=4 nact=3 interventions=6'
echo 'PASS sdr_cmd（::sdr causal 干预因果）'
out=$(printf '::sdr plan init 8 4\n::sdr plan learn 0 0 0\n::sdr plan learn 0 1 2\n::sdr plan learn 0 2 4\n::sdr plan learn 0 3 18\n::sdr plan learn 1 0 1\n::sdr plan learn 1 1 3\n::sdr plan learn 1 2 5\n::sdr plan learn 1 3 19\n::sdr plan learn 2 0 13\n::sdr plan learn 2 1 2\n::sdr plan learn 2 2 6\n::sdr plan learn 2 3 a\n::sdr plan learn 3 0 13\n::sdr plan learn 3 1 3\n::sdr plan learn 3 2 7\n::sdr plan learn 3 3 b\n::sdr plan learn 4 0 4\n::sdr plan learn 4 1 6\n::sdr plan learn 4 2 4\n::sdr plan learn 4 3 1c\n::sdr plan learn 5 0 5\n::sdr plan learn 5 1 7\n::sdr plan learn 5 2 5\n::sdr plan learn 5 3 1d\n::sdr plan learn 6 0 7\n::sdr plan learn 6 1 6\n::sdr plan learn 6 2 6\n::sdr plan learn 6 3 e\n::sdr plan learn 7 0 7\n::sdr plan learn 7 1 7\n::sdr plan learn 7 2 7\n::sdr plan learn 7 3 f\n::sdr plan learn 8 0 8\n::sdr plan learn 8 1 a\n::sdr plan learn 8 2 c\n::sdr plan learn 8 3 18\n::sdr plan learn 9 0 9\n::sdr plan learn 9 1 b\n::sdr plan learn 9 2 d\n::sdr plan learn 9 3 19\n::sdr plan learn a 0 1b\n::sdr plan learn a 1 a\n::sdr plan learn a 2 e\n::sdr plan learn a 3 a\n::sdr plan learn b 0 1b\n::sdr plan learn b 1 b\n::sdr plan learn b 2 f\n::sdr plan learn b 3 b\n::sdr plan learn c 0 c\n::sdr plan learn c 1 e\n::sdr plan learn c 2 c\n::sdr plan learn c 3 1c\n::sdr plan learn d 0 d\n::sdr plan learn d 1 f\n::sdr plan learn d 2 d\n::sdr plan learn d 3 1d\n::sdr plan learn e 0 f\n::sdr plan learn e 1 e\n::sdr plan learn e 2 e\n::sdr plan learn e 3 e\n::sdr plan learn f 0 f\n::sdr plan learn f 1 f\n::sdr plan learn f 2 f\n::sdr plan learn f 3 f\n::sdr plan goal 0 9 9 10 0\n::sdr plan goal 0 9 9 10 0 greedy\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'plan init nbits=8 nact=4'
printf '%s\n' "$out" | grep -q 'plan result found=1 mode=model'
printf '%s\n' "$out" | grep -q 'plan result found=0 mode=greedy'
echo 'PASS sdr_cmd（::sdr plan 模型规划 vs 贪心）'

# 多跳中介分解与宏概念自动归纳端到端
out=$(printf '::sdr mediate init 1 1\n::sdr mediate learn 1 1 1\n::sdr mediate learn 1 1 1\n::sdr mediate learn 1 1 1\n::sdr mediate learn 1 1 1\n::sdr mediate learn 1 1 1\n::sdr mediate learn 1 1 1\n::sdr mediate learn 0 0 0\n::sdr mediate learn 0 0 0\n::sdr mediate learn 0 0 0\n::sdr mediate learn 0 0 0\n::sdr mediate learn 0 0 0\n::sdr mediate learn 0 0 0\n::sdr mediate nested 0 1 1 1\n::sdr mediate nested 0 1 1 1\n::sdr mediate nested 0 1 0 0\n::sdr mediate nested 0 1 0 0\n::sdr mediate nested 0 0 1 1\n::sdr mediate nested 0 0 1 1\n::sdr mediate nested 0 0 0 0\n::sdr mediate nested 0 0 0 0\n::sdr mediate decomp 0\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'mediate decomp type=2 best_m=0 TE=1.000 DE=0.000 IE=1.000'
echo 'PASS sdr_cmd（::sdr mediate 完全中介分解）'
out=$(printf '::sdr macro2 init 3 3\n::sdr macro2 traj 0,1,2,3,4,5\n::sdr macro2 traj 0,1,2,3,4,5\n::sdr macro2 traj 0,1,2,3,4,5\n::sdr macro2 stats\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -qE 'macro2 total=[1-9][0-9]* active=[1-9]'
echo 'PASS sdr_cmd（::sdr macro2 自动归纳）'

# 阶段 A/B 新模块命令面端到端：obj / drive / social / ref
out=$(printf '::sdr obj init\n::sdr obj finalize\n::sdr drive init 7 3 1 7 40\n::sdr drive step 1 f0 f0\n::sdr social init 12 8\n::sdr social other 0 1 3\n::sdr social other 0 1 3\n::sdr social other 0 1 3\n::sdr social self 0 1 1\n::sdr social self 0 1 1\n::sdr social self 0 1 1\n::sdr social joint 2 1 0 1\n::sdr social jplan 1 1\n::sdr ref init\n::sdr ref stats\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q '\[sdr\] obj init ok'
printf '%s\n' "$out" | grep -q 'drive step mode=0 goal_mask=0x7 goal_val=0x7'
printf '%s\n' "$out" | grep -qE 'social obs .*other_ok=1 other_pred=0x3'
printf '%s\n' "$out" | grep -q 'social jplan found=1'
printf '%s\n' "$out" | grep -q '\[sdr\] ref init ok'
echo 'PASS sdr_cmd（obj/drive/social/ref 命令面）'

# 联合自主闭环命令 ::sdr auto 端到端
out=$(printf '::sdr auto init 17\n::sdr auto run 2400\n::sdr auto init 18\n::sdr auto ablate 1 0 0 0\n::sdr auto run 400\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -qE 'auto run done shutdown=0 .*chest=1.*coop=1'
printf '%s\n' "$out" | grep -qE 'auto run done shutdown=1 '
echo 'PASS sdr_cmd（::sdr auto 联合自主闭环与内稳态消融）'

# 漂移压力测试命令 ::sdr drift 端到端
out=$(printf '::sdr drift run 257\n::sdr drift ablate 257\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -qE 'drift run done alive=1 steps=[0-9]+ charge_recover=[1-9][0-9]+ doors_reopen=[2-9]'
printf '%s\n' "$out" | grep -qE 'drift ablate done alive=1 steps=[0-9]+ charge_recover=0 doors_reopen=0 coop_rebind=0'
echo 'PASS sdr_cmd（::sdr drift 环境漂移适应与消融）'

# 经典符号逻辑学习命令 ::sdr sym demo 端到端
out=$(printf '::sdr sym demo\n::quit\n' | "$BIN" --model model.bin 2>&1)
printf '%s\n' "$out" | grep -q 'sym demo learned_rules=[1-9]'
printf '%s\n' "$out" | grep -q 'sym demo plan found=1'
printf '%s\n' "$out" | grep -q 'sym demo done ok=1'
echo 'PASS sdr_cmd（::sdr sym 自主归纳规则与符号规划演示）'
# 阶段 A/B/C 新命令面
for sub in exp xfer ongoing; do
    out=$(printf '::sdr sym %s\n::quit\n' "$sub" | "$BIN" --model model.bin 2>&1)
    printf '%s\n' "$out" | grep -q "sym $sub done ok=1"
done
echo 'PASS sdr_cmd（::sdr sym exp/xfer/ongoing 阶段 A/B/C 命令面）'
# 第五至七层命令面
for sub in concept meta knowledge; do
    out=$(printf '::sdr sym %s\n::quit\n' "$sub" | "$BIN" --model model.bin 2>&1)
    printf '%s\n' "$out" | grep -q "sym $sub done ok=1"
done
echo 'PASS sdr_cmd（::sdr sym concept/meta/knowledge 第五至七层命令面）'

