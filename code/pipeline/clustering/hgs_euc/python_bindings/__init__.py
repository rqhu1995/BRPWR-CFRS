"""Python bindings for paper3 HGS-EUC clustering library (Tier C-0).

Re-exports the compiled pybind11 module (`_hgs_euc`) plus a convenience
`solve_h5` wrapper for the common case of "configure from HDF5 path + run".

Usage:
    from hgs_euc import solve_h5

    result = solve_h5(
        instance_h5="/path/to/n50_1.h5",
        num_clusters=5,
        seed=42,
        alpha=0.5,
        gamma=1.0,
    )
    print(result.objective, [len(c.station_ids) for c in result.solution.clusters])
"""
from __future__ import annotations

from typing import Optional

from ._hgs_euc import (
    Cluster,
    ClusteringResult,
    Parameters,
    Solution,
    solve_clustering,
)

__all__ = [
    "Cluster",
    "ClusteringResult",
    "Parameters",
    "Solution",
    "solve_clustering",
    "solve_h5",
]


def solve_h5(
    instance_h5: str,
    *,
    num_stations: Optional[int] = None,
    num_clusters: Optional[int] = None,
    seed: int = 0,
    alpha: float = 0.5,
    gamma: float = 1.0,
    time_budget: int = 7200,
    load_time: float = 60.0,
    repair_time: float = 300.0,
    repairer_time_multiplier: float = 1.68,
    vehicle_capacity: int = 20,
    max_iteration: int = 5000,
    max_iteration_without_improvement: int = 500,
    time_limit: float = 14400.0,
    mu: int = 25,
    lambda_: int = 40,
    n_elite: int = 5,
    n_close: int = 5,
    min_cluster_size: int = 10,
    max_cluster_size: int = 50,
    config_file: Optional[str] = None,
) -> ClusteringResult:
    """High-level convenience wrapper.

    Builds Parameters from kwargs, points station/duration paths at the same
    unified instance HDF5, runs solve_clustering(), returns ClusteringResult.

    Parameters
    ----------
    instance_h5 : path to the unified HDF5 file (single file holds station_info
        + time_matrix + dissat_table + etc., per Tier B-0 schema).
    config_file : optional path to INI config. If given, loaded first; all
        kwargs then override.
    """
    params = Parameters()
    if config_file is not None:
        params.load_from_file(config_file)

    params.station_data_path = instance_h5
    params.duration_matrix_path = instance_h5

    if num_stations is not None:
        params.num_of_stations = num_stations
    if num_clusters is not None:
        params.num_of_clusters = num_clusters

    params.random_seed = seed
    params.alpha = alpha
    params.gamma = gamma
    params.time_budget = time_budget
    params.load_time = load_time
    params.repair_time = repair_time
    params.repairer_time_multiplier = repairer_time_multiplier
    params.vehicle_capacity = vehicle_capacity
    params.max_iteration = max_iteration
    params.max_iteration_without_improvement = max_iteration_without_improvement
    params.time_limit = time_limit
    params.min_subpopulation_size = mu
    params.offspring_number_in_one_generation = lambda_
    params.n_elite = n_elite
    params.n_close = n_close
    params.min_cluster_size = min_cluster_size
    params.max_cluster_size = max_cluster_size

    return solve_clustering(params)
