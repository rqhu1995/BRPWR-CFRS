"""Sensitivity experiments for Paper 3 Method C at N=2000.

Usage:
  python run_sensitivity.py --dim {T,Q,broken,cluster_size}

For each level in the chosen dimension, runs Method C with 20 algo seeds
on N=2000 inst=42, parallelism=8, max_workers=4 per cell. Idempotent
(skips existing summary.json). Writes a per-dim summary.csv at end.

Cluster_size convention: bounds = [0.4×target, 1.6×target] (symmetric
multiplicative around target, r=0.6 — matches user's 25/[10,40] convention).
"""
from __future__ import annotations

import argparse
import configparser
import csv
import json
import math
import multiprocessing as mp
import statistics
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path("/home/runqiu/brp-series/paper3/code")
PIPELINE = ROOT / "pipeline"
BASE_INI = ROOT / "data" / "large_instances" / "code" / "stage_a_largeN.ini"
DEFAULT_INSTANCE = ROOT / "data" / "large_instances" / "n2000" / "instance_seed42.h5"
RESULTS = ROOT / "results"

N, INST = 2000, 42
ALGO_SEEDS = list(range(1, 21))
DEFAULT_N_SEEDS = 20
PARALLEL = 8
MAX_WORKERS = 4


def load_base_ini() -> configparser.ConfigParser:
    cp = configparser.ConfigParser()
    cp.optionxform = str
    cp.read(BASE_INI)
    return cp


def write_ini(cp: configparser.ConfigParser, target: Path) -> None:
    target.parent.mkdir(parents=True, exist_ok=True)
    with target.open("w") as f:
        cp.write(f)


def setup_T(level_value, level_dir):
    cp = load_base_ini()
    cp["Problem-Definition"]["time_budget"] = str(level_value)
    ini_path = level_dir / "config.ini"
    write_ini(cp, ini_path)
    return {"ini_path": ini_path, "instance_path": DEFAULT_INSTANCE,
            "extra_cli": [], "num_clusters": 20}


def setup_Q(level_value, level_dir):
    return {"ini_path": BASE_INI, "instance_path": DEFAULT_INSTANCE,
            "extra_cli": ["--vehicle-capacity", str(level_value)],
            "num_clusters": 20}


def setup_broken(level_value, level_dir):
    # Deficit-based variants (2026-05-05): rate = b / max(0, target - current).
    # Filename pattern: instance_seed42_broken_def_{rate:.2f}.h5.
    path = ROOT / "data" / "large_instances" / "n2000" / f"instance_seed42_broken_def_{level_value}.h5"
    if not path.exists():
        raise FileNotFoundError(
            f"broken variant {path} not found — run gen_broken_variant.py first")
    return {"ini_path": BASE_INI, "instance_path": path,
            "extra_cli": [], "num_clusters": 20}


def setup_cluster_size(level_value, level_dir):
    target = int(level_value)
    cmin = int(round(target * 0.4))
    cmax = int(round(target * 1.6))
    K = math.ceil(N / target)
    cp = load_base_ini()
    cp["Cluster-Constraints"]["min_cluster_size"] = str(cmin)
    cp["Cluster-Constraints"]["max_cluster_size"] = str(cmax)
    ini_path = level_dir / "config.ini"
    write_ini(cp, ini_path)
    return {"ini_path": ini_path, "instance_path": DEFAULT_INSTANCE,
            "extra_cli": [], "num_clusters": K}


DIMS = {
    # T uses 40 seeds (extended 2026-05-05) to tighten SEM and visualize plateau
    # at T >= 7200. Other dims keep 20 seeds.
    "T": {"levels": [3600, 5400, 7200, 9000, 10800],
          "label_fn": lambda v: f"T{v}",
          "setup": setup_T,
          "out_base": RESULTS / "sensitivity_T",
          "default_value": 7200,
          "n_seeds": 40},
    "Q": {"levels": [15, 20, 25, 30, 35],
          "label_fn": lambda v: f"Q{v}",
          "setup": setup_Q,
          "out_base": RESULTS / "sensitivity_Q",
          "default_value": 25},
    # 2026-05-05: deficit-based reformulation. Rate = b / max(0, target - current).
    # Uniform 0.25 step over [0, 2.0] = 9 levels. No "default" — the base
    # instance has no natural mapping to a single rate value here.
    "broken": {"levels": ["0.00", "0.25", "0.50", "0.75", "1.00",
                          "1.25", "1.50", "1.75", "2.00"],
               "label_fn": lambda v: f"rate_{v}",
               "setup": setup_broken,
               "out_base": RESULTS / "sensitivity_broken",
               "default_value": None},
    "cluster_size": {"levels": [50, 75, 100, 125, 150],
                     "label_fn": lambda v: f"cs{v}",
                     "setup": setup_cluster_size,
                     "out_base": RESULTS / "sensitivity_cluster_size",
                     "default_value": 100},
}


