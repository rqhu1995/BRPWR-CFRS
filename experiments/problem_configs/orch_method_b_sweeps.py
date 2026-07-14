"""Method B full-problem runs for Paper 3 problem-configuration tables.

This runner mirrors the Method C problem-configuration rows that are intended
for final review tables. It varies one parameter at a time and fixes all
others at the final default values.
"""
from __future__ import annotations

import argparse
import csv
import multiprocessing as mp
import os
import subprocess
import sys
import time
from dataclasses import dataclass
from pathlib import Path
from typing import Any


ROOT = Path("/home/runqiu/brp-series/paper3/code")
RUNNER = ROOT / "experiments" / "problem_configs" / "run_method_b_sweep_cell.py"
OUT_ROOT = ROOT / "results" / "final_600s" / "problem_configs" / "method_b"
METHOD_C_ROOT = ROOT / "results" / "final_600s" / "problem_configs"

SIZES = [400, 500, 800, 1000, 2000]
K_BY_SIZE = {400: 4, 500: 5, 800: 8, 1000: 10, 2000: 20}
ALGOS = [1, 2, 3, 4, 5]
DEFAULT_Q = 25
DEFAULT_T = 7200.0
GA_TIME_LIMIT = 600.0
NB_ITER_NO_IMP = 5000

EFFECTIVE_QT_INSTS = {
    400: [103, 104, 108, 109, 110],
    500: [106, 108, 111, 112, 113],
    800: [101, 102, 103, 104, 105],
    1000: [100, 102, 104, 106, 107],
    2000: [100, 101, 102, 103, 104],
}
BASE_INSTS = [100, 101, 102, 103, 104]

LEVELS = {
    "Q": [15, 20, 25, 30, 35],
    "T": [3600, 5400, 7200, 9000, 10800],
    "broken": [0.00, 0.25, 0.50, 0.75, 1.00, 1.25, 1.50, 1.75, 2.00],
}


@dataclass(frozen=True)
class Cell:
    dimension: str
    size: int
    inst_seed: int
    algo_seed: int
    level: float

    @property
    def k(self) -> int:
        return K_BY_SIZE[self.size]

    @property
    def vehicle_capacity(self) -> int:
        return int(self.level) if self.dimension == "Q" else DEFAULT_Q

    @property
    def route_time_budget(self) -> float:
        return float(self.level) if self.dimension == "T" else DEFAULT_T

    @property
    def level_label(self) -> str:
        if self.dimension == "broken":
            return f"r{self.level:.2f}".replace(".", "p")
        return f"{self.dimension}{int(self.level)}"

    @property
    def name(self) -> str:
        return f"n{self.size}_inst{self.inst_seed}_algo{self.algo_seed}_{self.level_label}"

    def instance_path(self) -> Path:
        if self.dimension == "broken":
            label = f"r{self.level:.2f}".replace(".", "p")
            return (
                METHOD_C_ROOT / "_instances" / "broken" / label /
                f"n{self.size}" / f"instance_seed{self.inst_seed}.h5"
            )
        return ROOT / "data" / f"n{self.size}" / f"instance_seed{self.inst_seed}.h5"

    def out_csv(self, out_root: Path) -> Path:
        return out_root / self.dimension / f"{self.name}.csv"


def csv_complete(path: Path, cell: Cell) -> bool:
    if not path.exists() or path.stat().st_size == 0:
        return False
    try:
        with path.open(newline="") as f:
            rows = list(csv.DictReader(f))
    except csv.Error:
        return False
    if len(rows) != 1:
        return False
    row = rows[0]
    if (row.get("error") or "").strip():
        return False
    try:
        return (
            int(row["size"]) == cell.size
            and int(row["inst_seed"]) == cell.inst_seed
            and int(row["algo_seed"]) == cell.algo_seed
            and int(float(row["vehicle_capacity"])) == cell.vehicle_capacity
            and abs(float(row["route_time_budget"]) - cell.route_time_budget) < 1e-6
            and abs(float(row["ga_time_limit"]) - GA_TIME_LIMIT) < 1e-6
            and int(row["nb_iter_no_imp"]) == NB_ITER_NO_IMP
            and bool((row.get("obj_val") or "").strip())
        )
    except (KeyError, ValueError):
        return False


