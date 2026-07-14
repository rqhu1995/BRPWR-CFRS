#!/usr/bin/env bash
set -u

ROOT="${ROOT:-/home/runqiu/brp-series/paper3/code}"
OUT_ROOT="${OUT_ROOT:-${ROOT}/results/final_600s_eatsguard}"
REMOTE_HOST="${REMOTE_HOST:-trsp-04}"
REMOTE_ROOT="${REMOTE_ROOT:-/home/runqiu/brp-series/paper3/code}"
REMOTE_OUT_ROOT="${REMOTE_OUT_ROOT:-${REMOTE_ROOT}/results/final_600s_eatsguard}"

TMP_DIR="$(mktemp -d)"
trap 'rm -rf "${TMP_DIR}"' EXIT

LOCAL_HOST="$(hostname 2>/dev/null || echo local)"

collect_done() {
  local host="$1"
  local root="$2"
  local f cell dim

  for f in "${root}"/gurobi_benchmark/method_c/n*_inst*_algo*/summary.json; do
    [ -e "${f}" ] && printf '%s small %s\n' "${host}" "$(basename "$(dirname "${f}")")"
  done
  for f in "${root}"/large_comparison/method_c/n*_inst*_algo*/summary.json; do
    [ -e "${f}" ] && printf '%s large %s\n' "${host}" "$(basename "$(dirname "${f}")")"
  done
  for f in "${root}"/problem_configs/*/n*_inst*_algo*/summary.json; do
    [ -e "${f}" ] || continue
    cell="$(basename "$(dirname "${f}")")"
    dim="$(basename "$(dirname "$(dirname "${f}")")")"
    printf '%s sweep %s:%s\n' "${host}" "${dim}" "${cell}"
  done
}

collect_done "${LOCAL_HOST}" "${OUT_ROOT}" > "${TMP_DIR}/done.tsv"

ssh -o BatchMode=yes -o ConnectTimeout=5 "${REMOTE_HOST}" \
  "REMOTE_OUT_ROOT='${REMOTE_OUT_ROOT}' bash -s" >> "${TMP_DIR}/done.tsv" 2> "${TMP_DIR}/remote.err" <<'REMOTE'
host="$(hostname 2>/dev/null || echo remote)"
root="${REMOTE_OUT_ROOT}"

for f in "${root}"/gurobi_benchmark/method_c/n*_inst*_algo*/summary.json; do
  [ -e "${f}" ] && printf '%s small %s\n' "${host}" "$(basename "$(dirname "${f}")")"
done
for f in "${root}"/large_comparison/method_c/n*_inst*_algo*/summary.json; do
  [ -e "${f}" ] && printf '%s large %s\n' "${host}" "$(basename "$(dirname "${f}")")"
done
for f in "${root}"/problem_configs/*/n*_inst*_algo*/summary.json; do
  [ -e "${f}" ] || continue
  cell="$(basename "$(dirname "${f}")")"
  dim="$(basename "$(dirname "$(dirname "${f}")")")"
  printf '%s sweep %s:%s\n' "${host}" "${dim}" "${cell}"
done
REMOTE
REMOTE_RC=$?

{
  printf '## %s\n' "${LOCAL_HOST}"
  tmux list-sessions 2>/dev/null | grep 'method_c_eatsguard' || true
  pgrep -af 'method_c_eatsguard|final_600s_eatsguard|orch_method_c|orch_method_c_sweeps|run_end_to_end' \
    | grep -v 'check_eatsguard_progress' || true
} > "${TMP_DIR}/running.txt"

{
  printf '## %s\n' "${REMOTE_HOST}"
  if [ "${REMOTE_RC}" -eq 0 ]; then
    ssh -o BatchMode=yes -o ConnectTimeout=5 "${REMOTE_HOST}" \
      "bash -lc 'tmux list-sessions 2>/dev/null | grep method_c_eatsguard || true; pgrep -af \"method_c_eatsguard|final_600s_eatsguard|orch_method_c|orch_method_c_sweeps|run_end_to_end\" | grep -v check_eatsguard_progress || true'" \
      2>/dev/null || true
  else
    printf 'remote unreachable: %s\n' "$(tr '\n' ' ' < "${TMP_DIR}/remote.err")"
  fi
} >> "${TMP_DIR}/running.txt"

python3 - "${TMP_DIR}/done.tsv" "${TMP_DIR}/running.txt" "${REMOTE_HOST}" "${REMOTE_RC}" <<'PY'
from __future__ import annotations

import collections
import datetime as dt
import re
import shlex
import sys
from pathlib import Path

done_path = Path(sys.argv[1])
running_path = Path(sys.argv[2])
remote_host = sys.argv[3]
remote_ok = int(sys.argv[4]) == 0

