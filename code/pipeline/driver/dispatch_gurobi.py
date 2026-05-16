"""Method C Gurobi per-cluster dispatcher.

For each cluster produced by Stage A, slice a sub-instance HDF5 and run
BRPWR-Gurobi on it with Paper 1 settings (4 threads, Heuristics=0, 2h
time limit, trivial MIPStart). Collect UB / LB / MIP gap per cluster,
sum up to get Paper 3 Method C aggregate.

BRPWR-Gurobi is invoked as a subprocess because its dataloader reads from
a fixed path at module import time; subprocess is the cleanest isolation.

The sub-instance HDF5 is written to BRPWR-Gurobi's own datasets_h5
directory with a unique `(N, inst_no)` tag that BRPWR-Gurobi's CLI can
resolve. The tag convention: `inst_no = 900000 + seed*1000 + cluster_idx`
so it never collides with canonical instance numbers (1..5 typically).

Output per cluster: {obj, lb, mip_gap, wall_sec, num_stations, status}.
Aggregate: {total_obj (sum of UB), total_lb (sum of LB), max_cluster_gap, ...}.
"""
from __future__ import annotations

import os
import re
import subprocess
import sys
import time
from concurrent.futures import ProcessPoolExecutor, as_completed
from dataclasses import asdict, dataclass, field
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Union

from .h5_subinstance import slice_sub_instance

PathLike = Union[str, Path]

# Path to the BRPWR-Gurobi (Method A) repo, used to run Paper 1 MILP as
# Method A baseline. Override via env var on machines where the repo lives
# elsewhere. Default reflects the standard `brp-series/paper1/BRPWR-Gurobi`
# layout on the experiment host.
BRPWR_GUROBI_ROOT = Path(
    os.environ.get(
        "BRPWR_GUROBI_ROOT",
        "/home/runqiu/brp-series/paper1/BRPWR-Gurobi",
    )
)
GUROBI_PYTHON = Path(
    os.environ.get(
        "GUROBI_PYTHON",
        "/home/runqiu/anaconda3/envs/gurobi/bin/python",
    )
)
BRPWR_DATASETS_DIR = BRPWR_GUROBI_ROOT / "resources" / "datasets_h5"


@dataclass
class GurobiClusterConfig:
    """Per-cluster Gurobi invocation config (Paper 1 dissertation-consistent)."""
    num_intervals: int = 12          # T' periods
    time_interval_sec: int = 600      # τ
    vehicle_capacity: int = 25
    loading_time: int = 60
    repair_time: int = 300
    gurobi_threads: int = 4           # Paper 1 setting
    gurobi_heuristics: float = 0.0    # Paper 1 setting
    time_limit_sec: int = 7200        # 2h (Paper 1 setting)


@dataclass
class GurobiClusterResult:
    cluster_id: int
    station_ids: List[int]
    num_stations: int
    obj_val: float                   # best feasible UB reported by Gurobi
    lb: float                         # best bound reported by Gurobi
    mip_gap: float                    # (UB - LB) / UB
    wall_sec: float                   # wall-clock of this Gurobi invocation
    gurobi_status: int                # Gurobi status code
    error: Optional[str] = None


# -----------------------------------------------------
# Parsing helper — read summary.txt written by BRPWR-Gurobi
# -----------------------------------------------------
def _parse_summary(summary_path: Path) -> Dict[str, Any]:
    """Parse BRPWR-Gurobi's resources/solutions/<date>/<tag>/summary.txt.

    Returns dict with keys: solution_time, objective_value, lower_bound,
    solution_status (all floats / int). Raises on missing fields.
    """
    txt = summary_path.read_text()
    # Last "======" block (in case of appends)
    blocks = re.split(r"^======", txt, flags=re.MULTILINE)
    last = blocks[-1]
    fields: Dict[str, Any] = {}
    for line in last.splitlines():
        line = line.strip()
        if line.startswith("Solution time:"):
            fields["sol_time"] = float(line.split(":", 1)[1].strip())
        elif line.startswith("Objective value:"):
            fields["obj"] = float(line.split(":", 1)[1].strip())
        elif line.startswith("Lower bound:"):
            fields["lb"] = float(line.split(":", 1)[1].strip())
        elif line.startswith("Solution status:"):
            fields["status"] = int(line.split(":", 1)[1].strip())
    return fields


