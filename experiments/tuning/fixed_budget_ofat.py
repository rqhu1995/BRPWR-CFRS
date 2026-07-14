"""Two-pass fixed-budget OFAT tuning for Paper 3 Method C.

This is the formal replacement for the old no-improvement-driven OFAT tuning.
It uses one N=60 calibration instance and 20 algorithm seeds, with the Method C
end-to-end wall-clock budget fixed at B=600 seconds.

Two-pass execution:
  1. Run all Stage A clustering jobs for the current phase.
  2. Synchronize Stage A outputs to all worker hosts.
  3. Run all Stage B per-cluster routing jobs as a single-core job queue.
  4. Aggregate each Method C cell as:
       total_wall = stage_a_elapsed + max(cluster_elapsed)
  5. Select the phase winner by mean objective, then paired mean rank, then wall.

The script can act as the manager or as an individual Stage A / Stage B worker.
"""
from __future__ import annotations

import argparse
import csv
import json
import math
import os
import shlex
import statistics
import subprocess
import sys
import time
from dataclasses import asdict
from pathlib import Path
from typing import Any


ROOT = Path("/home/runqiu/brp-series/paper3/code")
PIPELINE = ROOT / "pipeline"
BUILD_PYTHON = ROOT / "build" / "python"
BASE_INI = ROOT / "data" / "scripts" / "stage_a_largeN.ini"
INSTANCE = ROOT / "data" / "n60" / "instance_seed999.h5"
OUT_BASE = ROOT / "results" / "fixed_budget_ofat_n60"

N = 60
K = 2
INST_SEED = 999
BUDGET_SEC = 600.0
ALGO_SEEDS = list(range(1, 21))

NO_IMP_DISABLED = 100_000_000
MAX_ITER_DISABLED = 100_000_000

INITIAL_PARAMS = {
    "stage_a_cap_sec": 240.0,
    "mu": 15,
    "lambda": 50,
    "n_elite": 8,
    "n_close": 5,
    "alpha": 0.5,
}

PHASES_FULL = [
    ("phase1_ta", "stage_a_cap_sec", [60, 120, 180, 240, 300]),
    ("phase2_mu", "mu", [5, 10, 15, 20, 25, 30, 40]),
    ("phase3_lambda", "lambda", [20, 30, 40, 50, 60]),
    ("phase4_n_elite", "n_elite", [2, 4, 6, 8, 10, 12]),
    ("phase5_n_close", "n_close", [1, 2, 3, 4, 5, 6, 7]),
    ("phase6_alpha", "alpha", [round(i / 10, 1) for i in range(11)]),
]

PHASES_SMOKE = [
    ("smoke_ta", "stage_a_cap_sec", [2, 3]),
]

DEFAULT_HOSTS = [
    {"name": "local", "slots": 28, "python": "/home/runqiu/anaconda3/bin/python", "env": ""},
    {"name": "trsp-04", "slots": 20, "python": "/home/runqiu/anaconda3/bin/python", "env": ""},
    {
        "name": "brp-rig",
        "slots": 28,
        "python": "/home/runqiu/anaconda3/bin/python",
        "env": "export LD_LIBRARY_PATH=/home/runqiu/brp-series/paper3/code/lib:$LD_LIBRARY_PATH",
    },
]


def ensure_paths() -> None:
    for p in (str(BUILD_PYTHON), str(PIPELINE)):
        if p not in sys.path:
            sys.path.insert(0, p)


def parse_hosts(text: str | None) -> list[dict[str, Any]]:
    if not text:
        return [dict(h) for h in DEFAULT_HOSTS]
    hosts = []
    by_name = {h["name"]: h for h in DEFAULT_HOSTS}
    for item in text.split(","):
        item = item.strip()
        if not item:
            continue
        name, slots_s = item.split(":", 1)
        base = dict(by_name.get(name, {"name": name, "python": "/home/runqiu/anaconda3/bin/python", "env": ""}))
        base["slots"] = int(slots_s)
        hosts.append(base)
    return hosts


def parse_int_list(text: str | None, default: list[int]) -> list[int]:
    if not text:
        return list(default)
    return [int(x.strip()) for x in text.split(",") if x.strip()]


def load_phase_spec(path: Path | None) -> list[tuple[str, str, list[Any]]] | None:
    if path is None:
        return None
    doc = read_json(path)
    raw_phases = doc["phases"] if isinstance(doc, dict) else doc
    phases = []
    for item in raw_phases:
        phases.append((
            str(item["phase"]),
            str(item["param_key"]),
            list(item["candidates"]),
        ))
    return phases


def load_initial_params(path: Path | None) -> dict[str, Any]:
    if path is None:
        return dict(INITIAL_PARAMS)
    doc = read_json(path)
    params = doc.get("initial_params", doc)
    return dict(params)


