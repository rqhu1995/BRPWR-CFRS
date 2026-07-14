"""Method A wrapper: run the BRPWR-Gurobi MILP on a Paper 3 .h5 instance.

Paper 3 v1 needs a "full-problem Gurobi" baseline (Method A) to compare against
Method B (full-problem HGSADC-SBC) and Method C (CFRS + per-cluster
HGSADC-SBC). This thin wrapper:
  - Symlinks the paper3 instance into BRPWR-Gurobi's expected
    `resources/datasets_h5/<N>_<inst>.h5` path (Option A).
  - Subprocess-launches BRPWR-Gurobi's `main.py` through a small shim that
    monkey-patches `gurobipy.Model.optimize` to honor our --time-limit
    (BRPWR-Gurobi's `time_limit` mode hard-codes 7200s in model/model.py:89,
    and the repo is read-only per Paper 3 v1 rules).
  - Locks Paper 1 §5 settings: threads=4 (CLI override allowed), heuristics=0,
    MIPStart=trivial-feasible (called inside Solver.optimize), MIPGap=1e-5.
    `setMIPStart()` already supports arbitrary n_repairer on `no-emission`.
  - Parses BRPWR-Gurobi's `summary.txt` for obj / lower_bound / status, and
    writes a one-row `result.csv` plus the full Gurobi log to `run.log`.

Usage:
    python3 run_gurobi.py \\
        --instance /home/runqiu/brp-series/paper3/code/data/.../instance_seed1.h5 \\
        --output-dir /home/runqiu/brp-series/paper3/code/results/method_a/n60_seed1/ \\
        --num-trucks 1 --num-repairers 1 \\
        --time-limit 600 --threads 1

The wrapper does NOT modify BRPWR-Gurobi. Symlinks are removed on exit.
"""
from __future__ import annotations

import argparse
import csv
import json
import os
import shutil
import subprocess
import sys
import textwrap
import time
from datetime import date
from pathlib import Path

import h5py


BRPWR_GUROBI_REPO = Path("/home/runqiu/brp-series/BRPWR-Gurobi")
BRPWR_GUROBI_FALLBACK = Path("/home/runqiu/brp-series/paper1/BRPWR-Gurobi")
# Conda env that has gurobipy installed (matches scripts/large.sh's
# `conda activate gurobi311` intent — actual env name on this machine is
# `gurobi`). Override with --python.
DEFAULT_PYTHON = "/home/runqiu/anaconda3/envs/gurobi/bin/python3"


# ----- Gurobi status code -> string label ------------------------------------
# https://www.gurobi.com/documentation/current/refman/optimization_status_codes.html
GUROBI_STATUS = {
    1: "loaded",
    2: "optimal",
    3: "infeasible",
    4: "inf_or_unbd",
    5: "unbounded",
    6: "cutoff",
    7: "iteration_limit",
    8: "node_limit",
    9: "time_limit",
    10: "solution_limit",
    11: "interrupted",
    12: "numeric",
    13: "suboptimal",
    14: "in_progress",
    15: "user_obj_limit",
    16: "work_limit",
    17: "mem_limit",
}


def _normalize_status(gurobi_status: int, sol_count_positive: bool) -> str:
    """Map Gurobi status int to {optimal, feasible, timeout, infeasible, error}."""
    if gurobi_status == 2:
        return "optimal"
    if gurobi_status == 3:
        return "infeasible"
    if gurobi_status == 9:
        return "feasible" if sol_count_positive else "timeout"
    if gurobi_status in (11, 13):
        return "feasible" if sol_count_positive else "error"
    return "error"


def _read_n_station(instance_path: Path) -> int:
    with h5py.File(instance_path, "r") as f:
        return int(f.attrs["num_stations"])


