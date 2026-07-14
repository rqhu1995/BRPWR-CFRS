"""Two-phase Method C runner for the N=2000 equal-budget experiment.

This separates CFRS clustering (Stage A) from per-cluster HGSADC-SBC routing
(Stage B), so all missing clusterings can be produced first and the resulting
cluster jobs can then be pooled across machines.
"""
from __future__ import annotations

import argparse
import concurrent.futures as cf
import datetime as dt
import json
import os
import re
import shlex
import socket
import subprocess
import sys
import time
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Any


ROOT = Path("/home/runqiu/brp-series/paper3/code")
BASE = ROOT / "results" / "final_600s" / "large_comparison"
OUT_BASE = BASE / "method_c"
INI = ROOT / "data" / "scripts" / "stage_a_largeN.ini"
PIPELINE_CWD = ROOT / "pipeline"
BUILD_PYTHON = ROOT / "build" / "python"
LOG_DIR = BASE / "orchestrator_logs" / "final_600"
MANIFEST_DIR = LOG_DIR / "two_phase"

DEFAULT_TOTAL_BUDGET = 600.0
DEFAULT_NB_ITER_NO_IMP = 5000
DEFAULT_INST_SEEDS = [100, 101, 102, 103, 104]
DEFAULT_ALGO_SEEDS = list(range(1, 21))
TWO_PHASE_RESULT_DIR = "_two_phase_cluster_results"
DEFAULT_HOSTS = ["local:28", "trsp-04:28"]
DEFAULT_REMOTE_HOSTS = ["trsp-04"]

CELLS_BY_SIZE = {
    60: (2, 100),
    200: (2, 1),
    300: (3, 1),
    400: (4, 1),
    500: (5, 1),
    800: (8, 1337),
    1000: (10, 42),
    2000: (20, 42),
}

CELL_RE = re.compile(r"n(?P<size>\d+)_inst(?P<inst>\d+)_algo(?P<algo>\d+)$")


@dataclass(frozen=True)
class Cell:
    size: int
    num_clusters: int
    inst_seed: int
    algo_seed: int

    @property
    def name(self) -> str:
        return f"n{self.size}_inst{self.inst_seed}_algo{self.algo_seed}"

    @property
    def out_dir(self) -> Path:
        return OUT_BASE / self.name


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
    jobs: list[dict[str, Any]] = []
    if not path.exists():
        return jobs
    with path.open() as handle:
        for line in handle:
            line = line.strip()
            if line:
                jobs.append(json.loads(line))
    return jobs