def run_one(args):
    setup, seed, level_label = args
    out_dir = setup["level_dir"] / f"n{N}_inst{INST}_algo{seed}"
    sentinel = out_dir / "summary.json"
    if sentinel.exists():
        try:
            d = json.loads(sentinel.read_text())
            obj = d["stage_b"]["aggregate"]["total_obj"]
            sa = d["stage_a"]["elapsed_sec"] or 0
            sb = d["stage_b"]["wall_clock_sec"]
            return {"level": level_label, "seed": seed, "ok": True, "obj": obj,
                    "wall": sa + sb, "skipped": True}
        except Exception:
            pass
    out_dir.mkdir(parents=True, exist_ok=True)
    cmd = [
        sys.executable, "-m", "driver.run_end_to_end",
        "--instance", str(setup["instance_path"]),
        "--output-dir", str(out_dir),
        "--stage-a-config", str(setup["ini_path"]),
        "--seed", str(seed),
        "--num-stations", str(N),
        "--num-clusters", str(setup["num_clusters"]),
        "--vehicle-capacity", "25",
        "--loading-time", "60",
        "--repair-time", "300",
        "--ga-time-limit", "7200",
        "--nb-iter-no-imp", "5000",
        "--max-workers", str(MAX_WORKERS),
        "--seed-base", str(seed),
    ] + setup["extra_cli"]
    t0 = time.perf_counter()
    res = subprocess.run(cmd, capture_output=True, text=True, cwd=PIPELINE)
    walltot = time.perf_counter() - t0
    if res.returncode != 0 or not sentinel.exists():
        (out_dir / "stderr.txt").write_text(res.stderr[-2000:])
        return {"level": level_label, "seed": seed, "ok": False,
                "stderr_tail": res.stderr[-300:], "wall": walltot}
    d = json.loads(sentinel.read_text())
    obj = d["stage_b"]["aggregate"]["total_obj"]
    sa = d["stage_a"]["elapsed_sec"] or 0
    sb = d["stage_b"]["wall_clock_sec"]
    return {"level": level_label, "seed": seed, "ok": True, "obj": obj,
            "wall": sa + sb, "skipped": False}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dim", required=True, choices=list(DIMS.keys()))
    args = ap.parse_args()
    dim = DIMS[args.dim]
    out_base = dim["out_base"]
    out_base.mkdir(parents=True, exist_ok=True)
    seeds = list(range(1, dim.get("n_seeds", DEFAULT_N_SEEDS) + 1))

    print(f"[sens-{args.dim}] start at {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    print(f"[sens-{args.dim}] levels={dim['levels']}, "
          f"{len(seeds)} seeds × {len(dim['levels'])} = "
          f"{len(seeds) * len(dim['levels'])} cells, parallel={PARALLEL}",
          flush=True)

    all_cells = []
    by_level = {}
    for v in dim["levels"]:
        label = dim["label_fn"](v)
        level_dir = out_base / label
        setup = dim["setup"](v, level_dir)
        setup["level_dir"] = level_dir
        setup["level_value"] = v
        by_level[label] = {"setup": setup, "results": []}
        for seed in seeds:
            all_cells.append((setup, seed, label))

    t0 = time.perf_counter()
    done = 0
    with mp.Pool(processes=PARALLEL) as pool:
        for r in pool.imap_unordered(run_one, all_cells):
            done += 1
            by_level[r["level"]]["results"].append(r)
            tag = "OK" if r.get("ok") else "FAIL"
            obj_s = (f"obj={r['obj']:.2f}" if r.get("ok")
                     else f"err={r.get('stderr_tail', '')[:60]}")
            extra = " [skip]" if r.get("skipped") else ""
            print(f"[sens-{args.dim}] {done}/{len(all_cells)} "
                  f"level={r['level']} seed={r['seed']} {tag}{extra} {obj_s} "
                  f"wall={r.get('wall', 0):.0f}s", flush=True)

    rows = []
    for v in dim["levels"]:
        label = dim["label_fn"](v)
        results = by_level[label]["results"]
        ok = [r for r in results if r.get("ok")]
        if not ok:
            rows.append({"level_label": label, "level_value": str(v),
                         "n_ok": 0, "n_fail": len(results),
                         "mean_obj": "", "std_obj": "",
                         "min_obj": "", "max_obj": "",
                         "mean_wall": "", "std_wall": ""})
            continue
        objs = [r["obj"] for r in ok]
        walls = [r["wall"] for r in ok]
        rows.append({
            "level_label": label, "level_value": str(v),
            "n_ok": len(ok), "n_fail": len(results) - len(ok),
            "mean_obj": statistics.mean(objs),
            "std_obj": statistics.stdev(objs) if len(ok) > 1 else 0,
            "min_obj": min(objs), "max_obj": max(objs),
            "mean_wall": statistics.mean(walls),
            "std_wall": statistics.stdev(walls) if len(ok) > 1 else 0,
        })

    summary_path = out_base / "summary.csv"
    fieldnames = ["level_label", "level_value", "n_ok", "n_fail",
                  "mean_obj", "std_obj", "min_obj", "max_obj",
                  "mean_wall", "std_wall"]
    with summary_path.open("w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=fieldnames)
        w.writeheader()
        for r in rows:
            w.writerow(r)
    print(f"\n[sens-{args.dim}] DONE in {time.perf_counter() - t0:.0f}s; "
          f"summary at {summary_path}", flush=True)


if __name__ == "__main__":
    main()