def _allocate_inst_no(brpwr_h5_dir: Path, n_station: int) -> int:
    """Pick an inst_no that doesn't collide with existing <N>_<I>.h5 files."""
    used = set()
    prefix = f"{n_station}_"
    for p in brpwr_h5_dir.iterdir():
        if p.suffix == ".h5" and p.name.startswith(prefix):
            try:
                used.add(int(p.stem.split("_", 1)[1]))
            except ValueError:
                continue
    # start high so we don't shadow Paper 1 inst 1..20.
    cand = 90001
    while cand in used:
        cand += 1
    return cand


def _write_shim(shim_path: Path, time_limit: int, mip_gap: float) -> None:
    """Write a tiny launcher that monkey-patches Gurobi's optimize() to use
    our time_limit (overriding the hard-coded 7200 in model/model.py)."""
    shim = textwrap.dedent(
        f"""\
        import runpy
        import gurobipy as gp

        _USER_TIME_LIMIT = {int(time_limit)}
        _USER_MIP_GAP = {float(mip_gap)!r}
        _orig_optimize = gp.Model.optimize

        def _patched_optimize(self, *args, **kwargs):
            # Last setParam wins. BRPWR-Gurobi sets timeLimit=7200 just before
            # calling optimize(); by re-setting it here we override that value.
            self.setParam("TimeLimit", _USER_TIME_LIMIT)
            self.setParam("MIPGap", _USER_MIP_GAP)
            return _orig_optimize(self, *args, **kwargs)

        gp.Model.optimize = _patched_optimize  # type: ignore[assignment]

        runpy.run_path("main.py", run_name="__main__")
        """
    )
    shim_path.write_text(shim)


def _parse_summary(summary_path: Path) -> dict:
    """Parse BRPWR-Gurobi's summary.txt -- the last block contains the run we
    just executed. Lines look like:
        ======HH_MM_SS,wr,<dfname>======
        Solution time: <float>
        Objective value: <float>
        Lower bound: <float>
        running using <n> threads, under <mode> mode
        Solution status: <int>
    """
    info = {
        "sol_time": None,
        "obj": None,
        "lb": None,
        "status_int": None,
    }
    if not summary_path.exists():
        return info
    text = summary_path.read_text()
    # Take the last block (everything after the last "======" header line).
    blocks = text.split("======")
    if len(blocks) < 2:
        return info
    last = blocks[-1]
    for line in last.splitlines():
        line = line.strip()
        if line.startswith("Solution time:"):
            try:
                info["sol_time"] = float(line.split(":", 1)[1].strip())
            except ValueError:
                pass
        elif line.startswith("Objective value:"):
            try:
                info["obj"] = float(line.split(":", 1)[1].strip())
            except ValueError:
                pass
        elif line.startswith("Lower bound:"):
            try:
                info["lb"] = float(line.split(":", 1)[1].strip())
            except ValueError:
                pass
        elif line.startswith("Solution status:"):
            try:
                info["status_int"] = int(line.split(":", 1)[1].strip())
            except ValueError:
                pass
    return info


def _detect_solution_dir(
    brpwr_root: Path,
    n_station: int,
    inst_no: int,
    n_truck: int,
    n_repairer: int,
    n_intervals: int,
    time_interval: int,
    has_repairer: bool,
    started_after: float,
) -> Path | None:
    """Find the solution dir BRPWR-Gurobi just wrote.

    Naming (from model/model.py:save_result):
        resources/solutions/<YYYY-MM-DD>/<N>_<inst>_<wr|nr>_t<K>_r<R>_T<hours>/
    Where <hours> = int(n_intervals * time_interval / 3600).
    """
    model_type = "wr" if has_repairer else "nr"
    time_budget_h = int(n_intervals * time_interval / 3600)
    dfname = f"{n_station}_{inst_no}_{model_type}_t{n_truck}_r{n_repairer}_T{time_budget_h}"
    today = date.today().isoformat()
    candidate = brpwr_root / "resources" / "solutions" / today / dfname
    if candidate.exists() and candidate.stat().st_mtime >= started_after - 1:
        return candidate
    # Fallback: walk recent dates if save crossed midnight
    sols_root = brpwr_root / "resources" / "solutions"
    if sols_root.exists():
        for date_dir in sorted(sols_root.iterdir(), reverse=True):
            cand = date_dir / dfname
            if cand.exists() and cand.stat().st_mtime >= started_after - 1:
                return cand
    return None


