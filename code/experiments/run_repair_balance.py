"""Repair-balance experiment for Paper 3 (2026-05-05).

Tests whether the time-balance hypothesis explains the broken-bike
sensitivity argmin. Hypothesis: r* ≈ T_load / T_repair (the rate where
truck-loading time equals repairer-repairing time per unit deficit).

For each (loading_time, repair_time) pair, sweep 21 rate levels (0.05
step over [0, 1.0]) × 20 algo seeds. Predicted argmins:
  ratio 1:2 (60s, 120s)  → r* ≈ 0.50
  ratio 1:3 (60s, 180s)  → r* ≈ 0.33
  ratio 1:5 (60s, 300s)  → r* ≈ 0.20
  ratio 1:8 (60s, 480s)  → r* ≈ 0.125
  ratio 1:10 (60s, 600s) → r* ≈ 0.10

Usage:
  python run_repair_balance.py --ratio-label 1_5 --parallel 7 --max-workers 4

Output: results/sensitivity_repair_balance/ratio_{label}/{rate}/...
Idempotent: skips cells with existing summary.json.
"""
from __future__ import annotations

import argparse
import csv
import json
import multiprocessing as mp
import statistics
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path("/home/runqiu/brp-series/paper3/code")
PIPELINE = ROOT / "pipeline"
BASE_INI = ROOT / "data" / "large_instances" / "code" / "stage_a_largeN.ini"
INSTANCE_DIR = ROOT / "data" / "large_instances" / "n2000"
RESULTS = ROOT / "results"

N, INST = 2000, 42
NUM_CLUSTERS = 20
ALGO_SEEDS = list(range(1, 21))
RATE_LEVELS = [round(0.05 * i, 2) for i in range(21)]

RATIO_TIMES = {
    "1_2":  (60, 120),
    "1_3":  (60, 180),
    "1_5":  (60, 300),
    "1_8":  (60, 480),
    "1_10": (60, 600),
}


def variant_path(rate: float) -> Path:
    return INSTANCE_DIR / f"instance_seed42_broken_def_{rate:.2f}.h5"


