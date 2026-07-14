"""Method C orchestrator: Paper 3 CFRS+HGSADC-SBC on main comparison cells.

Each cell = (N, K, inst_seed, algo_seed). Spawns one
`driver.run_end_to_end` subprocess per cell. cluster size = 100,
K=ceil(N/100). Each cell writes to its own output_dir.

Pass --sizes and --inst-seeds for the paper-facing block being run.

Parallelism is controlled by the launcher. For equal-budget runs,
max-workers should be at least K so all clusters in a cell are solved in one
parallel wave.
Stage A uses the final fixed-budget OFAT large-instance config.
"""
from __future__ import annotations

import argparse
import json
import multiprocessing as mp
import os
import signal
import subprocess
import sys
import time
from pathlib import Path
from typing import Any

ROOT = Path("/home/runqiu/brp-series/paper3/code")
INI = ROOT / "data" / "scripts" / "stage_a_largeN.ini"
PIPELINE_CWD = ROOT / "pipeline"
DEFAULT_OUT_BASE = ROOT / "results" / "final_600s" / "large_comparison" / "method_c"
DEFAULT_GA_TIME_LIMIT = 600.0
DEFAULT_ROUTE_TIME_BUDGET = 7200.0
DEFAULT_NB_ITER_NO_IMP = 5000
OUT_BASE = DEFAULT_OUT_BASE
OUT_BASE.mkdir(parents=True, exist_ok=True)
LOG_DIR = OUT_BASE / "logs"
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


def resolve_instance_path(size: int, inst_seed: int) -> Path:
    return ROOT / "data" / f"n{size}" / f"instance_seed{inst_seed}.h5"


def run_one(args):
    (N, K, INST, algo, max_workers, ga_time_limit, nb_iter_no_imp,
     total_budget, route_time_budget, out_base, log_dir, cell_wall_timeout) = args
    if max_workers <= 0:
        max_workers = K
    out_dir = out_base / f"n{N}_inst{INST}_algo{algo}"
    sentinel = out_dir / "summary.json"
    if sentinel.exists() and completed_summary(sentinel, total_budget):
        return f"[skip] n={N} algo={algo}"
    out_dir.mkdir(parents=True, exist_ok=True)
    instance = resolve_instance_path(N, INST)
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
        "--stage-a-time-budget", str(int(route_time_budget)),
        "--stage-a-vehicle-capacity", "25",
        "--route-time-budget", str(route_time_budget),
        "--ga-time-limit", str(ga_time_limit),
        "--nb-iter-no-imp", str(nb_iter_no_imp),
        "--max-workers", str(max_workers),
        "--seed-base", str(algo),
    ]
    if N == 60:
        cmd.extend(["--min-cluster-size", "15", "--max-cluster-size", "45"])
    if total_budget is not None:
        cmd.extend(["--total-budget", str(total_budget)])
    env = os.environ.copy()
    env["PYTHONPATH"] = (
        f"{ROOT / 'build' / 'python'}:{ROOT / 'pipeline'}:"
        + env.get("PYTHONPATH", "")
    )
    env["LD_LIBRARY_PATH"] = (
        f"/home/runqiu/anaconda3/lib:{ROOT / 'lib'}:"
        + env.get("LD_LIBRARY_PATH", "")
    )
    timeout = cell_wall_timeout if cell_wall_timeout and cell_wall_timeout > 0 else None
    try:
        res = subprocess.run(
            cmd,
            capture_output=True,
            text=True,
            cwd=PIPELINE_CWD,
            env=env,
            timeout=timeout,
            start_new_session=True,
        )
        tag = "OK" if res.returncode == 0 else f"FAIL_rc{res.returncode}"
        stdout = res.stdout
        stderr = res.stderr
    except subprocess.TimeoutExpired as exc:
        tag = "FAIL_timeout"
        stdout = exc.stdout or ""
        stderr = (exc.stderr or "") + f"\nTimeoutExpired: cell_wall_timeout={timeout}s"
    wall = time.perf_counter() - t0
    log = log_dir / f"cell_n{N}_inst{INST}_algo{algo}.log"
    log.write_text(
        "$ " + " ".join(cmd) + "\n\n"
        + "STDOUT\n" + stdout + "\n\n"
        + "STDERR\n" + stderr
    )
    return f"[{tag}] n={N} algo={algo} wall={wall:.0f}s"


