#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -f "$tmp/check" "$tmp/out" "$tmp/state" "$tmp/bad" "$tmp/next" "$tmp/history" "$tmp/revised" "$tmp/concept" "$tmp/feature"; rmdir "$tmp"' EXIT
gcc -std=c11 -Wall -Wextra -Werror -Wpedantic -O2 tools/active_learn_test.c -o "$tmp/check"
"$tmp/check" > "$tmp/out"
for result in 'one predict=+ live=1' 'two predict=unknown live=2' 'one predict=conflict live=0' \
              'one predict=- live=1' 'one live=2 status=query mask=0 yes=1' 'status=missing'; do
    grep -Fq "$result" "$tmp/out"
done
grep -E '^(tasks=|composition:|transfer cold|auto match|drift mode|plan tasks|compare states|concept cases|discovery cases|invent cases|concept registry)' "$tmp/out"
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
session "::glearn active load rule $tmp/next" '::glearn active predict rule 6' \
    '::glearn active new target 3' '::glearn active transfer target rule' \
    '::glearn active predict target 6' '::glearn active drop rule' \
    '::glearn active teach target 6 +' '::glearn active teach target 6 ?' \
    '::glearn active transfer target -' '::glearn active transfer target target'
grep -Fq 'active=rule predict=- live=1' "$tmp/out"
grep -Fq 'active=target predict=unknown live=18' "$tmp/out"
[ "$(grep -Fc 'prior=consistent' "$tmp/out")" -eq 2 ]
grep -Fq 'prior=rejected' "$tmp/out"
grep -Fq 'status=incompatible' "$tmp/out"
session '::glearn active new a 2' '::glearn active teach a 0 -' \
    '::glearn active teach a 1 +' '::glearn active teach a 3 +' \
    '::glearn active new b 2' '::glearn active teach b 0 -' \
    '::glearn active teach b 2 +' '::glearn active teach b 3 +' \
    '::glearn active new c 2' '::glearn active auto c' \
    '::glearn active teach c 0 -' '::glearn active teach c 1 +' \
    '::glearn active predict c 3' '::glearn active teach c 1 -' \
    '::glearn active cautious c' '::glearn active drop b' '::glearn active ask c' \
    '::glearn active transfer c -' '::glearn active ask c'
grep -Fq 'prior=consistent auto=b mode=cautious' "$tmp/out"
[ "$(grep -Fc 'mode=cautious' "$tmp/out")" -eq 2 ]
grep -Fq 'auto=ambiguous' "$tmp/out"
grep -q 'prior=consistent auto=a$' "$tmp/out"
grep -q 'prior=consistent auto=b$' "$tmp/out"
grep -Fq 'active=c predict=unknown' "$tmp/out"
[ "$(grep -Fc 'auto=none' "$tmp/out")" -eq 2 ]
session "::glearn active load rule $tmp/next" '::glearn active new stream 3' \
    '::glearn active adapt stream' '::glearn active teach stream 0 -' \
    '::glearn active predict stream 6' '::glearn active teach stream 6 +'
grep -Fq 'auto=rule mode=adapt policy=cautious' "$tmp/out"
grep -Fq 'active=stream predict=unknown' "$tmp/out"
[ "$(grep -Fc 'mode=adapt policy=independent' "$tmp/out")" -eq 2 ]
# Reuse the temporary paths. Old IL1 contains only labels (x0).
printf 'IL1 src 2 0\n-+-+\nEND\n' > "$tmp/bad"
session "::glearn active load src $tmp/bad" \
    '::glearn active new t 2' '::glearn active adapt t' '::glearn active teach t 0 -' '::glearn active teach t 1 +' '::glearn active drop t' \
    '::glearn active new t 2' '::glearn active adapt t' '::glearn active teach t 0 -' '::glearn active teach t 1 +' '::glearn active drop t' \
    '::glearn active new t 2' '::glearn active adapt t' '::glearn active teach t 0 -' '::glearn active teach t 1 +' '::glearn active drop t' \
    "::glearn active save src $tmp/history"
grep -Fxq 'TRUST ?????HHH' "$tmp/history"
printf 'IL2 src 2 0\n-+-+\nTRUST ?????HHX\nEND\n' > "$tmp/bad"
session "::glearn active load src $tmp/bad" "::glearn active load src $tmp/history" \
    '::glearn active new t 2' '::glearn active adapt t' '::glearn active teach t 0 -' \
    '::glearn active teach t 1 -' "::glearn active save src $tmp/revised"
grep -Fq 'active status=load_error' "$tmp/out"
grep -Fq 'auto=src mode=adapt policy=guided' "$tmp/out"
grep -Fxq 'TRUST ????HHHM' "$tmp/revised"
session '::glearn active new probe 2' '::glearn active plan probe' \
    '::glearn active predict probe 0' '::glearn active new wide 12' '::glearn active plan wide'
grep -Fq 'active=probe plan=two' "$tmp/out"
grep -Fq 'active=probe predict=unknown live=8' "$tmp/out"
grep -Fq 'active=wide plan=fallback' "$tmp/out"
session "::glearn active load rule $tmp/next" '::glearn active new trial 3' \
    '::glearn active compare trial rule' '::glearn active predict trial 0' \
    '::glearn active teach trial 0 +' '::glearn active compare trial rule' \
    '::glearn active compare trial trial'
