"""Tier C-4: end-to-end Stage A (HGS-EUC) → persist → Stage B (HGSADC-SBC).

Usage:
    python3 -m driver.run_end_to_end --instance n50_1.h5 --output-dir runs/s42 \\
        --stage-a-config stage_a.ini --seed 42 --num-clusters 5 \\
        --ga-time-limit 600 --max-workers 20

    # Resume (skip Stage A, re-dispatch from persisted clusters.json):
    python3 -m driver.run_end_to_end --resume-from runs/s42/clusters.json \\
        --output-dir runs/s42/stageb_v2 --ga-time-limit 1800

Both paths write:
    <output-dir>/clusters.json         # (Stage A run only)
    <output-dir>/per_cluster.csv       # one row per cluster
    <output-dir>/summary.json          # aggregate + metadata
"""
from __future__ import annotations

import argparse
import csv
import json
import sys
import time
from dataclasses import asdict
from pathlib import Path
from typing import Any, Dict, List, Optional

# The driver package lives at paper3/pipeline/driver/; bindings live at
# paper3/build/python/. This file is usually run as a module
# (`python -m driver.run_end_to_end`), so sys.path is expected to already
# include paper3/pipeline/. For the bindings we inject explicitly.
_DEFAULT_BUILD_PYTHON = Path(__file__).resolve().parents[2] / "build" / "python"


def _ensure_sys_path(build_python: Path) -> List[str]:
    """Ensure bindings are importable; return the sys.path list to pass to
    ProcessPool workers."""
    bp = str(build_python)
    if bp not in sys.path:
        sys.path.insert(0, bp)
    pipeline = str(Path(__file__).resolve().parents[1])
    if pipeline not in sys.path:
        sys.path.insert(0, pipeline)
    return [bp, pipeline]


def run_stage_a(
    instance_h5: Path,
    *,
    config_ini: Optional[Path],
    seed: int,
    num_stations: Optional[int],
    num_clusters: Optional[int],
) -> "ClusteringResultLike":  # noqa: F821  (runtime import for binding)
    import hgs_euc  # type: ignore

    params = hgs_euc.Parameters()
    if config_ini is not None:
        params.load_from_file(str(config_ini))

    params.station_data_path = str(instance_h5)
    params.duration_matrix_path = str(instance_h5)
    params.random_seed = seed
    if num_stations is not None:
        params.num_of_stations = num_stations
    if num_clusters is not None:
        params.num_of_clusters = num_clusters

    print(f"[Stage A] instance={instance_h5} seed={seed} "
          f"N={params.num_of_stations} K={params.num_of_clusters} "
          f"alpha={params.alpha} gamma={params.gamma}")
    t0 = time.perf_counter()
    result = hgs_euc.solve_clustering(params)
    wall = time.perf_counter() - t0
    print(f"[Stage A] done: obj={result.objective:.6f} iters={result.iterations} "
          f"K={len(result.solution.clusters)} elapsed={wall:.2f}s")

    return result, params


def write_per_cluster_csv(out_path: Path, results: List[Any]) -> None:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with out_path.open("w", newline="") as f:
        w = csv.writer(f)
        w.writerow([
            "cluster_id", "num_stations", "station_ids",
            "obj_val", "is_feasible", "dissat", "emission",
            "route_truck_sec", "route_repairer_sec",
            "operation_time_truck_sec", "operation_time_repairer_sec",
            "capacity_excess", "elapsed_sec", "error",
        ])
        for r in results:
            w.writerow([
                r.cluster_id, len(r.station_ids),
                " ".join(str(s) for s in r.station_ids),
                r.obj_val, r.is_feasible, r.dissat, r.emission,
                r.route_truck, r.route_repairer,
                r.operation_time_truck, r.operation_time_repairer,
                r.capacity_excess, r.elapsed_sec,
                r.error or "",
            ])


