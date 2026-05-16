"""Tier C-3: ProcessPoolExecutor-based Stage B parallel dispatch.

For each cluster produced by Stage A, build an in-memory Stage B Instance via
`adapter.build_subinstance`, run `hgsadc_sbc.solve`, and collect a pickle-safe
summary of the result.

Parallelism is driven by `concurrent.futures.ProcessPoolExecutor`. We use
processes rather than threads because:
  1. The GIL would serialize C++ calls if we used threads.
  2. HGSADC-SBC's RNG / GA state lives in per-process globals (W1 T1.5 made it
     thread-safe only within a single process); ProcessPool gives each worker
     its own address space, avoiding any shared-state surprises.
  3. Each worker imports hgsadc_sbc once and amortizes across many clusters
     when max_workers < len(clusters).

Per the v1 frozen design (A5): default `max_workers=20`.
Per the v1 frozen design (A9 + B7 revised 2026-04-23): every cluster gets
`nb_trucks=1, nb_repairers=1`. Whether the repairer is actually needed is
decided by HGSADC-SBC at routing time (empty or single-stop repairer routes
are valid).
"""
from __future__ import annotations

import sys
import time
from concurrent.futures import ProcessPoolExecutor, as_completed
from dataclasses import dataclass, field, asdict
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Union

PathLike = Union[str, Path]


@dataclass
class StageBConfig:
    """Global Stage B routing config shared across clusters.

    nb_repairers exposed for cost-effectiveness experiments (Paper 1 §5.4
    style): 0 disables repairer fleet entirely (truck-only baseline).
    """
    vehicle_capacity: int = 25
    loading_time: int = 60            # seconds
    repair_time: int = 300            # seconds
    nb_repairers: int = 1             # 0 → no repairer fleet (truck-only)
    ga_time_limit: float = 7200.0     # seconds (A5)
    nb_iter_no_imp: int = 5000
    mu: int = 25
    lambda_: int = 40
    it_edu: int = 40
    seed_base: Optional[int] = None   # None → GA picks its own; else seed = base + cluster_idx
    route_time_budget: Optional[float] = None  # None → defaults to ga_time_limit inside GA


@dataclass
class ClusterResult:
    """Pickle-safe summary of a single Stage B solve."""
    cluster_id: int                 # 0-indexed
    station_ids: List[int]          # original 1-indexed global IDs (from clusters.json)
    obj_val: float
    is_feasible: bool
    dissat: float
    emission: float
    route_truck: float              # route time (seconds)
    route_repairer: float
    operation_time_truck: float
    operation_time_repairer: float
    capacity_excess: float
    chrom_truck: List[List[int]]    # sub-instance local IDs (0 = depot, 1..k = cluster[0..k-1])
    chrom_repairer: List[List[int]]
    elapsed_sec: float
    error: Optional[str] = None


# ---- Worker (runs in child process) ----

_WORKER_SYS_PATH: List[str] = []


def _init_worker(sys_path: List[str]) -> None:
    """ProcessPoolExecutor initializer. Reapplies sys.path extensions so child
    processes can find `hgsadc_sbc` and `driver.adapter`."""
    for p in sys_path:
        if p not in sys.path:
            sys.path.insert(0, p)


def _solve_one_cluster(
    instance_h5: str,
    station_ids: List[int],
    cluster_id: int,
    config_dict: Dict[str, Any],
) -> Dict[str, Any]:
    """Worker function (runs in child process). Returns a plain dict so it is
    trivially pickle-safe across the process boundary.

    NB: we return a dict rather than the ClusterResult dataclass so importing
    this module on the parent side isn't strictly required in the worker.
    """
    import hgsadc_sbc  # type: ignore
    from driver import adapter  # type: ignore

    cfg = hgsadc_sbc.SolverConfig()
    # Only the in-memory Instance path is used; instance_dir/nb_stns are
    # cosmetic but kept consistent.
    cfg.instance.nb_stns = len(station_ids)
    cfg.instance.nb_inst = 1
    cfg.instance.broken_proportion = None
    cfg.instance.instance_dir = str(Path(instance_h5).parent)

    cfg.ops.nb_trucks = 1
    cfg.ops.nb_repairers = config_dict.get("nb_repairers", 1)
    cfg.ops.vehicle_capacity = config_dict["vehicle_capacity"]
    cfg.ops.loading_time = config_dict["loading_time"]
    cfg.ops.repair_time = config_dict["repair_time"]
    if config_dict["route_time_budget"] is not None:
        cfg.ops.route_time_budget = config_dict["route_time_budget"]

    cfg.algo.mu = config_dict["mu"]
    cfg.algo.lambda_ = config_dict["lambda_"]
    cfg.algo.it_edu = config_dict["it_edu"]
    cfg.algo.nb_iter_no_imp = config_dict["nb_iter_no_imp"]
    cfg.algo.ga_time_limit = config_dict["ga_time_limit"]
    if config_dict["seed_base"] is not None:
        cfg.algo.seed = int(config_dict["seed_base"]) + cluster_id

    kwargs = adapter.build_subinstance(instance_h5, station_ids=station_ids)
    inst = hgsadc_sbc.Instance(**kwargs)

    t0 = time.perf_counter()
    try:
        ind = hgsadc_sbc.solve(inst, cfg)
        elapsed = time.perf_counter() - t0
        return {
            "cluster_id": cluster_id,
            "station_ids": list(station_ids),
            "obj_val": ind.eval.obj_val,
            "is_feasible": ind.eval.is_feasible,
            "dissat": ind.eval.dissat,
            "emission": ind.eval.emission,
            "route_truck": ind.eval.route_truck,
            "route_repairer": ind.eval.route_repairer,
            "operation_time_truck": ind.eval.operation_time_truck,
            "operation_time_repairer": ind.eval.operation_time_repairer,
            "capacity_excess": ind.eval.capacity_excess,
            "chrom_truck": [list(r) for r in ind.chrom_truck],
            "chrom_repairer": [list(r) for r in ind.chrom_repairer],
            "elapsed_sec": elapsed,
            "error": None,
        }
    except Exception as e:
        elapsed = time.perf_counter() - t0
        return {
            "cluster_id": cluster_id,
            "station_ids": list(station_ids),
            "obj_val": float("nan"),
            "is_feasible": False,
            "dissat": float("nan"),
            "emission": float("nan"),
            "route_truck": float("nan"),
            "route_repairer": float("nan"),
            "operation_time_truck": float("nan"),
            "operation_time_repairer": float("nan"),
            "capacity_excess": float("nan"),
            "chrom_truck": [],
            "chrom_repairer": [],
            "elapsed_sec": elapsed,
            "error": f"{type(e).__name__}: {e}",
        }


