#!/bin/sh
# v0.15 可断点续跑门禁：每批跑剩余套件，把 rc 存到 _t/gatev15/rc。
# 进程被收走也没关系：下次从剩余套件继续。
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT" || exit 2
STATE="$ROOT/_t/gatev15"
mkdir -p "$STATE/rc"
awk -F'|' '!/^[[:space:]]*#/ && NF>0 {print $1}' tests/suites.txt | sort > "$STATE/all.txt"
pass=0; fail=0; done_n=0
for round in $(seq 1 30); do
    : > "$STATE/missing.txt"
    while read -r s; do [ -f "$STATE/rc/$s.rc" ] || printf '%s\n' "$s" >> "$STATE/missing.txt"; done < "$STATE/all.txt"
    done_n=$(find "$STATE/rc" -name '*.rc' | wc -l | tr -d ' ')
    echo "=== round $round done=$done_n pass=$pass fail=$fail"
    [ "$done_n" -ge "$(wc -l < "$STATE/all.txt")" ] && break
    batch=$(head -40 "$STATE/missing.txt" | tr '\n' ' ')
    rm -rf _t/par/.lock
    SUITES="$batch" JOBS=24 timeout 580 sh tests/all.sh > "$STATE/batch-$round.log" 2>&1
    rc=$?
    cp _t/par/*.rc "$STATE/rc/" 2>/dev/null || true
    echo "batch=$round rc=$rc" >> "$STATE/status.txt"
done
fail=$(find "$STATE/rc" -name '*.rc' -exec sh -c 'read a b < "$1"; [ "$a" = 0 ] || echo x' _ {} \; 2>/dev/null | wc -l | tr -d ' ')
echo "=== final done=$(find "$STATE/rc" -name '*.rc' | wc -l | tr -d ' ')/$(wc -l < "$STATE/all.txt") failish=$fail" | tee "$STATE/final.txt"
