"""Final Method C problem-configuration sweeps for Paper 3.

Runs CFRS/HGS-EUC + per-cluster HGSADC-SBC on the final five-instance grid.
Outputs are written under code/results/final_600s/problem_configs/.

Dimensions:
  T            operational route-time budget
  Q            truck capacity
  broken       deficit-based broken-bike rate
  cluster_size target stations per cluster

The computational budget is always the end-to-end Method C wall-clock budget:
Stage A receives the tuned 120s cap, and Stage B receives the remaining
total-budget time after measured Stage A elapsed time.
"""
from __future__ import annotations

import argparse
import json
import math
import multiprocessing as mp
import os
import shutil
import signal
import subprocess
import sys
import time
from dataclasses import dataclass
from pathlib import Path
from typing import Any

import h5py
import numpy as np


ROOT = Path("/home/runqiu/brp-series/paper3/code")
INI = ROOT / "data" / "scripts" / "stage_a_largeN.ini"
PIPELINE_CWD = ROOT / "pipeline"
OUT_ROOT = ROOT / "results" / "final_600s" / "problem_configs"
VARIANT_ROOT = OUT_ROOT / "_instances"

DEFAULT_SIZES = [400, 500, 800, 1000, 2000]
DEFAULT_INST_SEEDS = [100, 101, 102, 103, 104]
DEFAULT_ALGO_SEEDS = [1, 2, 3, 4, 5]
DEFAULT_TOTAL_BUDGET = 600.0
DEFAULT_OPERATIONAL_T = 7200.0
DEFAULT_Q = 25
DEFAULT_NB_ITER_NO_IMP = 5000

LEVELS = {
    "T": [3600, 5400, 7200, 9000, 10800],
    "Q": [15, 20, 25, 30, 35],
    "broken": [0.00, 0.25, 0.50, 0.75, 1.00, 1.25, 1.50, 1.75, 2.00],
    "cluster_size": [50, 75, 100, 125, 150],
}


@dataclass(frozen=True)
class Cell:
    dimension: str
    level: float
    size: int
    inst_seed: int
    algo_seed: int

    @property
    def target_cluster_size(self) -> int:
        if self.dimension == "cluster_size":
            return int(self.level)
        return 100

    @property
    def num_clusters(self) -> int:
        return max(1, math.ceil(self.size / self.target_cluster_size))

    @property
    def min_cluster_size(self) -> int | None:
        if self.dimension != "cluster_size":
            return None
        return max(1, int(round(0.4 * self.target_cluster_size)))

    @property
    def max_cluster_size(self) -> int | None:
        if self.dimension != "cluster_size":
            return None
        return max(self.min_cluster_size or 1, int(round(1.6 * self.target_cluster_size)))

    @property
    def route_time_budget(self) -> float:
        if self.dimension == "T":
            return float(self.level)
        return DEFAULT_OPERATIONAL_T

    @property
    def vehicle_capacity(self) -> int:
        if self.dimension == "Q":
            return int(self.level)
        return DEFAULT_Q

    @property
    def level_label(self) -> str:
        if self.dimension == "broken":
            return f"r{self.level:.2f}".replace(".", "p")
        if self.dimension == "cluster_size":
            return f"target{int(self.level)}"
        return f"{self.dimension}{int(self.level)}"

    @property
    def name(self) -> str:
        return (
            f"n{self.size}_inst{self.inst_seed}_algo{self.algo_seed}_"
            f"{self.level_label}"
        )

    def out_dir(self, out_root: Path = OUT_ROOT) -> Path:
        return out_root / self.dimension / self.name


def base_instance_path(size: int, inst_seed: int) -> Path:
    return ROOT / "data" / f"n{size}" / f"instance_seed{inst_seed}.h5"


def broken_variant_path(size: int, inst_seed: int, rate: float,
                        out_root: Path = OUT_ROOT) -> Path:
    label = f"r{rate:.2f}".replace(".", "p")
    return out_root / "_instances" / "broken" / label / f"n{size}" / f"instance_seed{inst_seed}.h5"


