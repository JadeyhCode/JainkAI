#!/bin/sh
# aip_server — 本地 OpenAI 兼容服务端端到端（--serve <port>）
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
# 404
code=$(curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:$PORT/nope")
[ "$code" = "404" ]
echo 'PASS aip_server（--serve：models / chat/completions / tools 只读白名单 / 404）'