def start_one(args) -> dict[str, Any]:
    (N, K, INST, algo, max_workers, ga_time_limit, nb_iter_no_imp,
     total_budget, route_time_budget, out_base, log_dir, cell_wall_timeout) = args
    if max_workers <= 0:
        max_workers = K
    out_dir = out_base / f"n{N}_inst{INST}_algo{algo}"
    sentinel = out_dir / "summary.json"
    if sentinel.exists() and completed_summary(sentinel, total_budget):
        return {"status": "skip", "message": f"[skip] n={N} algo={algo}"}
    out_dir.mkdir(parents=True, exist_ok=True)
    instance = resolve_instance_path(N, INST)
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
        "--stage-a-time-budget", str(int(route_time_budget)),
        "--stage-a-vehicle-capacity", "25",
        "--route-time-budget", str(route_time_budget),
        "--ga-time-limit", str(ga_time_limit),
        "--nb-iter-no-imp", str(nb_iter_no_imp),
        "--max-workers", str(max_workers),
        "--seed-base", str(algo),
    ]
    if N == 60:
        cmd.extend(["--min-cluster-size", "15", "--max-cluster-size", "45"])
    if total_budget is not None:
        cmd.extend(["--total-budget", str(total_budget)])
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
    fh = log.open("w")
    fh.write("$ " + " ".join(cmd) + "\n\n")
    fh.flush()
    proc = subprocess.Popen(
        cmd,
        stdout=fh,
        stderr=subprocess.STDOUT,
        cwd=PIPELINE_CWD,
        env=env,
        text=True,
        start_new_session=True,
    )
    return {
        "status": "running",
        "proc": proc,
        "log_fh": fh,
        "t0": time.perf_counter(),
        "size": N,
        "inst": INST,
        "algo": algo,
        "slots": K,
        "cell_wall_timeout": cell_wall_timeout,
    }


def terminate_job(job: dict[str, Any]) -> None:
    proc = job["proc"]
    try:
        os.killpg(proc.pid, signal.SIGTERM)
    except ProcessLookupError:
        return
    except OSError:
        proc.terminate()
    try:
        proc.wait(timeout=30)
    except subprocess.TimeoutExpired:
        try:
            os.killpg(proc.pid, signal.SIGKILL)
        except ProcessLookupError:
            return
        except OSError:
            proc.kill()


def run_weighted(cells: list[tuple], capacity: int) -> int:
    pending = sorted(cells, key=lambda c: (-c[1], c[0], c[2], c[3]))
    running: list[dict[str, Any]] = []
    failures = 0
    capacity = max(1, capacity)
    print(f"[orch_c] weighted capacity={capacity}", flush=True)

    while pending or running:
        used = sum(int(job["slots"]) for job in running)
        launched = False
        i = 0
        while i < len(pending):
            cell = pending[i]
            slots = int(cell[1])
            if slots > capacity:
                raise RuntimeError(
                    f"cell N={cell[0]} requires K={slots} workers, "
                    f"capacity={capacity}"
                )
            if slots <= capacity - used:
                pending.pop(i)
                job = start_one(cell)
                if job["status"] == "skip":
                    print(job["message"], flush=True)
                    launched = True
                    continue
                running.append(job)
                used += slots
                launched = True
                print(
                    f"[start] n={job['size']} inst={job['inst']} "
                    f"algo={job['algo']} slots={slots} "
                    f"used={used}/{capacity}",
                    flush=True,
                )
                continue
            i += 1

        next_running: list[dict[str, Any]] = []
        for job in running:
            rc = job["proc"].poll()
            timeout = job.get("cell_wall_timeout")
            if rc is None and timeout and timeout > 0:
                wall = time.perf_counter() - float(job["t0"])
                if wall > timeout:
                    terminate_job(job)
                    job["log_fh"].write(
                        f"\n[orch_c] TimeoutExpired: "
                        f"cell_wall_timeout={timeout}s wall={wall:.0f}s\n"
                    )
                    job["log_fh"].close()
                    failures += 1
                    print(
                        f"[FAIL_timeout] n={job['size']} inst={job['inst']} "
                        f"algo={job['algo']} wall={wall:.0f}s",
                        flush=True,
                    )
                    continue
                next_running.append(job)
                continue
            if rc is None:
                next_running.append(job)
                continue
            job["log_fh"].close()
            wall = time.perf_counter() - float(job["t0"])
            tag = "OK" if rc == 0 else f"FAIL_rc{rc}"
            print(
                f"[{tag}] n={job['size']} inst={job['inst']} "
                f"algo={job['algo']} wall={wall:.0f}s",
                flush=True,
            )
            if rc != 0:
                failures += 1
        running = next_running

        if running and not launched:
            time.sleep(5)
        elif running:
            time.sleep(1)

    return failures


