#!/bin/sh
# aip_server — 本地 OpenAI 兼容服务端端到端（--serve <port>）
# 覆盖：models / chat / 文件输入 / 长文检索 / tools 白名单 / tool_calls / agent 循环 / 流式 / 404
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
BIN=${TMPDIR:-/tmp}/aip_server_bin
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -o "$BIN" main.c -lm
PORT=18093
"$BIN" --model model.bin --serve "$PORT" > /tmp/aip_server_check.log 2>&1 &
SRV=$!
trap 'kill "$SRV" 2>/dev/null || true' EXIT
i=0
while [ $i -lt 40 ]; do
  if curl -s "http://127.0.0.1:$PORT/v1/models" > /tmp/aip_server_models.json 2>/dev/null; then break; fi
  i=$((i+1)); sleep 0.25
done
grep -q '"object":"list"' /tmp/aip_server_models.json
grep -q 'tlndbcompleter-' /tmp/aip_server_models.json
# chat completions
curl -s -X POST "http://127.0.0.1:$PORT/v1/chat/completions" \
  -H 'Content-Type: application/json' \
  -d '{"model":"x","messages":[{"role":"user","content":"猫 属于 动物 吗"}]}' > /tmp/aip_server_chat.json
grep -q '"object":"chat.completion"' /tmp/aip_server_chat.json
grep -q '猫' /tmp/aip_server_chat.json
# read-only tool endpoint
curl -s -X POST "http://127.0.0.1:$PORT/v1/tools/execute" \
  -H 'Content-Type: application/json' \
  -d '{"name":"sym","arguments":"active"}' > /tmp/aip_server_tool.json
grep -q '"name":"sym"' /tmp/aip_server_tool.json
grep -q '活跃符号' /tmp/aip_server_tool.json
# write tool must be rejected
curl -s -X POST "http://127.0.0.1:$PORT/v1/tools/execute" \
  -H 'Content-Type: application/json' \
  -d '{"name":"sym","arguments":"write on"}' > /tmp/aip_server_tool2.json
grep -q 'only read-only subcommands' /tmp/aip_server_tool2.json
# 文件输入：上传后提问，陈述行进图
curl -s -X POST "http://127.0.0.1:$PORT/v1/files" \
  -H 'Content-Type: application/json' \
  -d '{"name":"facts.txt","content":"鸭嘴兽 属于 哺乳动物\n企鹅 会 游泳"}' > /tmp/aip_server_file.json
grep -q '"id":"facts.txt"' /tmp/aip_server_file.json
curl -s -X POST "http://127.0.0.1:$PORT/v1/chat/completions" \
  -H 'Content-Type: application/json' \
  -d '{"model":"x","messages":[{"role":"user","content":"鸭嘴兽 属于 哺乳动物 吗"}],"files":["facts.txt"]}' > /tmp/aip_server_filechat.json
grep -q '鸭嘴兽' /tmp/aip_server_filechat.json
grep -q '哺乳动物' /tmp/aip_server_filechat.json
# content 数组里的 file 引用（OpenAI multimodal 形态）
curl -s -X POST "http://127.0.0.1:$PORT/v1/chat/completions" \
  -H 'Content-Type: application/json' \
  -d '{"model":"x","messages":[{"role":"user","content":[{"type":"text","text":"企鹅 会 游泳 吗"},{"type":"file","file":{"filename":"facts.txt"}}]}]}' > /tmp/aip_server_contentarr.json
grep -q '企鹅' /tmp/aip_server_contentarr.json
grep -q '游泳' /tmp/aip_server_contentarr.json
# base64 上传（data 字段）也走同一条路
python3 - "$PORT" <<'PYB64'
import base64, json, sys, urllib.request
port = sys.argv[1]
base = f"http://127.0.0.1:{port}"
def post(path, obj):
    req = urllib.request.Request(base + path, data=json.dumps(obj).encode(),
                                 headers={'Content-Type': 'application/json'})
    return json.loads(urllib.request.urlopen(req, timeout=120).read())
r = post('/v1/files', {'name': 'b64.txt', 'data': base64.b64encode('袋熊 属于 哺乳动物\n'.encode()).decode()})
assert r['id'] == 'b64.txt', r
c = post('/v1/chat/completions', {'model': 'x',
    'messages': [{'role': 'user', 'content': '袋熊 属于 哺乳动物 吗'}], 'files': ['b64.txt']})['choices'][0]['message']['content']
assert '袋熊' in c and '哺乳动物' in c, c
print('PASS base64 file upload:', c[:40])
PYB64
# 路径穿越必须被拒绝
curl -s -X POST "http://127.0.0.1:$PORT/v1/files" \
  -H 'Content-Type: application/json' \
  -d '{"name":"evil.txt","path":"../../etc/passwd"}' > /tmp/aip_server_filebad.json
