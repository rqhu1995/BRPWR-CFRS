#!/usr/bin/env bash
# Run selected Paper 3 Method A cells with bounded parallelism.
#
# Usage examples:
#   run_small_5inst_method_a_cells.sh --sizes 300 --seeds 100 101 102 103 104 --parallel 3
#   run_small_5inst_method_a_cells.sh --sizes 200 --seeds 100 101 102 103 104 --parallel 3

set -u

ROOT="/home/runqiu/brp-series/paper3/code"
PYBIN="/home/runqiu/anaconda3/envs/gurobi/bin/python3"
RUNNER="$ROOT/experiments/benchmark_gurobi/run_gurobi.py"
BRPWR_ROOT="/home/runqiu/brp-series/paper1/BRPWR-Gurobi"
INST_ROOT="$ROOT/data"
OUT_BASE="$ROOT/results/final_600s/gurobi_benchmark/method_a"
LOG_DIR="$OUT_BASE/logs"
TIME_LIMIT=600
THREADS=1
MIP_GAP="1e-5"
PARALLEL=1
SIZES=()
SEEDS=()

while [ "$#" -gt 0 ]; do
  case "$1" in
    --sizes)
      shift
      while [ "$#" -gt 0 ] && [[ "$1" != --* ]]; do
        SIZES+=("$1")
        shift
      done
      ;;
    --seeds)
      shift
      while [ "$#" -gt 0 ] && [[ "$1" != --* ]]; do
        SEEDS+=("$1")
        shift
      done
      ;;
    --parallel)
      PARALLEL="$2"
      shift 2
      ;;
    --time-limit)
      TIME_LIMIT="$2"
      shift 2
      ;;
    --threads)
      THREADS="$2"
      shift 2
      ;;
    --mip-gap)
      MIP_GAP="$2"
      shift 2
      ;;
    *)
      echo "unknown argument: $1" >&2
      exit 2
      ;;
  esac
done

if [ "${#SIZES[@]}" -eq 0 ]; then
  SIZES=(200 300)
fi
if [ "${#SEEDS[@]}" -eq 0 ]; then
  SEEDS=(100 101 102 103 104)
fi

mkdir -p "$LOG_DIR"

is_clean_result() {
  local result="$1"
  [ -s "$result" ] || return 1
  /home/runqiu/anaconda3/bin/python - "$result" <<'PY'
import csv
import sys
path = sys.argv[1]
with open(path, newline="") as f:
    rows = list(csv.DictReader(f))
if not rows:
    raise SystemExit(1)
status = (rows[-1].get("status") or "").strip().lower()
obj = (rows[-1].get("obj_val") or "").strip()
raise SystemExit(0 if status in {"feasible", "optimal"} and obj else 1)
PY
}

run_cell() {
  local n="$1"
  local seed="$2"
  local k=$((n / 100))
  if [ "$k" -lt 2 ]; then
    k=2
  fi
  local inst="$INST_ROOT/n${n}/instance_seed${seed}.h5"
  local out="$OUT_BASE/n${n}_inst${seed}_K${k}"
  local cell_log="$LOG_DIR/n${n}_inst${seed}_K${k}.controller.log"
  local inst_no=$((91000 + n + seed))

  mkdir -p "$out"
  if [ ! -f "$inst" ]; then
    echo "[$(date '+%F %T')] MISSING n=$n seed=$seed instance=$inst" | tee -a "$cell_log"
    return 2
  fi
  if is_clean_result "$out/result.csv"; then
    echo "[$(date '+%F %T')] SKIP clean n=$n seed=$seed result=$out/result.csv" | tee -a "$cell_log"
    return 0
  fi

  rm -f "$out/result.csv" "$out/run.log" "$out/summary.txt" "$out/solution.json"
  echo "[$(date '+%F %T')] START n=$n seed=$seed K=$k" | tee -a "$cell_log"
  "$PYBIN" "$RUNNER" \
    --instance "$inst" \
    --output-dir "$out" \
    --num-trucks "$k" \
    --num-repairers "$k" \
    --time-limit "$TIME_LIMIT" \
    --threads "$THREADS" \
    --mip-gap "$MIP_GAP" \
    --brpwr-root "$BRPWR_ROOT" \
    --inst-no "$inst_no" \
    >> "$cell_log" 2>&1
  local rc=$?
  echo "[$(date '+%F %T')] DONE n=$n seed=$seed K=$k rc=$rc" | tee -a "$cell_log"
  return "$rc"
}

export ROOT PYBIN RUNNER BRPWR_ROOT INST_ROOT OUT_BASE LOG_DIR
export TIME_LIMIT THREADS MIP_GAP
export -f is_clean_result run_cell

job_file="$LOG_DIR/jobs_${HOSTNAME}_$(date '+%Y%m%d_%H%M%S').txt"
: > "$job_file"
for n in "${SIZES[@]}"; do
  for seed in "${SEEDS[@]}"; do
    printf '%s %s\n' "$n" "$seed" >> "$job_file"
  done
done

echo "===== Method A selected cells start $(date '+%F %T %Z') ====="
echo "host=$HOSTNAME parallel=$PARALLEL time_limit=$TIME_LIMIT threads=$THREADS mip_gap=$MIP_GAP"
echo "sizes=${SIZES[*]} seeds=${SEEDS[*]}"
echo "jobs=$job_file"

xargs -P "$PARALLEL" -n 2 bash -c 'run_cell "$0" "$1"' < "$job_file"
rc=$?

echo "===== Method A selected cells end rc=$rc $(date '+%F %T %Z') ====="
exit "$rc"
