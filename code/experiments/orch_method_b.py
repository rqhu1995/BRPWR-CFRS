"""W2 Method B orchestrator: HGSADC-SBC full problem on Paper 3 v1 cells.

Each cell = (N, K, inst_seed, algo_seed). Spawns one `run_method_b.py`
subprocess per cell with single-element --algo-seeds, single --sizes,
producing a per-cell CSV. Idempotent (skips existing non-empty CSVs).

Cells: 7 sizes × 20 algo seeds = 140.
- (200,2,1), (300,3,1), (400,4,1), (500,5,1)  -- Paper 1 instances
- (800,8,42), (1000,10,42), (2000,20,42)      -- paper3 large instances

Parallelism: 12 concurrent subprocesses (leaves CPU for Method A Gurobi
4 threads + Method C 4×4 workers ≈ 32 cores total budget).

Aggregate later: cat all cell_*.csv into method_b_v1_all.csv.
"""
from __future__ import annotations

import multiprocessing as mp
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path("/home/runqiu/brp-series/paper3/code")
RUNNER = ROOT / "data" / "large_instances" / "code" / "run_method_b.py"
OUT_DIR = ROOT / "results" / "method_b_v1"
OUT_DIR.mkdir(parents=True, exist_ok=True)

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
    csv = OUT_DIR / f"cell_n{N}_inst{INST}_algo{algo}.csv"
    if csv.exists() and csv.stat().st_size > 100:
        return f"[skip] n={N} algo={algo}"
    t0 = time.perf_counter()
    cmd = [
        sys.executable, str(RUNNER),
        "--sizes", str(N),
        "--inst-seeds", str(INST),
        "--algo-seeds", str(algo),
        "--k-override", str(K),
        "--ga-time-limit", "7200",
        "--nb-iter-no-imp", "5000",
        "--csv", str(csv),
    ]
    res = subprocess.run(cmd, capture_output=True, text=True)
    wall = time.perf_counter() - t0
    tag = "OK" if res.returncode == 0 else f"FAIL_rc{res.returncode}"
    return f"[{tag}] n={N} algo={algo} wall={wall:.0f}s"


if __name__ == "__main__":
    PARALLEL = 12
    print(f"[orch_b] {len(CELLS)} cells, parallelism={PARALLEL}", flush=True)
    print(f"[orch_b] start at {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    with mp.Pool(processes=PARALLEL) as pool:
        for r in pool.imap_unordered(run_one, CELLS):
            print(r, flush=True)
    print(f"[orch_b] DONE at {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
