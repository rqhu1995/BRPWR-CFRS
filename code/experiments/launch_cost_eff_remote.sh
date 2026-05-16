#!/bin/bash
# trsp-04 (24 cores). PARALLEL=4, MAX_WORKERS=4 = 16 used, 8 free.
set -uo pipefail
PYBIN=/home/runqiu/anaconda3/envs/gurobi/bin/python3
ROOT=/home/runqiu/brp-series/paper3
LOG=$ROOT/results/cost_eff_trsp04.log
mkdir -p "$ROOT/results"
echo "=== trsp-04 cost-effectiveness start: $(date '+%F %T') ===" > "$LOG"
$PYBIN $ROOT/experiments/run_cost_effectiveness.py \
  --ell-list 0.7,0.8,0.9,1.0 \
  --repair-list 300,400,500,600,700,800,900,1000,1100,1200 \
  --parallel 4 --max-workers 4 \
  --out-suffix _trsp04 >> "$LOG" 2>&1
echo "" >> "$LOG"
echo "=== trsp-04 DONE: $(date '+%F %T') ===" >> "$LOG"
