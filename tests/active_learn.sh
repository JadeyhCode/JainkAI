#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -f "$tmp/check" "$tmp/out" "$tmp/state" "$tmp/bad" "$tmp/next"; rmdir "$tmp"' EXIT
gcc -std=c11 -Wall -Wextra -Werror -Wpedantic -O2 tools/active_learn_test.c -o "$tmp/check"
"$tmp/check" > "$tmp/out"
for result in 'one predict=+ live=1' 'two predict=unknown live=2' 'one predict=conflict live=0' \
              'one predict=- live=1' 'one live=2 status=query mask=0 yes=1' 'status=missing'; do
    grep -Fq "$result" "$tmp/out"
done
grep -E '^(tasks=|composition:)' "$tmp/out"
bin=${AIP_ACTIVE_BIN:-./build_aip}
session() {
    printf '%s\n' "$@" '::quit' | "$bin" --model model.bin > "$tmp/out"
}
session '::glearn active compose rule 3' '::glearn active teach rule 0 -' \
    '::glearn active teach rule 1 +' '::glearn active teach rule 2 +' \
    '::glearn active teach rule 3 -' "::glearn active save rule $tmp/state" \
    '::glearn active teach rule 2 -' "::glearn active save rule $tmp/state"
grep -Fq 'active=rule status=saved' "$tmp/out"
grep -Fq 'active=rule status=save_error' "$tmp/out"
printf 'IL1 rule 3 1\n-++-' > "$tmp/bad"
session "::glearn active load rule $tmp/bad" "::glearn active load other $tmp/state" \
    "::glearn active load rule $tmp/state" '::glearn active predict rule 6' \
    '::glearn active teach rule 2 -' "::glearn active load rule $tmp/state" \
    "::glearn active save rule $tmp/next"
[ "$(grep -Fc 'active status=load_error' "$tmp/out")" -eq 2 ]
grep -Fq 'active=rule live=1 status=identified form=or' "$tmp/out"
grep -Fq 'active=rule predict=+ live=1' "$tmp/out"
grep -Fq 'active status=exists' "$tmp/out"
session "::glearn active load rule $tmp/next" '::glearn active predict rule 6'
grep -Fq 'active=rule predict=- live=1' "$tmp/out"
echo 'PASS active_learn'