def build_broken_variant(src: Path, dst: Path, rate: float) -> None:
    if dst.exists() and clean_broken_variant(dst, rate):
        return
    dst.parent.mkdir(parents=True, exist_ok=True)
    tmp = dst.with_suffix(dst.suffix + f".tmp.{os.getpid()}")
    if tmp.exists():
        tmp.unlink()
    shutil.copy2(src, tmp)
    with h5py.File(tmp, "r+") as f:
        cap = f["/stations/capacity"][:].astype(np.int64)
        cur = f["/stations/current_usable"][:].astype(np.int64)
        target = f["/stations/target_usable"][:].astype(np.int64)
        deficit = np.maximum(0, target - cur)
        max_broken = np.maximum(0, cap - cur)
        broken = np.rint(float(rate) * deficit).astype(np.int64)
        broken = np.clip(broken, 0, max_broken).astype(np.int32)
        f["/stations/current_broken"][...] = broken
        f.attrs["paper3_variant"] = "broken_rate"
        f.attrs["broken_rate"] = float(rate)
        f.attrs["broken_rate_formula"] = (
            "round(rate * max(0, target_usable-current_usable)), "
            "clipped by capacity-current_usable"
        )
    tmp.replace(dst)


def clean_broken_variant(path: Path, rate: float) -> bool:
    try:
        with h5py.File(path, "r") as f:
            return (
                f.attrs.get("paper3_variant", "") == "broken_rate"
                and abs(float(f.attrs.get("broken_rate", -999.0)) - float(rate)) < 1e-9
            )
    except OSError:
        return False


def prepare_broken_variants(cells: list[Cell], out_root: Path) -> None:
    needed = sorted({
        (c.size, c.inst_seed, float(c.level))
        for c in cells
        if c.dimension == "broken"
    })
    if not needed:
        return
    print(f"[sweeps] preparing {len(needed)} broken-rate HDF5 variants", flush=True)
    for size, inst_seed, rate in needed:
        src = base_instance_path(size, inst_seed)
        dst = broken_variant_path(size, inst_seed, rate, out_root)
        build_broken_variant(src, dst, rate)


def instance_for_cell(cell: Cell, out_root: Path) -> Path:
    if cell.dimension == "broken":
        return broken_variant_path(cell.size, cell.inst_seed, float(cell.level), out_root)
    return base_instance_path(cell.size, cell.inst_seed)


def completed_summary(path: Path, cell: Cell, total_budget: float) -> bool:
    try:
        doc = json.loads(path.read_text())
    except Exception:
        return False
    agg = doc.get("stage_b", {}).get("aggregate", {})
    if int(agg.get("num_errors", 0) or 0) != 0:
        return False
    budget = doc.get("budget", {})
    if abs(float(budget.get("total_budget_sec", -1.0)) - float(total_budget)) > 1e-6:
        return False
    cfg = doc.get("stage_b", {}).get("config", {})
    try:
        if abs(float(cfg.get("route_time_budget")) - cell.route_time_budget) > 1e-6:
            return False
        if int(cfg.get("vehicle_capacity")) != cell.vehicle_capacity:
            return False
    except (TypeError, ValueError):
        return False
    if int(agg.get("num_clusters", -1)) != cell.num_clusters:
        return False
    return True


def parse_cell_pairs(values: list[str] | None) -> set[tuple[int, int]] | None:
    if not values:
        return None
    pairs: set[tuple[int, int]] = set()
    for value in values:
        if ":" not in value:
            raise SystemExit(f"--cell-pairs entries must be N:algo, got {value!r}")
        n_text, algo_text = value.split(":", 1)
        pairs.add((int(n_text), int(algo_text)))
    return pairs


def build_cells(args: argparse.Namespace) -> list[Cell]:
    allowed_pairs = parse_cell_pairs(args.cell_pairs)
    cells: list[Cell] = []
    for dim in args.dimensions:
        if dim not in LEVELS:
            raise SystemExit(f"unknown dimension {dim!r}; expected one of {sorted(LEVELS)}")
        for level in LEVELS[dim]:
            for size in args.sizes:
                for inst_seed in args.inst_seeds:
                    for algo_seed in args.algo_seeds:
                        if allowed_pairs is not None and (size, algo_seed) not in allowed_pairs:
                            continue
                        cells.append(Cell(dim, float(level), size, inst_seed, algo_seed))
    return cells


