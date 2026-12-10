#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd); cd "$ROOT"
check(){ spec=$1; in=$2; want=$3; src=tests/v17/gen/$spec.c; python3 tools/v17gen.py --spec "$spec" --out "$src" >/dev/null; out=$(python3 tools/v17lab.py --src "$src" --input "$in" --json); printf '%s\n' "$out" | grep -Fq "\"stdout\": \"$want"; echo "OK $spec"; }
check sum_n '5
' '15\n'
check double_n '21
' '42\n'
check fahrenheit '212
' '100.00\n'
check max3 '3 9 4
' '9\n'
echo 'PASS v17gen (4/4)'