# ---- Parent (orchestrator) ----

def dispatch_clusters(
    instance_h5: PathLike,
    clusters: Sequence[Sequence[int]],
    *,
    stage_b_cfg: Optional[StageBConfig] = None,
    max_workers: int = 20,
    worker_sys_path: Optional[List[str]] = None,
    progress: bool = False,
) -> List[ClusterResult]:
    """Dispatch each cluster to Stage B (HGSADC-SBC) in parallel.

    Parameters
    ----------
    instance_h5 : source Tier B-0 instance HDF5 (data sliced per cluster).
    clusters : list of station ID lists, same order as clusters.json.
    stage_b_cfg : global per-run Stage B config. If None, defaults (v1 frozen).
    max_workers : cap on concurrent child processes (v1 frozen A5: 20).
    worker_sys_path : list of paths to inject into each worker's sys.path.
        Typically should include `<paper3-build>/python` (for hgsadc_sbc) and
        `<paper3>/pipeline` (for driver.adapter). If None, inherits the
        parent's sys.path entries verbatim.
    progress : print a line per completed cluster.
    """
    if stage_b_cfg is None:
        stage_b_cfg = StageBConfig()
    if worker_sys_path is None:
        worker_sys_path = list(sys.path)

    config_dict = asdict(stage_b_cfg)
    instance_h5_str = str(instance_h5)

    results: List[Optional[ClusterResult]] = [None] * len(clusters)

    effective_workers = min(max_workers, len(clusters)) or 1

    with ProcessPoolExecutor(
        max_workers=effective_workers,
        initializer=_init_worker,
        initargs=(worker_sys_path,),
    ) as pool:
        futures = {
            pool.submit(
                _solve_one_cluster,
                instance_h5_str,
                list(c),
                i,
                config_dict,
            ): i
            for i, c in enumerate(clusters)
        }
        for fut in as_completed(futures):
            d = fut.result()
            r = ClusterResult(**d)
            results[r.cluster_id] = r
            if progress:
                if r.error:
                    print(f"  cluster {r.cluster_id:3d} [{len(r.station_ids)} stns] "
                          f"FAILED in {r.elapsed_sec:.1f}s: {r.error}")
                else:
                    print(f"  cluster {r.cluster_id:3d} [{len(r.station_ids)} stns] "
                          f"obj={r.obj_val:.3f} feas={r.is_feasible} "
                          f"truck={r.route_truck:.0f}s rep={r.route_repairer:.0f}s "
                          f"in {r.elapsed_sec:.1f}s")

    assert all(r is not None for r in results)
    return [r for r in results if r is not None]


@dataclass
class AggregateSummary:
    """Cross-cluster rollup for reporting."""
    total_obj: float
    total_dissat: float
    total_emission: float
    total_route_truck: float
    total_route_repairer: float
    max_cluster_elapsed_sec: float     # proxy for wall-clock (parallel dispatch)
    sum_cluster_elapsed_sec: float     # CPU time sum across workers
    num_clusters: int
    num_infeasible: int
    num_errors: int


def summarize(results: Sequence[ClusterResult]) -> AggregateSummary:
    num_err = sum(1 for r in results if r.error)
    num_infeas = sum(1 for r in results if (not r.error) and not r.is_feasible)
    good = [r for r in results if not r.error]
    return AggregateSummary(
        total_obj=sum(r.obj_val for r in good),
        total_dissat=sum(r.dissat for r in good),
        total_emission=sum(r.emission for r in good),
        total_route_truck=sum(r.route_truck for r in good),
        total_route_repairer=sum(r.route_repairer for r in good),
        max_cluster_elapsed_sec=max((r.elapsed_sec for r in results), default=0.0),
        sum_cluster_elapsed_sec=sum(r.elapsed_sec for r in results),
        num_clusters=len(results),
        num_infeasible=num_infeas,
        num_errors=num_err,
    )