grep -q 'path must be relative' /tmp/aip_server_filebad.json
# OpenAI tools：显式 TOOL_CALL 返回 tool_calls；未授权工具返回 400
curl -s -X POST "http://127.0.0.1:$PORT/v1/chat/completions" \
  -H 'Content-Type: application/json' \
  -d '{"model":"x","messages":[{"role":"user","content":"TOOL_CALL rel 猫 属于 动物 吗"}],"tools":[{"type":"function","function":{"name":"rel","parameters":{}}}]}' > /tmp/aip_server_tc.json
grep -q '"tool_calls"' /tmp/aip_server_tc.json
grep -q '"name":"rel"' /tmp/aip_server_tc.json
code=$(curl -s -o /tmp/aip_server_tc_bad.json -w '%{http_code}' -X POST "http://127.0.0.1:$PORT/v1/chat/completions" \
  -H 'Content-Type: application/json' \
  -d '{"model":"x","messages":[{"role":"user","content":"TOOL_CALL exec ls"}],"tools":[{"type":"function","function":{"name":"rel"}}]}')
[ "$code" = "400" ]
grep -q 'not allowed' /tmp/aip_server_tc_bad.json
# 标准工具回合：role=tool 的结果当学习材料
curl -s -X POST "http://127.0.0.1:$PORT/v1/chat/completions" \
  -H 'Content-Type: application/json' \
  -d '{"model":"x","messages":[{"role":"user","content":"树懒 属于 哺乳动物 吗"},{"role":"tool","content":"树懒 属于 哺乳动物"}]}' > /tmp/aip_server_toolturn.json
grep -q '树懒' /tmp/aip_server_toolturn.json
# 代理循环：任务带工具指令 → 执行 → 回灌 → 回答
curl -s -X POST "http://127.0.0.1:$PORT/v1/agent/run" \
  -H 'Content-Type: application/json' \
  -d '{"task":"TOOL_CALL read_file _t/srv_files/facts.txt\n鸭嘴兽 属于 哺乳动物 吗","max_turns":3}' > /tmp/aip_server_agent.json
grep -q '"answer"' /tmp/aip_server_agent.json
grep -q '鸭嘴兽' /tmp/aip_server_agent.json
grep -q 'TOOL_CALL read_file' /tmp/aip_server_agent.json
# 长文：200 行无关文本 + 末尾事实，检索后仍能答
python3 - "$PORT" <<'PY'
import json, sys, urllib.request
port = sys.argv[1]
base = f"http://127.0.0.1:{port}"
def post(path, obj):
    req = urllib.request.Request(base + path, data=json.dumps(obj).encode(),
                                 headers={'Content-Type': 'application/json'})
    return json.loads(urllib.request.urlopen(req, timeout=120).read())
# 用前文未出现过的实体做长文检索，避免被其他用例提前教过
content = "\n".join([f"这是第{i}行无关的说明文字，内容只是填充。" for i in range(200)] + ["水獭 属于 哺乳动物"])
post('/v1/files', {'name': 'long.txt', 'content': content})
r0 = post('/v1/chat/completions', {'model': 'x',
    'messages': [{'role': 'user', 'content': '水獭 属于 哺乳动物 吗'}]})
c0 = r0['choices'][0]['message']['content']
assert '水獭' not in c0 or '不' in c0 or '没' in c0, c0
r = post('/v1/chat/completions', {'model': 'x',
    'messages': [{'role': 'user', 'content': '水獭 属于 哺乳动物 吗'}], 'files': ['long.txt']})
c = r['choices'][0]['message']['content']
assert '水獭' in c and '哺乳动物' in c, c
print('PASS long-context retrieval:', c[:40])
PY
# 工具消融：同一问题，不带工具指令答不出，带工具指令（读未见文件）能答
python3 - "$PORT" <<'PYABL'
import json, sys, urllib.request
port = sys.argv[1]
base = f"http://127.0.0.1:{port}"
def post(path, obj):
    req = urllib.request.Request(base + path, data=json.dumps(obj).encode(),
                                 headers={'Content-Type': 'application/json'})
    return json.loads(urllib.request.urlopen(req, timeout=120).read())
