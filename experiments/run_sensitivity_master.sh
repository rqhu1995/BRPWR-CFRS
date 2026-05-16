#!/bin/bash
# Master driver for all 4 sensitivity experiments (Method C @ N=2000).
# Sequential to avoid CPU oversubscription (each phase already uses 32 threads).
# Idempotent — orchestrator skips existing summary.json per cell.
set -uo pipefail

PYBIN=/home/runqiu/anaconda3/envs/gurobi/bin/python3
ROOT=/home/runqiu/brp-series/paper3
LOG=$ROOT/results/sensitivity_master.log

echo "=== Sensitivity master start: $(date '+%Y-%m-%d %H:%M:%S') ===" | tee "$LOG"

# Step 1: Generate broken-bike variants if missing
echo "" | tee -a "$LOG"
echo "--- Step 1: broken variants ---" | tee -a "$LOG"
NEED_GEN=0
for r in 0.00 0.05 0.15 0.25; do
  f=$ROOT/data/large_instances/n2000/instance_seed42_broken_${r}.h5
  if [ ! -f "$f" ]; then NEED_GEN=1; fi
done
if [ "$NEED_GEN" = "1" ]; then
  $PYBIN $ROOT/experiments/gen_broken_variant.py 2>&1 | tee -a "$LOG"
else
  echo "All broken variants exist, skipping gen." | tee -a "$LOG"
fi

# Step 2-5: Run 4 sensitivities sequentially
for DIM in T Q broken cluster_size; do
  echo "" | tee -a "$LOG"
  echo "--- Step: sensitivity $DIM at $(date '+%H:%M:%S') ---" | tee -a "$LOG"
  $PYBIN $ROOT/experiments/run_sensitivity.py --dim $DIM 2>&1 | tee -a "$LOG"
done

# Step 6: Plot
echo "" | tee -a "$LOG"
echo "--- Step: plot figures ---" | tee -a "$LOG"
$PYBIN $ROOT/experiments/plot_sensitivity_figures.py 2>&1 | tee -a "$LOG"

echo "" | tee -a "$LOG"
echo "=== Sensitivity master DONE: $(date '+%Y-%m-%d %H:%M:%S') ===" | tee -a "$LOG"
