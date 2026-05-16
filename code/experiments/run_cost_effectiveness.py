"""Cost-effectiveness experiment for Paper 3 (Paper 1 §5.4 ported).

Sweeps (ℓ, repair_time, with/without repairer) and computes the
cost-effectiveness ratio ν = c_p × (F_noR - F_R) / (wage × T/3600).

ℓ ∈ {0.1, ..., 1.0}, repair_time ∈ {300, 400, ..., 1200}s, R ∈ {0, 1}.

Distributed-friendly: --ell-list and --repair-list let you split the workload
across machines. Idempotent (skips existing summary.json per cell).

Usage:
  python run_cost_effectiveness.py --ell-list 0.1,0.2,0.3,0.4,0.5,0.6 \
      --repair-list 300,400,500,600,700,800,900,1000,1100,1200 \
      --parallel 6 --max-workers 4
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


def variant_path(ell: float) -> Path:
    return INSTANCE_DIR / f"instance_seed42_broken_ell_{ell:.2f}.h5"


def cell_dir(out_base: Path, ell: float, repair: int, R: int) -> Path:
    return out_base / f"ell_{ell:.2f}_rep_{repair}_R{R}"


def run_one(args):
    ell, repair, R, seed, out_base, max_workers = args
    out_dir = cell_dir(out_base, ell, repair, R) / f"n{N}_inst{INST}_algo{seed}"
    sentinel = out_dir / "summary.json"
    if sentinel.exists():
        try:
            d = json.loads(sentinel.read_text())
            obj = d["stage_b"]["aggregate"]["total_obj"]
            sa = d["stage_a"]["elapsed_sec"] or 0
            sb = d["stage_b"]["wall_clock_sec"]
            return {"ell": ell, "repair": repair, "R": R, "seed": seed,
                    "ok": True, "obj": obj, "wall": sa + sb, "skipped": True}
        except Exception:
            pass
    out_dir.mkdir(parents=True, exist_ok=True)
    cmd = [
        sys.executable, "-m", "driver.run_end_to_end",
        "--instance", str(variant_path(ell)),
        "--output-dir", str(out_dir),
        "--stage-a-config", str(BASE_INI),
        "--seed", str(seed),
        "--num-stations", str(N),
        "--num-clusters", str(NUM_CLUSTERS),
        "--vehicle-capacity", "25",
        "--loading-time", "60",
        "--repair-time", str(repair),
        "--num-repairers", str(R),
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
        return {"ell": ell, "repair": repair, "R": R, "seed": seed,
                "ok": False, "stderr_tail": res.stderr[-300:], "wall": walltot}
    d = json.loads(sentinel.read_text())
    obj = d["stage_b"]["aggregate"]["total_obj"]
    sa = d["stage_a"]["elapsed_sec"] or 0
    sb = d["stage_b"]["wall_clock_sec"]
    return {"ell": ell, "repair": repair, "R": R, "seed": seed,
            "ok": True, "obj": obj, "wall": sa + sb, "skipped": False}


def parse_float_list(s):
    return [round(float(x), 2) for x in s.split(",") if x.strip()]


def parse_int_list(s):
    return [int(x) for x in s.split(",") if x.strip()]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ell-list", type=parse_float_list, required=True,
                    help="Comma-separated list of ℓ values, e.g. 0.1,0.2,0.3")
    ap.add_argument("--repair-list", type=parse_int_list, required=True,
                    help="Comma-separated list of repair times in seconds")
    ap.add_argument("--parallel", type=int, required=True)
    ap.add_argument("--max-workers", type=int, default=4)
    ap.add_argument("--out-suffix", type=str, default="",
                    help="Optional suffix for output dir")
    args = ap.parse_args()

    out_base = RESULTS / f"cost_effectiveness{args.out_suffix}"
    out_base.mkdir(parents=True, exist_ok=True)

    cells = []
    for ell in args.ell_list:
        for rep in args.repair_list:
            for R in (0, 1):
                for seed in ALGO_SEEDS:
                    cells.append((ell, rep, R, seed, out_base, args.max_workers))

    print(f"[cost-eff] start at {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    print(f"  ell_list={args.ell_list}  ({len(args.ell_list)} levels)", flush=True)
    print(f"  repair_list={args.repair_list}  ({len(args.repair_list)} levels)", flush=True)
    print(f"  R={{0,1}} × seeds={len(ALGO_SEEDS)}  → {len(cells)} cells, "
          f"parallel={args.parallel}, max_workers={args.max_workers}", flush=True)

    t0 = time.perf_counter()
    done = 0
    by_cell = {}
    with mp.Pool(processes=args.parallel) as pool:
        for r in pool.imap_unordered(run_one, cells):
            done += 1
            key = (r["ell"], r["repair"], r["R"])
            by_cell.setdefault(key, []).append(r)
            tag = "OK" if r.get("ok") else "FAIL"
            obj_s = (f"obj={r['obj']:.2f}" if r.get("ok")
                     else f"err={r.get('stderr_tail', '')[:60]}")
            extra = " [skip]" if r.get("skipped") else ""
            print(f"[cost-eff] {done}/{len(cells)} ell={r['ell']:.2f} "
                  f"rep={r['repair']} R={r['R']} seed={r['seed']} "
                  f"{tag}{extra} {obj_s} wall={r.get('wall', 0):.0f}s",
                  flush=True)

    rows = []
    for (ell, rep, R), results in sorted(by_cell.items()):
        ok = [r for r in results if r.get("ok")]
        if not ok:
            rows.append({"ell": ell, "repair": rep, "R": R,
                         "n_ok": 0, "n_fail": len(results),
                         "mean_obj": "", "std_obj": "",
                         "mean_wall": ""})
            continue
        objs = [r["obj"] for r in ok]
        walls = [r["wall"] for r in ok]
        rows.append({
            "ell": ell, "repair": rep, "R": R,
            "n_ok": len(ok), "n_fail": len(results) - len(ok),
            "mean_obj": statistics.mean(objs),
            "std_obj": statistics.stdev(objs) if len(ok) > 1 else 0,
            "mean_wall": statistics.mean(walls),
        })

    suffix = args.out_suffix or "this_machine"
    summary_path = out_base / f"summary_{suffix.lstrip('_')}.csv"
    fieldnames = ["ell", "repair", "R", "n_ok", "n_fail",
                  "mean_obj", "std_obj", "mean_wall"]
    with summary_path.open("w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=fieldnames)
        w.writeheader()
        for r in rows:
            w.writerow(r)
    print(f"\n[cost-eff] DONE in {time.perf_counter() - t0:.0f}s; "
          f"summary at {summary_path}", flush=True)


if __name__ == "__main__":
    main()