def completed_summary(path: Path, total_budget: float | None) -> bool:
    try:
        doc = json.loads(path.read_text())
    except Exception:
        return False
    agg = doc.get("stage_b", {}).get("aggregate", {})
    if int(agg.get("num_errors", 0) or 0) != 0:
        return False
    if total_budget is None:
        return True
    stage_a = float(doc.get("stage_a", {}).get("elapsed_sec") or 0.0)
    stage_b_wall = float(doc.get("stage_b", {}).get("wall_clock_sec") or 0.0)
    recorded_total = doc.get("budget", {}).get("total_budget_sec")
    if recorded_total is None:
        return False
    if abs(float(recorded_total) - float(total_budget)) > 1e-6:
        return False
    # Allow modest process start/teardown overhead while rejecting summaries
    # produced by multi-wave Stage B dispatch.
    return stage_a + stage_b_wall <= float(total_budget) + 90.0


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--sizes", nargs="+", type=int,
                    default=[x[0] for x in CELLS_BY_SIZE])
    ap.add_argument("--inst-seeds", nargs="+", type=int, default=None,
                    help="If set, run each selected size on all these instance seeds.")
    ap.add_argument("--algo-seeds", nargs="+", type=int,
                    default=DEFAULT_ALGO_SEEDS)
    ap.add_argument("--parallel", type=int, default=8)
    ap.add_argument("--max-workers", type=int, default=4)
    ap.add_argument("--weighted-capacity", type=int, default=0,
                    help="If positive, schedule cells by worker slots instead "
                         "of using fixed process parallelism. Each Method C "
                         "cell consumes K slots and should use --max-workers 0 "
                         "or --max-workers >= K for equal-budget runs.")
    ap.add_argument("--out-base", type=Path, default=DEFAULT_OUT_BASE)
    ap.add_argument("--ga-time-limit", type=float, default=DEFAULT_GA_TIME_LIMIT,
                    help="Fallback Stage B time limit per cluster. Ignored when "
                         "--total-budget is set, except for old driver versions.")
    ap.add_argument("--route-time-budget", type=float,
                    default=DEFAULT_ROUTE_TIME_BUDGET,
                    help="Operational route-time budget T in seconds.")
    ap.add_argument("--nb-iter-no-imp", type=int, default=DEFAULT_NB_ITER_NO_IMP)
    ap.add_argument("--total-budget", type=float, default=None,
                    help="End-to-end Method C budget. Stage B receives the "
                         "remaining budget after Stage A.")
    ap.add_argument("--cell-wall-timeout", type=float, default=0.0,
                    help="External per-cell wall timeout in seconds. Use 0 to disable.")
    args = ap.parse_args()

    OUT_BASE = args.out_base
    if not OUT_BASE.is_absolute():
        OUT_BASE = ROOT.parent / OUT_BASE
    OUT_BASE.mkdir(parents=True, exist_ok=True)
    LOG_DIR = OUT_BASE / "logs"
    LOG_DIR.mkdir(parents=True, exist_ok=True)

    by_size = {N: (N, K, I) for (N, K, I) in CELLS_BY_SIZE}
    cells = []
    for N in args.sizes:
        _, K, default_inst = by_size[N]
        inst_seeds = args.inst_seeds if args.inst_seeds is not None else [default_inst]
        for inst in inst_seeds:
            for a in args.algo_seeds:
                cells.append((
                    N, K, inst, a, args.max_workers, args.ga_time_limit,
                    args.nb_iter_no_imp, args.total_budget,
                    args.route_time_budget, OUT_BASE, LOG_DIR,
                    args.cell_wall_timeout,
                ))

    print(f"[orch_c] {len(cells)} cells, parallelism={args.parallel}, "
          f"max-workers/cell={args.max_workers}, "
          f"weighted_capacity={args.weighted_capacity}, "
          f"ga_time_limit={args.ga_time_limit}s, "
          f"route_time_budget={args.route_time_budget}s, "
          f"nb_iter_no_imp={args.nb_iter_no_imp}, "
          f"total_budget={args.total_budget}, "
          f"cell_wall_timeout={args.cell_wall_timeout}", flush=True)
    print(f"[orch_c] start at {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    if args.weighted_capacity > 0:
        failures = run_weighted(cells, args.weighted_capacity)
    else:
        failures = 0
        with mp.Pool(processes=args.parallel) as pool:
            for r in pool.imap_unordered(run_one, cells):
                print(r, flush=True)
                if r.startswith("[FAIL"):
                    failures += 1
    print(f"[orch_c] DONE at {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    if failures:
        raise SystemExit(1)
