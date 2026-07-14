"""Two-phase Method C runner for problem-configuration sweeps.

This keeps the Method C algorithm and Stage B configuration unchanged, but
separates scheduling into:

1. cell-level Stage A jobs that only produce clusters.json;
2. cluster-level Stage B jobs pooled across machines;
3. assembly back into the normal per_cluster.csv and summary.json files.
"""
from __future__ import annotations

import argparse
import concurrent.futures as cf
import datetime as dt
import json
import math
import os
import shutil
import shlex
import socket
import subprocess
import sys
import time
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Any

import h5py
import numpy as np


ROOT = Path("/home/runqiu/brp-series/paper3/code")
INI = ROOT / "data" / "scripts" / "stage_a_largeN.ini"
BUILD_PYTHON = ROOT / "build" / "python"
OUT_ROOT = ROOT / "results" / "final_600s" / "problem_configs"
MANIFEST_DIR = OUT_ROOT / "logs" / "two_phase"
LOG_DIR = OUT_ROOT / "logs" / "two_phase"

DEFAULT_SIZES = [400, 500, 800, 1000, 2000]
DEFAULT_INST_SEEDS = [100, 101, 102, 103, 104]
DEFAULT_ALGO_SEEDS = [1, 2, 3, 4, 5]
DEFAULT_TOTAL_BUDGET = 600.0
DEFAULT_OPERATIONAL_T = 7200.0
DEFAULT_Q = 25
DEFAULT_NB_ITER_NO_IMP = 5000
DEFAULT_HOSTS = ["local:28", "trsp-04:28"]
DEFAULT_REMOTE_HOSTS = ["trsp-04"]
TWO_PHASE_RESULT_DIR = "_two_phase_cluster_results"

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
        return int(self.level) if self.dimension == "cluster_size" else 100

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
        return float(self.level) if self.dimension == "T" else DEFAULT_OPERATIONAL_T

    @property
    def vehicle_capacity(self) -> int:
        return int(self.level) if self.dimension == "Q" else DEFAULT_Q

    @property
    def level_label(self) -> str:
        if self.dimension == "broken":
            return f"r{self.level:.2f}".replace(".", "p")
        if self.dimension == "cluster_size":
            return f"target{int(self.level)}"
        return f"{self.dimension}{int(self.level)}"

    @property
    def name(self) -> str:
        return f"n{self.size}_inst{self.inst_seed}_algo{self.algo_seed}_{self.level_label}"

    def out_dir(self, out_root: Path) -> Path:
        return out_root / self.dimension / self.name


def _ensure_sys_path(build_python: Path = BUILD_PYTHON) -> list[str]:
    bp = str(build_python)
    pipeline = str(ROOT / "pipeline")
    if bp not in sys.path:
        sys.path.insert(0, bp)
    if pipeline not in sys.path:
        sys.path.insert(0, pipeline)
    return [bp, pipeline]


def _atomic_json(path: Path, doc: Any) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(path.suffix + ".tmp")
    with tmp.open("w") as handle:
        json.dump(doc, handle, indent=2)
        handle.write("\n")
    tmp.replace(path)


def _read_jsonl(path: Path) -> list[dict[str, Any]]:
    if not path.exists():
        return []
    rows: list[dict[str, Any]] = []
    with path.open() as handle:
        for line in handle:
            line = line.strip()
            if line:
                rows.append(json.loads(line))
    return rows