grep -Fq 'active=trial compare=ok live=18 savings=' "$tmp/out"
grep -Fq 'active=trial predict=unknown live=18' "$tmp/out"
grep -Fq 'active=trial compare=rejected' "$tmp/out"
grep -Fq 'active=trial compare=incompatible' "$tmp/out"
# Reuse the learned XOR, do not teach labels to its child until restart.
session "::glearn active load rule $tmp/state" '::glearn active derive child rule' \
    '::glearn active drop rule' "::glearn active save child $tmp/concept"
grep -Fxq 'CONCEPT 01100110' "$tmp/concept"
grep -Fxq '????????' "$tmp/concept"
printf 'IL3 child 3 0\n????????\nTRUST ????????\nCONCEPT 0110011X\nEND\n' > "$tmp/bad"
session "::glearn active load child $tmp/bad" "::glearn active load child $tmp/concept" \
    '::glearn active teach child 5 +' '::glearn active teach child 6 +' \
    '::glearn active teach child 1 -' '::glearn active teach child 4 -' \
    '::glearn active predict child 7' '::glearn active derive next child'
grep -Fq 'active status=load_error' "$tmp/out"
grep -Fq 'active=child live=1 status=identified feature=concept' "$tmp/out"
grep -Fq 'active=child predict=- live=1' "$tmp/out"
grep -Fq 'active=next ' "$tmp/out"
session '::glearn active new find 3' '::glearn active discover find' \
    '::glearn active teach find 4 -' '::glearn active teach find 5 +' '::glearn active teach find 6 +' \
    '::glearn active discover find' "::glearn active load rule $tmp/state" \
    '::glearn active discover find' '::glearn active teach find 1 -' \
    '::glearn active discover find' '::glearn active predict find 7'
grep -Fq 'active status=not_needed' "$tmp/out"
grep -Fq 'discover=none behaviors=0' "$tmp/out"
grep -Fq 'discover=query' "$tmp/out"
grep -Fq 'discover=identified behaviors=1 source=rule' "$tmp/out"
grep -Fq 'active=find predict=- live=1' "$tmp/out"
session '::glearn active new seed 2' '::glearn active invent seed' \
    '::glearn active teach seed 0 -' '::glearn active teach seed 1 +' \
    '::glearn active teach seed 2 +' '::glearn active teach seed 3 -' \
    '::glearn active invent seed' '::glearn active derive child seed'
grep -Fq 'invent=query behaviors=16' "$tmp/out"
grep -Fq 'invent=synthesized behaviors=1' "$tmp/out"
grep -Fq 'active=child ' "$tmp/out"
# The parent is XOR(a,b) AND c. At input 1 the extracted feature must
# disagree with the parent. Learn the opposite gate after a fresh start.
session '::glearn active new parent 3' '::glearn active teach parent 0 -' \
    '::glearn active teach parent 1 -' '::glearn active teach parent 2 -' \
    '::glearn active teach parent 3 -' '::glearn active teach parent 4 -' \
    '::glearn active teach parent 5 +' '::glearn active teach parent 6 +' \
    '::glearn active teach parent 7 -' '::glearn active invent parent' \
    '::glearn active predict parent 1' '::glearn active extract core parent' \
    '::glearn active drop parent' "::glearn active save core $tmp/feature"
grep -Fq 'active=parent predict=- live=1' "$tmp/out"
grep -Fxq 'IL4 core 3 0' "$tmp/feature"
grep -Fxq '????????' "$tmp/feature"
grep -Fxq 'CONCEPT 01100110' "$tmp/feature"
printf 'IL4 core 3 0\n+???????\nTRUST ????????\nCONCEPT 01100110\nEND\n' > "$tmp/bad"
session "::glearn active load core $tmp/bad" "::glearn active load core $tmp/feature" \
    '::glearn active teach core 1 -' '::glearn active predict core 1' \
    '::glearn active new other 3' '::glearn active teach other 1 +' \
    '::glearn active teach other 2 +' '::glearn active teach other 0 -' \
    '::glearn active teach other 5 -' '::glearn active discover other' \
    '::glearn active predict other 3' '::glearn active predict other 6'
grep -Fq 'active status=load_error' "$tmp/out"
grep -Fq 'active status=read_only' "$tmp/out"
grep -Fq 'active=core predict=+ live=1' "$tmp/out"
grep -Fq 'discover=identified behaviors=1 source=core' "$tmp/out"
[ "$(grep -Fc 'active=other predict=- live=1' "$tmp/out")" -eq 2 ]
session '::glearn active new x 2' '::glearn active teach x 0 -' \
    '::glearn active teach x 1 +' '::glearn active teach x 2 +' '::glearn active teach x 3 -' \
    '::glearn active invent x' '::glearn active concepts' '::glearn active concept c1 3'
grep -Fq 'invent=synthesized behaviors=1 concept=c1' "$tmp/out"
grep -Fq 'concepts=1 c1:2:1' "$tmp/out"
grep -Fq 'concept=c1 nf=2 uses=1 last=' "$tmp/out"
echo 'PASS active_learn'
