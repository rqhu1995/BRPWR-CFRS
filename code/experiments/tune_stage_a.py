"""Stage A HGS-EATS parameter tuning (Paper 3 v1).

Sequential 6-phase single-parameter sweep on N=200 K=2 inst_seed=1,
following Paper 2's HGS-UC tuning protocol exactly:

  phase1: max_iteration_without_improvement   ∈ [100, 200, 300, 500, 1000, 2000, 3000]
  phase2: min_subpopulation_size              ∈ [10, 15, 20, 25, 30]
  phase3: offspring_number_in_one_generation  ∈ [20, 30, 40, 50, 60]
  phase4: n_elite                             ∈ [2, 4, 6, 8, 10]
  phase5: n_close                             ∈ [1, 2, 3, 4, 5]
  phase6: alpha                               ∈ [0.1, 0.3, 0.5, 0.7, 0.9]

Each phase: every candidate × 20 algo seeds = 100-140 cells. Selection
criterion = (primary) min mean end-to-end obj, (tiebreak) min mean wall.
Winner inherited into next phase. itEDU = 0.4 × max_iter_ni is hardcoded
in parameters.hpp:37 so tracks max_iter_ni implicitly.

`max_iteration` and `time_limit` overridden to non-binding (100000 / 36000s)
so `max_iteration_without_improvement` is the only Stage A stop criterion
(matches Paper 2 protocol semantics).

Stage B uses main-table HGSADC-SBC config: --ga-time-limit 7200, --nb-iter-no-imp 5000
(both effectively non-binding for K=2 N=200).

Smoke mode (`SMOKE=1` env): phase1, candidates [100, 500], 2 seeds — pipeline check.
"""
from __future__ import annotations

import configparser
import csv
import json
import multiprocessing as mp
import os
import statistics
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path("/home/runqiu/brp-series/paper3/code")
PIPELINE_CWD = ROOT / "pipeline"
BASE_INI = ROOT / "data" / "large_instances" / "code" / "stage_a_largeN.ini"
INSTANCE = ROOT / "data" / "small_instances" / "n200" / "instance_seed1.h5"
OUT_BASE = ROOT / "results" / "tuning_v2_tier_b"
OUT_BASE.mkdir(parents=True, exist_ok=True)

N, K, INST_SEED = 200, 2, 1

SMOKE = os.environ.get("SMOKE") == "1"
ALGO_SEEDS = list(range(1, 3)) if SMOKE else list(range(1, 21))

PARALLEL = 4 if SMOKE else 16
MAX_WORKERS_PER_CELL = 2

NO_LIMIT_OVERRIDES = [
    ("Algorithm-Parameters", "max_iteration", "100000"),
    ("Algorithm-Parameters", "time_limit", "36000"),
]

PHASES_FULL = [
    ("phase1_max_iter_ni",
     "Algorithm-Parameters", "max_iteration_without_improvement",
     [100, 200, 300, 500, 1000, 2000, 3000]),
    ("phase2_mu",
     "Algorithm-Parameters", "min_subpopulation_size",
     [10, 15, 20, 25, 30]),
    ("phase3_lambda",
     "Algorithm-Parameters", "offspring_number_in_one_generation",
     [20, 30, 40, 50, 60]),
    ("phase4_n_elite",
     "Algorithm-Parameters", "n_elite",
     [2, 4, 6, 8, 10]),
    ("phase5_n_close",
     "Algorithm-Parameters", "n_close",
     [1, 2, 3, 4, 5]),
    ("phase6_alpha",
     "Model-Parameters", "alpha",
     [0.1, 0.3, 0.5, 0.7, 0.9]),
]

PHASES_SMOKE = [
    ("phase1_max_iter_ni",
     "Algorithm-Parameters", "max_iteration_without_improvement",
     [100, 500]),
]

PHASES = PHASES_SMOKE if SMOKE else PHASES_FULL


def write_ini(target: Path, base_overrides: dict, section: str, key: str, value) -> None:
    cp = configparser.ConfigParser()
    cp.optionxform = str
    cp.read(BASE_INI)
    for sec, k, v in NO_LIMIT_OVERRIDES:
        cp[sec][k] = v
    for (sec, k), v in base_overrides.items():
        cp[sec][k] = str(v)
    cp[section][key] = str(value)
    target.parent.mkdir(parents=True, exist_ok=True)
    with target.open("w") as f:
        cp.write(f)


def _read_summary(p: Path):
    doc = json.loads(p.read_text())
    obj = doc["stage_b"]["aggregate"]["total_obj"]
    a = doc["stage_a"]["elapsed_sec"] or 0.0
    b = doc["stage_b"]["wall_clock_sec"] or 0.0
    return obj, a, b


def run_one(args):
    cand_dir, ini_path, seed, candidate = args
    out_dir = cand_dir / f"seed_{seed}"
    sentinel = out_dir / "summary.json"
    if sentinel.exists():
        try:
            obj, a, b = _read_summary(sentinel)
            return {"candidate": candidate, "seed": seed, "ok": True,
                    "obj": obj, "stage_a_wall": a, "stage_b_wall": b,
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
        "--max-workers", str(MAX_WORKERS_PER_CELL),
        "--seed-base", str(seed),
    ]
    t0 = time.perf_counter()
    res = subprocess.run(cmd, capture_output=True, text=True, cwd=PIPELINE_CWD)
    walltot = time.perf_counter() - t0
    if res.returncode != 0 or not sentinel.exists():
        (out_dir / "stderr.txt").write_text(res.stderr[-2000:])
        return {"candidate": candidate, "seed": seed, "ok": False,
                "stderr_tail": res.stderr[-300:], "wall": walltot}
    obj, a, b = _read_summary(sentinel)
    return {"candidate": candidate, "seed": seed, "ok": True,
            "obj": obj, "stage_a_wall": a, "stage_b_wall": b,
            "wall": a + b, "skipped": False}


