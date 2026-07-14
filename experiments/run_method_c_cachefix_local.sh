#!/usr/bin/env bash
set -euo pipefail

ROOT="/home/runqiu/brp-series/paper3/code"
PY="/home/runqiu/anaconda3/bin/python3"
OUT_ROOT="${ROOT}/results/final_600s_cachefix"
CAPACITY="${METHOD_C_WEIGHTED_CAPACITY:-28}"
TIMEOUT="${METHOD_C_CELL_TIMEOUT:-900}"

export PYTHONPATH="${ROOT}/build/python:${ROOT}/pipeline:${PYTHONPATH:-}"
export LD_LIBRARY_PATH="/home/runqiu/anaconda3/lib:${ROOT}/lib:${LD_LIBRARY_PATH:-}"
export OMP_NUM_THREADS="${OMP_NUM_THREADS:-1}"
export OPENBLAS_NUM_THREADS="${OPENBLAS_NUM_THREADS:-1}"
export MKL_NUM_THREADS="${MKL_NUM_THREADS:-1}"

cd "${ROOT}"

echo "[cachefix] start $(date '+%Y-%m-%d %H:%M:%S')"
echo "[cachefix] out_root=${OUT_ROOT} capacity=${CAPACITY} timeout=${TIMEOUT}"

run_main() {
  local label="$1"
  local out_base="$2"
  shift 2
  echo "[cachefix] block=${label} start $(date '+%Y-%m-%d %H:%M:%S')"
  "${PY}" experiments/main_comparison/orch_method_c.py \
    "$@" \
    --inst-seeds 100 101 102 103 104 \
    --algo-seeds $(seq 1 20) \
    --out-base "${out_base}" \
    --max-workers 0 \
    --weighted-capacity "${CAPACITY}" \
    --total-budget 600 \
    --route-time-budget 7200 \
    --nb-iter-no-imp 5000 \
    --cell-wall-timeout "${TIMEOUT}"
  echo "[cachefix] block=${label} done $(date '+%Y-%m-%d %H:%M:%S')"
}

run_sweep() {
  local label="$1"
  shift
  echo "[cachefix] block=${label} start $(date '+%Y-%m-%d %H:%M:%S')"
  "${PY}" experiments/problem_configs/orch_method_c_sweeps.py \
    "$@" \
    --algo-seeds 1 2 3 4 5 \
    --out-root "${OUT_ROOT}/problem_configs" \
    --weighted-capacity "${CAPACITY}" \
    --max-processes "${CAPACITY}" \
    --total-budget 600 \
    --ga-time-limit 600 \
    --nb-iter-no-imp 5000 \
    --cell-wall-timeout "${TIMEOUT}"
  echo "[cachefix] block=${label} done $(date '+%Y-%m-%d %H:%M:%S')"
}

run_main "small_comparison" \
  "${OUT_ROOT}/gurobi_benchmark/method_c" \
  --sizes 60 200 300

run_main "large_comparison" \
  "${OUT_ROOT}/large_comparison/method_c" \
  --sizes 400 500 800 1000 2000

run_sweep "broken_cluster_size_base" \
  --dimensions broken cluster_size \
  --sizes 400 500 800 1000 2000 \
  --inst-seeds 100 101 102 103 104

run_sweep "T_n400_candidates" \
  --dimensions T \
  --sizes 400 \
  --inst-seeds 100 101 102 103 104 105 106 107 108 109 110

run_sweep "T_n500_candidates" \
  --dimensions T \
  --sizes 500 \
  --inst-seeds 100 101 102 103 104 105 106 107 108 109 111 112 113

run_sweep "T_large_candidates" \
  --dimensions T \
  --sizes 800 1000 2000 \
  --inst-seeds 100 101 102 103 104 105 106 107 108 109

run_sweep "Q_n400_n500_candidates" \
  --dimensions Q \
  --sizes 400 500 \
  --inst-seeds 100 101 102 103 104 105 106 107 108 109 \
               110 111 112 113 114 115 116 117 118 119 \
               120 121 122 123 124 125 126 127 128 129

run_sweep "Q_large_candidates" \
  --dimensions Q \
  --sizes 800 1000 2000 \
  --inst-seeds 100 101 102 103 104 105 106 107 108 109

echo "[cachefix] all done $(date '+%Y-%m-%d %H:%M:%S')"
