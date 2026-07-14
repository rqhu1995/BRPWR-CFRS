#!/usr/bin/env bash
# Method A small-size comparison batch.
# Runs Gurobi on N={200,300}, instance seeds 100..104, K=R=N/100.
# Final layout defaults: Threads=1, Heuristics=0, TimeLimit=600s, MIPGap=1e-5.

set -u

ROOT="/home/runqiu/brp-series/paper3/code"
PYBIN="/home/runqiu/anaconda3/envs/gurobi/bin/python3"
RUNNER="$ROOT/experiments/benchmark_gurobi/run_gurobi.py"
BRPWR_ROOT="/home/runqiu/brp-series/paper1/BRPWR-Gurobi"
INST_ROOT="$ROOT/data"
OUT_BASE="$ROOT/results/final_600s/gurobi_benchmark/method_a"
LOG_DIR="$OUT_BASE/logs"

mkdir -p "$LOG_DIR"

echo "===== Method A small 5inst start $(date '+%F %T %Z') ====="
echo "root=$ROOT"
echo "out_base=$OUT_BASE"
echo "settings: threads=1 heuristics=0 time_limit=600 mip_gap=1e-5"

for n in 200 300; do
  k=$((n / 100))
  for seed in 100 101 102 103 104; do
    inst="$INST_ROOT/n${n}/instance_seed${seed}.h5"
    out="$OUT_BASE/n${n}_inst${seed}_K${k}"
    cell_log="$LOG_DIR/n${n}_inst${seed}_K${k}.controller.log"
    inst_no=$((91000 + seed))

    if [ ! -f "$inst" ]; then
      echo "[$(date '+%F %T')] MISSING n=$n seed=$seed instance=$inst" | tee -a "$cell_log"
      continue
    fi
    if [ -s "$out/result.csv" ]; then
      echo "[$(date '+%F %T')] SKIP n=$n seed=$seed result exists: $out/result.csv" | tee -a "$cell_log"
      continue
    fi

    mkdir -p "$out"
    echo "[$(date '+%F %T')] START n=$n seed=$seed K=$k" | tee -a "$cell_log"
    set +e
    "$PYBIN" "$RUNNER" \
      --instance "$inst" \
      --output-dir "$out" \
      --num-trucks "$k" \
      --num-repairers "$k" \
      --time-limit 600 \
      --threads 1 \
      --mip-gap 1e-5 \
      --brpwr-root "$BRPWR_ROOT" \
      --inst-no "$inst_no" \
      >> "$cell_log" 2>&1
    rc=$?
    set -e
    echo "[$(date '+%F %T')] DONE n=$n seed=$seed K=$k rc=$rc" | tee -a "$cell_log"
  done
done

echo "===== Method A small 5inst end $(date '+%F %T %Z') ====="