# -----------------------------------------------------
# Per-cluster worker: write sub-h5, invoke BRPWR-Gurobi, parse result.
# -----------------------------------------------------
def _solve_one_cluster(
    source_h5: str,
    station_ids: List[int],
    cluster_id: int,
    seed: int,
    config: GurobiClusterConfig,
) -> Dict[str, Any]:
    # Unique inst_no tag: won't collide with canonical 1..99
    inst_no = 900000 + (seed % 1000) * 1000 + cluster_id
    K = len(station_ids)
    sub_h5 = BRPWR_DATASETS_DIR / f"{K}_{inst_no}.h5"

    slice_sub_instance(source_h5, station_ids, sub_h5)

    cmd = [
        str(GUROBI_PYTHON), "main.py",
        "-S", str(K),
        "-K", "1",                    # 1 truck per cluster (Paper 3 A9)
        "-R", "1",                    # 1 repairer per cluster (Paper 3 B7 revised)
        "-i", str(inst_no),
        "-NT", str(config.num_intervals),
        "-tau", str(config.time_interval_sec),
        "-Q", str(config.vehicle_capacity),
        "-tl", str(config.loading_time),
        "-tr", str(config.repair_time),
        "-r", "True",
        "-t", str(config.gurobi_threads),
        "-heu", str(config.gurobi_heuristics),
        "-m", "time_limit",
    ]

    # BRPWR-Gurobi's main.py save_result writes to
    #   resources/solutions/<YYYY-MM-DD>/<K>_<inst_no>_wr_t1_r1_T2/summary.txt
    # Our wall-clock timer is around the subprocess.
    t0 = time.perf_counter()
    proc = subprocess.run(
        cmd,
        cwd=str(BRPWR_GUROBI_ROOT),
        capture_output=True,
        text=True,
        timeout=config.time_limit_sec + 300,  # 5-min safety buffer
    )
    wall = time.perf_counter() - t0

    # Clean up temporary sub-h5 file (leave logs + solutions)
    try:
        sub_h5.unlink(missing_ok=True)
    except Exception:
        pass

    # BRPWR-Gurobi has a known post-Gurobi parse_sol_file AssertionError bug;
    # Gurobi's obj/LB is already written to summary.txt BEFORE parse_sol_file
    # runs, so we locate summary.txt first and treat its presence as success
    # regardless of subprocess return code. Search today + yesterday + day
    # before to handle long runs that cross midnight.
    import datetime
    tb_hours = int(config.num_intervals * config.time_interval_sec / 3600)
    tag_dir = f"{K}_{inst_no}_wr_t1_r1_T{tb_hours}"
    solutions_root = BRPWR_GUROBI_ROOT / "resources" / "solutions"
    candidate_dates = [
        (datetime.date.today() - datetime.timedelta(days=d)).isoformat()
        for d in (0, 1, 2)
    ]
    summary_path = None
    for d in candidate_dates:
        p = solutions_root / d / tag_dir / "summary.txt"
        if p.exists():
            summary_path = p
            break

    if summary_path is None:
        err = (f"summary.txt not found for {tag_dir} in {candidate_dates} "
               f"under {solutions_root}; subprocess rc={proc.returncode}; "
               f"stderr tail: {proc.stderr[-300:]}")
        return {
            "cluster_id": cluster_id,
            "station_ids": list(station_ids),
            "num_stations": K,
            "obj_val": float("nan"),
            "lb": float("nan"),
            "mip_gap": float("nan"),
            "wall_sec": wall,
            "gurobi_status": -1,
            "error": err,
        }

    fields = _parse_summary(summary_path)
    obj = fields.get("obj")
    lb = fields.get("lb")

    if obj is None or lb is None:
        return {
            "cluster_id": cluster_id,
            "station_ids": list(station_ids),
            "num_stations": K,
            "obj_val": float("nan"),
            "lb": float("nan"),
            "mip_gap": float("nan"),
            "wall_sec": wall,
            "gurobi_status": -1,
            "error": f"summary.txt missing obj/lb: {summary_path}",
        }

    gap = ((obj - lb) / obj) if obj else float("nan")
    # Flag (but don't error) if post-processing also crashed after Gurobi
    # successfully wrote summary.txt.
    post_err = None
    if proc.returncode != 0:
        post_err = (f"post-Gurobi subprocess rc={proc.returncode} "
                     f"(parse_sol_file bug; Gurobi output already salvaged "
                     f"from summary.txt). stderr tail: {proc.stderr[-200:]}")

    return {
        "cluster_id": cluster_id,
        "station_ids": list(station_ids),
        "num_stations": K,
        "obj_val": obj,
        "lb": lb,
        "mip_gap": gap,
        "wall_sec": wall,
        "gurobi_status": fields.get("status", -1),
        "error": post_err,
    }


