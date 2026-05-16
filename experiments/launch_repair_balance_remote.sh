#!/bin/bash
# Sequential launcher for remote machine. Usage: launch_repair_balance_remote.sh <ratio1> <ratio2> ...
# PARALLEL is hardcoded for trsp-04 (4); MAX_WORKERS=4.
set -uo pipefail

PYBIN=/home/runqiu/anaconda3/envs/gurobi/bin/python3
ROOT=/home/runqiu/brp-series/paper3
LOG=$ROOT/results/repair_balance_trsp04.log

mkdir -p "$ROOT/results"
echo "=== trsp-04 repair-balance start: $(date '+%F %T') ===" > "$LOG"

for RATIO in "$@"; do
  echo "" >> "$LOG"
  echo "--- ratio $RATIO at $(date '+%H:%M:%S') ---" >> "$LOG"
  $PYBIN $ROOT/experiments/run_repair_balance.py \
    --ratio-label "$RATIO" --parallel 4 --max-workers 4 >> "$LOG" 2>&1
done

echo "" >> "$LOG"
echo "=== trsp-04 DONE: $(date '+%F %T') ===" >> "$LOG"
