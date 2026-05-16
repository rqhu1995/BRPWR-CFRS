#!/bin/bash
# Sequential launcher for trsp-07 (32 cores). PARALLEL=6, MAX_WORKERS=4 = 24 used, 8 free.
# Usage: launch_repair_balance_local.sh <ratio1> <ratio2> ...
set -uo pipefail

PYBIN=/home/runqiu/anaconda3/envs/gurobi/bin/python3
ROOT=/home/runqiu/brp-series/paper3
LOG=$ROOT/results/repair_balance_trsp07.log

mkdir -p "$ROOT/results"
echo "" >> "$LOG"
echo "=== trsp-07 repair-balance RESUME at $(date '+%F %T') ===" >> "$LOG"

for RATIO in "$@"; do
  echo "" >> "$LOG"
  echo "--- ratio $RATIO at $(date '+%H:%M:%S') ---" >> "$LOG"
  $PYBIN $ROOT/experiments/run_repair_balance.py \
    --ratio-label "$RATIO" --parallel 6 --max-workers 4 >> "$LOG" 2>&1
done

echo "" >> "$LOG"
echo "=== trsp-07 DONE: $(date '+%F %T') ===" >> "$LOG"
