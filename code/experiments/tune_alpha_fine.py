"""Phase-6-only alpha re-tuning with non-extreme grid.

Avoids the methodologically awkward extremes alpha ∈ {0.1, 0.9} from the
Paper 2 grid by sweeping a finer moderate grid [0.2, 0.3, 0.4, 0.5, 0.6,
0.7, 0.8]. Other Tier-B-tuned params held fixed at v2 winners (already
encoded in stage_a_largeN.ini):
  max_iter_ni=100, mu=10, λ=50, n_elite=8, n_close=3.

Cells: N=200 K=2 inst_seed=1, 20 algo seeds × 7 alphas = 140 cells.
Selection: min mean obj, tiebreak min mean wall.
"""
from __future__ import annotations

import configparser
import csv
import json
import multiprocessing as mp
import statistics
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path("/home/runqiu/brp-series/paper3/code")
PIPELINE_CWD = ROOT / "pipeline"
BASE_INI = ROOT / "data" / "large_instances" / "code" / "stage_a_largeN.ini"
INSTANCE = ROOT / "data" / "small_instances" / "n200" / "instance_seed1.h5"
OUT_BASE = ROOT / "results" / "tuning_v2_alpha_fine"
OUT_BASE.mkdir(parents=True, exist_ok=True)

N, K = 200, 2
ALGO_SEEDS = list(range(1, 21))
ALPHAS = [0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8]
PARALLEL = 16


def write_ini(target: Path, alpha: float) -> None:
    cp = configparser.ConfigParser()
    cp.optionxform = str
    cp.read(BASE_INI)
    cp["Model-Parameters"]["alpha"] = str(alpha)
    target.parent.mkdir(parents=True, exist_ok=True)
    with target.open("w") as f:
        cp.write(f)


def run_one(args):
    cand_dir, ini_path, seed, alpha = args
    out_dir = cand_dir / f"seed_{seed}"
    sentinel = out_dir / "summary.json"
    if sentinel.exists():
        try:
            d = json.loads(sentinel.read_text())
            obj = d["stage_b"]["aggregate"]["total_obj"]
            a = d["stage_a"]["elapsed_sec"] or 0
            b = d["stage_b"]["wall_clock_sec"] or 0
            return {"alpha": alpha, "seed": seed, "ok": True, "obj": obj,
                    "wall": a + b, "skipped": True}
        except Exception:
            pass
    out_dir.mkdir(parents=True, exist_ok=True)
    cmd = [
        sys.executable, "-m", "driver.run_end_to_end",
        "--instance", str(INSTANCE),
        "--output-dir", str(out_dir),
        "--stage-a-config", str(ini_path),
        "--seed", str(seed),
        "--num-stations", str(N),
        "--num-clusters", str(K),
        "--vehicle-capacity", "25",
        "--loading-time", "60",
        "--repair-time", "300",
        "--ga-time-limit", "7200",
        "--nb-iter-no-imp", "5000",
        "--max-workers", "2",
        "--seed-base", str(seed),
    ]
    t0 = time.perf_counter()
    res = subprocess.run(cmd, capture_output=True, text=True, cwd=PIPELINE_CWD)
    walltot = time.perf_counter() - t0
    if res.returncode != 0 or not sentinel.exists():
        (out_dir / "stderr.txt").write_text(res.stderr[-2000:])
        return {"alpha": alpha, "seed": seed, "ok": False, "wall": walltot,
                "stderr_tail": res.stderr[-300:]}
    d = json.loads(sentinel.read_text())
    obj = d["stage_b"]["aggregate"]["total_obj"]
    a = d["stage_a"]["elapsed_sec"] or 0
    b = d["stage_b"]["wall_clock_sec"] or 0
    return {"alpha": alpha, "seed": seed, "ok": True, "obj": obj,
            "wall": a + b, "skipped": False}


def main():
    print(f"[alpha_fine] start at {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    print(f"[alpha_fine] alphas={ALPHAS}, seeds={len(ALGO_SEEDS)}, parallel={PARALLEL}", flush=True)

    cells = []
    for alpha in ALPHAS:
        cand_dir = OUT_BASE / f"alpha_{alpha}"
        ini_path = cand_dir / "config.ini"
        write_ini(ini_path, alpha)
        for seed in ALGO_SEEDS:
            cells.append((cand_dir, ini_path, seed, alpha))

    by_alpha = {a: [] for a in ALPHAS}
    done = 0
    t0 = time.perf_counter()
    with mp.Pool(processes=PARALLEL) as pool:
        for r in pool.imap_unordered(run_one, cells):
            done += 1
            by_alpha[r["alpha"]].append(r)
            tag = "OK" if r.get("ok") else "FAIL"
            obj_s = f"obj={r['obj']:.2f}" if r.get("ok") else f"err={r.get('stderr_tail','')[:60]}"
            extra = " [skip]" if r.get("skipped") else ""
            print(f"[alpha_fine] {done}/{len(cells)} α={r['alpha']} seed={r['seed']} "
                  f"{tag}{extra} {obj_s} wall={r.get('wall', 0):.0f}s", flush=True)

    rows = []
    for alpha in ALPHAS:
        ok = [r for r in by_alpha[alpha] if r.get("ok")]
        if not ok:
            rows.append({"alpha": alpha, "n_ok": 0, "mean_obj": None,
                         "std_obj": None, "min_obj": None, "max_obj": None, "mean_wall": None})
            continue
        objs = [r["obj"] for r in ok]
        walls = [r["wall"] for r in ok]
        rows.append({
            "alpha": alpha, "n_ok": len(ok),
            "mean_obj": statistics.mean(objs),
            "std_obj": statistics.stdev(objs) if len(ok) > 1 else 0,
            "min_obj": min(objs),
            "max_obj": max(objs),
            "mean_wall": statistics.mean(walls),
        })

    summary_csv = OUT_BASE / "alpha_summary.csv"
    with summary_csv.open("w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader()
        for r in rows:
            w.writerow(r)

    valid = [r for r in rows if r["n_ok"] >= int(0.75 * len(ALGO_SEEDS))]
    if not valid:
        raise RuntimeError("no candidate has ≥75% successful seeds")
    winner = min(valid, key=lambda r: (r["mean_obj"], r["mean_wall"]))
    (OUT_BASE / "winner.json").write_text(json.dumps(winner, indent=2) + "\n")
    print(f"\n[alpha_fine] WINNER: alpha={winner['alpha']} "
          f"mean_obj={winner['mean_obj']:.3f} ± {winner['std_obj']:.3f}  "
          f"mean_wall={winner['mean_wall']:.1f}s", flush=True)
    print(f"[alpha_fine] DONE in {time.perf_counter() - t0:.0f}s", flush=True)


if __name__ == "__main__":
    main()
