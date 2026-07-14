#!/usr/bin/env bash
set -euo pipefail

ROOT="${ROOT:-/home/runqiu/brp-series/paper3/code}"
PY="${PY:-/home/runqiu/anaconda3/bin/python3}"
OUT_ROOT="${OUT_ROOT:-${ROOT}/results/final_600s_eatsguard/problem_configs}"
MANIFEST_DIR="${MANIFEST_DIR:-${OUT_ROOT}/logs/two_phase}"
REMOTE_HOST="${REMOTE_HOST:-trsp-04}"
LOCAL_STAGE_A_SESSION="${LOCAL_STAGE_A_SESSION:-method_c_eatsguard_stage_a_local}"
REMOTE_STAGE_A_SESSION="${REMOTE_STAGE_A_SESSION:-method_c_eatsguard_stage_a_trsp04}"
STAGE_B_PREFIX="${STAGE_B_PREFIX:-method_c_eatsguard_stage_b}"
CHECK_INTERVAL="${CHECK_INTERVAL:-300}"

export PYTHONPATH="${ROOT}/build/python:${ROOT}/pipeline:${PYTHONPATH:-}"
export LD_LIBRARY_PATH="/home/runqiu/anaconda3/lib:${ROOT}/lib:${LD_LIBRARY_PATH:-}"
export OMP_NUM_THREADS="${OMP_NUM_THREADS:-1}"
export OPENBLAS_NUM_THREADS="${OPENBLAS_NUM_THREADS:-1}"
export MKL_NUM_THREADS="${MKL_NUM_THREADS:-1}"

cd "${ROOT}"

stage_a_running() {
  local local_running=1
  local remote_running=1
  if tmux has-session -t "${LOCAL_STAGE_A_SESSION}" 2>/dev/null; then
    local_running=0
  fi
  set +e
  ssh -o BatchMode=yes -o ConnectTimeout=10 "${REMOTE_HOST}" \
      "tmux has-session -t '${REMOTE_STAGE_A_SESSION}' 2>/dev/null"
  local remote_rc=$?
  set -e
  if [ "${remote_rc}" -eq 0 ]; then
    remote_running=0
  elif [ "${remote_rc}" -eq 255 ]; then
    echo "[handoff-two-phase] remote check failed; will keep waiting"
    remote_running=0
  fi
  [ "${local_running}" -eq 0 ] || [ "${remote_running}" -eq 0 ]
}

echo "[handoff-two-phase] start $(date '+%Y-%m-%d %H:%M:%S')"
echo "[handoff-two-phase] waiting for ${LOCAL_STAGE_A_SESSION} and ${REMOTE_HOST}:${REMOTE_STAGE_A_SESSION}"
while stage_a_running; do
  echo "[handoff-two-phase] Stage A still running $(date '+%Y-%m-%d %H:%M:%S')"
  sleep "${CHECK_INTERVAL}"
done

echo "[handoff-two-phase] Stage A sessions finished $(date '+%Y-%m-%d %H:%M:%S')"

"${PY}" experiments/problem_configs/orch_method_c_sweeps_two_phase.py \
  status \
  --plan eatsguard \
  --out-root "${OUT_ROOT}" \
  --sync

"${PY}" experiments/problem_configs/orch_method_c_sweeps_two_phase.py \
  stage-b-manifest \
  --plan eatsguard \
  --out-root "${OUT_ROOT}" \
  --manifest-dir "${MANIFEST_DIR}" \
  --host local:28 \
  --host "${REMOTE_HOST}:28"

"${PY}" experiments/problem_configs/orch_method_c_sweeps_two_phase.py \
  distribute \
  --manifest-dir "${MANIFEST_DIR}" \
  --host "${REMOTE_HOST}"

"${PY}" experiments/problem_configs/orch_method_c_sweeps_two_phase.py \
  launch-stage-b \
  --out-root "${OUT_ROOT}" \
  --manifest-dir "${MANIFEST_DIR}" \
  --host local:28 \
  --host "${REMOTE_HOST}:28" \
  --session-prefix "${STAGE_B_PREFIX}"

echo "[handoff-two-phase] Stage B launched $(date '+%Y-%m-%d %H:%M:%S')"