open('_t/srv_files/ablation.txt', 'w').write('穿山甲 属于 哺乳动物\n')
r0 = post('/v1/agent/run', {'task': '穿山甲 属于 哺乳动物 吗', 'max_turns': 2})
a0 = r0['answer']
assert '穿山甲' not in a0 or '不' in a0 or '没' in a0, a0
r1 = post('/v1/agent/run', {'task': 'TOOL_CALL read_file _t/srv_files/ablation.txt\n穿山甲 属于 哺乳动物 吗', 'max_turns': 3})
a1 = r1['answer']
assert '穿山甲' in a1 and '哺乳动物' in a1, a1
assert 'TOOL_CALL read_file' in r1['trajectory'], r1['trajectory']
print('PASS tool ablation:', a0[:30], '=>', a1[:30])
PYABL
# 流式 SSE
curl -s -N -X POST "http://127.0.0.1:$PORT/v1/chat/completions" \
  -H 'Content-Type: application/json' \
  -d '{"model":"x","messages":[{"role":"user","content":"猫 属于 动物 吗"}],"stream":true}' > /tmp/aip_server_sse.txt
grep -q 'data: ' /tmp/aip_server_sse.txt
grep -q '\[DONE\]' /tmp/aip_server_sse.txt
# 404
code=$(curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:$PORT/nope")
[ "$code" = "404" ]
echo 'PASS aip_server（--serve：models / chat / files / longctx / tools / tool_calls / agent / SSE / 404）'
# —— 真实执行器（--exec）——
# 默认（未 --exec）必须拒绝
curl -s -X POST "http://127.0.0.1:$PORT/v1/tools/execute" \
  -H 'Content-Type: application/json' \
  -d '{"name":"shell","arguments":"echo hi"}' > /tmp/aip_server_exec_off.json
grep -q 'exec disabled' /tmp/aip_server_exec_off.json
# 另起一个 --exec 服务
PORT2=18094
"$BIN" --model model.bin --serve "$PORT2" --exec > /tmp/aip_server_check_exec.log 2>&1 &
SRV2=$!
trap 'kill "$SRV2" 2>/dev/null || true; kill "$SRV" 2>/dev/null || true' EXIT
j=0
while [ $j -lt 40 ]; do
  if curl -s "http://127.0.0.1:$PORT2/v1/models" > /dev/null 2>&1; then break; fi
  j=$((j+1)); sleep 0.25
done
# shell
curl -s -X POST "http://127.0.0.1:$PORT2/v1/tools/execute" \
  -H 'Content-Type: application/json' \
  -d '{"name":"shell","arguments":"echo hello-exec"}' > /tmp/aip_server_exec_shell.json
grep -q 'hello-exec' /tmp/aip_server_exec_shell.json
grep -q 'exit code 0' /tmp/aip_server_exec_shell.json
# write_file + compile + run
curl -s -X POST "http://127.0.0.1:$PORT2/v1/tools/execute" \
  -H 'Content-Type: application/json' \
  -d '{"name":"write_file","arguments":"t.c\n#include <stdio.h>\nint main(void){puts(\"from-exec\");return 0;}\n"}' > /tmp/aip_server_exec_write.json
grep -q '"output"' /tmp/aip_server_exec_write.json
curl -s -X POST "http://127.0.0.1:$PORT2/v1/tools/execute" \
  -H 'Content-Type: application/json' \
  -d '{"name":"compile","arguments":"t.c t.bin"}' > /tmp/aip_server_exec_compile.json
grep -q 'exit code 0' /tmp/aip_server_exec_compile.json
curl -s -X POST "http://127.0.0.1:$PORT2/v1/tools/execute" \
  -H 'Content-Type: application/json' \
  -d '{"name":"shell","arguments":"./t.bin"}' > /tmp/aip_server_exec_run.json
grep -q 'from-exec' /tmp/aip_server_exec_run.json
# 超时：sleep 被 10s 上限截断太慢，这里用 exec 的默认 10s 不测；测非零退出码
curl -s -X POST "http://127.0.0.1:$PORT2/v1/tools/execute" \
  -H 'Content-Type: application/json' \
  -d '{"name":"shell","arguments":"exit 3"}' > /tmp/aip_server_exec_exit.json
grep -q 'exit code 3' /tmp/aip_server_exec_exit.json
# 代理循环里用 shell：读文件内容再答
printf '树懒 属于 哺乳动物\n' > _t/srv_files/shellfacts.txt
curl -s -X POST "http://127.0.0.1:$PORT2/v1/agent/run" \
  -H 'Content-Type: application/json' \
  -d '{"task":"TOOL_CALL shell cat ../srv_files/shellfacts.txt\n树懒 属于 哺乳动物 吗","max_turns":3}' > /tmp/aip_server_exec_agent.json
grep -q 'TOOL_CALL shell' /tmp/aip_server_exec_agent.json
grep -q '树懒' /tmp/aip_server_exec_agent.json
echo 'PASS aip_server exec（--exec：shell / write_file / compile / 非零退出 / 代理循环；未 --exec 时拒绝）'
