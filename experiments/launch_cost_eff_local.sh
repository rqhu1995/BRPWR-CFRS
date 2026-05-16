#!/bin/bash
# trsp-07 (32 cores). PARALLEL=6, MAX_WORKERS=4 = 24 used, 8 free.
set -uo pipefail
PYBIN=/home/runqiu/anaconda3/envs/gurobi/bin/python3
ROOT=/home/runqiu/brp-series/paper3
LOG=$ROOT/results/cost_eff_trsp07.log
mkdir -p "$ROOT/results"
echo "=== trsp-07 cost-effectiveness start: $(date '+%F %T') ===" > "$LOG"
$PYBIN $ROOT/experiments/run_cost_effectiveness.py \
  --ell-list 0.1,0.2,0.3,0.4,0.5,0.6 \
  --repair-list 300,400,500,600,700,800,900,1000,1100,1200 \
  --parallel 6 --max-workers 4 \
  --out-suffix _trsp07 >> "$LOG" 2>&1
echo "" >> "$LOG"
echo "=== trsp-07 DONE: $(date '+%F %T') ===" >> "$LOG"
