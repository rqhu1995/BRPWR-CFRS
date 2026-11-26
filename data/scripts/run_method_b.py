"""Method B baseline: HGSADC-SBC on the full N-station problem.

This is the comparison baseline for Method C (decomposition) — same algorithm,
same objective, same solver settings, just no clustering: HGS sees the full
N-station chromosome.

Usage:
    python3 run_method_b.py --sizes 800 1000 2000 \
        --inst-seeds 42 --algo-seeds 42 \
        --ga-time-limit 600

Outputs one CSV row per (size, inst_seed, algo_seed). Instances are read from
the final flat data layout: code/data/n{N}/instance_seed{S}.h5.
"""
from __future__ import annotations

import argparse
import csv
import resource
import sys
import time
import traceback
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DATA_ROOT = ROOT / "data"
RES = ROOT / "results" / "final_600s" / "large_comparison" / "method_b"

# Pybind paths
sys.path.insert(0, str(ROOT / "build" / "python"))
sys.path.insert(0, str(ROOT / "pipeline"))


COLS = [
    "size", "k", "inst_seed", "algo_seed",
    "obj_val", "is_feasible", "dissat", "emission",
    "route_truck", "route_repairer",
    "operation_time_truck", "operation_time_repairer",
    "capacity_excess", "elapsed_sec", "max_rss_kb",
    "route_time_budget", "ga_time_limit", "nb_iter_no_imp", "error",
]


def resolve_instance_path(size: int, inst_seed: int) -> Path:
    """Resolve an instance from the final flat data layout."""
    return DATA_ROOT / f"n{size}" / f"instance_seed{inst_seed}.h5"


def run_one(size: int, k: int, inst_seed: int, algo_seed: int,
             ga_time_limit: float, nb_iter_no_imp: int,
             route_time_budget: float):
    import hgsadc_sbc  # type: ignore
    from driver import adapter  # type: ignore

    instance_h5 = resolve_instance_path(size, inst_seed)
    if not instance_h5.exists():
        return {"error": f"missing instance: {instance_h5}"}

    # Full-problem cluster = all stations, 1-indexed
    station_ids = list(range(1, size + 1))

    cfg = hgsadc_sbc.SolverConfig()
    cfg.instance.nb_stns = size
    cfg.instance.nb_inst = 1
    cfg.instance.broken_proportion = None
    cfg.instance.instance_dir = str(instance_h5.parent)

    cfg.ops.nb_trucks = k
    cfg.ops.nb_repairers = k
    cfg.ops.vehicle_capacity = 25
    cfg.ops.loading_time = 60
    cfg.ops.repair_time = 300
    cfg.ops.route_time_budget = route_time_budget

    cfg.algo.mu = 25
    cfg.algo.lambda_ = 40
    cfg.algo.it_edu = 40
    cfg.algo.nb_iter_no_imp = nb_iter_no_imp
    cfg.algo.ga_time_limit = ga_time_limit
    cfg.algo.seed = algo_seed
    # Init-phase scaling for large-K runs. Default 4 / False matches Paper 1.
    # Override via INIT_POP_FACTOR / SKIP_INIT_REPAIR env vars.
    import os
    cfg.algo.init_pop_factor = int(os.environ.get("INIT_POP_FACTOR", "4"))
    cfg.algo.skip_init_repair = (os.environ.get("SKIP_INIT_REPAIR", "0") == "1")

    print(f"[method_b] building Instance for n={size} k={k}…")
    kwargs = adapter.build_subinstance(instance_h5, station_ids=station_ids)
    inst = hgsadc_sbc.Instance(**kwargs)

    print(f"[method_b] solve start (ga_time_limit={ga_time_limit}s, "
          f"nb_iter_no_imp={nb_iter_no_imp})…")
    t0 = time.perf_counter()
    rss0 = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
    try:
        ind = hgsadc_sbc.solve(inst, cfg)
        elapsed = time.perf_counter() - t0
        rss1 = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
        return {
            "size": size, "k": k,
            "inst_seed": inst_seed, "algo_seed": algo_seed,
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
            "route_time_budget": route_time_budget,
            "ga_time_limit": ga_time_limit,
            "nb_iter_no_imp": nb_iter_no_imp,
            "error": "",
        }
    except Exception as e:
        elapsed = time.perf_counter() - t0
        rss1 = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
        tb = traceback.format_exc(limit=4)
        return {
            "size": size, "k": k,
            "inst_seed": inst_seed, "algo_seed": algo_seed,
            "obj_val": "", "is_feasible": "",
            "dissat": "", "emission": "",
            "route_truck": "", "route_repairer": "",
            "operation_time_truck": "", "operation_time_repairer": "",
            "capacity_excess": "",
            "elapsed_sec": elapsed,
            "max_rss_kb": max(rss0, rss1),
            "route_time_budget": route_time_budget,
            "ga_time_limit": ga_time_limit,
            "nb_iter_no_imp": nb_iter_no_imp,
            "error": f"{type(e).__name__}: {e}\n{tb}",
        }


