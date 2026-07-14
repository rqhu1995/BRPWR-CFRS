"""Shared target-evaluation core for both irace and SMAC3.

A single call evaluates one (parameter-configuration, instance, algorithm-seed)
cell and returns the total Stage B objective from summary.json. Used by:
- irace via the bash wrapper experiments/irace/target_runner.sh
- SMAC3 via the Python entry point experiments/smac3/runner.py

Stage A hyperparameters tuned:
    mu, lambda, n_elite, n_close, alpha
Stage A hyperparameters held fixed (per Deep Research 2026-05-20):
    it_NI = 20000  (safe convergence; tuned post-hoc via anytime curve)
Stage B (HGSADC-SBC) hyperparameters held fixed (Paper 1 defaults).

Cluster count: K = max(2, ceil(N / 100)) where N is read from the HDF5 instance.
"""
from __future__ import annotations

import configparser
import json
import math
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Optional

import h5py

ROOT = Path("/home/runqiu/brp-series/paper3/code")
PIPELINE_CWD = ROOT / "pipeline"
BASE_INI = ROOT / "data" / "scripts" / "stage_a_largeN.ini"

# Stage A: fixed during configuration; chosen separately from anytime curve.
FIXED_IT_NI = 20000
# Stage A: also enforce non-binding max_iteration / time_limit so it_NI is the
# binding stop criterion.
## Stage A safety caps. it_NI is the *intended* stop criterion at the deployment
## scale tested in v3b (N=60), but at larger N the same it_NI translates to much
## more wall-clock. We add a wall-clock cap so irace cells finish within a
## predictable budget; whichever cap (it_NI or wall) fires first wins.
STAGE_A_TIME_LIMIT_SEC = 300  # 5 min per cell
NO_LIMIT_OVERRIDES = [
    ("Algorithm-Parameters", "max_iteration", "1000000"),
    ("Algorithm-Parameters", "time_limit", str(STAGE_A_TIME_LIMIT_SEC)),
    ("Algorithm-Parameters", "max_iteration_without_improvement", str(FIXED_IT_NI)),
]

# Stage B: Paper 1 frozen defaults.
STAGE_B_DEFAULTS = {
    "vehicle_capacity": 25,
    "loading_time": 60,
    "repair_time": 300,
    "ga_time_limit": 7200,
    "nb_iter_no_imp": 5000,
}


def read_num_stations(instance_path: Path) -> int:
    with h5py.File(instance_path, "r") as f:
        return int(f.attrs["num_stations"])


def k_clusters(n_stations: int) -> int:
    return max(2, math.ceil(n_stations / 100))


def write_ini(target: Path, mu: int, lam: int, n_elite: int, n_close: int,
              alpha: float) -> None:
    cp = configparser.ConfigParser()
    cp.optionxform = str
    cp.read(BASE_INI)
    for sec, key, val in NO_LIMIT_OVERRIDES:
        cp[sec][key] = val
    cp["Algorithm-Parameters"]["min_subpopulation_size"] = str(mu)
    cp["Algorithm-Parameters"]["offspring_number_in_one_generation"] = str(lam)
    cp["Algorithm-Parameters"]["n_elite"] = str(n_elite)
    cp["Algorithm-Parameters"]["n_close"] = str(n_close)
    cp["Model-Parameters"]["alpha"] = f"{alpha:.6f}"
    target.parent.mkdir(parents=True, exist_ok=True)
    with target.open("w") as f:
        cp.write(f)


def run_cell(instance_path: Path, seed: int,
             mu: int, lam: int, n_elite: int, n_close: int, alpha: float,
             output_dir: Optional[Path] = None,
             max_workers: int = 2) -> dict:
    """Evaluate one cell. Returns {'obj': float, 'wall_sec': float} on success
    or {'obj': float('inf'), 'error': str} on failure.
    """
    n = read_num_stations(instance_path)
    k = k_clusters(n)

    if output_dir is None:
        output_dir = Path(tempfile.mkdtemp(prefix="cell_"))
    else:
        output_dir = Path(output_dir)
        output_dir.mkdir(parents=True, exist_ok=True)

    ini_path = output_dir / "config.ini"
    write_ini(ini_path, mu, lam, n_elite, n_close, alpha)

    sentinel = output_dir / "summary.json"
    if sentinel.exists():
        try:
            doc = json.loads(sentinel.read_text())
            obj = float(doc["stage_b"]["aggregate"]["total_obj"])
            a = doc["stage_a"]["elapsed_sec"] or 0.0
            b = doc["stage_b"]["wall_clock_sec"] or 0.0
            return {"obj": obj, "wall_sec": a + b, "skipped": True}
        except Exception:
            pass  # corrupt; re-run

    cmd = [
        sys.executable, "-m", "driver.run_end_to_end",
        "--instance", str(instance_path),
        "--output-dir", str(output_dir),
        "--stage-a-config", str(ini_path),
        "--seed", str(seed),
        "--num-stations", str(n),
        "--num-clusters", str(k),
        "--vehicle-capacity", str(STAGE_B_DEFAULTS["vehicle_capacity"]),
        "--loading-time", str(STAGE_B_DEFAULTS["loading_time"]),
        "--repair-time", str(STAGE_B_DEFAULTS["repair_time"]),
        "--ga-time-limit", str(STAGE_B_DEFAULTS["ga_time_limit"]),
        "--nb-iter-no-imp", str(STAGE_B_DEFAULTS["nb_iter_no_imp"]),
        "--max-workers", str(max_workers),
        "--seed-base", str(seed),
    ]
    import time
    t0 = time.perf_counter()
    res = subprocess.run(cmd, capture_output=True, text=True, cwd=PIPELINE_CWD)
    wall = time.perf_counter() - t0

    if res.returncode != 0 or not sentinel.exists():
        (output_dir / "stderr.txt").write_text(res.stderr[-3000:])
        return {"obj": float("inf"), "wall_sec": wall,
                "error": res.stderr[-300:]}
    doc = json.loads(sentinel.read_text())
    obj = float(doc["stage_b"]["aggregate"]["total_obj"])
    a = doc["stage_a"]["elapsed_sec"] or 0.0
    b = doc["stage_b"]["wall_clock_sec"] or 0.0
    return {"obj": obj, "wall_sec": a + b, "skipped": False}


if __name__ == "__main__":
    # Quick sanity-check usage:
    #   python run_cell.py <instance_path> <seed> <mu> <lam> <n_elite> <n_close> <alpha>
    if len(sys.argv) < 8:
        print(f"Usage: {sys.argv[0]} <instance> <seed> <mu> <lam> <n_elite> <n_close> <alpha>",
              file=sys.stderr)
        sys.exit(2)
    r = run_cell(Path(sys.argv[1]), int(sys.argv[2]),
                 int(sys.argv[3]), int(sys.argv[4]),
                 int(sys.argv[5]), int(sys.argv[6]),
                 float(sys.argv[7]))
    print(json.dumps(r, indent=2))