# -----------------------------------------------------
# Parent orchestrator
# -----------------------------------------------------
@dataclass
class GurobiAggregate:
    total_obj: float
    total_lb: float
    aggregate_gap_pct: float
    max_cluster_wall_sec: float
    sum_cluster_wall_sec: float
    num_clusters: int
    num_errors: int


def dispatch_clusters_gurobi(
    source_h5: PathLike,
    clusters: Sequence[Sequence[int]],
    seed: int,
    *,
    config: Optional[GurobiClusterConfig] = None,
    max_parallel: int = 8,      # 32 cores / 4 threads per Gurobi = 8
    progress: bool = True,
) -> List[GurobiClusterResult]:
    """Run BRPWR-Gurobi on each cluster in parallel. Returns per-cluster list."""
    if config is None:
        config = GurobiClusterConfig()

    source_h5 = str(source_h5)
    results: List[Optional[GurobiClusterResult]] = [None] * len(clusters)
    effective = min(max_parallel, len(clusters)) or 1

    with ProcessPoolExecutor(max_workers=effective) as pool:
        futures = {
            pool.submit(
                _solve_one_cluster,
                source_h5, list(c), i, seed, config,
            ): i
            for i, c in enumerate(clusters)
        }
        for fut in as_completed(futures):
            d = fut.result()
            r = GurobiClusterResult(**d)
            results[r.cluster_id] = r
            if progress:
                if r.error:
                    print(f"  cluster {r.cluster_id:3d} [{r.num_stations} stns] "
                          f"ERROR in {r.wall_sec:.0f}s: {r.error[:150]}")
                else:
                    print(f"  cluster {r.cluster_id:3d} [{r.num_stations} stns] "
                          f"UB={r.obj_val:.2f} LB={r.lb:.2f} "
                          f"gap={r.mip_gap*100:.2f}% "
                          f"wall={r.wall_sec:.0f}s status={r.gurobi_status}")

    assert all(r is not None for r in results)
    return [r for r in results if r is not None]


def summarize_gurobi(results: Sequence[GurobiClusterResult]) -> GurobiAggregate:
    num_err = sum(1 for r in results if r.error)
    good = [r for r in results if not r.error]
    total_obj = sum(r.obj_val for r in good)
    total_lb = sum(r.lb for r in good)
    agg_gap = ((total_obj - total_lb) / total_obj) if total_obj else float("nan")
    walls = [r.wall_sec for r in results]
    return GurobiAggregate(
        total_obj=total_obj,
        total_lb=total_lb,
        aggregate_gap_pct=agg_gap * 100,
        max_cluster_wall_sec=max(walls, default=0.0),
        sum_cluster_wall_sec=sum(walls),
        num_clusters=len(results),
        num_errors=num_err,
    )