def run_phase(phase_name, section, key, candidates, base_overrides):
    phase_dir = OUT_BASE / phase_name
    phase_dir.mkdir(parents=True, exist_ok=True)

    cells = []
    for cand in candidates:
        cand_dir = phase_dir / f"cand_{cand}"
        ini_path = cand_dir / "config.ini"
        write_ini(ini_path, base_overrides, section, key, cand)
        for seed in ALGO_SEEDS:
            cells.append((cand_dir, ini_path, seed, cand))

    print(f"\n[{phase_name}] start at {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    print(f"[{phase_name}] {len(cells)} cells = {len(candidates)} cand × {len(ALGO_SEEDS)} seeds, "
          f"parallel={PARALLEL}, base_overrides={base_overrides}", flush=True)

    by_cand = {c: [] for c in candidates}
    done = 0
    t_phase = time.perf_counter()
    with mp.Pool(processes=PARALLEL) as pool:
        for r in pool.imap_unordered(run_one, cells):
            done += 1
            by_cand[r["candidate"]].append(r)
            tag = "OK" if r.get("ok") else "FAIL"
            extra = " [skip]" if r.get("skipped") else ""
            obj_s = f"obj={r['obj']:.2f}" if r.get("ok") else f"err={r.get('stderr_tail', '')[:80]}"
            print(f"[{phase_name}] {done}/{len(cells)} cand={r['candidate']} "
                  f"seed={r['seed']} {tag}{extra} {obj_s} wall={r.get('wall', 0):.0f}s", flush=True)

    rows = []
    for cand in candidates:
        results = by_cand[cand]
        ok = [r for r in results if r.get("ok")]
        if not ok:
            rows.append({"candidate": cand, "n_ok": 0, "n_fail": len(results),
                         "mean_obj": None, "std_obj": None, "min_obj": None, "max_obj": None,
                         "mean_wall": None, "std_wall": None})
            continue
        objs = [r["obj"] for r in ok]
        walls = [r["wall"] for r in ok]
        rows.append({
            "candidate": cand,
            "n_ok": len(ok),
            "n_fail": len(results) - len(ok),
            "mean_obj": statistics.mean(objs),
            "std_obj": statistics.stdev(objs) if len(ok) > 1 else 0.0,
            "min_obj": min(objs),
            "max_obj": max(objs),
            "mean_wall": statistics.mean(walls),
            "std_wall": statistics.stdev(walls) if len(ok) > 1 else 0.0,
        })

    summary_csv = phase_dir / "phase_summary.csv"
    with summary_csv.open("w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader()
        for r in rows:
            w.writerow(r)

    valid = [r for r in rows if r["n_ok"] >= max(1, int(0.75 * len(ALGO_SEEDS)))]
    if not valid:
        raise RuntimeError(f"{phase_name}: no candidate has ≥75% successful seeds; rows={rows}")
    winner_row = min(valid, key=lambda r: (r["mean_obj"], r["mean_wall"]))
    winner_value = winner_row["candidate"]
    (phase_dir / "winner.json").write_text(json.dumps({
        "phase": phase_name, "section": section, "key": key,
        "winner": winner_value,
        "mean_obj": winner_row["mean_obj"],
        "std_obj": winner_row["std_obj"],
        "mean_wall": winner_row["mean_wall"],
        "n_ok": winner_row["n_ok"],
        "phase_wall_sec": time.perf_counter() - t_phase,
        "all_candidates": rows,
    }, indent=2) + "\n")
    print(f"\n[{phase_name}] WINNER: {key}={winner_value} "
          f"mean_obj={winner_row['mean_obj']:.3f} ± {winner_row['std_obj']:.3f}  "
          f"mean_wall={winner_row['mean_wall']:.1f}s  (phase wall: {time.perf_counter() - t_phase:.0f}s)",
          flush=True)
    return winner_value


def main():
    print(f"[tune] SMOKE={SMOKE}  PARALLEL={PARALLEL}  seeds={ALGO_SEEDS}", flush=True)
    print(f"[tune] instance: {INSTANCE} (N={N}, K={K})", flush=True)
    print(f"[tune] start at {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    t0 = time.perf_counter()

    base_overrides: dict = {}
    for spec in PHASES:
        phase_name, section, key, candidates = spec
        winner = run_phase(phase_name, section, key, candidates, base_overrides)
        base_overrides[(section, key)] = winner

    final = OUT_BASE / "final_params.json"
    final.write_text(json.dumps({
        "smoke": SMOKE,
        "instance": str(INSTANCE), "N": N, "K": K, "inst_seed": INST_SEED,
        "algo_seeds": ALGO_SEEDS,
        "param_winners": {f"{s}|{k}": v for (s, k), v in base_overrides.items()},
        "no_limit_overrides": [list(t) for t in NO_LIMIT_OVERRIDES],
        "total_wall_sec": time.perf_counter() - t0,
    }, indent=2) + "\n")
    print(f"\n[tune] DONE in {time.perf_counter() - t0:.0f}s; final params at {final}", flush=True)


if __name__ == "__main__":
    main()
