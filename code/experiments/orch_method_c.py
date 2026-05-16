"""W2 Method C orchestrator: Paper 3 CFRS+HGSADC-SBC on v1 cells.

Each cell = (N, K, inst_seed, algo_seed). Spawns one
`driver.run_end_to_end` subprocess per cell. cluster size = 100,
K=ceil(N/100). Each cell writes to its own output_dir.

Cells: 7 sizes × 20 algo seeds = 140.

Parallelism: 8 concurrent cells × max-workers=4 each = up to 32 threads.
Bumped from W2-v1 (4×4=16) since Method A/B are no longer running.

W2-v2 (post-Tier-B): writes to method_c_v2_tier_b/. Stage A config now
uses Tier-B-tuned params (alpha=0.9 etc) and relaxed iteration caps.
"""
from __future__ import annotations

import multiprocessing as mp
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path("/home/runqiu/brp-series/paper3/code")
INI = ROOT / "data" / "large_instances" / "code" / "stage_a_largeN.ini"
PIPELINE_CWD = ROOT / "pipeline"
OUT_BASE = ROOT / "results" / "method_c_v3_alpha025"
OUT_BASE.mkdir(parents=True, exist_ok=True)

CELLS_BY_SIZE = [
    (200, 2, 1),
    (300, 3, 1),
    (400, 4, 1),
    (500, 5, 1),
    (800, 8, 1337),
    (1000, 10, 42),
    (2000, 20, 42),
]
ALGO_SEEDS = list(range(1, 21))

CELLS = [(N, K, I, a) for (N, K, I) in CELLS_BY_SIZE for a in ALGO_SEEDS]


def run_one(args):
    N, K, INST, algo = args
    out_dir = OUT_BASE / f"n{N}_inst{INST}_algo{algo}"
    sentinel = out_dir / "summary.json"
    if sentinel.exists():
        return f"[skip] n={N} algo={algo}"
    out_dir.mkdir(parents=True, exist_ok=True)
    instance = ROOT / "data" / "large_instances" / f"n{N}" / f"instance_seed{INST}.h5"
    t0 = time.perf_counter()
    cmd = [
        sys.executable, "-m", "driver.run_end_to_end",
        "--instance", str(instance),
        "--output-dir", str(out_dir),
        "--stage-a-config", str(INI),
        "--seed", str(algo),
        "--num-stations", str(N),
        "--num-clusters", str(K),
        "--vehicle-capacity", "25",
        "--loading-time", "60",
        "--repair-time", "300",
        "--ga-time-limit", "7200",
        "--nb-iter-no-imp", "5000",
        "--max-workers", "4",
        "--seed-base", str(algo),
    ]
    res = subprocess.run(cmd, capture_output=True, text=True, cwd=PIPELINE_CWD)
    wall = time.perf_counter() - t0
    tag = "OK" if res.returncode == 0 else f"FAIL_rc{res.returncode}"
    return f"[{tag}] n={N} algo={algo} wall={wall:.0f}s"


if __name__ == "__main__":
    PARALLEL = 8
    print(f"[orch_c] {len(CELLS)} cells, parallelism={PARALLEL}, max-workers/cell=4", flush=True)
    print(f"[orch_c] start at {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    with mp.Pool(processes=PARALLEL) as pool:
        for r in pool.imap_unordered(run_one, CELLS):
            print(r, flush=True)
    print(f"[orch_c] DONE at {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
