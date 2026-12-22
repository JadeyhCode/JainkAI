#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -f "$tmp/check" "$tmp/out"; rmdir "$tmp"' EXIT
gcc -std=c11 -Wall -Wextra -Werror -Wpedantic -O2 tools/active_learn_test.c -o "$tmp/check"
"$tmp/check" > "$tmp/out"
for result in 'one predict=+ live=1' 'two predict=unknown live=2' 'one predict=conflict live=0' \
              'one predict=- live=1' 'one live=2 status=query mask=0 yes=1' 'status=missing'; do
    grep -Fq "$result" "$tmp/out"
done
grep '^tasks=' "$tmp/out"
echo 'PASS active_learn'