PLAN = {"small": 300, "large": 500, "sweep": 5350}
TOTAL = sum(PLAN.values())
LARGE_SIZES = [400, 500, 800, 1000, 2000]
SWEEP_DIMS = ["T", "Q", "broken", "cluster_size"]
SWEEP_TOTAL = {"T": 1350, "Q": 2250, "broken": 1125, "cluster_size": 625}


def pct(n: int, d: int) -> str:
    return f"{100.0 * n / d:.1f}%"


by_machine: dict[str, dict[str, set[str]]] = collections.defaultdict(
    lambda: collections.defaultdict(set)
)
unique: dict[str, set[str]] = collections.defaultdict(set)

for line in done_path.read_text().splitlines():
    parts = line.split(maxsplit=2)
    if len(parts) != 3:
        continue
    machine, block, key = parts
    by_machine[machine][block].add(key)
    unique[block].add(key)


def size_of(key: str) -> int | None:
    key = key.split(":", 1)[-1]
    m = re.match(r"n(\d+)_", key)
    return int(m.group(1)) if m else None


def large_counts(keys: set[str]) -> str:
    counts = collections.Counter(size_of(k) for k in keys)
    return " ".join(f"n{s}:{counts.get(s, 0)}/100" for s in LARGE_SIZES)


def sweep_counts(keys: set[str]) -> str:
    counts = collections.Counter(k.split(":", 1)[0] for k in keys if ":" in k)
    return " ".join(f"{d}:{counts.get(d, 0)}/{SWEEP_TOTAL[d]}" for d in SWEEP_DIMS)


running_lines = running_path.read_text(errors="replace").splitlines()
running_by_machine: dict[str, list[str]] = collections.defaultdict(list)
machine = None
for line in running_lines:
    if line.startswith("## "):
        machine = line[3:].strip()
    elif machine and line.strip():
        running_by_machine[machine].append(line)


def option_values(tokens: list[str], name: str) -> list[str]:
    if name not in tokens:
        return []
    vals = []
    i = tokens.index(name) + 1
    while i < len(tokens) and not tokens[i].startswith("--"):
        vals.append(tokens[i])
        i += 1
    return vals


def parse_running(lines: list[str]) -> tuple[list[str], list[str], list[str]]:
    sessions: list[str] = []
    assigned: list[str] = []
    active: list[str] = []
    for line in lines:
        if line.startswith("method_c_eatsguard"):
            sessions.append(line.split(":", 1)[0])
            continue
        if "orch_method_c.py" in line or "orch_method_c_sweeps.py" in line:
            try:
                toks = shlex.split(line)
            except ValueError:
                toks = line.split()
            sizes = ",".join(option_values(toks, "--sizes")) or "?"
            dims = ",".join(option_values(toks, "--dimensions"))
            label = f"sweep {dims} sizes={sizes}" if dims else f"large sizes={sizes}"
            assigned.append(label)
            continue
        if "driver.run_end_to_end" in line and "--output-dir" in line:
            try:
                toks = shlex.split(line)
                out = option_values(toks, "--output-dir")
                active.append(Path(out[0]).name if out else "unknown")
            except Exception:
                m = re.search(r"(n\d+_inst\d+_algo\d+(?:_[^/\s]+)?)", line)
                active.append(m.group(1) if m else "unknown")
    return sorted(set(sessions)), sorted(set(assigned)), sorted(set(active))


small = len(unique["small"])
large = len(unique["large"])
sweep = len(unique["sweep"])
total = small + large + sweep

print(f"Method C progress @ {dt.datetime.now():%Y-%m-%d %H:%M:%S}")
print(f"remote {remote_host}: {'ok' if remote_ok else 'unreachable'}")
print()
print(f"TOTAL  {total}/{TOTAL} ({pct(total, TOTAL)})")
print(f"small  {small}/{PLAN['small']} ({pct(small, PLAN['small'])})")
print(f"large  {large}/{PLAN['large']} ({pct(large, PLAN['large'])})  {large_counts(unique['large'])}")
print(f"sweep  {sweep}/{PLAN['sweep']} ({pct(sweep, PLAN['sweep'])})  {sweep_counts(unique['sweep'])}")
print()
print("Machines")
for m in sorted(set(by_machine) | set(running_by_machine)):
    sessions, assigned, active = parse_running(running_by_machine.get(m, []))
    m_large = len(by_machine[m]["large"])
    m_sweep = len(by_machine[m]["sweep"])
    print(f"{m}: large {m_large}/500, sweep {m_sweep}/5350")
    print(f"  active: {', '.join(active) if active else '-'}")
    print(f"  assigned: {'; '.join(assigned) if assigned else '-'}")
    print(f"  sessions: {', '.join(sessions) if sessions else '-'}")
print()
print("Logs:")
print("  local  code/results/final_600s_eatsguard/logs/")
print("  trsp-04 /home/runqiu/brp-series/paper3/code/results/final_600s_eatsguard/logs/")
PY
