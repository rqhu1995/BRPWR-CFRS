#!/usr/bin/env python3
"""Rerun Method B abnormal cells listed by audit_final_abnormal_cells.py."""

from __future__ import annotations

import argparse
import csv
import datetime as dt
import multiprocessing as mp
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path
from typing import Any


CODE_ROOT = Path(__file__).resolve().parents[1]
MANIFEST = CODE_ROOT / "results" / "final_600s_eatsguard" / "tables" / "abnormal_cells_only.csv"
MAIN_RUNNER = CODE_ROOT / "data" / "scripts" / "run_method_b.py"
SWEEP_RUNNER = CODE_ROOT / "experiments" / "problem_configs" / "run_method_b_sweep_cell.py"
LOG_DIR = CODE_ROOT / "results" / "final_600s_eatsguard" / "tables" / "rerun_logs" / "method_b_abnormal"
BACKUP_ROOT = CODE_ROOT / "results" / "final_600s" / "_backup_before_abnormal_method_b_rerun"
DEFAULT_Q = 25
DEFAULT_T = 7200.0
DEFAULT_PYTHON = Path("/home/runqiu/anaconda3/bin/python3")


def k_for_size(n: int) -> int:
    return max(2, (n + 99) // 100)


def read_manifest(path: Path) -> list[dict[str, str]]:
    with path.open(newline="") as f:
        rows = [row for row in csv.DictReader(f) if row.get("method") == "B"]
    by_path: dict[str, dict[str, str]] = {}
    for row in rows:
        path_key = row["path"]
        # Prefer the large-comparison row over duplicated cluster-size rows.
        if path_key not in by_path or row["scope"] == "large":
            by_path[path_key] = row
    return list(by_path.values())


def instance_path(row: dict[str, str]) -> Path:
    n = int(row["n"])
    inst = int(row["inst_seed"])
    dim = row["dimension"]
    if dim == "broken":
        label = row["level_label"]
        return CODE_ROOT / "results" / "final_600s" / "problem_configs" / "_instances" / "broken" / label / f"n{n}" / f"instance_seed{inst}.h5"
    return CODE_ROOT / "data" / f"n{n}" / f"instance_seed{inst}.h5"


def command_for(
    row: dict[str, str],
    tmp_csv: Path,
    ga_time_limit: float,
    nb_iter_no_imp: int,
    python_bin: Path,
) -> list[str]:
    n = int(row["n"])
    inst = int(row["inst_seed"])
    algo = int(row["algo_seed"])
    dim = row["dimension"]
    if "/large_comparison/" in row["path"] or row["scope"] == "large":
        return [
            str(python_bin),
            str(MAIN_RUNNER),
            "--sizes",
            str(n),
            "--inst-seeds",
            str(inst),
            "--algo-seeds",
            str(algo),
            "--k-override",
            str(k_for_size(n)),
            "--route-time-budget",
            str(DEFAULT_T),
            "--ga-time-limit",
            str(ga_time_limit),
            "--nb-iter-no-imp",
            str(nb_iter_no_imp),
            "--csv",
            str(tmp_csv),
        ]

    level = float(row["level"])
    vehicle_capacity = int(level) if dim == "Q" else DEFAULT_Q
    route_time_budget = level if dim == "T" else DEFAULT_T
    return [
        str(python_bin),
        str(SWEEP_RUNNER),
        "--dimension",
        dim,
        "--level",
        row["level_label"],
        "--size",
        str(n),
        "--k",
        str(k_for_size(n)),
        "--inst-seed",
        str(inst),
        "--algo-seed",
        str(algo),
        "--instance",
        str(instance_path(row)),
        "--vehicle-capacity",
        str(vehicle_capacity),
        "--route-time-budget",
        str(route_time_budget),
        "--ga-time-limit",
        str(ga_time_limit),
        "--nb-iter-no-imp",
        str(nb_iter_no_imp),
        "--csv",
        str(tmp_csv),
    ]


def classify_csv(path: Path) -> str:
    if not path.exists() or path.stat().st_size == 0:
        return "missing"
    try:
        with path.open(newline="") as f:
            rows = list(csv.DictReader(f))
    except csv.Error:
        return "malformed"
    if not rows:
        return "malformed"
    row = rows[-1]
    if (row.get("error") or "").strip():
        return "error"
    if not (row.get("obj_val") or "").strip():
        return "malformed"
    feasible = (row.get("is_feasible") or "").strip().lower()
    if feasible not in {"true", "1", "yes"}:
        return "infeasible"
    return "ok"


def backup_existing(path: Path, backup_root: Path) -> None:
    if not path.exists():
        return
    try:
        rel = path.relative_to(CODE_ROOT / "results" / "final_600s")
    except ValueError:
        rel = Path(path.name)
    target = backup_root / rel
    target.parent.mkdir(parents=True, exist_ok=True)
    if not target.exists():
        shutil.copy2(path, target)


def run_one(payload: tuple[dict[str, str], argparse.Namespace]) -> dict[str, Any]:
    row, args = payload
    out_csv = Path(row["path"])
    log_name = out_csv.name.replace(".csv", "") + ".log"
    if row["dimension"]:
        log_name = f"{row['dimension']}_{log_name}"
    log = args.log_dir / log_name
    log.parent.mkdir(parents=True, exist_ok=True)
    tmp_csv = out_csv.with_name(out_csv.name + f".rerun_tmp_{os.getpid()}")
    if tmp_csv.exists():
        tmp_csv.unlink()

    inst = instance_path(row)
    if not inst.exists():
        return {"status": "missing_instance", "cell": cell_name(row), "path": str(inst)}

    cmd = command_for(row, tmp_csv, args.ga_time_limit, args.nb_iter_no_imp, args.python_bin)
    env = os.environ.copy()
    env["PYTHONPATH"] = f"{CODE_ROOT / 'build' / 'python'}:{CODE_ROOT / 'pipeline'}:" + env.get("PYTHONPATH", "")
    env["LD_LIBRARY_PATH"] = f"/home/runqiu/anaconda3/lib:{CODE_ROOT / 'lib'}:" + env.get("LD_LIBRARY_PATH", "")
    env.setdefault("OMP_NUM_THREADS", "1")
    env.setdefault("OPENBLAS_NUM_THREADS", "1")
    env.setdefault("MKL_NUM_THREADS", "1")

    t0 = time.perf_counter()
    try:
        res = subprocess.run(
            cmd,
            cwd=CODE_ROOT,
            env=env,
            capture_output=True,
            text=True,
            timeout=args.wall_timeout,
        )
        wall = time.perf_counter() - t0
        log.write_text(
            "$ " + " ".join(cmd) + "\n\n"
            + "STDOUT\n" + res.stdout + "\n\n"
            + "STDERR\n" + res.stderr
        )
        new_status = classify_csv(tmp_csv)
        if tmp_csv.exists() and tmp_csv.stat().st_size > 0:
            backup_existing(out_csv, args.backup_root)
            out_csv.parent.mkdir(parents=True, exist_ok=True)
            tmp_csv.replace(out_csv)
        elif tmp_csv.exists():
            tmp_csv.unlink()
        return {
            "status": new_status if res.returncode == 0 else f"rc{res.returncode}_{new_status}",
            "cell": cell_name(row),
            "wall": wall,
            "path": str(out_csv),
        }
    except subprocess.TimeoutExpired as exc:
        wall = time.perf_counter() - t0
        stdout = exc.stdout.decode(errors="replace") if isinstance(exc.stdout, bytes) else (exc.stdout or "")
        stderr = exc.stderr.decode(errors="replace") if isinstance(exc.stderr, bytes) else (exc.stderr or "")
        log.write_text(
            "$ " + " ".join(cmd) + "\n\n"
            + f"TIMEOUT after {wall:.1f}s\n\n"
            + "STDOUT\n" + stdout + "\n\n"
            + "STDERR\n" + stderr
        )
        if tmp_csv.exists():
            tmp_csv.unlink()
        return {"status": "timeout", "cell": cell_name(row), "wall": wall, "path": str(out_csv)}


def cell_name(row: dict[str, str]) -> str:
    label = row["level_label"] or "base"
    return f"{row['scope']}:{row['dimension'] or 'main'}:n{row['n']}_inst{row['inst_seed']}_algo{row['algo_seed']}_{label}"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--manifest", type=Path, default=MANIFEST)
    ap.add_argument("--ga-time-limit", type=float, default=1800.0)
    ap.add_argument("--nb-iter-no-imp", type=int, default=5000)
    ap.add_argument("--parallel", type=int, default=8)
    ap.add_argument("--wall-timeout", type=float, default=None)
    ap.add_argument("--python-bin", type=Path, default=DEFAULT_PYTHON if DEFAULT_PYTHON.exists() else Path(sys.executable))
    ap.add_argument("--backup-root", type=Path, default=None)
    ap.add_argument("--log-dir", type=Path, default=LOG_DIR)
    ap.add_argument("--limit", type=int, default=0, help="Run only the first N deduplicated cells.")
    ap.add_argument("--shard-count", type=int, default=1)
    ap.add_argument("--shard-index", type=int, default=0)
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()

    if args.wall_timeout is None:
        args.wall_timeout = args.ga_time_limit + 900.0
    if args.backup_root is None:
        stamp = dt.datetime.now().strftime("%Y%m%d_%H%M%S")
        args.backup_root = BACKUP_ROOT / stamp

    rows = read_manifest(args.manifest)
    rows.sort(key=lambda r: (int(r["n"]), r["scope"], r["dimension"], r["inst_seed"], r["level_label"], int(r["algo_seed"])))
    if args.shard_count < 1:
        raise SystemExit("--shard-count must be >= 1")
    if args.shard_index < 0 or args.shard_index >= args.shard_count:
        raise SystemExit("--shard-index must satisfy 0 <= index < shard-count")
    rows = [row for idx, row in enumerate(rows) if idx % args.shard_count == args.shard_index]
    if args.limit > 0:
        rows = rows[: args.limit]

    print(
        f"[rerun_b_abnormal] cells={len(rows)} parallel={args.parallel} "
        f"shard={args.shard_index}/{args.shard_count} "
        f"ga_time_limit={args.ga_time_limit}s nb_iter_no_imp={args.nb_iter_no_imp} "
        f"wall_timeout={args.wall_timeout}s",
        flush=True,
    )
    print(f"[rerun_b_abnormal] backup_root={args.backup_root}", flush=True)
    if args.dry_run:
        for row in rows[:20]:
            tmp = Path(row["path"]).with_name(Path(row["path"]).name + ".rerun_tmp")
            print(" ".join(command_for(row, tmp, args.ga_time_limit, args.nb_iter_no_imp, args.python_bin)))
        if len(rows) > 20:
            print(f"... {len(rows) - 20} more")
        return 0

    counts: dict[str, int] = {}
    with mp.Pool(processes=max(1, args.parallel)) as pool:
        for result in pool.imap_unordered(run_one, [(row, args) for row in rows]):
            status = str(result["status"])
            counts[status] = counts.get(status, 0) + 1
            wall = float(result.get("wall") or 0.0)
            print(f"[{status}] {result['cell']} wall={wall:.0f}s", flush=True)
    print("[rerun_b_abnormal] status counts:", counts, flush=True)
    return 0 if all(status == "ok" for status in counts) else 1


if __name__ == "__main__":
    raise SystemExit(main())
