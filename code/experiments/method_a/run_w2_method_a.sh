#!/bin/bash
# W2 Method A chain: Gurobi at N=300, 400, 500 sequentially.
# N=200 K=2 already completed 2026-04-29 (results/method_a/n200_seed1_K2/).
# Settings: K=R=ceil(N/100), threads=4, Heuristics=0, time_limit=7200s,
# trivial MIPStart (Paper 1 §5). Each cell ~2h, total ~6h sequential.
# Sequential chosen over parallel because each Gurobi run uses ~15-30 GB RSS;
# 3 in parallel risks 64 GB OOM.
set -uo pipefail

PYBIN=/home/runqiu/anaconda3/envs/gurobi/bin/python3
RUNNER=/home/runqiu/brp-series/paper3/code/experiments/method_a/run_gurobi.py
INST_DIR=/home/runqiu/brp-series/paper3/code/data/small_instances
OUT_BASE=/home/runqiu/brp-series/paper3/code/results/method_a

for entry in "200 2" "300 3"; do
  read -r N K <<< "$entry"
  OUT="$OUT_BASE/n${N}_seed1_K${K}"
  if [ -f "$OUT/result.csv" ]; then
    echo "=== W2 Method A: N=$N K=$K SKIP (result.csv exists) ==="
    continue
  fi
  echo "=== W2 Method A: N=$N K=$K start at $(date '+%Y-%m-%d %H:%M:%S') ==="
  mkdir -p "$OUT"
  set +e
  $PYBIN "$RUNNER" \
    --instance "$INST_DIR/n${N}/instance_seed1.h5" \
    --output-dir "$OUT" \
    --num-trucks "$K" --num-repairers "$K" \
    --time-limit 7200 --threads 4
  rc=$?
  set -e
  echo "=== W2 Method A: N=$N K=$K done (rc=$rc) at $(date '+%Y-%m-%d %H:%M:%S') ==="
done

echo "=== W2 Method A ALL DONE at $(date '+%Y-%m-%d %H:%M:%S') ==="