def write_summary_json(
    out_path: Path,
    *,
    instance: str,
    seed: int,
    stage_a_objective: Optional[float],
    stage_a_elapsed: Optional[float],
    stage_b_elapsed_wall: float,
    aggregate: Any,
    stage_b_cfg: Any,
) -> None:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    doc = {
        "instance": instance,
        "seed": seed,
        "stage_a": {
            "objective": stage_a_objective,
            "elapsed_sec": stage_a_elapsed,
        },
        "stage_b": {
            "wall_clock_sec": stage_b_elapsed_wall,
            "config": asdict(stage_b_cfg),
            "aggregate": asdict(aggregate),
        },
    }
    with out_path.open("w") as f:
        json.dump(doc, f, indent=2)
        f.write("\n")


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(
        description="Paper 3 end-to-end driver: Stage A clustering + Stage B routing."
    )

    # Shared
    ap.add_argument("--output-dir", type=Path, required=True,
                    help="Directory for clusters.json / per_cluster.csv / summary.json")
    ap.add_argument("--build-python", type=Path, default=_DEFAULT_BUILD_PYTHON,
                    help="Path to <paper3>/build/python (pybind modules)")

    # Stage A inputs — EITHER run fresh OR --resume-from clusters.json
    ap.add_argument("--instance", type=Path,
                    help="Source instance HDF5 (required unless --resume-from)")
    ap.add_argument("--stage-a-config", type=Path, default=None,
                    help="Optional Stage A INI (defaults to pybind Parameters defaults)")
    ap.add_argument("--seed", type=int, default=42)
    ap.add_argument("--num-stations", type=int, default=None)
    ap.add_argument("--num-clusters", type=int, default=None)
    ap.add_argument("--resume-from", type=Path, default=None,
                    help="Skip Stage A; load clusters from this clusters.json instead")

    # Stage B config (v1 frozen: 1 truck + 1 repairer per cluster)
    ap.add_argument("--vehicle-capacity", type=int, default=25)
    ap.add_argument("--loading-time", type=int, default=60,
                    help="Per-bike load time in seconds")
    ap.add_argument("--repair-time", type=int, default=300)
    ap.add_argument("--num-repairers", type=int, default=1,
                    help="Number of repairers per cluster. Set to 0 for "
                         "truck-only baseline (cost-effectiveness experiment).")
    ap.add_argument("--ga-time-limit", type=float, default=7200.0,
                    help="HGSADC-SBC time budget per cluster (seconds, A5 frozen)")
    ap.add_argument("--nb-iter-no-imp", type=int, default=5000)
    ap.add_argument("--max-workers", type=int, default=20,
                    help="ProcessPool size (v1 frozen A5: 20)")
    ap.add_argument("--seed-base", type=int, default=None,
                    help="Base seed for Stage B; per-cluster seed = base + cluster_id. "
                         "If omitted, defaults to --seed.")

    args = ap.parse_args(argv)

    if args.resume_from is None and args.instance is None:
        ap.error("either --instance or --resume-from is required")

    worker_sys_path = _ensure_sys_path(args.build_python)
    from driver import dispatch, persist

    args.output_dir.mkdir(parents=True, exist_ok=True)

    # ---- Stage A (or resume) ----
    stage_a_obj: Optional[float] = None
    stage_a_elapsed: Optional[float] = None
    clusters_json_path = args.output_dir / "clusters.json"

    if args.resume_from is not None:
        doc = persist.load_clusters_json(args.resume_from)
        print(f"[Resume] {args.resume_from}: instance={doc.instance} "
              f"seed={doc.seed} K={doc.num_clusters} N={doc.num_stations}")
        instance_h5 = Path(doc.instance)
        clusters = doc.clusters
        seed = doc.seed
        stage_a_obj = doc.objective
        stage_a_elapsed = doc.clustering_time_sec
    else:
        instance_h5 = args.instance
        result, params = run_stage_a(
            instance_h5,
            config_ini=args.stage_a_config,
            seed=args.seed,
            num_stations=args.num_stations,
            num_clusters=args.num_clusters,
        )
        stage_a_obj = result.objective
        stage_a_elapsed = result.elapsed_sec
        clusters = [list(c.station_ids) for c in result.solution.clusters]
        seed = args.seed

        persist.save_from_result(
            clusters_json_path,
            instance_h5=instance_h5,
            seed=seed,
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
        print(f"[Stage A] persisted {clusters_json_path}")

    # ---- Stage B dispatch ----
    stage_b_cfg = dispatch.StageBConfig(
        vehicle_capacity=args.vehicle_capacity,
        loading_time=args.loading_time,
        repair_time=args.repair_time,
        nb_repairers=args.num_repairers,
        ga_time_limit=args.ga_time_limit,
        nb_iter_no_imp=args.nb_iter_no_imp,
        seed_base=args.seed_base if args.seed_base is not None else seed,
    )

    print(f"[Stage B] dispatching {len(clusters)} clusters "
          f"max_workers={args.max_workers} ga_time_limit={args.ga_time_limit}s")
    t0 = time.perf_counter()
    results = dispatch.dispatch_clusters(
        instance_h5,
        clusters,
        stage_b_cfg=stage_b_cfg,
        max_workers=args.max_workers,
        worker_sys_path=worker_sys_path,
        progress=True,
    )
    wall = time.perf_counter() - t0
    agg = dispatch.summarize(results)
    print(f"[Stage B] wall={wall:.2f}s  "
          f"total_obj={agg.total_obj:.3f}  "
          f"infeas={agg.num_infeasible}  errors={agg.num_errors}")

    # ---- Write outputs ----
    write_per_cluster_csv(args.output_dir / "per_cluster.csv", results)
    write_summary_json(
        args.output_dir / "summary.json",
        instance=str(instance_h5),
        seed=seed,
        stage_a_objective=stage_a_obj,
        stage_a_elapsed=stage_a_elapsed,
        stage_b_elapsed_wall=wall,
        aggregate=agg,
        stage_b_cfg=stage_b_cfg,
    )
    print(f"[End] {args.output_dir}/summary.json + per_cluster.csv written")

    return 0 if agg.num_errors == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