def q(path_or_text: Any) -> str:
    return shlex.quote(str(path_or_text))


def cell_name(candidate: Any, seed: int) -> str:
    if isinstance(candidate, float):
        cand_s = f"{candidate:.1f}"
    else:
        cand_s = str(candidate)
    return f"cand_{cand_s}_seed_{seed}"


def phase_dir(out_base: Path, phase_name: str) -> Path:
    return out_base / phase_name


def cell_dir(out_base: Path, phase_name: str, candidate: Any, seed: int) -> Path:
    return phase_dir(out_base, phase_name) / "cells" / cell_name(candidate, seed)


def write_json(path: Path, doc: dict[str, Any]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(path.suffix + ".tmp")
    tmp.write_text(json.dumps(doc, indent=2) + "\n")
    tmp.replace(path)


def read_json(path: Path) -> dict[str, Any]:
    with path.open() as f:
        return json.load(f)


def apply_param(params: dict[str, Any], key: str, value: Any) -> dict[str, Any]:
    out = dict(params)
    if key == "lambda":
        out[key] = int(value)
    elif key in {"mu", "n_elite", "n_close"}:
        out[key] = int(value)
    elif key in {"alpha", "stage_a_cap_sec"}:
        out[key] = float(value)
    else:
        raise KeyError(key)
    return out


def configure_stage_a(params: Any, cfg: dict[str, Any], seed: int, out_dir: Path) -> None:
    params.load_from_file(str(BASE_INI))
    params.station_data_path = str(INSTANCE)
    params.duration_matrix_path = str(INSTANCE)
    params.num_of_stations = N
    params.num_of_clusters = K
    params.random_seed = seed

    params.time_limit = float(cfg["stage_a_cap_sec"])
    params.max_iteration_without_improvement = NO_IMP_DISABLED
    params.max_iteration = MAX_ITER_DISABLED
    params.min_subpopulation_size = int(cfg["mu"])
    params.offspring_number_in_one_generation = int(cfg["lambda"])
    params.n_elite = int(cfg["n_elite"])
    params.n_close = int(cfg["n_close"])
    params.alpha = float(cfg["alpha"])
    params.min_cluster_size = 15
    params.max_cluster_size = 45
    params.convergence_log_path = str(out_dir / "convergence.csv")


def stage_a_worker(args: argparse.Namespace) -> int:
    ensure_paths()
    import hgs_euc  # type: ignore

    out_dir = Path(args.cell_dir)
    clusters_path = out_dir / "clusters.json"
    summary_path = out_dir / "stage_a_summary.json"
    if clusters_path.exists() and summary_path.exists() and not args.force:
        return 0

    out_dir.mkdir(parents=True, exist_ok=True)
    cfg = read_json(Path(args.params_json))
    seed = int(args.algo_seed)
    started = time.perf_counter()
    try:
        params = hgs_euc.Parameters()
        configure_stage_a(params, cfg, seed, out_dir)
        result = hgs_euc.solve_clustering(params)
        clusters = [list(c.station_ids) for c in result.solution.clusters]
        stage_a_elapsed = float(result.elapsed_sec)
        stage_b_budget = max(1.0, float(args.budget) - stage_a_elapsed)

        clusters_doc = {
            "instance": str(INSTANCE),
            "seed": seed,
            "objective": float(result.objective),
            "iterations": int(result.iterations),
            "clustering_time_sec": stage_a_elapsed,
            "clusters": [[int(s) for s in c] for c in clusters],
            "config": {
                "protocol": "fixed_budget_ofat_n60_v1",
                "budget_sec": float(args.budget),
                "stage_a_cap_sec": float(cfg["stage_a_cap_sec"]),
                "stage_b_budget_sec": stage_b_budget,
                "num_stations": N,
                "num_clusters": K,
                "max_iteration_without_improvement": NO_IMP_DISABLED,
                "max_iteration": MAX_ITER_DISABLED,
                "min_cluster_size": 15,
                "max_cluster_size": 45,
                **cfg,
            },
        }
        write_json(clusters_path, clusters_doc)
        write_json(summary_path, {
            "ok": True,
            "phase": args.phase,
            "param_key": args.param_key,
            "candidate": args.candidate,
            "algo_seed": seed,
            "budget_sec": float(args.budget),
            "params": cfg,
            "stage_a": {
                "objective": float(result.objective),
                "iterations": int(result.iterations),
                "elapsed_sec": stage_a_elapsed,
            },
            "stage_b_budget_sec": stage_b_budget,
            "wall_sec": time.perf_counter() - started,
            "clusters_path": str(clusters_path),
        })
        return 0
    except Exception as exc:  # noqa: BLE001 - experiment worker records failures.
        write_json(summary_path, {
            "ok": False,
            "phase": args.phase,
            "param_key": args.param_key,
            "candidate": args.candidate,
            "algo_seed": seed,
            "budget_sec": float(args.budget),
            "params": cfg,
            "error": repr(exc),
            "wall_sec": time.perf_counter() - started,
        })
        return 1


def stage_b_worker(args: argparse.Namespace) -> int:
    ensure_paths()
    from driver import dispatch  # type: ignore

    cell = Path(args.cell_dir)
    cluster_id = int(args.cluster_id)
    out_path = cell / "stage_b" / f"cluster_{cluster_id}.json"
    if out_path.exists() and not args.force:
        return 0

    clusters_doc = read_json(cell / "clusters.json")
    clusters = clusters_doc["clusters"]
    station_ids = [int(s) for s in clusters[cluster_id]]
    stage_b_budget = float(clusters_doc["config"]["stage_b_budget_sec"])
    algo_seed = int(clusters_doc["seed"])
    started = time.perf_counter()

    cfg = dispatch.StageBConfig(
        vehicle_capacity=25,
        loading_time=60,
        repair_time=300,
        nb_repairers=1,
        ga_time_limit=stage_b_budget,
        nb_iter_no_imp=NO_IMP_DISABLED,
        seed_base=algo_seed,
    )
    try:
        result_dict = dispatch._solve_one_cluster(
            str(INSTANCE),
            station_ids,
            cluster_id,
            asdict(cfg),
        )
        result_dict["ok"] = result_dict.get("error") is None
        result_dict["stage_b_budget_sec"] = stage_b_budget
        result_dict["algo_seed"] = algo_seed
        result_dict["worker_wall_sec"] = time.perf_counter() - started
        result_dict["config"] = asdict(cfg)
        write_json(out_path, result_dict)
        return 0 if result_dict["ok"] else 1
    except Exception as exc:  # noqa: BLE001
        write_json(out_path, {
            "ok": False,
            "cluster_id": cluster_id,
            "station_ids": station_ids,
            "stage_b_budget_sec": stage_b_budget,
            "algo_seed": algo_seed,
            "error": repr(exc),
            "worker_wall_sec": time.perf_counter() - started,
            "config": asdict(cfg),
        })
        return 1


def write_per_cluster_csv(path: Path, cluster_docs: list[dict[str, Any]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    fields = [
        "cluster_id", "num_stations", "station_ids", "obj_val", "is_feasible",
        "dissat", "emission", "route_truck_sec", "route_repairer_sec",
        "operation_time_truck_sec", "operation_time_repairer_sec",
        "capacity_excess", "elapsed_sec", "error",
    ]
    with path.open("w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=fields)
        writer.writeheader()
        for d in sorted(cluster_docs, key=lambda x: int(x["cluster_id"])):
            writer.writerow({
                "cluster_id": d["cluster_id"],
                "num_stations": len(d.get("station_ids", [])),
                "station_ids": " ".join(str(s) for s in d.get("station_ids", [])),
                "obj_val": d.get("obj_val"),
                "is_feasible": d.get("is_feasible"),
                "dissat": d.get("dissat"),
                "emission": d.get("emission"),
                "route_truck_sec": d.get("route_truck"),
                "route_repairer_sec": d.get("route_repairer"),
                "operation_time_truck_sec": d.get("operation_time_truck"),
                "operation_time_repairer_sec": d.get("operation_time_repairer"),
                "capacity_excess": d.get("capacity_excess"),
                "elapsed_sec": d.get("elapsed_sec"),
                "error": d.get("error") or "",
            })


def aggregate_cell(cell: Path, phase: str, param_key: str, candidate: Any) -> dict[str, Any]:
    ensure_paths()
    from driver import dispatch  # type: ignore

    clusters_doc = read_json(cell / "clusters.json")
    stage_a_doc = read_json(cell / "stage_a_summary.json")
    cluster_docs = [
        read_json(cell / "stage_b" / f"cluster_{i}.json")
        for i in range(len(clusters_doc["clusters"]))
    ]
    results = [dispatch.ClusterResult(**{
        "cluster_id": int(d["cluster_id"]),
        "station_ids": [int(s) for s in d.get("station_ids", [])],
        "obj_val": float(d.get("obj_val", math.nan)),
        "is_feasible": bool(d.get("is_feasible", False)),
        "dissat": float(d.get("dissat", math.nan)),
        "emission": float(d.get("emission", math.nan)),
        "route_truck": float(d.get("route_truck", math.nan)),
        "route_repairer": float(d.get("route_repairer", math.nan)),
        "operation_time_truck": float(d.get("operation_time_truck", math.nan)),
        "operation_time_repairer": float(d.get("operation_time_repairer", math.nan)),
        "capacity_excess": float(d.get("capacity_excess", math.nan)),
        "chrom_truck": d.get("chrom_truck", []),
        "chrom_repairer": d.get("chrom_repairer", []),
        "elapsed_sec": float(d.get("elapsed_sec", d.get("worker_wall_sec", 0.0))),
        "error": d.get("error"),
    }) for d in cluster_docs]
    agg = dispatch.summarize(results)
    stage_a_elapsed = float(clusters_doc["clustering_time_sec"])
    total_wall = stage_a_elapsed + float(agg.max_cluster_elapsed_sec)
    ok = bool(stage_a_doc.get("ok")) and agg.num_errors == 0
    summary = {
        "ok": ok,
        "protocol": "fixed_budget_ofat_n60_v1",
        "phase": phase,
        "param_key": param_key,
        "candidate": candidate,
        "budget_sec": float(clusters_doc["config"]["budget_sec"]),
        "stage_a_cap_sec": float(clusters_doc["config"]["stage_a_cap_sec"]),
        "stage_b_budget_sec": float(clusters_doc["config"]["stage_b_budget_sec"]),
        "instance": str(INSTANCE),
        "inst_seed": INST_SEED,
        "algo_seed": int(clusters_doc["seed"]),
        "num_stations": N,
        "num_clusters": K,
        "params": clusters_doc["config"],
        "stage_a": {
            "objective": float(clusters_doc["objective"]),
            "iterations": int(clusters_doc["iterations"]),
            "elapsed_sec": stage_a_elapsed,
        },
        "stage_b": {
            "config": cluster_docs[0].get("config", {}) if cluster_docs else {},
            "aggregate": asdict(agg),
            "clusters": cluster_docs,
        },
        "total_wall_sec": total_wall,
    }
    write_json(cell / "summary.json", summary)
    write_per_cluster_csv(cell / "per_cluster.csv", cluster_docs)
    return summary


class Job:
    def __init__(self, label: str, argv: list[str], sync_back: Path | None = None) -> None:
        self.label = label
        self.argv = argv
        self.sync_back = sync_back

    def to_dict(self) -> dict[str, Any]:
        return {
            "label": self.label,
            "argv": self.argv,
            "sync_back": str(self.sync_back) if self.sync_back is not None else None,
        }

    @classmethod
    def from_dict(cls, doc: dict[str, Any]) -> "Job":
        sync_back = Path(doc["sync_back"]) if doc.get("sync_back") else None
        return cls(str(doc["label"]), [str(x) for x in doc["argv"]], sync_back=sync_back)


def host_slots(hosts: list[dict[str, Any]]) -> dict[str, int]:
    return {h["name"]: int(h["slots"]) for h in hosts}


def remote_shell_command(host: dict[str, Any], argv: list[str]) -> list[str]:
    cmd_argv = [host["python"], *argv]
    cmd = " ".join(q(a) for a in cmd_argv)
    if host.get("env"):
        cmd = f"{host['env']}; {cmd}"
    cmd = f"cd {q(ROOT)}; {cmd}"
    if host["name"] == "local":
        return ["bash", "-lc", cmd]
    return ["ssh", "-o", "BatchMode=yes", host["name"], f"bash -lc {q(cmd)}"]


def sync_from_host(host: dict[str, Any], path: Path) -> None:
    if host["name"] == "local":
        return
    path.mkdir(parents=True, exist_ok=True)
    src = f"{host['name']}:{path}/"
    subprocess.run(["rsync", "-az", src, f"{path}/"], check=True)


def sync_to_host(host: dict[str, Any], path: Path) -> None:
    if host["name"] == "local":
        return
    subprocess.run(["ssh", "-o", "BatchMode=yes", host["name"], "mkdir", "-p", str(path)], check=True)
    subprocess.run(["rsync", "-az", f"{path}/", f"{host['name']}:{path}/"], check=True)


def sync_file_to_host(host: dict[str, Any], path: Path) -> None:
    if host["name"] == "local":
        return
    subprocess.run(["ssh", "-o", "BatchMode=yes", host["name"], "mkdir", "-p", str(path.parent)], check=True)
    subprocess.run(["rsync", "-az", str(path), f"{host['name']}:{path}"], check=True)


def sync_tree_to_hosts(hosts: list[dict[str, Any]], path: Path) -> None:
    for host in hosts:
        sync_to_host(host, path)


def run_jobs(
    jobs: list[Job],
    hosts: list[dict[str, Any]],
    *,
    logs_dir: Path,
    label: str,
    stop_on_failure: bool = True,
) -> list[dict[str, Any]]:
    logs_dir.mkdir(parents=True, exist_ok=True)
    pending = list(jobs)
    running: list[dict[str, Any]] = []
    completed: list[dict[str, Any]] = []
    slots = host_slots(hosts)
    host_by_name = {h["name"]: h for h in hosts}
    job_counter = 0
    start_time = time.perf_counter()

    def available(host: dict[str, Any]) -> int:
        used = sum(1 for r in running if r["host"] == host["name"])
        return slots[host["name"]] - used

    while pending or running:
        launched = False
        for host in sorted(hosts, key=lambda h: available(h), reverse=True):
            while pending and available(host) > 0:
                job = pending.pop(0)
                job_counter += 1
                log_base = logs_dir / f"{label}_{job_counter:05d}_{host['name']}"
                err = log_base.with_suffix(".err")
                argv = remote_shell_command(host, job.argv)
                with err.open("w") as stderr:
                    proc = subprocess.Popen(
                        argv,
                        stdout=subprocess.DEVNULL,
                        stderr=stderr,
                    )
                running.append({
                    "job": job,
                    "host": host["name"],
                    "proc": proc,
                    "started": time.perf_counter(),
                    "stderr": str(err),
                })
                launched = True
        if launched:
            continue

        time.sleep(2.0)
        still = []
        for r in running:
            rc = r["proc"].poll()
            if rc is None:
                still.append(r)
                continue
            host = host_by_name[r["host"]]
            elapsed = time.perf_counter() - r["started"]
            if r["job"].sync_back is not None:
                try:
                    sync_from_host(host, r["job"].sync_back)
                except Exception as exc:  # noqa: BLE001
                    rc = rc if rc != 0 else 99
                    r["sync_error"] = repr(exc)
            record = {
                "label": r["job"].label,
                "host": r["host"],
                "returncode": rc,
                "elapsed_sec": elapsed,
                "stderr": r["stderr"],
                "sync_error": r.get("sync_error", ""),
            }
            completed.append(record)
            status = "OK" if rc == 0 else f"FAIL{rc}"
            print(
                f"[{label}] {len(completed)}/{len(jobs)} {status} "
                f"{r['host']} {r['job'].label} elapsed={elapsed:.1f}s",
                flush=True,
            )
            if rc != 0 and stop_on_failure:
                for other in still:
                    other["proc"].terminate()
                raise RuntimeError(f"{label}: job failed: {record}")
        running = still
    print(f"[{label}] completed {len(jobs)} jobs in {time.perf_counter() - start_time:.1f}s", flush=True)
    return completed


def run_job_list_worker(args: argparse.Namespace) -> int:
    doc = read_json(Path(args.run_job_list))
    jobs = [Job.from_dict(item) for item in doc["jobs"]]
    host = {
        "name": "local",
        "slots": int(args.job_slots),
        "python": sys.executable,
        "env": "",
    }
    completed = run_jobs(
        jobs,
        [host],
        logs_dir=Path(args.job_log_dir),
        label=str(args.job_label),
    )
    write_json(Path(args.run_job_list).with_suffix(".summary.json"), {
        "ok": all(int(r["returncode"]) == 0 for r in completed),
        "label": args.job_label,
        "slots": int(args.job_slots),
        "jobs": len(jobs),
        "completed": completed,
    })
    return 0 if all(int(r["returncode"]) == 0 for r in completed) else 1


def distribute_jobs(jobs: list[Job], hosts: list[dict[str, Any]]) -> dict[str, list[Job]]:
    assigned = {h["name"]: [] for h in hosts}
    load = {h["name"]: 0.0 for h in hosts}
    slots = {h["name"]: max(1, int(h["slots"])) for h in hosts}
    for job in jobs:
        host = min(hosts, key=lambda h: load[h["name"]] / slots[h["name"]])
        assigned[host["name"]].append(job)
        load[host["name"]] += 1.0
    return assigned


def run_jobs_batched(
    jobs: list[Job],
    hosts: list[dict[str, Any]],
    *,
    logs_dir: Path,
    label: str,
    sync_root: Path,
    script: Path,
) -> list[dict[str, Any]]:
    """Run one batch runner per host, avoiding one SSH connection per cell."""
    logs_dir.mkdir(parents=True, exist_ok=True)
    batch_dir = logs_dir / "batches"
    batch_dir.mkdir(parents=True, exist_ok=True)
    assigned = distribute_jobs(jobs, hosts)
    batch_count = sum(1 for host_jobs in assigned.values() if host_jobs)
    host_by_name = {h["name"]: h for h in hosts}
    running: list[dict[str, Any]] = []
    completed: list[dict[str, Any]] = []
    t0 = time.perf_counter()

    for host in hosts:
        host_jobs = assigned[host["name"]]
        if not host_jobs:
            continue
        host_label = f"{label}_{host['name']}"
        job_list = batch_dir / f"{host_label}.json"
        write_json(job_list, {
            "label": host_label,
            "host": host["name"],
            "slots": int(host["slots"]),
            "jobs": [job.to_dict() for job in host_jobs],
        })
        sync_file_to_host(host, job_list)

        argv = [
            str(script),
            "--run-job-list", str(job_list),
            "--job-slots", str(int(host["slots"])),
            "--job-label", host_label,
            "--job-log-dir", str(logs_dir / f"{host_label}_workers"),
        ]
        out = logs_dir / f"{host_label}.out"
        err = logs_dir / f"{host_label}.err"
        proc = subprocess.Popen(
            remote_shell_command(host, argv),
            stdout=out.open("w"),
            stderr=err.open("w"),
        )
        running.append({
            "host": host["name"],
            "jobs": len(host_jobs),
            "proc": proc,
            "started": time.perf_counter(),
            "stdout": str(out),
            "stderr": str(err),
            "job_list": str(job_list),
        })
        print(
            f"[{label}] launched batch {host['name']} jobs={len(host_jobs)} "
            f"slots={host['slots']}",
            flush=True,
        )

    while running:
        time.sleep(5.0)
        still = []
        for r in running:
            rc = r["proc"].poll()
            if rc is None:
                still.append(r)
                continue
            host = host_by_name[r["host"]]
            sync_error = ""
            try:
                sync_from_host(host, sync_root)
                sync_from_host(host, logs_dir / f"{label}_{host['name']}_workers")
                sync_from_host(host, batch_dir)
            except Exception as exc:  # noqa: BLE001
                sync_error = repr(exc)
                rc = rc if rc != 0 else 99
            rec = {
                "host": r["host"],
                "returncode": rc,
                "jobs": r["jobs"],
                "elapsed_sec": time.perf_counter() - r["started"],
                "stdout": r["stdout"],
                "stderr": r["stderr"],
                "job_list": r["job_list"],
                "sync_error": sync_error,
            }
            completed.append(rec)
            status = "OK" if rc == 0 else f"FAIL{rc}"
            print(
                f"[{label}] batch {len(completed)}/{batch_count} {status} "
                f"{r['host']} jobs={r['jobs']} elapsed={rec['elapsed_sec']:.1f}s",
                flush=True,
            )
            if rc != 0:
                for other in still:
                    other["proc"].terminate()
                raise RuntimeError(f"{label}: host batch failed: {rec}")
        running = still

    print(f"[{label}] completed {len(jobs)} jobs in {time.perf_counter() - t0:.1f}s", flush=True)
    return completed


def write_csv(path: Path, rows: list[dict[str, Any]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    if not rows:
        return
    fields: list[str] = []
    for row in rows:
        for key in row:
            if key not in fields:
                fields.append(key)
    with path.open("w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=fields, extrasaction="ignore")
        writer.writeheader()
        writer.writerows(rows)


def rank_phase(rows: list[dict[str, Any]]) -> None:
    by_seed: dict[int, list[dict[str, Any]]] = {}
    for row in rows:
        by_seed.setdefault(int(row["algo_seed"]), []).append(row)
    for group in by_seed.values():
        valid = [r for r in group if r["ok"] and math.isfinite(float(r["objective"]))]
        valid.sort(key=lambda r: float(r["objective"]))
        for rank, row in enumerate(valid, 1):
            row["rank"] = rank
        for row in group:
            row.setdefault("rank", "")


def summarize_phase(
    phase_path: Path,
    phase_name: str,
    param_key: str,
    candidates: list[Any],
    seeds: list[int],
    base_params: dict[str, Any],
) -> tuple[Any, dict[str, Any]]:
    rows: list[dict[str, Any]] = []
    for cand in candidates:
        for seed in seeds:
            cdir = phase_path / "cells" / cell_name(cand, seed)
            summary = read_json(cdir / "summary.json")
            rows.append({
                "phase": phase_name,
                "param_key": param_key,
                "candidate": cand,
                "algo_seed": seed,
                "ok": bool(summary.get("ok")),
                "objective": float(summary["stage_b"]["aggregate"]["total_obj"])
                if summary.get("ok") else math.inf,
                "stage_a_elapsed_sec": summary["stage_a"]["elapsed_sec"],
                "stage_b_wall_sec": summary["stage_b"]["aggregate"]["max_cluster_elapsed_sec"],
                "total_wall_sec": summary["total_wall_sec"],
                "stage_a_cap_sec": summary["stage_a_cap_sec"],
                "stage_b_budget_sec": summary["stage_b_budget_sec"],
                "num_errors": summary["stage_b"]["aggregate"]["num_errors"],
                "summary_path": str(cdir / "summary.json"),
            })
    rank_phase(rows)
    write_csv(phase_path / "evaluations.csv", rows)

    by_cand: dict[Any, list[dict[str, Any]]] = {}
    for row in rows:
        by_cand.setdefault(row["candidate"], []).append(row)

    summaries = []
    for cand in candidates:
        group = by_cand[cand]
        ok = [r for r in group if r["ok"]]
        objs = [float(r["objective"]) for r in ok]
        ranks = [float(r["rank"]) for r in ok if r["rank"] != ""]
        walls = [float(r["total_wall_sec"]) for r in ok]
        summaries.append({
            "phase": phase_name,
            "param_key": param_key,
            "candidate": cand,
            "n": len(group),
            "n_ok": len(ok),
            "n_fail": len(group) - len(ok),
            "mean_rank": statistics.mean(ranks) if ranks else math.inf,
            "median_rank": statistics.median(ranks) if ranks else math.inf,
            "mean_obj": statistics.mean(objs) if objs else math.inf,
            "median_obj": statistics.median(objs) if objs else math.inf,
            "mean_wall_sec": statistics.mean(walls) if walls else math.inf,
            "median_wall_sec": statistics.median(walls) if walls else math.inf,
        })
    summaries.sort(key=lambda r: (r["mean_obj"], r["mean_rank"], r["mean_wall_sec"]))
    write_csv(phase_path / "phase_summary.csv", summaries)
    winner_row = summaries[0]
    winner = winner_row["candidate"]
    winner_doc = {
        "phase": phase_name,
        "param_key": param_key,
        "winner": winner,
        "base_params_before_phase": base_params,
        "winner_row": winner_row,
        "all_candidates": summaries,
        "selection_rule": "mean objective, then mean paired rank, then mean wall time",
    }
    write_json(phase_path / "winner.json", winner_doc)
    return winner, winner_doc


def make_stage_a_jobs(
    script: Path,
    phase_name: str,
    param_key: str,
    candidates: list[Any],
    seeds: list[int],
    base_params: dict[str, Any],
    out_base: Path,
    budget: float,
    force: bool,
) -> list[Job]:
    jobs = []
    for cand in candidates:
        cfg = apply_param(base_params, param_key, cand)
        for seed in seeds:
            cdir = cell_dir(out_base, phase_name, cand, seed)
            params_path = cdir / "params.json"
            write_json(params_path, cfg)
            if (cdir / "clusters.json").exists() and (cdir / "stage_a_summary.json").exists() and not force:
                continue
            argv = [
                str(script), "--stage-a-cell",
                "--phase", phase_name,
                "--param-key", param_key,
                "--candidate", str(cand),
                "--algo-seed", str(seed),
                "--budget", str(budget),
                "--params-json", str(params_path),
                "--cell-dir", str(cdir),
            ]
            if force:
                argv.append("--force")
            jobs.append(Job(f"{phase_name}:A:{cand}:seed{seed}", argv, sync_back=cdir))
    return jobs


def make_stage_b_jobs(
    script: Path,
    phase_name: str,
    candidates: list[Any],
    seeds: list[int],
    out_base: Path,
    force: bool,
) -> list[Job]:
    jobs = []
    for cand in candidates:
        for seed in seeds:
            cdir = cell_dir(out_base, phase_name, cand, seed)
            clusters_doc = read_json(cdir / "clusters.json")
            for cluster_id in range(len(clusters_doc["clusters"])):
                out_path = cdir / "stage_b" / f"cluster_{cluster_id}.json"
                if out_path.exists() and not force:
                    continue
                argv = [
                    str(script), "--stage-b-cluster",
                    "--cell-dir", str(cdir),
                    "--cluster-id", str(cluster_id),
                ]
                if force:
                    argv.append("--force")
                jobs.append(Job(f"{phase_name}:B:{cand}:seed{seed}:c{cluster_id}", argv, sync_back=cdir / "stage_b"))
    return jobs


def run_manager(args: argparse.Namespace) -> int:
    hosts = parse_hosts(args.hosts)
    seeds = parse_int_list(args.algo_seeds, ALGO_SEEDS)
    custom_phases = load_phase_spec(args.phase_spec_json)
    phases = PHASES_SMOKE if args.smoke else (custom_phases or PHASES_FULL)
    initial_params = load_initial_params(args.initial_params_json)
    budget = float(args.budget)
    out_base = Path(args.out_base).resolve()
    out_base.mkdir(parents=True, exist_ok=True)
    logs_dir = out_base / "logs"
    logs_dir.mkdir(parents=True, exist_ok=True)
    script = Path(__file__).resolve()

    manifest = {
        "protocol": "fixed_budget_ofat_n60_v1",
        "created_at": time.strftime("%Y-%m-%d %H:%M:%S"),
        "budget_sec": budget,
        "instance": str(INSTANCE),
        "inst_seed": INST_SEED,
        "algo_seeds": seeds,
        "initial_params": initial_params,
        "phases": phases,
        "hosts": hosts,
        "smoke": args.smoke,
    }
    write_json(out_base / "manifest.json", manifest)

    print(f"[ofat] out={out_base}", flush=True)
    print(f"[ofat] hosts={hosts}", flush=True)
    print(f"[ofat] seeds={seeds}", flush=True)

    base_params = dict(initial_params)
    history = []
    t0 = time.perf_counter()

    for phase_name, param_key, candidates0 in phases:
        candidates = list(candidates0)
        pdir = phase_dir(out_base, phase_name)
        pdir.mkdir(parents=True, exist_ok=True)
        write_json(pdir / "base_params_before_phase.json", base_params)
        print(
            f"[ofat] {phase_name} key={param_key} candidates={candidates} "
            f"base={base_params}",
            flush=True,
        )

        stage_a_jobs = make_stage_a_jobs(
            script, phase_name, param_key, candidates, seeds, base_params, out_base, budget, args.force
        )
        print(f"[ofat] {phase_name}: Stage A jobs={len(stage_a_jobs)}", flush=True)
        if stage_a_jobs:
            print(f"[ofat] {phase_name}: syncing Stage A input cells to workers", flush=True)
            sync_tree_to_hosts(hosts, pdir / "cells")
        if stage_a_jobs:
            run_jobs_batched(
                stage_a_jobs,
                hosts,
                logs_dir=logs_dir,
                label=f"{phase_name}_stageA",
                sync_root=pdir / "cells",
                script=script,
            )

        print(f"[ofat] {phase_name}: syncing Stage A cells to workers", flush=True)
        sync_tree_to_hosts(hosts, pdir / "cells")

        stage_b_jobs = make_stage_b_jobs(
            script, phase_name, candidates, seeds, out_base, args.force
        )
        print(f"[ofat] {phase_name}: Stage B cluster jobs={len(stage_b_jobs)}", flush=True)
        if stage_b_jobs:
            run_jobs_batched(
                stage_b_jobs,
                hosts,
                logs_dir=logs_dir,
                label=f"{phase_name}_stageB",
                sync_root=pdir / "cells",
                script=script,
            )

        print(f"[ofat] {phase_name}: aggregating cells", flush=True)
        for cand in candidates:
            for seed in seeds:
                cdir = cell_dir(out_base, phase_name, cand, seed)
                aggregate_cell(cdir, phase_name, param_key, cand)

        winner, winner_doc = summarize_phase(
            pdir, phase_name, param_key, candidates, seeds, base_params
        )
        base_params = apply_param(base_params, param_key, winner)
        history.append({
            "phase": phase_name,
            "param_key": param_key,
            "winner": winner,
            "params_after_phase": dict(base_params),
            "winner_doc": winner_doc,
        })
        write_json(out_base / "current_params.json", base_params)
        write_json(out_base / "history.json", {"history": history})
        print(
            f"[ofat] {phase_name} WINNER {param_key}={winner}; "
            f"params now {base_params}",
            flush=True,
        )

    final_doc = {
        "protocol": "fixed_budget_ofat_n60_v1",
        "total_wall_sec": time.perf_counter() - t0,
        "final_params": base_params,
        "history": history,
    }
    write_json(out_base / "final_params.json", final_doc)
    print(f"[ofat] DONE final_params={base_params}", flush=True)
    return 0


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser()
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--stage-a-cell", action="store_true")
    mode.add_argument("--stage-b-cluster", action="store_true")
    mode.add_argument("--run-job-list", type=Path)

    ap.add_argument("--phase")
    ap.add_argument("--param-key")
    ap.add_argument("--candidate")
    ap.add_argument("--algo-seed", type=int)
    ap.add_argument("--budget", type=float, default=BUDGET_SEC)
    ap.add_argument("--params-json", type=Path)
    ap.add_argument("--cell-dir", type=Path)
    ap.add_argument("--cluster-id", type=int)
    ap.add_argument("--out-base", type=Path, default=OUT_BASE)
    ap.add_argument("--hosts")
    ap.add_argument("--algo-seeds")
    ap.add_argument("--job-slots", type=int, default=1)
    ap.add_argument("--job-label", default="job_batch")
    ap.add_argument("--job-log-dir", type=Path, default=OUT_BASE / "logs" / "job_batch")
    ap.add_argument("--phase-spec-json", type=Path)
    ap.add_argument("--initial-params-json", type=Path)
    ap.add_argument("--smoke", action="store_true")
    ap.add_argument("--force", action="store_true")
    args = ap.parse_args(argv)

    if args.stage_a_cell:
        required = [args.phase, args.param_key, args.candidate, args.algo_seed, args.params_json, args.cell_dir]
        if any(v is None for v in required):
            ap.error("--stage-a-cell requires phase, param key, candidate, algo seed, params json, cell dir")
        return stage_a_worker(args)
    if args.stage_b_cluster:
        if args.cell_dir is None or args.cluster_id is None:
            ap.error("--stage-b-cluster requires --cell-dir and --cluster-id")
        return stage_b_worker(args)
    if args.run_job_list is not None:
        return run_job_list_worker(args)
    return run_manager(args)


if __name__ == "__main__":
    raise SystemExit(main())
