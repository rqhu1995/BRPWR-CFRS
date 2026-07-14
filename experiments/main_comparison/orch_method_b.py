"""Method B orchestrator: HGSADC-SBC full problem on Paper 3 final cells.

Each cell = (N, K, inst_seed, algo_seed). Spawns one `run_method_b.py`
subprocess per cell with single-element --algo-seeds, single --sizes,
producing a per-cell CSV. Idempotent (skips existing non-empty CSVs).

Pass --sizes and --inst-seeds for the paper-facing block being run.

Parallelism: 12 concurrent subprocesses (leaves CPU for Method A Gurobi
4 threads + Method C 4×4 workers ≈ 32 cores total budget).

Aggregate later: cat all cell_*.csv into a main-comparison table.
"""
from __future__ import annotations

import argparse
import csv
import multiprocessing as mp
import os
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path("/home/runqiu/brp-series/paper3/code")
RUNNER = ROOT / "data" / "scripts" / "run_method_b.py"
DEFAULT_OUT_DIR = ROOT / "results" / "final_600s" / "large_comparison" / "method_b"
DEFAULT_GA_TIME_LIMIT = 600.0
DEFAULT_ROUTE_TIME_BUDGET = 7200.0
DEFAULT_NB_ITER_NO_IMP = 5000
DEFAULT_WALL_TIMEOUT_GRACE = 300.0
OUT_DIR = DEFAULT_OUT_DIR
OUT_DIR.mkdir(parents=True, exist_ok=True)
LOG_DIR = OUT_DIR / "logs"
LOG_DIR.mkdir(parents=True, exist_ok=True)

CELLS_BY_SIZE = [
    (60, 2, 100),
    (200, 2, 1),
    (300, 3, 1),
    (400, 4, 1),
    (500, 5, 1),
    (800, 8, 1337),
    (1000, 10, 42),
    (2000, 20, 42),
]
DEFAULT_ALGO_SEEDS = list(range(1, 21))
CSV_COLS = [
    "size", "k", "inst_seed", "algo_seed",
    "obj_val", "is_feasible", "dissat", "emission",
    "route_truck", "route_repairer",
    "operation_time_truck", "operation_time_repairer",
    "capacity_excess", "elapsed_sec", "max_rss_kb",
    "route_time_budget", "ga_time_limit", "nb_iter_no_imp", "error",
]


def completed_csv(
    path: Path,
    expected_ga_time_limit: float | None = None,
    expected_nb_iter_no_imp: int | None = None,
    expected_route_time_budget: float | None = None,
) -> bool:
    if not path.exists():
        return False
    try:
        row = read_last_csv_row(path)
    except csv.Error:
        return False
    if row is None:
        return False
    if expected_ga_time_limit is not None:
        try:
            observed = float(row.get("ga_time_limit") or "nan")
        except ValueError:
            return False
        if abs(observed - expected_ga_time_limit) > 1e-6:
            return False
    if expected_nb_iter_no_imp is not None:
        try:
            observed_iter = int(row.get("nb_iter_no_imp") or "")
        except ValueError:
            return False
        if observed_iter != expected_nb_iter_no_imp:
            return False
    if expected_route_time_budget is not None:
        try:
            observed_t = float(row.get("route_time_budget") or "nan")
        except ValueError:
            return False
        if abs(observed_t - expected_route_time_budget) > 1e-6:
            return False
    return bool((row.get("obj_val") or "").strip()) and not (
        row.get("error") or ""
    ).strip()


def read_last_csv_row(path: Path) -> dict[str, str] | None:
    """Read the last row from a per-cell CSV.

    Some interrupted/restarted runs left zero-byte files. When those files were
    later appended by the per-cell runner, they could become valid row-only CSVs
    without a header. Treat those as valid by mapping fields by CSV_COLS.
    """
    with path.open(newline="") as f:
        rows = list(csv.reader(f))
    rows = [row for row in rows if any(cell.strip() for cell in row)]
    if not rows:
        return None
    header = rows[0]
    if header == CSV_COLS or "size" in header:
        if len(rows) < 2:
            return None
        return dict(zip(header, rows[-1]))
    return dict(zip(CSV_COLS, rows[-1]))