def _write_jsonl(path: Path, rows: list[dict[str, Any]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(path.suffix + ".tmp")
    with tmp.open("w") as handle:
        for row in rows:
            handle.write(json.dumps(row, separators=(",", ":")) + "\n")
    tmp.replace(path)


def resolve_instance_path(size: int, inst_seed: int) -> Path:
    return ROOT / "data" / f"n{size}" / f"instance_seed{inst_seed}.h5"


def build_cells(args: argparse.Namespace) -> list[Cell]:
    cells: list[Cell] = []
    for size in args.sizes:
        if size not in CELLS_BY_SIZE:
            raise SystemExit(f"unknown size {size}; known={sorted(CELLS_BY_SIZE)}")
        default_k, default_inst = CELLS_BY_SIZE[size]
        inst_seeds = args.inst_seeds if args.inst_seeds is not None else [default_inst]
        for inst_seed in inst_seeds:
            for algo_seed in args.algo_seeds:
                cells.append(Cell(size, default_k, inst_seed, algo_seed))
    return cells


def completed_summary(path: Path, total_budget: float | None) -> bool:
    try:
        doc = json.loads(path.read_text())
    except Exception:
        return False
    agg = doc.get("stage_b", {}).get("aggregate", {})
    if int(agg.get("num_errors", 0) or 0) != 0:
        return False
    cfg = doc.get("stage_b", {}).get("config", {})
    try:
        if int(cfg.get("nb_iter_no_imp", 0)) != DEFAULT_NB_ITER_NO_IMP:
            return False
    except (TypeError, ValueError):
        return False
    if total_budget is None:
        return True
    recorded_total = doc.get("budget", {}).get("total_budget_sec")
    if recorded_total is None:
        return False
    if abs(float(recorded_total) - float(total_budget)) > 1e-6:
        return False
    stage_a = float(doc.get("stage_a", {}).get("elapsed_sec") or 0.0)
    stage_b_wall = float(doc.get("stage_b", {}).get("wall_clock_sec") or 0.0)
    return stage_a + stage_b_wall <= float(total_budget) + 90.0


def load_clusters(path: Path):
    _ensure_sys_path()
    from driver import persist

    return persist.load_clusters_json(path)


def has_valid_clusters(cell: Cell) -> bool:
    path = cell.out_dir / "clusters.json"
    if not path.exists():
        return False
    try:
        doc = load_clusters(path)
    except Exception:
        return False
    return doc.num_clusters == cell.num_clusters and doc.num_stations == cell.size


def cluster_result_path(out_base: Path, cell_name: str, cluster_id: int) -> Path:
    return out_base / cell_name / TWO_PHASE_RESULT_DIR / f"cluster_{cluster_id:03d}.json"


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


def _stage_a_worker(task: dict[str, Any]) -> dict[str, Any]:
    _ensure_sys_path(Path(task["build_python"]))
    import hgs_euc  # type: ignore
    from driver import persist

    params = hgs_euc.Parameters()
    params.load_from_file(str(task["stage_a_config"]))
    params.station_data_path = str(task["instance"])
    params.duration_matrix_path = str(task["instance"])
    params.random_seed = int(task["algo_seed"])
    params.num_of_stations = int(task["size"])
    params.num_of_clusters = int(task["num_clusters"])
    if task.get("stage_a_time_budget") is not None:
        params.time_budget = int(task["stage_a_time_budget"])
    if task.get("stage_a_vehicle_capacity") is not None:
        params.vehicle_capacity = int(task["stage_a_vehicle_capacity"])
    if task.get("stage_a_load_time") is not None:
        params.load_time = float(task["stage_a_load_time"])
    if task.get("stage_a_repair_time") is not None:
        params.repair_time = float(task["stage_a_repair_time"])
    if task.get("min_cluster_size") is not None:
        params.min_cluster_size = int(task["min_cluster_size"])
    if task.get("max_cluster_size") is not None:
        params.max_cluster_size = int(task["max_cluster_size"])

    started = dt.datetime.now().isoformat(timespec="seconds")
    t0 = time.perf_counter()
    result = hgs_euc.solve_clustering(params)
    wall = time.perf_counter() - t0

    out_dir = Path(task["out_dir"])
    persist.save_from_result(
        out_dir / "clusters.json",
        instance_h5=Path(task["instance"]),
        seed=int(task["algo_seed"]),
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
        "cell": task["cell"],
        "status": "ok",
        "objective": float(result.objective),
        "iterations": int(result.iterations),
        "stage_a_elapsed_sec": float(result.elapsed_sec),
        "measured_wall_sec": wall,
        "started_at": started,
        "finished_at": dt.datetime.now().isoformat(timespec="seconds"),
    }


def cmd_stage_a(args: argparse.Namespace) -> int:
    global OUT_BASE
    OUT_BASE = args.out_base
    cells = build_cells(args)
    tasks: list[dict[str, Any]] = []
    skipped_complete = skipped_clusters = 0

    for cell in cells:
        summary = cell.out_dir / "summary.json"
        if args.skip_complete and completed_summary(summary, args.total_budget):
            skipped_complete += 1
            continue
        if has_valid_clusters(cell) and not args.force:
            skipped_clusters += 1
            continue
        cell.out_dir.mkdir(parents=True, exist_ok=True)
        tasks.append({
            "cell": cell.name,
            "size": cell.size,
            "num_clusters": cell.num_clusters,
            "inst_seed": cell.inst_seed,
            "algo_seed": cell.algo_seed,
            "instance": str(resolve_instance_path(cell.size, cell.inst_seed)),
            "out_dir": str(cell.out_dir),
            "stage_a_config": str(args.stage_a_config),
            "build_python": str(args.build_python),
            "stage_a_time_budget": args.stage_a_time_budget,
            "stage_a_vehicle_capacity": args.stage_a_vehicle_capacity,
            "stage_a_load_time": args.loading_time,
            "stage_a_repair_time": args.repair_time,
            "min_cluster_size": 15 if cell.size == 60 else None,
            "max_cluster_size": 45 if cell.size == 60 else None,
        })

    print(
        f"[two_phase:stage-a] cells={len(cells)} run={len(tasks)} "
        f"skip_complete={skipped_complete} skip_clusters={skipped_clusters} "
        f"parallel={args.parallel}",
        flush=True,
    )
    if not tasks:
        return 0

    failures = 0
    results: list[dict[str, Any]] = []
    with cf.ProcessPoolExecutor(max_workers=max(1, args.parallel)) as pool:
        futures = {pool.submit(_stage_a_worker, task): task for task in tasks}
        for fut in cf.as_completed(futures):
            task = futures[fut]
            try:
                result = fut.result()
                results.append(result)
                print(
                    f"[stage-a ok] {result['cell']} "
                    f"elapsed={result['stage_a_elapsed_sec']:.2f}s "
                    f"obj={result['objective']:.6f}",
                    flush=True,
                )
            except Exception as exc:
                failures += 1
                print(f"[stage-a fail] {task['cell']}: {type(exc).__name__}: {exc}", flush=True)

    _atomic_json(args.manifest_dir / "stage_a_last_run.json", {
        "created_at": dt.datetime.now().isoformat(timespec="seconds"),
        "parallel": args.parallel,
        "num_tasks": len(tasks),
        "num_failures": failures,
        "results": sorted(results, key=lambda row: row["cell"]),
    })
    return 1 if failures else 0


def parse_hosts(values: list[str]) -> list[tuple[str, int]]:
    hosts: list[tuple[str, int]] = []
    for value in values:
        if ":" not in value:
            raise SystemExit(f"host spec must be NAME:CAPACITY, got {value!r}")
        name, cap_text = value.rsplit(":", 1)
        cap = int(cap_text)
        if not name or cap <= 0:
            raise SystemExit(f"invalid host spec {value!r}")
        hosts.append((name, cap))
    return hosts


def make_stage_b_config(job_budget: float, algo_seed: int, args: argparse.Namespace) -> dict[str, Any]:
    _ensure_sys_path(args.build_python)
    from driver import dispatch

    return asdict(dispatch.StageBConfig(
        vehicle_capacity=args.vehicle_capacity,
        loading_time=args.loading_time,
        repair_time=args.repair_time,
        nb_repairers=args.num_repairers,
        ga_time_limit=job_budget,
        nb_iter_no_imp=args.nb_iter_no_imp,
        seed_base=algo_seed,
        route_time_budget=args.route_time_budget,
    ))


def cmd_build_manifest(args: argparse.Namespace) -> int:
    global OUT_BASE
    OUT_BASE = args.out_base
    cells = build_cells(args)
    jobs: list[dict[str, Any]] = []
    complete = missing_clusters = skipped_existing = 0

    for cell in cells:
        if completed_summary(cell.out_dir / "summary.json", args.total_budget):
            complete += 1
            continue
        clusters_path = cell.out_dir / "clusters.json"
        if not clusters_path.exists():
            missing_clusters += 1
            print(f"[manifest missing clusters] {cell.name}", flush=True)
            continue
        doc = load_clusters(clusters_path)
        stage_b_budget = max(args.min_stage_b_budget, args.total_budget - doc.clustering_time_sec)
        cfg = make_stage_b_config(stage_b_budget, cell.algo_seed, args)
        for cluster_id, station_ids in enumerate(doc.clusters):
            job = {
                "job_id": f"{cell.name}_cluster{cluster_id:03d}",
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
                result_path = cluster_result_path(args.out_base, cell.name, cluster_id)
                if clean_cluster_result(result_path, job):
                    skipped_existing += 1
                    continue
            jobs.append(job)

    if missing_clusters and args.require_clusters:
        print(
            f"[manifest] missing clusters for {missing_clusters} cells; "
            "run stage-a first or drop --require-clusters",
            flush=True,
        )
        return 2

    hosts = parse_hosts(args.host or DEFAULT_HOSTS)
    assigned: dict[str, list[dict[str, Any]]] = {name: [] for name, _ in hosts}
    counts = {name: 0 for name, _ in hosts}
    caps = {name: cap for name, cap in hosts}
    for job in jobs:
        host = min(counts, key=lambda name: counts[name] / caps[name])
        assigned[host].append(job)
        counts[host] += 1

    args.manifest_dir.mkdir(parents=True, exist_ok=True)
    _write_jsonl(args.manifest_dir / "jobs_all.jsonl", jobs)
    for host, rows in assigned.items():
        _write_jsonl(args.manifest_dir / f"jobs_{host}.jsonl", rows)

    summary = {
        "created_at": dt.datetime.now().isoformat(timespec="seconds"),
        "out_base": str(args.out_base),
        "total_budget_sec": args.total_budget,
        "cells_requested": len(cells),
        "cells_complete": complete,
        "cells_missing_clusters": missing_clusters,
        "cluster_jobs": len(jobs),
        "skipped_existing_results": skipped_existing,
        "hosts": [
            {
                "host": host,
                "capacity": caps[host],
                "jobs": len(assigned[host]),
                "estimated_waves": len(assigned[host]) / caps[host],
            }
            for host, _ in hosts
        ],
    }
    _atomic_json(args.manifest_dir / "assignment_summary.json", summary)
    print(json.dumps(summary, indent=2), flush=True)
    return 0


def _solve_manifest_job(job: dict[str, Any], build_python: str, host_label: str) -> dict[str, Any]:
    _ensure_sys_path(Path(build_python))
    from driver import dispatch

    started = dt.datetime.now().isoformat(timespec="seconds")
    result = dispatch._solve_one_cluster(  # noqa: SLF001 - intentional reuse of driver worker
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


def cmd_run_jobs(args: argparse.Namespace) -> int:
    jobs = _read_jsonl(args.manifest)
    pending: list[dict[str, Any]] = []
    skipped_summary = skipped_result = 0
    for job in jobs:
        if completed_summary(args.out_base / job["cell"] / "summary.json", job["total_budget_sec"]):
            skipped_summary += 1
            continue
        result_path = cluster_result_path(args.out_base, job["cell"], int(job["cluster_id"]))
        if clean_cluster_result(result_path, job) and not args.force:
            skipped_result += 1
            continue
        pending.append(job)

    print(
        f"[two_phase:run-jobs] manifest={args.manifest} jobs={len(jobs)} "
        f"pending={len(pending)} skip_summary={skipped_summary} "
        f"skip_result={skipped_result} max_workers={args.max_workers} "
        f"host={args.host_label}",
        flush=True,
    )
    if not pending:
        return 0

    failures = 0
    with cf.ProcessPoolExecutor(max_workers=max(1, args.max_workers)) as pool:
        futures = {
            pool.submit(_solve_manifest_job, job, str(args.build_python), args.host_label): job
            for job in pending
        }
        for fut in cf.as_completed(futures):
            job = futures[fut]
            path = cluster_result_path(args.out_base, job["cell"], int(job["cluster_id"]))
            try:
                payload = fut.result()
                _atomic_json(path, payload)
                result = payload["result"]
                if result.get("error"):
                    failures += 1
                    print(
                        f"[cluster error] {job['job_id']} elapsed={result.get('elapsed_sec'):.1f}s "
                        f"{result.get('error')}",
                        flush=True,
                    )
                else:
                    print(
                        f"[cluster ok] {job['job_id']} obj={result.get('obj_val'):.3f} "
                        f"elapsed={result.get('elapsed_sec'):.1f}s",
                        flush=True,
                    )
            except Exception as exc:
                failures += 1
                _atomic_json(path, {
                    "job": job,
                    "host_label": args.host_label,
                    "hostname": socket.gethostname(),
                    "failed_at": dt.datetime.now().isoformat(timespec="seconds"),
                    "result": {
                        "cluster_id": int(job["cluster_id"]),
                        "station_ids": [int(x) for x in job["station_ids"]],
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
                print(f"[cluster fail] {job['job_id']}: {type(exc).__name__}: {exc}", flush=True)
    return 1 if failures else 0


def sync_from_hosts(out_base: Path, hosts: list[str]) -> None:
    out_base.mkdir(parents=True, exist_ok=True)
    for host in hosts:
        print(f"[sync] {host}:{out_base}/ -> {out_base}/", flush=True)
        subprocess.run([
            "rsync", "-a", "--prune-empty-dirs",
            "--include", "*/",
            "--include", "summary.json",
            "--include", "per_cluster.csv",
            "--include", "clusters.json",
            "--include", f"{TWO_PHASE_RESULT_DIR}/***",
            "--exclude", "*",
            f"{host}:{out_base}/",
            str(out_base) + "/",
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
    global OUT_BASE
    OUT_BASE = args.out_base
    if args.sync:
        sync_from_hosts(args.out_base, args.sync_host or DEFAULT_REMOTE_HOSTS)

    _ensure_sys_path(args.build_python)
    from driver import dispatch
    from driver.run_end_to_end import write_per_cluster_csv, write_summary_json

    cells = build_cells(args)
    assembled = already_complete = incomplete = error_cells = 0
    details: list[str] = []
    for cell in cells:
        out_dir = cell.out_dir
        summary = out_dir / "summary.json"
        if completed_summary(summary, args.total_budget):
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
            path = cluster_result_path(args.out_base, cell.name, cluster_id)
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
    global OUT_BASE
    OUT_BASE = args.out_base
    cells = build_cells(args)
    clean = clusters = partial_results = missing = bad = 0
    result_files = 0
    details: list[str] = []
    for cell in cells:
        out_dir = cell.out_dir
        if completed_summary(out_dir / "summary.json", args.total_budget):
            clean += 1
            continue
        if (out_dir / "clusters.json").exists():
            clusters += 1
            files = list((out_dir / TWO_PHASE_RESULT_DIR).glob("cluster_*.json"))
            result_files += len(files)
            if files:
                partial_results += 1
            details.append(f"{cell.name}: clusters result_files={len(files)}")
        elif out_dir.exists():
            bad += 1
            details.append(f"{cell.name}: partial without clusters")
        else:
            missing += 1
    print(json.dumps({
        "cells": len(cells),
        "clean_summary": clean,
        "clusters_without_clean_summary": clusters,
        "cells_with_two_phase_results": partial_results,
        "two_phase_result_files": result_files,
        "partial_without_clusters": bad,
        "missing_dirs": missing,
        "details": details[:20],
    }, indent=2), flush=True)
    return 0


def safe_session_label(host: str) -> str:
    return host.replace("-", "")


def remote_run(host: str, command: str) -> None:
    if host == "local":
        subprocess.run(["bash", "-lc", command], check=True)
    else:
        subprocess.run(["ssh", host, "bash", "-s"], input=command, text=True, check=True)


def cmd_distribute(args: argparse.Namespace) -> int:
    script = Path(__file__).resolve()
    for host in args.host or DEFAULT_REMOTE_HOSTS:
        print(f"[distribute] {host}", flush=True)
        remote_run(host, f"mkdir -p {shlex.quote(str(ROOT / 'experiments'))} {shlex.quote(str(args.manifest_dir))}")
        if host != "local":
            subprocess.run([
                "rsync", "-a", str(script),
                f"{host}:{ROOT / 'experiments' / script.name}",
            ], check=True)
            subprocess.run([
                "rsync", "-a", str(args.manifest_dir) + "/",
                f"{host}:{args.manifest_dir}/",
            ], check=True)
    return 0


def cmd_launch_jobs(args: argparse.Namespace) -> int:
    hosts = parse_hosts(args.host or DEFAULT_HOSTS)
    manifest_dir = args.manifest_dir.resolve()
    out_base = args.out_base.resolve()
    for host, workers in hosts:
        session = f"{args.session_prefix}_{safe_session_label(host)}"
        manifest = manifest_dir / f"jobs_{host}.jsonl"
        log = LOG_DIR / f"{session}.log"
        run_cmd = " ".join([
            f"cd {shlex.quote(str(ROOT))}",
            "&&",
            f"export PYTHONPATH={shlex.quote(str(BUILD_PYTHON))}:{shlex.quote(str(ROOT / 'pipeline'))}:$PYTHONPATH",
            "&&",
            f"export LD_LIBRARY_PATH=/home/runqiu/anaconda3/lib:{shlex.quote(str(ROOT / 'lib'))}:$LD_LIBRARY_PATH",
            "&&",
            "export OMP_NUM_THREADS=1 OPENBLAS_NUM_THREADS=1 MKL_NUM_THREADS=1",
            "&&",
            shlex.quote(args.python_bin),
            "experiments/main_comparison/orch_method_c_two_phase.py",
            "run-jobs",
            "--manifest", shlex.quote(str(manifest)),
            "--out-base", shlex.quote(str(out_base)),
            "--max-workers", str(workers),
            "--host-label", shlex.quote(host),
            ">", shlex.quote(str(log)),
            "2>&1",
        ])
        tmux_cmd = f"tmux new-session -d -s {shlex.quote(session)} {shlex.quote('bash -lc ' + shlex.quote(run_cmd))}"
        print(f"[launch] {host} session={session} workers={workers}", flush=True)
        if args.dry_run:
            print(f"[launch dry-run] {host}: {tmux_cmd}", flush=True)
        else:
            remote_run(host, tmux_cmd)
    return 0


def add_common_cell_args(parser: argparse.ArgumentParser) -> None:
    parser.add_argument("--sizes", nargs="+", type=int, default=[2000])
    parser.add_argument("--inst-seeds", nargs="+", type=int, default=DEFAULT_INST_SEEDS)
    parser.add_argument("--algo-seeds", nargs="+", type=int, default=DEFAULT_ALGO_SEEDS)
    parser.add_argument("--out-base", type=Path, default=OUT_BASE)
    parser.add_argument("--total-budget", type=float, default=DEFAULT_TOTAL_BUDGET)
    parser.add_argument("--manifest-dir", type=Path, default=MANIFEST_DIR)
    parser.add_argument("--build-python", type=Path, default=BUILD_PYTHON)


def add_stage_b_config_args(parser: argparse.ArgumentParser) -> None:
    parser.add_argument("--vehicle-capacity", type=int, default=25)
    parser.add_argument("--loading-time", type=int, default=60)
    parser.add_argument("--repair-time", type=int, default=300)
    parser.add_argument("--route-time-budget", type=float, default=7200.0)
    parser.add_argument("--num-repairers", type=int, default=1)
    parser.add_argument("--nb-iter-no-imp", type=int, default=DEFAULT_NB_ITER_NO_IMP)
    parser.add_argument("--min-stage-b-budget", type=float, default=1.0)


def main(argv: list[str] | None = None) -> int:
    os.environ.setdefault("OMP_NUM_THREADS", "1")
    os.environ.setdefault("OPENBLAS_NUM_THREADS", "1")
    os.environ.setdefault("MKL_NUM_THREADS", "1")

    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_stage_a = sub.add_parser("stage-a", help="produce missing clusters.json files")
    add_common_cell_args(p_stage_a)
    p_stage_a.add_argument("--stage-a-config", type=Path, default=INI)
    p_stage_a.add_argument("--stage-a-time-budget", type=int, default=7200)
    p_stage_a.add_argument("--stage-a-vehicle-capacity", type=int, default=25)
    p_stage_a.add_argument("--loading-time", type=int, default=60)
    p_stage_a.add_argument("--repair-time", type=int, default=300)
    p_stage_a.add_argument("--parallel", type=int, default=8)
    p_stage_a.add_argument("--force", action="store_true")
    p_stage_a.add_argument("--skip-complete", action="store_true", default=True)
    p_stage_a.set_defaults(func=cmd_stage_a)

    p_manifest = sub.add_parser("build-manifest", help="build cluster-level Stage B manifests")
    add_common_cell_args(p_manifest)
    add_stage_b_config_args(p_manifest)
    p_manifest.add_argument("--host", action="append", default=None)
    p_manifest.add_argument("--require-clusters", action="store_true", default=True)
    p_manifest.add_argument("--include-existing-results", action="store_true")
    p_manifest.set_defaults(func=cmd_build_manifest)

    p_run = sub.add_parser("run-jobs", help="run one host's assigned Stage B cluster jobs")
    p_run.add_argument("--manifest", type=Path, required=True)
    p_run.add_argument("--out-base", type=Path, default=OUT_BASE)
    p_run.add_argument("--max-workers", type=int, required=True)
    p_run.add_argument("--host-label", default=socket.gethostname())
    p_run.add_argument("--build-python", type=Path, default=BUILD_PYTHON)
    p_run.add_argument("--force", action="store_true")
    p_run.set_defaults(func=cmd_run_jobs)

    p_assemble = sub.add_parser("assemble", help="assemble cluster result files into normal Method C outputs")
    add_common_cell_args(p_assemble)
    p_assemble.add_argument("--sync", action="store_true")
    p_assemble.add_argument("--sync-host", action="append", default=None)
    p_assemble.add_argument("--require-complete", action="store_true")
    p_assemble.set_defaults(func=cmd_assemble)

    p_status = sub.add_parser("status", help="summarize two-phase readiness/progress")
    add_common_cell_args(p_status)
    p_status.set_defaults(func=cmd_status)

    p_dist = sub.add_parser("distribute", help="rsync this script and manifests to remote hosts")
    p_dist.add_argument("--manifest-dir", type=Path, default=MANIFEST_DIR)
    p_dist.add_argument("--host", action="append", default=None)
    p_dist.set_defaults(func=cmd_distribute)

    p_launch = sub.add_parser("launch-jobs", help="start run-jobs sessions from built manifests")
    p_launch.add_argument("--host", action="append", default=None)
    p_launch.add_argument("--manifest-dir", type=Path, default=MANIFEST_DIR)
    p_launch.add_argument("--out-base", type=Path, default=OUT_BASE)
    p_launch.add_argument("--session-prefix", default="n2000_7200_two_phase")
    p_launch.add_argument("--python-bin", default="/home/runqiu/anaconda3/bin/python3")
    p_launch.add_argument("--dry-run", action="store_true")
    p_launch.set_defaults(func=cmd_launch_jobs)

    args = parser.parse_args(argv)
    return int(args.func(args))


if __name__ == "__main__":
    raise SystemExit(main())