def run_one(cell: Cell, args: argparse.Namespace) -> dict[str, Any]:
    out_dir = cell.out_dir(args.out_root)
    summary = out_dir / "summary.json"
    if args.skip_complete and completed_summary(summary, cell, args.total_budget):
        return {"status": "skip", "message": f"[skip] {cell.name}"}

    out_dir.mkdir(parents=True, exist_ok=True)
    instance = instance_for_cell(cell, args.out_root)
    if not instance.exists():
        return {"status": "fail", "message": f"[missing] {cell.name} instance={instance}"}

    cmd = [
        sys.executable, "-m", "driver.run_end_to_end",
        "--instance", str(instance),
        "--output-dir", str(out_dir),
        "--stage-a-config", str(args.stage_a_config),
        "--seed", str(cell.algo_seed),
        "--num-stations", str(cell.size),
        "--num-clusters", str(cell.num_clusters),
        "--vehicle-capacity", str(cell.vehicle_capacity),
        "--stage-a-vehicle-capacity", str(cell.vehicle_capacity),
        "--loading-time", str(args.loading_time),
        "--repair-time", str(args.repair_time),
        "--stage-a-time-budget", str(int(cell.route_time_budget)),
        "--route-time-budget", str(cell.route_time_budget),
        "--ga-time-limit", str(args.ga_time_limit),
        "--nb-iter-no-imp", str(args.nb_iter_no_imp),
        "--total-budget", str(args.total_budget),
        "--max-workers", str(cell.num_clusters),
        "--seed-base", str(cell.algo_seed),
    ]
    if cell.min_cluster_size is not None:
        cmd.extend(["--min-cluster-size", str(cell.min_cluster_size)])
    if cell.max_cluster_size is not None:
        cmd.extend(["--max-cluster-size", str(cell.max_cluster_size)])

    env = os.environ.copy()
    env["PYTHONPATH"] = f"{ROOT / 'build' / 'python'}:{ROOT / 'pipeline'}:" + env.get("PYTHONPATH", "")
    env["LD_LIBRARY_PATH"] = f"/home/runqiu/anaconda3/lib:{ROOT / 'lib'}:" + env.get("LD_LIBRARY_PATH", "")
    env.setdefault("OMP_NUM_THREADS", "1")
    env.setdefault("OPENBLAS_NUM_THREADS", "1")
    env.setdefault("MKL_NUM_THREADS", "1")

    log = args.log_dir / cell.dimension / f"{cell.name}.log"
    log.parent.mkdir(parents=True, exist_ok=True)
    t0 = time.perf_counter()
    try:
        res = subprocess.run(
            cmd,
            cwd=PIPELINE_CWD,
            env=env,
            capture_output=True,
            text=True,
            timeout=args.cell_wall_timeout if args.cell_wall_timeout > 0 else None,
            start_new_session=True,
        )
        wall = time.perf_counter() - t0
        log.write_text(
            "$ " + " ".join(cmd) + "\n\n"
            + "STDOUT\n" + res.stdout + "\n\n"
            + "STDERR\n" + res.stderr
        )
        tag = "OK" if res.returncode == 0 else f"FAIL_rc{res.returncode}"
        return {"status": "ok" if res.returncode == 0 else "fail",
                "message": f"[{tag}] {cell.name} slots={cell.num_clusters} wall={wall:.0f}s"}
    except subprocess.TimeoutExpired as exc:
        try:
            if exc.process and exc.process.pid:
                os.killpg(exc.process.pid, signal.SIGKILL)
        except Exception:
            pass
        wall = time.perf_counter() - t0
        stdout = exc.stdout.decode(errors="replace") if isinstance(exc.stdout, bytes) else (exc.stdout or "")
        stderr = exc.stderr.decode(errors="replace") if isinstance(exc.stderr, bytes) else (exc.stderr or "")
        log.write_text(
            "$ " + " ".join(cmd) + "\n\n"
            + f"TIMEOUT after {wall:.1f}s\n\n"
            + "STDOUT\n" + stdout + "\n\n"
            + "STDERR\n" + stderr
        )
        return {"status": "fail", "message": f"[FAIL_timeout] {cell.name} slots={cell.num_clusters} wall={wall:.0f}s"}