def write_timeout_csv(
    csv_path: Path,
    N: int,
    K: int,
    INST: int,
    algo: int,
    elapsed: float,
    ga_time_limit: float,
    nb_iter_no_imp: int,
    route_time_budget: float,
    error: str,
) -> None:
    csv_path.parent.mkdir(parents=True, exist_ok=True)
    with csv_path.open("w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=CSV_COLS)
        writer.writeheader()
        row = {col: "" for col in CSV_COLS}
        row.update({
            "size": N,
            "k": K,
            "inst_seed": INST,
            "algo_seed": algo,
            "is_feasible": False,
            "elapsed_sec": elapsed,
            "max_rss_kb": "",
            "route_time_budget": route_time_budget,
            "ga_time_limit": ga_time_limit,
            "nb_iter_no_imp": nb_iter_no_imp,
            "error": error,
        })
        writer.writerow(row)


def run_one(args):
    (N, K, INST, algo, ga_time_limit, nb_iter_no_imp, route_time_budget, wall_timeout,
     out_dir, log_dir) = args
    csv = out_dir / f"cell_n{N}_inst{INST}_algo{algo}.csv"
    if completed_csv(csv, ga_time_limit, nb_iter_no_imp, route_time_budget):
        return f"[skip] n={N} algo={algo}"
    t0 = time.perf_counter()
    cmd = [
        sys.executable, str(RUNNER),
        "--sizes", str(N),
        "--inst-seeds", str(INST),
        "--algo-seeds", str(algo),
        "--k-override", str(K),
        "--ga-time-limit", str(ga_time_limit),
        "--nb-iter-no-imp", str(nb_iter_no_imp),
        "--route-time-budget", str(route_time_budget),
        "--csv", str(csv),
    ]
    env = os.environ.copy()
    env["PYTHONPATH"] = (
        f"{ROOT / 'build' / 'python'}:{ROOT / 'pipeline'}:"
        + env.get("PYTHONPATH", "")
    )
    env["LD_LIBRARY_PATH"] = (
        f"/home/runqiu/anaconda3/lib:{ROOT / 'lib'}:"
        + env.get("LD_LIBRARY_PATH", "")
    )
    log = log_dir / f"cell_n{N}_inst{INST}_algo{algo}.log"
    try:
        res = subprocess.run(
            cmd,
            capture_output=True,
            text=True,
            env=env,
            timeout=wall_timeout,
        )
        wall = time.perf_counter() - t0
        log.write_text(
            "$ " + " ".join(cmd) + "\n\n"
            + "STDOUT\n" + res.stdout + "\n\n"
            + "STDERR\n" + res.stderr
        )
        tag = "OK" if res.returncode == 0 else f"FAIL_rc{res.returncode}"
        return f"[{tag}] n={N} algo={algo} wall={wall:.0f}s"
    except subprocess.TimeoutExpired as exc:
        wall = time.perf_counter() - t0
        stdout = exc.stdout or ""
        stderr = exc.stderr or ""
        if isinstance(stdout, bytes):
            stdout = stdout.decode(errors="replace")
        if isinstance(stderr, bytes):
            stderr = stderr.decode(errors="replace")
        error = f"TimeoutExpired: wall_timeout={wall_timeout}s"
        log.write_text(
            "$ " + " ".join(cmd) + "\n\n"
            + f"TIMEOUT after {wall:.1f}s\n\n"
            + "STDOUT\n" + stdout + "\n\n"
            + "STDERR\n" + stderr
        )
        write_timeout_csv(
            csv, N, K, INST, algo, wall, ga_time_limit,
            nb_iter_no_imp, route_time_budget, error,
        )
        return f"[TIMEOUT] n={N} algo={algo} wall={wall:.0f}s"


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--sizes", nargs="+", type=int,
                    default=[x[0] for x in CELLS_BY_SIZE])
    ap.add_argument("--inst-seeds", nargs="+", type=int, default=None,
                    help="If set, run each selected size on all these instance seeds.")
    ap.add_argument("--algo-seeds", nargs="+", type=int,
                    default=DEFAULT_ALGO_SEEDS)
    ap.add_argument("--parallel", type=int, default=12)
    ap.add_argument("--out-dir", type=Path, default=DEFAULT_OUT_DIR)
    ap.add_argument("--ga-time-limit", type=float, default=DEFAULT_GA_TIME_LIMIT)
    ap.add_argument("--route-time-budget", type=float,
                    default=DEFAULT_ROUTE_TIME_BUDGET)
    ap.add_argument("--nb-iter-no-imp", type=int, default=DEFAULT_NB_ITER_NO_IMP)
    ap.add_argument("--wall-timeout", type=float, default=None,
                    help="Hard external timeout per cell. Defaults to "
                         "ga_time_limit + 900s. A timeout writes a diagnostic "
                         "CSV row and continues scheduling remaining cells.")
    args = ap.parse_args()

    OUT_DIR = args.out_dir
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    LOG_DIR = OUT_DIR / "logs"
    LOG_DIR.mkdir(parents=True, exist_ok=True)
    wall_timeout = args.wall_timeout
    if wall_timeout is None:
        wall_timeout = args.ga_time_limit + DEFAULT_WALL_TIMEOUT_GRACE

    by_size = {N: (N, K, I) for (N, K, I) in CELLS_BY_SIZE}
    cells = []
    for N in args.sizes:
        _, K, default_inst = by_size[N]
        inst_seeds = args.inst_seeds if args.inst_seeds is not None else [default_inst]
        for inst in inst_seeds:
            for a in args.algo_seeds:
                cells.append((
                    N, K, inst, a, args.ga_time_limit, args.nb_iter_no_imp,
                    args.route_time_budget,
                    wall_timeout, OUT_DIR, LOG_DIR,
                ))

    print(f"[orch_b] {len(cells)} cells, parallelism={args.parallel} "
          f"ga_time_limit={args.ga_time_limit}s "
          f"route_time_budget={args.route_time_budget}s "
          f"nb_iter_no_imp={args.nb_iter_no_imp} "
          f"wall_timeout={wall_timeout}s", flush=True)
    print(f"[orch_b] start at {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    failures = 0
    with mp.Pool(processes=args.parallel) as pool:
        for r in pool.imap_unordered(run_one, cells):
            print(r, flush=True)
            if r.startswith("[FAIL") or r.startswith("[TIMEOUT"):
                failures += 1
    print(f"[orch_b] DONE at {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    if failures:
        raise SystemExit(1)