def _write_jsonl(path: Path, rows: list[dict[str, Any]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(path.suffix + ".tmp")
    with tmp.open("w") as handle:
        for row in rows:
            handle.write(json.dumps(row, separators=(",", ":")) + "\n")
    tmp.replace(path)


def base_instance_path(size: int, inst_seed: int) -> Path:
    return ROOT / "data" / f"n{size}" / f"instance_seed{inst_seed}.h5"


def broken_variant_path(size: int, inst_seed: int, rate: float, out_root: Path) -> Path:
    label = f"r{rate:.2f}".replace(".", "p")
    return out_root / "_instances" / "broken" / label / f"n{size}" / f"instance_seed{inst_seed}.h5"


def clean_broken_variant(path: Path, rate: float) -> bool:
    try:
        with h5py.File(path, "r") as handle:
            return (
                handle.attrs.get("paper3_variant", "") == "broken_rate"
                and abs(float(handle.attrs.get("broken_rate", -999.0)) - float(rate)) < 1e-9
            )
    except OSError:
        return False


def build_broken_variant(src: Path, dst: Path, rate: float) -> None:
    if dst.exists() and clean_broken_variant(dst, rate):
        return
    dst.parent.mkdir(parents=True, exist_ok=True)
    tmp = dst.with_suffix(dst.suffix + f".tmp.{os.getpid()}")
    if tmp.exists():
        tmp.unlink()
    shutil.copy2(src, tmp)
    with h5py.File(tmp, "r+") as handle:
        cap = handle["/stations/capacity"][:].astype(np.int64)
        cur = handle["/stations/current_usable"][:].astype(np.int64)
        target = handle["/stations/target_usable"][:].astype(np.int64)
        deficit = np.maximum(0, target - cur)
        max_broken = np.maximum(0, cap - cur)
        broken = np.rint(float(rate) * deficit).astype(np.int64)
        broken = np.clip(broken, 0, max_broken).astype(np.int32)
        handle["/stations/current_broken"][...] = broken
        handle.attrs["paper3_variant"] = "broken_rate"
        handle.attrs["broken_rate"] = float(rate)
        handle.attrs["broken_rate_formula"] = (
            "round(rate * max(0, target_usable-current_usable)), "
            "clipped by capacity-current_usable"
        )
    tmp.replace(dst)


def instance_for_cell(cell: Cell, out_root: Path) -> Path:
    if cell.dimension == "broken":
        return broken_variant_path(cell.size, cell.inst_seed, float(cell.level), out_root)
    return base_instance_path(cell.size, cell.inst_seed)


def ensure_instance_for_cell(cell: Cell, out_root: Path) -> Path:
    instance = instance_for_cell(cell, out_root)
    if cell.dimension == "broken":
        build_broken_variant(base_instance_path(cell.size, cell.inst_seed), instance, float(cell.level))
    return instance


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
    if getattr(args, "plan", "generic") == "eatsguard":
        return build_eatsguard_cells(args)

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


def build_eatsguard_cells(args: argparse.Namespace) -> list[Cell]:
    """Exact sweep grid used by final_600s_eatsguard handoff scripts."""
    allowed_pairs = parse_cell_pairs(args.cell_pairs)
    requested_dims = set(args.dimensions)
    cells: list[Cell] = []

    def add(dim: str, sizes: list[int], inst_seeds: list[int]) -> None:
        if dim not in requested_dims:
            return
        for level in LEVELS[dim]:
            for size in sizes:
                for inst_seed in inst_seeds:
                    for algo_seed in args.algo_seeds:
                        if allowed_pairs is not None and (size, algo_seed) not in allowed_pairs:
                            continue
                        cells.append(Cell(dim, float(level), size, inst_seed, algo_seed))

    add("T", [400], list(range(100, 111)))
    add("T", [500], list(range(100, 110)) + [111, 112, 113])
    add("T", [800, 1000, 2000], list(range(100, 110)))
    add("Q", [800, 1000, 2000], list(range(100, 110)))
    add("Q", [400, 500], list(range(100, 130)))
    add("broken", [400, 500, 800, 1000, 2000], list(range(100, 105)))
    add("cluster_size", [400, 500, 800, 1000, 2000], list(range(100, 105)))
    return cells


def cell_from_job(job: dict[str, Any]) -> Cell:
    return Cell(
        dimension=str(job["dimension"]),
        level=float(job["level"]),
        size=int(job["size"]),
        inst_seed=int(job["inst_seed"]),
        algo_seed=int(job["algo_seed"]),
    )


def completed_summary(path: Path, cell: Cell, total_budget: float,
                      nb_iter_no_imp: int = DEFAULT_NB_ITER_NO_IMP) -> bool:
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
        if int(cfg.get("nb_iter_no_imp")) != int(nb_iter_no_imp):
            return False
    except (TypeError, ValueError):
        return False
    if int(agg.get("num_clusters", -1)) != cell.num_clusters:
        return False
    return True


def load_clusters(path: Path):
    _ensure_sys_path()
    from driver import persist

    return persist.load_clusters_json(path)


def has_valid_clusters(cell: Cell, out_root: Path) -> bool:
    clusters_path = cell.out_dir(out_root) / "clusters.json"
    if not clusters_path.exists():
        return False
    try:
        doc = load_clusters(clusters_path)
    except Exception:
        return False
    return doc.num_clusters == cell.num_clusters and doc.num_stations == cell.size


def sweep_cluster_result_path(out_root: Path, cell: Cell, cluster_id: int) -> Path:
    return cell.out_dir(out_root) / TWO_PHASE_RESULT_DIR / f"cluster_{cluster_id:03d}.json"


def clean_cluster_result(path: Path, job: dict[str, Any] | None = None) -> bool:
    try:
        payload = json.loads(path.read_text())
        result = payload["result"]
    except Exception:
        return False
    if result.get("error"):
        return False
    if job is not None:
        if int(result.get("cluster_id", -1)) != int(job["cluster_id"]):
            return False
        got = float(payload.get("job", {}).get("stage_b_budget_sec", -1.0))
        want = float(job["stage_b_budget_sec"])
        if abs(got - want) > 1e-6:
            return False
        old_cfg = payload.get("job", {}).get("stage_b_config", {})
        new_cfg = job.get("stage_b_config", {})
        for key in ("vehicle_capacity", "loading_time", "repair_time",
                    "nb_repairers", "nb_iter_no_imp", "route_time_budget"):
            if old_cfg.get(key) != new_cfg.get(key):
                return False
    return True


def stage_a_job_from_cell(cell: Cell, args: argparse.Namespace) -> dict[str, Any]:
    return {
        "dimension": cell.dimension,
        "level": cell.level,
        "cell": cell.name,
        "size": cell.size,
        "num_clusters": cell.num_clusters,
        "inst_seed": cell.inst_seed,
        "algo_seed": cell.algo_seed,
        "out_root": str(args.out_root),
        "stage_a_config": str(args.stage_a_config),
        "build_python": str(args.build_python),
        "loading_time": args.loading_time,
        "repair_time": args.repair_time,
        "route_time_budget": cell.route_time_budget,
        "vehicle_capacity": cell.vehicle_capacity,
        "min_cluster_size": cell.min_cluster_size,
        "max_cluster_size": cell.max_cluster_size,
    }


def _stage_a_worker(job: dict[str, Any]) -> dict[str, Any]:
    out_root = Path(job["out_root"])
    build_python = Path(job["build_python"])
    _ensure_sys_path(build_python)
    import hgs_euc  # type: ignore
    from driver import persist

    cell = cell_from_job(job)
    instance = ensure_instance_for_cell(cell, out_root)

    params = hgs_euc.Parameters()
    params.load_from_file(str(job["stage_a_config"]))
    params.station_data_path = str(instance)
    params.duration_matrix_path = str(instance)
    params.random_seed = int(cell.algo_seed)
    params.num_of_stations = int(cell.size)
    params.num_of_clusters = int(cell.num_clusters)
    params.time_budget = int(cell.route_time_budget)
    params.vehicle_capacity = int(cell.vehicle_capacity)
    params.load_time = float(job["loading_time"])
    params.repair_time = float(job["repair_time"])
    if cell.min_cluster_size is not None:
        params.min_cluster_size = int(cell.min_cluster_size)
    if cell.max_cluster_size is not None:
        params.max_cluster_size = int(cell.max_cluster_size)

    started = dt.datetime.now().isoformat(timespec="seconds")
    t0 = time.perf_counter()
    result = hgs_euc.solve_clustering(params)
    wall = time.perf_counter() - t0

    out_dir = cell.out_dir(out_root)
    persist.save_from_result(
        out_dir / "clusters.json",
        instance_h5=instance,
        seed=int(cell.algo_seed),
        result=result,
        config={
            "num_stations": params.num_of_stations,
            "num_clusters": params.num_of_clusters,
            "alpha": params.alpha,
            "gamma": params.gamma,
            "time_budget": params.time_budget,
            "load_time": params.load_time,
            "repair_time": params.repair_time,
            "repairer_time_multiplier": params.repairer_time_multiplier,
            "vehicle_capacity": params.vehicle_capacity,
            "min_cluster_size": params.min_cluster_size,
            "max_cluster_size": params.max_cluster_size,
        },
    )
    return {
        "cell": cell.name,
        "status": "ok",
        "objective": float(result.objective),
        "iterations": int(result.iterations),
        "stage_a_elapsed_sec": float(result.elapsed_sec),
        "measured_wall_sec": wall,
        "started_at": started,
        "finished_at": dt.datetime.now().isoformat(timespec="seconds"),
    }


def parse_hosts(values: list[str] | None) -> list[tuple[str, int]]:
    specs = values or DEFAULT_HOSTS
    hosts: list[tuple[str, int]] = []
    for value in specs:
        if ":" not in value:
            raise SystemExit(f"host spec must be NAME:CAPACITY, got {value!r}")
        name, cap_text = value.rsplit(":", 1)
        cap = int(cap_text)
        if not name or cap <= 0:
            raise SystemExit(f"invalid host spec {value!r}")
        hosts.append((name, cap))
    return hosts


def assign_balanced(rows: list[dict[str, Any]], hosts: list[tuple[str, int]],
                    weight_key: str | None = None) -> dict[str, list[dict[str, Any]]]:
    assigned: dict[str, list[dict[str, Any]]] = {name: [] for name, _ in hosts}
    load = {name: 0.0 for name, _ in hosts}
    caps = {name: float(cap) for name, cap in hosts}
    for row in rows:
        host = min(load, key=lambda name: load[name] / caps[name])
        assigned[host].append(row)
        load[host] += float(row.get(weight_key, 1.0) if weight_key else 1.0)
    return assigned


def cmd_stage_a_manifest(args: argparse.Namespace) -> int:
    cells = build_cells(args)
    jobs: list[dict[str, Any]] = []
    complete = clusters = 0
    for cell in cells:
        out_dir = cell.out_dir(args.out_root)
        if completed_summary(out_dir / "summary.json", cell, args.total_budget, args.nb_iter_no_imp):
            complete += 1
            continue
        if has_valid_clusters(cell, args.out_root) and not args.force:
            clusters += 1
            continue
        jobs.append(stage_a_job_from_cell(cell, args))

    assigned = assign_balanced(jobs, parse_hosts(args.host), weight_key=None)
    args.manifest_dir.mkdir(parents=True, exist_ok=True)
    _write_jsonl(args.manifest_dir / "stage_a_jobs_all.jsonl", jobs)
    for host, rows in assigned.items():
        _write_jsonl(args.manifest_dir / f"stage_a_jobs_{host}.jsonl", rows)

    summary = {
        "created_at": dt.datetime.now().isoformat(timespec="seconds"),
        "out_root": str(args.out_root),
        "cells_requested": len(cells),
        "cells_complete": complete,
        "cells_with_clusters": clusters,
        "stage_a_jobs": len(jobs),
        "hosts": [
            {"host": host, "capacity": cap, "jobs": len(assigned[host])}
            for host, cap in parse_hosts(args.host)
        ],
    }
    _atomic_json(args.manifest_dir / "stage_a_assignment_summary.json", summary)
    print(json.dumps(summary, indent=2), flush=True)
    return 0


def cmd_run_stage_a_jobs(args: argparse.Namespace) -> int:
    rows = _read_jsonl(args.manifest)
    pending: list[dict[str, Any]] = []
    skip_complete = skip_clusters = 0
    for row in rows:
        cell = cell_from_job(row)
        out_dir = cell.out_dir(args.out_root)
        if completed_summary(out_dir / "summary.json", cell, args.total_budget, args.nb_iter_no_imp):
            skip_complete += 1
            continue
        if has_valid_clusters(cell, args.out_root) and not args.force:
            skip_clusters += 1
            continue
        row = dict(row)
        row["out_root"] = str(args.out_root)
        row["build_python"] = str(args.build_python)
        pending.append(row)

    print(
        f"[two_phase:sweep-stage-a] manifest={args.manifest} jobs={len(rows)} "
        f"pending={len(pending)} skip_complete={skip_complete} "
        f"skip_clusters={skip_clusters} parallel={args.parallel}",
        flush=True,
    )
    failures = 0
    with cf.ProcessPoolExecutor(max_workers=max(1, args.parallel)) as pool:
        futures = {pool.submit(_stage_a_worker, row): row for row in pending}
        for fut in cf.as_completed(futures):
            row = futures[fut]
            try:
                result = fut.result()
                print(
                    f"[stage-a ok] {result['cell']} "
                    f"elapsed={result['stage_a_elapsed_sec']:.2f}s "
                    f"obj={result['objective']:.6f}",
                    flush=True,
                )
            except Exception as exc:
                failures += 1
                print(f"[stage-a fail] {row['cell']}: {type(exc).__name__}: {exc}", flush=True)
    return 1 if failures else 0


def make_stage_b_config(job_budget: float, cell: Cell, args: argparse.Namespace) -> dict[str, Any]:
    _ensure_sys_path(args.build_python)
    from driver import dispatch

    return asdict(dispatch.StageBConfig(
        vehicle_capacity=cell.vehicle_capacity,
        loading_time=args.loading_time,
        repair_time=args.repair_time,
        nb_repairers=args.num_repairers,
        ga_time_limit=job_budget,
        nb_iter_no_imp=args.nb_iter_no_imp,
        seed_base=cell.algo_seed,
        route_time_budget=cell.route_time_budget,
    ))


def cmd_stage_b_manifest(args: argparse.Namespace) -> int:
    cells = build_cells(args)
    jobs: list[dict[str, Any]] = []
    complete = missing_clusters = skipped_existing = 0
    for cell in cells:
        out_dir = cell.out_dir(args.out_root)
        if completed_summary(out_dir / "summary.json", cell, args.total_budget, args.nb_iter_no_imp):
            complete += 1
            continue
        clusters_path = out_dir / "clusters.json"
        if not clusters_path.exists():
            missing_clusters += 1
            print(f"[manifest missing clusters] {cell.name}", flush=True)
            continue
        doc = load_clusters(clusters_path)
        stage_b_budget = max(args.min_stage_b_budget, args.total_budget - doc.clustering_time_sec)
        cfg = make_stage_b_config(stage_b_budget, cell, args)
        for cluster_id, station_ids in enumerate(doc.clusters):
            job = {
                "job_id": f"{cell.name}_cluster{cluster_id:03d}",
                "dimension": cell.dimension,
                "level": cell.level,
                "cell": cell.name,
                "size": cell.size,
                "inst_seed": cell.inst_seed,
                "algo_seed": cell.algo_seed,
                "cluster_id": cluster_id,
                "station_ids": station_ids,
                "instance": doc.instance,
                "stage_a_objective": doc.objective,
                "stage_a_elapsed_sec": doc.clustering_time_sec,
                "stage_b_budget_sec": stage_b_budget,
                "total_budget_sec": args.total_budget,
                "stage_b_config": cfg,
            }
            if not args.include_existing_results:
                if clean_cluster_result(sweep_cluster_result_path(args.out_root, cell, cluster_id), job):
                    skipped_existing += 1
                    continue
            jobs.append(job)

    if missing_clusters and args.require_clusters:
        print(f"[manifest] missing clusters for {missing_clusters} cells; run Stage A first", flush=True)
        return 2

    assigned = assign_balanced(jobs, parse_hosts(args.host), weight_key=None)
    args.manifest_dir.mkdir(parents=True, exist_ok=True)
    _write_jsonl(args.manifest_dir / "stage_b_jobs_all.jsonl", jobs)
    for host, rows in assigned.items():
        _write_jsonl(args.manifest_dir / f"stage_b_jobs_{host}.jsonl", rows)

    summary = {
        "created_at": dt.datetime.now().isoformat(timespec="seconds"),
        "out_root": str(args.out_root),
        "cells_requested": len(cells),
        "cells_complete": complete,
        "cells_missing_clusters": missing_clusters,
        "cluster_jobs": len(jobs),
        "skipped_existing_results": skipped_existing,
        "hosts": [
            {"host": host, "capacity": cap, "jobs": len(assigned[host]),
             "estimated_waves": len(assigned[host]) / cap}
            for host, cap in parse_hosts(args.host)
        ],
    }
    _atomic_json(args.manifest_dir / "stage_b_assignment_summary.json", summary)
    print(json.dumps(summary, indent=2), flush=True)
    return 0


def _solve_stage_b_job(job: dict[str, Any], build_python: str, host_label: str) -> dict[str, Any]:
    _ensure_sys_path(Path(build_python))
    from driver import dispatch

    started = dt.datetime.now().isoformat(timespec="seconds")
    result = dispatch._solve_one_cluster(  # noqa: SLF001 - intentional reuse
        str(job["instance"]),
        [int(x) for x in job["station_ids"]],
        int(job["cluster_id"]),
        dict(job["stage_b_config"]),
    )
    return {
        "job": job,
        "result": result,
        "host_label": host_label,
        "hostname": socket.gethostname(),
        "started_at": started,
        "finished_at": dt.datetime.now().isoformat(timespec="seconds"),
    }


def cmd_run_stage_b_jobs(args: argparse.Namespace) -> int:
    rows = _read_jsonl(args.manifest)
    pending: list[dict[str, Any]] = []
    skip_complete = skip_result = 0
    for row in rows:
        cell = cell_from_job(row)
        out_dir = cell.out_dir(args.out_root)
        if completed_summary(out_dir / "summary.json", cell, row["total_budget_sec"],
                             int(row["stage_b_config"]["nb_iter_no_imp"])):
            skip_complete += 1
            continue
        if clean_cluster_result(sweep_cluster_result_path(args.out_root, cell, int(row["cluster_id"])), row) and not args.force:
            skip_result += 1
            continue
        pending.append(row)

    print(
        f"[two_phase:sweep-stage-b] manifest={args.manifest} jobs={len(rows)} "
        f"pending={len(pending)} skip_complete={skip_complete} "
        f"skip_result={skip_result} max_workers={args.max_workers} "
        f"host={args.host_label}",
        flush=True,
    )
    failures = 0
    with cf.ProcessPoolExecutor(max_workers=max(1, args.max_workers)) as pool:
        futures = {
            pool.submit(_solve_stage_b_job, row, str(args.build_python), args.host_label): row
            for row in pending
        }
        for fut in cf.as_completed(futures):
            row = futures[fut]
            cell = cell_from_job(row)
            path = sweep_cluster_result_path(args.out_root, cell, int(row["cluster_id"]))
            try:
                payload = fut.result()
                _atomic_json(path, payload)
                result = payload["result"]
                if result.get("error"):
                    failures += 1
                    print(f"[cluster error] {row['job_id']} {result.get('error')}", flush=True)
                else:
                    print(
                        f"[cluster ok] {row['job_id']} obj={result.get('obj_val'):.3f} "
                        f"elapsed={result.get('elapsed_sec'):.1f}s",
                        flush=True,
                    )
            except Exception as exc:
                failures += 1
                _atomic_json(path, {
                    "job": row,
                    "host_label": args.host_label,
                    "hostname": socket.gethostname(),
                    "failed_at": dt.datetime.now().isoformat(timespec="seconds"),
                    "result": {
                        "cluster_id": int(row["cluster_id"]),
                        "station_ids": [int(x) for x in row["station_ids"]],
                        "obj_val": float("nan"),
                        "is_feasible": False,
                        "dissat": float("nan"),
                        "emission": float("nan"),
                        "route_truck": float("nan"),
                        "route_repairer": float("nan"),
                        "operation_time_truck": float("nan"),
                        "operation_time_repairer": float("nan"),
                        "capacity_excess": float("nan"),
                        "chrom_truck": [],
                        "chrom_repairer": [],
                        "elapsed_sec": 0.0,
                        "error": f"{type(exc).__name__}: {exc}",
                    },
                })
                print(f"[cluster fail] {row['job_id']}: {type(exc).__name__}: {exc}", flush=True)
    return 1 if failures else 0


def sync_from_hosts(out_root: Path, hosts: list[str]) -> None:
    out_root.mkdir(parents=True, exist_ok=True)
    for host in hosts:
        print(f"[sync] {host}:{out_root}/ -> {out_root}/", flush=True)
        subprocess.run([
            "rsync", "-a", "--prune-empty-dirs",
            "--include", "*/",
            "--include", "summary.json",
            "--include", "per_cluster.csv",
            "--include", "clusters.json",
            "--include", f"{TWO_PHASE_RESULT_DIR}/***",
            "--include", "_instances/broken/**/*.h5",
            "--exclude", "*",
            f"{host}:{out_root}/",
            str(out_root) + "/",
        ], check=True)


def _stage_b_cfg_from_payload(payload: dict[str, Any]):
    _ensure_sys_path()
    from driver import dispatch

    cfg = payload["job"]["stage_b_config"]
    return dispatch.StageBConfig(
        vehicle_capacity=int(cfg["vehicle_capacity"]),
        loading_time=int(cfg["loading_time"]),
        repair_time=int(cfg["repair_time"]),
        nb_repairers=int(cfg["nb_repairers"]),
        ga_time_limit=float(cfg["ga_time_limit"]),
        nb_iter_no_imp=int(cfg["nb_iter_no_imp"]),
        mu=int(cfg["mu"]),
        lambda_=int(cfg["lambda_"]),
        it_edu=int(cfg["it_edu"]),
        seed_base=cfg["seed_base"],
        route_time_budget=cfg["route_time_budget"],
    )


def cmd_assemble(args: argparse.Namespace) -> int:
    if args.sync:
        sync_from_hosts(args.out_root, args.sync_host or DEFAULT_REMOTE_HOSTS)

    _ensure_sys_path(args.build_python)
    from driver import dispatch
    from driver.run_end_to_end import write_per_cluster_csv, write_summary_json

    cells = build_cells(args)
    assembled = already_complete = incomplete = error_cells = 0
    details: list[str] = []
    for cell in cells:
        out_dir = cell.out_dir(args.out_root)
        if completed_summary(out_dir / "summary.json", cell, args.total_budget, args.nb_iter_no_imp):
            already_complete += 1
            continue
        clusters_path = out_dir / "clusters.json"
        if not clusters_path.exists():
            incomplete += 1
            details.append(f"{cell.name}: missing clusters.json")
            continue
        doc = load_clusters(clusters_path)
        payloads: list[dict[str, Any]] = []
        missing: list[int] = []
        for cluster_id in range(len(doc.clusters)):
            path = sweep_cluster_result_path(args.out_root, cell, cluster_id)
            if not path.exists():
                missing.append(cluster_id)
                continue
            payloads.append(json.loads(path.read_text()))
        if missing:
            incomplete += 1
            details.append(f"{cell.name}: missing cluster results {missing[:5]}")
            continue

        payloads.sort(key=lambda row: int(row["result"]["cluster_id"]))
        results = [dispatch.ClusterResult(**payload["result"]) for payload in payloads]
        aggregate = dispatch.summarize(results)
        stage_b_cfg = _stage_b_cfg_from_payload(payloads[0])
        write_per_cluster_csv(out_dir / "per_cluster.csv", results)
        write_summary_json(
            out_dir / "summary.json",
            instance=doc.instance,
            seed=doc.seed,
            stage_a_objective=doc.objective,
            stage_a_elapsed=doc.clustering_time_sec,
            stage_b_elapsed_wall=aggregate.max_cluster_elapsed_sec,
            aggregate=aggregate,
            stage_b_cfg=stage_b_cfg,
            total_budget_sec=args.total_budget,
            stage_b_budget_sec=float(payloads[0]["job"]["stage_b_budget_sec"]),
        )
        summary_doc = json.loads((out_dir / "summary.json").read_text())
        summary_doc["two_phase"] = {
            "assembled_at": dt.datetime.now().isoformat(timespec="seconds"),
            "cluster_result_dir": TWO_PHASE_RESULT_DIR,
            "cluster_result_files": len(payloads),
            "scheduling_only": True,
        }
        _atomic_json(out_dir / "summary.json", summary_doc)
        assembled += 1
        if aggregate.num_errors:
            error_cells += 1
            details.append(f"{cell.name}: assembled with num_errors={aggregate.num_errors}")
        print(
            f"[assemble] {cell.name} clusters={len(results)} "
            f"max_elapsed={aggregate.max_cluster_elapsed_sec:.1f}s "
            f"errors={aggregate.num_errors}",
            flush=True,
        )

    report = {
        "created_at": dt.datetime.now().isoformat(timespec="seconds"),
        "cells_requested": len(cells),
        "already_complete": already_complete,
        "assembled": assembled,
        "incomplete": incomplete,
        "error_cells": error_cells,
        "details": details[:30],
    }
    _atomic_json(args.manifest_dir / "assemble_last_run.json", report)
    print(json.dumps(report, indent=2), flush=True)
    if args.require_complete and (incomplete or error_cells):
        return 2
    return 0


def cmd_status(args: argparse.Namespace) -> int:
    if args.sync:
        sync_from_hosts(args.out_root, args.sync_host or DEFAULT_REMOTE_HOSTS)
    cells = build_cells(args)
    clean = clusters = partial = missing = bad = 0
    result_files = 0
    for cell in cells:
        out_dir = cell.out_dir(args.out_root)
        if completed_summary(out_dir / "summary.json", cell, args.total_budget, args.nb_iter_no_imp):
            clean += 1
        elif (out_dir / "clusters.json").exists():
            clusters += 1
            files = list((out_dir / TWO_PHASE_RESULT_DIR).glob("cluster_*.json"))
            result_files += len(files)
            if files:
                partial += 1
        elif out_dir.exists():
            bad += 1
        else:
            missing += 1
    print(json.dumps({
        "cells": len(cells),
        "clean_summary": clean,
        "clusters_without_clean_summary": clusters,
        "cells_with_two_phase_results": partial,
        "two_phase_result_files": result_files,
        "partial_without_clusters": bad,
        "missing_dirs": missing,
    }, indent=2), flush=True)
    return 0


def safe_session_label(host: str) -> str:
    return host.replace("-", "")


def remote_run(host: str, command: str) -> None:
    if host == "local":
        subprocess.run(["bash", "-lc", command], check=True)
    else:
        subprocess.run(["ssh", host, "bash", "-lc", shlex.quote(command)], check=True)


def cmd_distribute(args: argparse.Namespace) -> int:
    script = Path(__file__).resolve()
    for host in args.host or DEFAULT_REMOTE_HOSTS:
        print(f"[distribute] {host}", flush=True)
        if host != "local":
            subprocess.run([
                "rsync", "-a", str(script),
                f"{host}:{ROOT / 'experiments' / 'problem_configs' / script.name}",
            ], check=True)
            subprocess.run([
                "rsync", "-a", str(args.manifest_dir) + "/",
                f"{host}:{args.manifest_dir}/",
            ], check=True)
    return 0


def _launch_session(host: str, session: str, command: str, log: Path, dry_run: bool) -> None:
    run_cmd = f"{command} > {shlex.quote(str(log))} 2>&1"
    tmux_cmd = f"tmux new-session -d -s {shlex.quote(session)} {shlex.quote('bash -lc ' + shlex.quote(run_cmd))}"
    print(f"[launch] {host} session={session} log={log}", flush=True)
    if dry_run:
        print(tmux_cmd, flush=True)
    else:
        remote_run(host, tmux_cmd)


def cmd_launch_stage_a(args: argparse.Namespace) -> int:
    log_dir = args.out_root / "logs" / "two_phase"
    log_dir.mkdir(parents=True, exist_ok=True)
    for host, workers in parse_hosts(args.host):
        manifest = args.manifest_dir / f"stage_a_jobs_{host}.jsonl"
        session = f"{args.session_prefix}_{safe_session_label(host)}"
        log = log_dir / f"{session}.log"
        command = " ".join([
            f"cd {shlex.quote(str(ROOT))}",
            "&&",
            f"export PYTHONPATH={shlex.quote(str(BUILD_PYTHON))}:{shlex.quote(str(ROOT / 'pipeline'))}:$PYTHONPATH",
            "&&",
            f"export LD_LIBRARY_PATH=/home/runqiu/anaconda3/lib:{shlex.quote(str(ROOT / 'lib'))}:$LD_LIBRARY_PATH",
            "&&",
            "export OMP_NUM_THREADS=1 OPENBLAS_NUM_THREADS=1 MKL_NUM_THREADS=1",
            "&&",
            shlex.quote(args.python_bin),
            "experiments/problem_configs/orch_method_c_sweeps_two_phase.py",
            "run-stage-a-jobs",
            "--manifest", shlex.quote(str(manifest)),
            "--out-root", shlex.quote(str(args.out_root)),
            "--parallel", str(workers),
            "--total-budget", str(args.total_budget),
            "--nb-iter-no-imp", str(args.nb_iter_no_imp),
        ])
        _launch_session(host, session, command, log, args.dry_run)
    return 0


def cmd_launch_stage_b(args: argparse.Namespace) -> int:
    log_dir = args.out_root / "logs" / "two_phase"
    log_dir.mkdir(parents=True, exist_ok=True)
    for host, workers in parse_hosts(args.host):
        manifest = args.manifest_dir / f"stage_b_jobs_{host}.jsonl"
        session = f"{args.session_prefix}_{safe_session_label(host)}"
        log = log_dir / f"{session}.log"
        command = " ".join([
            f"cd {shlex.quote(str(ROOT))}",
            "&&",
            f"export PYTHONPATH={shlex.quote(str(BUILD_PYTHON))}:{shlex.quote(str(ROOT / 'pipeline'))}:$PYTHONPATH",
            "&&",
            f"export LD_LIBRARY_PATH=/home/runqiu/anaconda3/lib:{shlex.quote(str(ROOT / 'lib'))}:$LD_LIBRARY_PATH",
            "&&",
            "export OMP_NUM_THREADS=1 OPENBLAS_NUM_THREADS=1 MKL_NUM_THREADS=1",
            "&&",
            shlex.quote(args.python_bin),
            "experiments/problem_configs/orch_method_c_sweeps_two_phase.py",
            "run-stage-b-jobs",
            "--manifest", shlex.quote(str(manifest)),
            "--out-root", shlex.quote(str(args.out_root)),
            "--max-workers", str(workers),
            "--host-label", shlex.quote(host),
        ])
        _launch_session(host, session, command, log, args.dry_run)
    return 0


def add_cell_args(parser: argparse.ArgumentParser) -> None:
    parser.add_argument("--plan", choices=["generic", "eatsguard"], default="generic")
    parser.add_argument("--dimensions", nargs="+", default=["T", "Q", "broken", "cluster_size"])
    parser.add_argument("--sizes", nargs="+", type=int, default=DEFAULT_SIZES)
    parser.add_argument("--inst-seeds", nargs="+", type=int, default=DEFAULT_INST_SEEDS)
    parser.add_argument("--algo-seeds", nargs="+", type=int, default=DEFAULT_ALGO_SEEDS)
    parser.add_argument("--cell-pairs", nargs="*", default=None)
    parser.add_argument("--out-root", type=Path, default=OUT_ROOT)
    parser.add_argument("--total-budget", type=float, default=DEFAULT_TOTAL_BUDGET)
    parser.add_argument("--nb-iter-no-imp", type=int, default=DEFAULT_NB_ITER_NO_IMP)
    parser.add_argument("--manifest-dir", type=Path, default=MANIFEST_DIR)
    parser.add_argument("--build-python", type=Path, default=BUILD_PYTHON)


def add_stage_a_config_args(parser: argparse.ArgumentParser) -> None:
    parser.add_argument("--stage-a-config", type=Path, default=INI)
    parser.add_argument("--loading-time", type=int, default=60)
    parser.add_argument("--repair-time", type=int, default=300)


def add_stage_b_config_args(parser: argparse.ArgumentParser) -> None:
    parser.add_argument("--loading-time", type=int, default=60)
    parser.add_argument("--repair-time", type=int, default=300)
    parser.add_argument("--num-repairers", type=int, default=1)
    parser.add_argument("--min-stage-b-budget", type=float, default=1.0)


def main(argv: list[str] | None = None) -> int:
    os.environ.setdefault("OMP_NUM_THREADS", "1")
    os.environ.setdefault("OPENBLAS_NUM_THREADS", "1")
    os.environ.setdefault("MKL_NUM_THREADS", "1")

    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_sam = sub.add_parser("stage-a-manifest")
    add_cell_args(p_sam)
    add_stage_a_config_args(p_sam)
    p_sam.add_argument("--host", action="append", default=None)
    p_sam.add_argument("--force", action="store_true")
    p_sam.set_defaults(func=cmd_stage_a_manifest)

    p_rsa = sub.add_parser("run-stage-a-jobs")
    p_rsa.add_argument("--manifest", type=Path, required=True)
    p_rsa.add_argument("--out-root", type=Path, default=OUT_ROOT)
    p_rsa.add_argument("--parallel", type=int, default=8)
    p_rsa.add_argument("--total-budget", type=float, default=DEFAULT_TOTAL_BUDGET)
    p_rsa.add_argument("--nb-iter-no-imp", type=int, default=DEFAULT_NB_ITER_NO_IMP)
    p_rsa.add_argument("--build-python", type=Path, default=BUILD_PYTHON)
    p_rsa.add_argument("--force", action="store_true")
    p_rsa.set_defaults(func=cmd_run_stage_a_jobs)

    p_sbm = sub.add_parser("stage-b-manifest")
    add_cell_args(p_sbm)
    add_stage_b_config_args(p_sbm)
    p_sbm.add_argument("--host", action="append", default=None)
    p_sbm.add_argument("--require-clusters", action="store_true", default=True)
    p_sbm.add_argument("--include-existing-results", action="store_true")
    p_sbm.set_defaults(func=cmd_stage_b_manifest)

    p_rsb = sub.add_parser("run-stage-b-jobs")
    p_rsb.add_argument("--manifest", type=Path, required=True)
    p_rsb.add_argument("--out-root", type=Path, default=OUT_ROOT)
    p_rsb.add_argument("--max-workers", type=int, required=True)
    p_rsb.add_argument("--host-label", default=socket.gethostname())
    p_rsb.add_argument("--build-python", type=Path, default=BUILD_PYTHON)
    p_rsb.add_argument("--force", action="store_true")
    p_rsb.set_defaults(func=cmd_run_stage_b_jobs)

    p_asm = sub.add_parser("assemble")
    add_cell_args(p_asm)
    p_asm.add_argument("--sync", action="store_true")
    p_asm.add_argument("--sync-host", action="append", default=None)
    p_asm.add_argument("--require-complete", action="store_true")
    p_asm.set_defaults(func=cmd_assemble)

    p_status = sub.add_parser("status")
    add_cell_args(p_status)
    p_status.add_argument("--sync", action="store_true")
    p_status.add_argument("--sync-host", action="append", default=None)
    p_status.set_defaults(func=cmd_status)

    p_dist = sub.add_parser("distribute")
    p_dist.add_argument("--manifest-dir", type=Path, default=MANIFEST_DIR)
    p_dist.add_argument("--host", action="append", default=None)
    p_dist.set_defaults(func=cmd_distribute)

    p_lsa = sub.add_parser("launch-stage-a")
    p_lsa.add_argument("--host", action="append", default=None)
    p_lsa.add_argument("--manifest-dir", type=Path, default=MANIFEST_DIR)
    p_lsa.add_argument("--out-root", type=Path, default=OUT_ROOT)
    p_lsa.add_argument("--total-budget", type=float, default=DEFAULT_TOTAL_BUDGET)
    p_lsa.add_argument("--nb-iter-no-imp", type=int, default=DEFAULT_NB_ITER_NO_IMP)
    p_lsa.add_argument("--session-prefix", default="method_c_eatsguard_stage_a")
    p_lsa.add_argument("--python-bin", default="/home/runqiu/anaconda3/bin/python3")
    p_lsa.add_argument("--dry-run", action="store_true")
    p_lsa.set_defaults(func=cmd_launch_stage_a)

    p_lsb = sub.add_parser("launch-stage-b")
    p_lsb.add_argument("--host", action="append", default=None)
    p_lsb.add_argument("--manifest-dir", type=Path, default=MANIFEST_DIR)
    p_lsb.add_argument("--out-root", type=Path, default=OUT_ROOT)
    p_lsb.add_argument("--session-prefix", default="method_c_eatsguard_stage_b")
    p_lsb.add_argument("--python-bin", default="/home/runqiu/anaconda3/bin/python3")
    p_lsb.add_argument("--dry-run", action="store_true")
    p_lsb.set_defaults(func=cmd_launch_stage_b)

    args = parser.parse_args(argv)
    if hasattr(args, "out_root"):
        args.out_root = args.out_root.resolve()
    if hasattr(args, "manifest_dir"):
        args.manifest_dir = args.manifest_dir.resolve()
    if hasattr(args, "build_python"):
        args.build_python = args.build_python.resolve()
    return int(args.func(args))


if __name__ == "__main__":
    raise SystemExit(main())