def build_cells(args: argparse.Namespace) -> list[Cell]:
    cells: list[Cell] = []
    for dim in args.dimensions:
        if dim not in LEVELS:
            raise SystemExit(f"unsupported Method B sweep dimension: {dim}")
        for size in args.sizes:
            insts = EFFECTIVE_QT_INSTS[size] if dim in {"Q", "T"} else BASE_INSTS
            for inst_seed in insts:
                for algo_seed in args.algo_seeds:
                    for level in LEVELS[dim]:
                        cells.append(Cell(dim, size, inst_seed, algo_seed, float(level)))
    return cells


def run_one(payload: tuple[Cell, argparse.Namespace]) -> dict[str, Any]:
    cell, args = payload
    out_csv = cell.out_csv(args.out_root)
    if args.skip_complete and csv_complete(out_csv, cell):
        return {"status": "skip", "message": f"[skip] {cell.name}"}
    instance = cell.instance_path()
    if not instance.exists():
        return {"status": "fail", "message": f"[missing] {cell.name} instance={instance}"}

    out_csv.parent.mkdir(parents=True, exist_ok=True)
    log = args.out_root / "logs" / cell.dimension / f"{cell.name}.log"
    log.parent.mkdir(parents=True, exist_ok=True)
    cmd = [
        sys.executable, str(RUNNER),
        "--dimension", cell.dimension,
        "--level", cell.level_label,
        "--size", str(cell.size),
        "--k", str(cell.k),
        "--inst-seed", str(cell.inst_seed),
        "--algo-seed", str(cell.algo_seed),
        "--instance", str(instance),
        "--vehicle-capacity", str(cell.vehicle_capacity),
        "--route-time-budget", str(cell.route_time_budget),
        "--ga-time-limit", str(GA_TIME_LIMIT),
        "--nb-iter-no-imp", str(NB_ITER_NO_IMP),
        "--csv", str(out_csv),
    ]
    env = os.environ.copy()
    env["PYTHONPATH"] = f"{ROOT / 'build' / 'python'}:{ROOT / 'pipeline'}:" + env.get("PYTHONPATH", "")
    env["LD_LIBRARY_PATH"] = f"/home/runqiu/anaconda3/lib:{ROOT / 'lib'}:" + env.get("LD_LIBRARY_PATH", "")
    env.setdefault("OMP_NUM_THREADS", "1")
    env.setdefault("OPENBLAS_NUM_THREADS", "1")
    env.setdefault("MKL_NUM_THREADS", "1")

    t0 = time.perf_counter()
    try:
        res = subprocess.run(
            cmd,
            cwd=ROOT,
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
        ok = res.returncode == 0 and csv_complete(out_csv, cell)
        tag = "OK" if ok else f"FAIL_rc{res.returncode}"
        return {
            "status": "ok" if ok else "fail",
            "message": f"[{tag}] {cell.name} wall={wall:.0f}s",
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
        return {"status": "fail", "message": f"[TIMEOUT] {cell.name} wall={wall:.0f}s"}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--dimensions", nargs="+", default=["Q", "T", "broken"])
    ap.add_argument("--sizes", nargs="+", type=int, default=SIZES)
    ap.add_argument("--algo-seeds", nargs="+", type=int, default=ALGOS)
    ap.add_argument("--out-root", type=Path, default=OUT_ROOT)
    ap.add_argument("--parallel", type=int, default=8)
    ap.add_argument("--wall-timeout", type=float, default=900.0)
    ap.add_argument("--skip-complete", action="store_true", default=True)
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()

    cells = build_cells(args)
    print(
        f"[method_b_sweeps] cells={len(cells)} dimensions={args.dimensions} "
        f"sizes={args.sizes} algos={args.algo_seeds} parallel={args.parallel}",
        flush=True,
    )
    if args.dry_run:
        by_dim: dict[str, int] = {}
        for cell in cells:
            by_dim[cell.dimension] = by_dim.get(cell.dimension, 0) + 1
        print(by_dim, flush=True)
        return 0

    failures = 0
    with mp.Pool(processes=max(1, args.parallel)) as pool:
        for result in pool.imap_unordered(run_one, [(cell, args) for cell in cells]):
            print(result["message"], flush=True)
            if result["status"] == "fail":
                failures += 1
    print(f"[method_b_sweeps] DONE failures={failures}", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