def existing_keys(csv_path: Path):
    if not csv_path.exists():
        return set()
    keys = set()
    with csv_path.open() as f:
        rows = [row for row in csv.reader(f) if any(cell.strip() for cell in row)]
    if not rows:
        return keys
    if rows[0] == COLS or "size" in rows[0]:
        data_rows = rows[1:]
        headers = rows[0]
    else:
        data_rows = rows
        headers = COLS
    for values in data_rows:
        row = dict(zip(headers, values))
        if (row.get("error") or "").strip():
            continue
        if not (row.get("obj_val") or "").strip():
            continue
        try:
            keys.add((int(row["size"]), int(row["inst_seed"]), int(row["algo_seed"])))
        except Exception:
            pass
    return keys


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sizes", nargs="+", type=int, default=[800, 1000, 2000])
    ap.add_argument("--inst-seeds", nargs="+", type=int, default=[42])
    ap.add_argument("--algo-seeds", nargs="+", type=int, default=[42])
    ap.add_argument("--ga-time-limit", type=float, default=7200.0)
    ap.add_argument("--route-time-budget", type=float, default=7200.0,
                    help="Operational route-time budget T in seconds.")
    ap.add_argument("--nb-iter-no-imp", type=int, default=5000)
    ap.add_argument("--k-override", type=int, default=None,
                    help="If set, override K (number of trucks/repairers) "
                         "instead of using ceil(N/25). Used for Paper 1 K=2 baseline.")
    ap.add_argument("--csv", type=Path, default=RES / "method_b.csv")
    args = ap.parse_args()

    args.csv.parent.mkdir(parents=True, exist_ok=True)
    done = existing_keys(args.csv)
    print(f"[method_b] CSV={args.csv}, already-done rows: {len(done)}")

    new_file = not args.csv.exists() or args.csv.stat().st_size == 0
    with args.csv.open("a", newline="") as f:
        w = csv.DictWriter(f, fieldnames=COLS)
        if new_file:
            w.writeheader()
        for size in args.sizes:
            k = args.k_override if args.k_override is not None else -(-size // 25)
            for inst_seed in args.inst_seeds:
                for algo_seed in args.algo_seeds:
                    key = (size, inst_seed, algo_seed)
                    if key in done:
                        print(f"[method_b] skip {key}")
                        continue
                    print(f"[method_b] === n={size} k={k} inst={inst_seed} alg={algo_seed} ===")
                    t0 = time.perf_counter()
                    row = run_one(size, k, inst_seed, algo_seed,
                                   args.ga_time_limit, args.nb_iter_no_imp,
                                   args.route_time_budget)
                    wall = time.perf_counter() - t0
                    w.writerow({c: row.get(c, "") for c in COLS})
                    f.flush()
                    print(f"[method_b] done in {wall:.1f}s  obj={row.get('obj_val', 'NA')}  "
                          f"err={row.get('error') or 'ok'}")

    print(f"[method_b] DONE → {args.csv}")


if __name__ == "__main__":
    main()