def _latest_solution_json(sol_dir: Path, started_after: float) -> Path | None:
    candidates = [
        p for p in sol_dir.glob("*.json")
        if p.is_file() and p.stat().st_mtime >= started_after - 1
    ]
    if not candidates:
        candidates = [p for p in sol_dir.glob("*.json") if p.is_file()]
    if not candidates:
        return None
    return max(candidates, key=lambda p: p.stat().st_mtime)


def _parse_solution_json(path: Path | None) -> dict:
    info = {
        "dissat": None,
        "emission": None,
        "cpu_time": None,
        "objective_value": None,
    }
    if path is None or not path.exists():
        return info
    try:
        data = json.loads(path.read_text())
    except (json.JSONDecodeError, OSError):
        return info
    for key in info:
        value = data.get(key)
        if value is not None:
            try:
                info[key] = float(value)
            except (TypeError, ValueError):
                info[key] = value
    return info


def main() -> int:
    parser = argparse.ArgumentParser(
        description=(
            "Method A: full-problem Gurobi MILP on a Paper 3 .h5 instance. "
            "Thin wrapper around BRPWR-Gurobi/main.py with Paper 1 §5 settings."
        ),
    )
    parser.add_argument(
        "--instance",
        type=Path,
        required=True,
        help="path to paper3 .h5 instance",
    )
    parser.add_argument(
        "--output-dir",
        type=Path,
        required=True,
        help="output directory (will be created); receives run.log + result.csv",
    )
    parser.add_argument(
        "--num-trucks",
        type=int,
        required=True,
        help="number of trucks K",
    )
    parser.add_argument(
        "--num-repairers",
        type=int,
        required=True,
        help="number of repairers R",
    )
    parser.add_argument(
        "--time-limit",
        type=int,
        default=600,
        help="Gurobi TimeLimit in seconds (final Paper 3 default 600)",
    )
    parser.add_argument(
        "--threads",
        type=int,
        default=1,
        help="Gurobi Threads for benchmark runs (final Paper 3 default 1)",
    )
    parser.add_argument(
        "--mip-gap",
        type=float,
        default=1e-5,
        help="Gurobi MIPGap set immediately before optimize (default 1e-5)",
    )
    parser.add_argument(
        "--brpwr-root",
        type=Path,
        default=None,
        help=(
            "Path to BRPWR-Gurobi. Defaults to BRPWR_GUROBI_REPO env var, "
            "then the historical path, then the paper1 fallback."
        ),
    )
    parser.add_argument(
        "--inst-no",
        type=int,
        default=None,
        help=(
            "Temporary BRPWR instance number. If omitted, a high unused value "
            "is allocated from resources/datasets_h5."
        ),
    )
    parser.add_argument(
        "--n-intervals",
        type=int,
        default=12,
        help="number of planning intervals (BRPWR default 12 -> 2h horizon)",
    )
    parser.add_argument(
        "--time-interval",
        type=int,
        default=600,
        help="seconds per interval (BRPWR default 600)",
    )
    parser.add_argument(
        "--has-repairer",
        type=lambda x: x == "True",
        default=True,
        choices=[True, False],
        help="include repairers in the model (default True)",
    )
    parser.add_argument(
        "--python",
        type=str,
        default=DEFAULT_PYTHON,
        help=(
            "Python interpreter to use for the BRPWR-Gurobi subprocess "
            "(must have gurobipy installed). Defaults to the gurobi conda env."
        ),
    )
    args = parser.parse_args()

    instance: Path = args.instance.resolve()
    output_dir: Path = args.output_dir.resolve()

    if not instance.exists():
        print(f"[run_gurobi] ERROR: instance not found: {instance}", file=sys.stderr)
        return 2
    output_dir.mkdir(parents=True, exist_ok=True)

    brpwr_root = (
        args.brpwr_root
        or Path(os.environ.get("BRPWR_GUROBI_REPO", ""))
        or BRPWR_GUROBI_REPO
    )
    if not (brpwr_root / "main.py").exists() and (BRPWR_GUROBI_FALLBACK / "main.py").exists():
        brpwr_root = BRPWR_GUROBI_FALLBACK
    brpwr_root = brpwr_root.resolve()
    if not (brpwr_root / "main.py").exists():
        print(
            f"[run_gurobi] ERROR: BRPWR-Gurobi not found at {brpwr_root}",
            file=sys.stderr,
        )
        return 2

    n_station = _read_n_station(instance)
    h5_dir = brpwr_root / "resources" / "datasets_h5"
    h5_dir.mkdir(parents=True, exist_ok=True)
    inst_no = args.inst_no if args.inst_no is not None else _allocate_inst_no(h5_dir, n_station)
    target_link = h5_dir / f"{n_station}_{inst_no}.h5"
    if target_link.exists() or target_link.is_symlink():
        print(
            f"[run_gurobi] ERROR: staged dataset path already exists: {target_link}",
            file=sys.stderr,
        )
        return 2

    # Pre-create resources/logs because BRPWR-Gurobi blindly opens a LogFile
    # there (model/model.py:80).
    (brpwr_root / "resources" / "logs").mkdir(parents=True, exist_ok=True)

    # Stage the instance via symlink (no copy needed; the loader only reads).
    target_link.symlink_to(instance)

    shim_path = brpwr_root / f".paper3_run_gurobi_shim_{os.getpid()}.py"
    run_log = output_dir / "run.log"
    result_csv = output_dir / "result.csv"

    if not Path(args.python).exists():
        print(
            f"[run_gurobi] ERROR: Python interpreter not found: {args.python}\n"
            "Pass --python /path/to/python with gurobipy installed.",
            file=sys.stderr,
        )
        return 2

    cmd_argv = [
        args.python,
        str(shim_path),
        "-S", str(n_station),
        "-K", str(args.num_trucks),
        "-R", str(args.num_repairers),
        "-NT", str(args.n_intervals),
        "-tau", str(args.time_interval),
        "-i", str(inst_no),
        "-t", str(args.threads),
        "-heu", "0.00",  # Paper 1 §5: heuristics off
        "-m", "time_limit",
        "-r", "True" if args.has_repairer else "False",
    ]

    started_after = time.time()
    wall_sec = None
    rc = -1
    try:
        _write_shim(shim_path, args.time_limit, args.mip_gap)
        with run_log.open("w") as logf:
            logf.write(
                "[run_gurobi] command: " + " ".join(cmd_argv) + "\n"
            )
            logf.write(
                f"[run_gurobi] instance: {instance}\n"
                f"[run_gurobi] symlink:  {target_link} -> {instance}\n"
                f"[run_gurobi] cwd:      {brpwr_root}\n"
                f"[run_gurobi] time_limit (overridden via shim): {args.time_limit}s\n"
                f"[run_gurobi] threads: {args.threads}, heuristics: 0.00, "
                f"MIPGap: {args.mip_gap:g} (overridden via shim)\n"
                f"[run_gurobi] n_station={n_station} K={args.num_trucks} "
                f"R={args.num_repairers} NT={args.n_intervals} tau={args.time_interval}\n"
                "[run_gurobi] ---------- BRPWR-Gurobi log begins ----------\n"
            )
            logf.flush()
            t0 = time.time()
            proc = subprocess.run(
                cmd_argv,
                cwd=str(brpwr_root),
                stdout=logf,
                stderr=subprocess.STDOUT,
            )
            wall_sec = time.time() - t0
            rc = proc.returncode
            logf.write(
                f"\n[run_gurobi] ---------- BRPWR-Gurobi log ends ----------\n"
                f"[run_gurobi] subprocess returncode: {rc}\n"
                f"[run_gurobi] wall_sec: {wall_sec:.2f}\n"
            )
    finally:
        # Cleanup: remove symlink + shim, no matter what happened.
        try:
            if target_link.is_symlink() or target_link.exists():
                target_link.unlink()
        except OSError as e:
            print(f"[run_gurobi] WARN: could not remove symlink {target_link}: {e}",
                  file=sys.stderr)
        try:
            if shim_path.exists():
                shim_path.unlink()
        except OSError as e:
            print(f"[run_gurobi] WARN: could not remove shim {shim_path}: {e}",
                  file=sys.stderr)

    # Locate BRPWR-Gurobi's per-run output dir and parse summary.txt.
    sol_dir = _detect_solution_dir(
        brpwr_root,
        n_station,
        inst_no,
        args.num_trucks,
        args.num_repairers,
        args.n_intervals,
        args.time_interval,
        args.has_repairer,
        started_after,
    )
    if sol_dir is None:
        print(
            "[run_gurobi] WARN: could not locate BRPWR-Gurobi solution dir; "
            "writing result.csv with status=error",
            file=sys.stderr,
        )
        info = {"sol_time": None, "obj": None, "lb": None, "status_int": None}
    else:
        info = _parse_summary(sol_dir / "summary.txt")
        try:
            shutil.copy2(sol_dir / "summary.txt", output_dir / "summary.txt")
        except OSError:
            pass

    solution_json = _latest_solution_json(sol_dir, started_after) if sol_dir is not None else None
    solution_info = _parse_solution_json(solution_json)
    copied_solution_json = ""
    if solution_json is not None:
        copied = output_dir / "solution.json"
        try:
            shutil.copy2(solution_json, copied)
            copied_solution_json = str(copied)
        except OSError:
            copied_solution_json = str(solution_json)

    sol_count_positive = (info["obj"] is not None)
    if rc != 0 and info["status_int"] is None:
        status = "error"
    elif info["status_int"] is None:
        status = "error"
    else:
        status = _normalize_status(info["status_int"], sol_count_positive)

    obj_val = info["obj"] if info["obj"] is not None else ""
    lb = info["lb"] if info["lb"] is not None else ""
    if isinstance(obj_val, float) and isinstance(lb, float) and obj_val != 0.0:
        mip_gap = (obj_val - lb) / abs(obj_val)
    else:
        mip_gap = ""
    # Prefer Gurobi's own runtime if available (more precise).
    runtime_recorded = info["sol_time"] if info["sol_time"] is not None else wall_sec

    with result_csv.open("w", newline="") as csvf:
        writer = csv.writer(csvf)
        writer.writerow([
            "instance_path",
            "n_station",
            "n_truck",
            "n_repairer",
            "time_limit",
            "threads",
            "mip_gap_target",
            "inst_no",
            "obj_val",
            "dissat",
            "emission",
            "cpu_time",
            "lower_bound",
            "mip_gap",
            "wall_sec",
            "status",
            "solution_dir",
            "solution_json",
        ])
        writer.writerow([
            str(instance),
            n_station,
            args.num_trucks,
            args.num_repairers,
            args.time_limit,
            args.threads,
            args.mip_gap,
            inst_no,
            obj_val,
            solution_info["dissat"] if solution_info["dissat"] is not None else "",
            solution_info["emission"] if solution_info["emission"] is not None else "",
            solution_info["cpu_time"] if solution_info["cpu_time"] is not None else "",
            lb,
            mip_gap,
            f"{runtime_recorded:.2f}" if runtime_recorded is not None else "",
            status,
            str(sol_dir) if sol_dir is not None else "",
            copied_solution_json,
        ])

    print(
        f"[run_gurobi] done. status={status} obj={obj_val} lb={lb} "
        f"wall={wall_sec:.2f}s -> {result_csv}"
    )
    # Non-zero exit only on hard error (subprocess failed AND no result parsed).
    if status == "error" and (rc != 0 or info["status_int"] is None):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