def run_one(args):
    rate, seed, loading_time, repair_time, level_dir, max_workers = args
    out_dir = level_dir / f"n{N}_inst{INST}_algo{seed}"
    sentinel = out_dir / "summary.json"
    if sentinel.exists():
        try:
            d = json.loads(sentinel.read_text())
            obj = d["stage_b"]["aggregate"]["total_obj"]
            sa = d["stage_a"]["elapsed_sec"] or 0
            sb = d["stage_b"]["wall_clock_sec"]
            return {"rate": rate, "seed": seed, "ok": True, "obj": obj,
                    "wall": sa + sb, "skipped": True}
        except Exception:
            pass
    out_dir.mkdir(parents=True, exist_ok=True)
    cmd = [
        sys.executable, "-m", "driver.run_end_to_end",
        "--instance", str(variant_path(rate)),
        "--output-dir", str(out_dir),
        "--stage-a-config", str(BASE_INI),
        "--seed", str(seed),
        "--num-stations", str(N),
        "--num-clusters", str(NUM_CLUSTERS),
        "--vehicle-capacity", "25",
        "--loading-time", str(loading_time),
        "--repair-time", str(repair_time),
        "--ga-time-limit", "7200",
        "--nb-iter-no-imp", "5000",
        "--max-workers", str(max_workers),
        "--seed-base", str(seed),
    ]
    t0 = time.perf_counter()
    res = subprocess.run(cmd, capture_output=True, text=True, cwd=PIPELINE)
    walltot = time.perf_counter() - t0
    if res.returncode != 0 or not sentinel.exists():
        (out_dir / "stderr.txt").write_text(res.stderr[-2000:])
        return {"rate": rate, "seed": seed, "ok": False,
                "stderr_tail": res.stderr[-300:], "wall": walltot}
    d = json.loads(sentinel.read_text())
    obj = d["stage_b"]["aggregate"]["total_obj"]
    sa = d["stage_a"]["elapsed_sec"] or 0
    sb = d["stage_b"]["wall_clock_sec"]
    return {"rate": rate, "seed": seed, "ok": True, "obj": obj,
            "wall": sa + sb, "skipped": False}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ratio-label", required=True, choices=list(RATIO_TIMES.keys()))
    ap.add_argument("--parallel", type=int, required=True,
                    help="Outer parallelism (cells run concurrently)")
    ap.add_argument("--max-workers", type=int, default=4,
                    help="Inner cluster-level parallelism per cell")
    args = ap.parse_args()

    loading_time, repair_time = RATIO_TIMES[args.ratio_label]
    out_base = RESULTS / "sensitivity_repair_balance" / f"ratio_{args.ratio_label}"
    out_base.mkdir(parents=True, exist_ok=True)

    print(f"[repair-balance ratio={args.ratio_label}] start at "
          f"{time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    print(f"  loading_time={loading_time}s, repair_time={repair_time}s, "
          f"predicted r* ≈ {loading_time / repair_time:.3f}", flush=True)
    print(f"  {len(ALGO_SEEDS)} seeds × {len(RATE_LEVELS)} rates = "
          f"{len(ALGO_SEEDS) * len(RATE_LEVELS)} cells, "
          f"parallel={args.parallel}, max_workers={args.max_workers}", flush=True)

    all_cells = []
    by_rate = {}
    for rate in RATE_LEVELS:
        level_dir = out_base / f"rate_{rate:.2f}"
        by_rate[rate] = {"results": []}
        for seed in ALGO_SEEDS:
            all_cells.append((rate, seed, loading_time, repair_time,
                              level_dir, args.max_workers))

    t0 = time.perf_counter()
    done = 0
    with mp.Pool(processes=args.parallel) as pool:
        for r in pool.imap_unordered(run_one, all_cells):
            done += 1
            by_rate[r["rate"]]["results"].append(r)
            tag = "OK" if r.get("ok") else "FAIL"
            obj_s = (f"obj={r['obj']:.2f}" if r.get("ok")
                     else f"err={r.get('stderr_tail', '')[:60]}")
            extra = " [skip]" if r.get("skipped") else ""
            print(f"[ratio_{args.ratio_label}] {done}/{len(all_cells)} "
                  f"rate={r['rate']:.2f} seed={r['seed']} {tag}{extra} {obj_s} "
                  f"wall={r.get('wall', 0):.0f}s", flush=True)

    rows = []
    for rate in RATE_LEVELS:
        results = by_rate[rate]["results"]
        ok = [r for r in results if r.get("ok")]
        if not ok:
            rows.append({"rate": f"{rate:.2f}", "n_ok": 0,
                         "n_fail": len(results), "mean_obj": "",
                         "std_obj": "", "min_obj": "", "max_obj": "",
                         "mean_wall": "", "std_wall": ""})
            continue
        objs = [r["obj"] for r in ok]
        walls = [r["wall"] for r in ok]
        rows.append({
            "rate": f"{rate:.2f}", "n_ok": len(ok),
            "n_fail": len(results) - len(ok),
            "mean_obj": statistics.mean(objs),
            "std_obj": statistics.stdev(objs) if len(ok) > 1 else 0,
            "min_obj": min(objs), "max_obj": max(objs),
            "mean_wall": statistics.mean(walls),
            "std_wall": statistics.stdev(walls) if len(ok) > 1 else 0,
        })

    summary_path = out_base / "summary.csv"
    fieldnames = ["rate", "n_ok", "n_fail", "mean_obj", "std_obj",
                  "min_obj", "max_obj", "mean_wall", "std_wall"]
    with summary_path.open("w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=fieldnames)
        w.writeheader()
        for r in rows:
            w.writerow(r)
    print(f"\n[ratio_{args.ratio_label}] DONE in "
          f"{time.perf_counter() - t0:.0f}s; summary at {summary_path}",
          flush=True)


if __name__ == "__main__":
    main()
