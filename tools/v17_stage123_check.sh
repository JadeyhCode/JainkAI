#!/bin/sh
# v0.17pre 阶段一/二/三核心机制合并复核
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
for s in sdr_entail_drive sdr_index sdr_discover sdr_discover_transfer \
         sdr_discover_neg sdr_concept2 sdr_dynamics; do
    echo "--- $s ---"
    sh "tools/${s}_check.sh"
done
echo 'PASS v17_stage123（7 套核心机制）'