def run_weighted(cells: list[Cell], args: argparse.Namespace) -> int:
    pending = sorted(cells, key=lambda c: (-c.num_clusters, c.dimension, c.size, c.inst_seed, c.algo_seed, c.level))
    running: list[tuple[mp.pool.AsyncResult, Cell]] = []
    failures = 0
    capacity = max(1, args.weighted_capacity)
    pool = mp.Pool(processes=max(1, min(args.max_processes, len(cells) or 1)))
    try:
        while pending or running:
            used = sum(cell.num_clusters for _, cell in running)
            launched = False
            i = 0
            while i < len(pending):
                cell = pending[i]
                if cell.num_clusters > capacity:
                    raise RuntimeError(
                        f"{cell.name} requires {cell.num_clusters} workers, "
                        f"but weighted capacity is {capacity}"
                    )
                if cell.num_clusters <= capacity - used:
                    pending.pop(i)
                    result = pool.apply_async(run_one, (cell, args))
                    running.append((result, cell))
                    used += cell.num_clusters
                    launched = True
                    print(f"[start] {cell.name} slots={cell.num_clusters} used={used}/{capacity}", flush=True)
                    continue
                i += 1

            next_running: list[tuple[mp.pool.AsyncResult, Cell]] = []
            for result, cell in running:
                if not result.ready():
                    next_running.append((result, cell))
                    continue
                try:
                    payload = result.get()
                except Exception as exc:
                    payload = {"status": "fail", "message": f"[FAIL_exc] {cell.name}: {type(exc).__name__}: {exc}"}
                print(payload["message"], flush=True)
                if payload["status"] == "fail":
                    failures += 1
            running = next_running

            if running and not launched:
                time.sleep(5)
            elif running:
                time.sleep(1)
    finally:
        pool.close()
        pool.join()
    return failures


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--dimensions", nargs="+", default=["T", "Q", "broken", "cluster_size"])
    ap.add_argument("--sizes", nargs="+", type=int, default=DEFAULT_SIZES)
    ap.add_argument("--inst-seeds", nargs="+", type=int, default=DEFAULT_INST_SEEDS)
    ap.add_argument("--algo-seeds", nargs="+", type=int, default=DEFAULT_ALGO_SEEDS)
    ap.add_argument("--cell-pairs", nargs="*", default=None,
                    help="Optional exact size/algorithm-seed shard, e.g. 400:2 2000:5.")
    ap.add_argument("--out-root", type=Path, default=OUT_ROOT)
    ap.add_argument("--stage-a-config", type=Path, default=INI)
    ap.add_argument("--total-budget", type=float, default=DEFAULT_TOTAL_BUDGET)
    ap.add_argument("--ga-time-limit", type=float, default=DEFAULT_TOTAL_BUDGET)
    ap.add_argument("--nb-iter-no-imp", type=int, default=DEFAULT_NB_ITER_NO_IMP)
    ap.add_argument("--loading-time", type=int, default=60)
    ap.add_argument("--repair-time", type=int, default=300)
    ap.add_argument("--weighted-capacity", type=int, default=24)
    ap.add_argument("--max-processes", type=int, default=24)
    ap.add_argument("--cell-wall-timeout", type=float, default=900.0)
    ap.add_argument("--skip-complete", action="store_true", default=True)
    ap.add_argument("--no-prepare-broken", action="store_true")
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args(argv)
    args.log_dir = args.out_root / "logs"

    cells = build_cells(args)
    print(
        f"[sweeps] cells={len(cells)} dimensions={args.dimensions} "
        f"sizes={args.sizes} inst_seeds={args.inst_seeds} "
        f"algo_seeds={args.algo_seeds} total_budget={args.total_budget} "
        f"weighted_capacity={args.weighted_capacity}",
        flush=True,
    )
    if args.dry_run:
        by_dim: dict[str, int] = {}
        for cell in cells:
            by_dim[cell.dimension] = by_dim.get(cell.dimension, 0) + 1
        print(json.dumps({"cells_by_dimension": by_dim}, indent=2), flush=True)
        return 0

    if not args.no_prepare_broken:
        prepare_broken_variants(cells, args.out_root)
    failures = run_weighted(cells, args)
    print(f"[sweeps] DONE failures={failures}", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
