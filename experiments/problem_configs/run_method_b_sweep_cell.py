"""Run one Method B full-problem cell for problem-configuration sweeps."""
from __future__ import annotations

import argparse
import csv
import resource
import sys
import time
import traceback
from pathlib import Path


ROOT = Path("/home/runqiu/brp-series/paper3/code")
sys.path.insert(0, str(ROOT / "build" / "python"))
sys.path.insert(0, str(ROOT / "pipeline"))

COLS = [
    "dimension", "level", "size", "k", "inst_seed", "algo_seed",
    "instance_path", "vehicle_capacity", "route_time_budget",
    "obj_val", "is_feasible", "dissat", "emission",
    "route_truck", "route_repairer",
    "operation_time_truck", "operation_time_repairer",
    "capacity_excess", "elapsed_sec", "max_rss_kb",
    "ga_time_limit", "nb_iter_no_imp", "error",
]


def run_one(args: argparse.Namespace) -> dict[str, object]:
    import hgsadc_sbc  # type: ignore
    from driver import adapter  # type: ignore

    instance_h5 = args.instance
    if not instance_h5.exists():
        return {"error": f"missing instance: {instance_h5}"}

    station_ids = list(range(1, args.size + 1))

    cfg = hgsadc_sbc.SolverConfig()
    cfg.instance.nb_stns = args.size
    cfg.instance.nb_inst = 1
    cfg.instance.broken_proportion = None
    cfg.instance.instance_dir = str(instance_h5.parent)

    cfg.ops.nb_trucks = args.k
    cfg.ops.nb_repairers = args.k
    cfg.ops.vehicle_capacity = args.vehicle_capacity
    cfg.ops.loading_time = 60
    cfg.ops.repair_time = 300
    cfg.ops.route_time_budget = args.route_time_budget

    cfg.algo.mu = 25
    cfg.algo.lambda_ = 40
    cfg.algo.it_edu = 40
    cfg.algo.nb_iter_no_imp = args.nb_iter_no_imp
    cfg.algo.ga_time_limit = args.ga_time_limit
    cfg.algo.seed = args.algo_seed

    kwargs = adapter.build_subinstance(instance_h5, station_ids=station_ids)
    inst = hgsadc_sbc.Instance(**kwargs)

    t0 = time.perf_counter()
    rss0 = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
    try:
        ind = hgsadc_sbc.solve(inst, cfg)
        elapsed = time.perf_counter() - t0
        rss1 = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
        return {
            "dimension": args.dimension,
            "level": args.level,
            "size": args.size,
            "k": args.k,
            "inst_seed": args.inst_seed,
            "algo_seed": args.algo_seed,
            "instance_path": str(instance_h5),
            "vehicle_capacity": args.vehicle_capacity,
            "route_time_budget": args.route_time_budget,
            "obj_val": ind.eval.obj_val,
            "is_feasible": ind.eval.is_feasible,
            "dissat": ind.eval.dissat,
            "emission": ind.eval.emission,
            "route_truck": ind.eval.route_truck,
            "route_repairer": ind.eval.route_repairer,
            "operation_time_truck": ind.eval.operation_time_truck,
            "operation_time_repairer": ind.eval.operation_time_repairer,
            "capacity_excess": ind.eval.capacity_excess,
            "elapsed_sec": elapsed,
            "max_rss_kb": max(rss0, rss1),
            "ga_time_limit": args.ga_time_limit,
            "nb_iter_no_imp": args.nb_iter_no_imp,
            "error": "",
        }
    except Exception as exc:
        elapsed = time.perf_counter() - t0
        rss1 = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
        return {
            "dimension": args.dimension,
            "level": args.level,
            "size": args.size,
            "k": args.k,
            "inst_seed": args.inst_seed,
            "algo_seed": args.algo_seed,
            "instance_path": str(instance_h5),
            "vehicle_capacity": args.vehicle_capacity,
            "route_time_budget": args.route_time_budget,
            "obj_val": "",
            "is_feasible": "",
            "dissat": "",
            "emission": "",
            "route_truck": "",
            "route_repairer": "",
            "operation_time_truck": "",
            "operation_time_repairer": "",
            "capacity_excess": "",
            "elapsed_sec": elapsed,
            "max_rss_kb": max(rss0, rss1),
            "ga_time_limit": args.ga_time_limit,
            "nb_iter_no_imp": args.nb_iter_no_imp,
            "error": f"{type(exc).__name__}: {exc}\n{traceback.format_exc(limit=4)}",
        }


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--dimension", required=True)
    ap.add_argument("--level", required=True)
    ap.add_argument("--size", type=int, required=True)
    ap.add_argument("--k", type=int, required=True)
    ap.add_argument("--inst-seed", type=int, required=True)
    ap.add_argument("--algo-seed", type=int, required=True)
    ap.add_argument("--instance", type=Path, required=True)
    ap.add_argument("--vehicle-capacity", type=int, required=True)
    ap.add_argument("--route-time-budget", type=float, required=True)
    ap.add_argument("--ga-time-limit", type=float, default=600.0)
    ap.add_argument("--nb-iter-no-imp", type=int, default=5000)
    ap.add_argument("--csv", type=Path, required=True)
    args = ap.parse_args()

    args.csv.parent.mkdir(parents=True, exist_ok=True)
    row = run_one(args)
    with args.csv.open("w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=COLS)
        w.writeheader()
        w.writerow({c: row.get(c, "") for c in COLS})
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
