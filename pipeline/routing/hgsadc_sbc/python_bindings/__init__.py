"""Python bindings for paper3 HGSADC-SBC library (Tier B-1).

Re-exports the compiled pybind11 module (`_hgsadc_sbc`) plus a convenience
`solve_h5` wrapper for the common case of "load from HDF5 file + run".

Usage:
    from hgsadc_sbc import solve_h5

    result = solve_h5(
        "/path/to/Instances_h5",
        nb_stns=10, nb_inst=1,
        seed=42, ga_time_limit=10.0,
    )
    print(result.eval.obj_val, result.chrom_truck)
"""
from __future__ import annotations

from typing import Optional

from ._hgsadc_sbc import (
    AlgorithmConfig,
    EvalIndiv,
    Individual,
    Instance,
    InstanceConfig,
    OperationsConfig,
    SolverConfig,
    Station,
    solve,
)

__all__ = [
    "AlgorithmConfig",
    "EvalIndiv",
    "Individual",
    "Instance",
    "InstanceConfig",
    "OperationsConfig",
    "SolverConfig",
    "Station",
    "solve",
    "solve_h5",
]


def solve_h5(
    instance_dir: str,
    nb_stns: int,
    nb_inst: int = 1,
    *,
    broken_proportion: Optional[float] = None,
    nb_trucks: int = 1,
    nb_repairers: int = 1,
    vehicle_capacity: int = 25,
    loading_time: int = 60,
    repair_time: int = 300,
    route_time_budget: Optional[float] = None,
    mu: int = 25,
    lambda_: int = 40,
    nb_iter_no_imp: int = 5000,
    ga_time_limit: float = 7200.0,
    it_edu: int = 40,
    seed: Optional[int] = None,
) -> Individual:
    """High-level convenience wrapper.

    Builds a SolverConfig + Instance from keyword args, runs solve(), returns
    the best Individual. Defaults match Paper 1 CLI defaults.

    Parameters
    ----------
    instance_dir : directory containing ``<nb_stns>_<nb_inst>.h5``.
    """
    cfg = SolverConfig()
    cfg.instance.nb_stns = nb_stns
    cfg.instance.nb_inst = nb_inst
    cfg.instance.broken_proportion = broken_proportion
    cfg.instance.instance_dir = instance_dir

    cfg.ops.nb_trucks = nb_trucks
    cfg.ops.nb_repairers = nb_repairers
    cfg.ops.vehicle_capacity = vehicle_capacity
    cfg.ops.loading_time = loading_time
    cfg.ops.repair_time = repair_time
    cfg.ops.route_time_budget = route_time_budget

    cfg.algo.mu = mu
    cfg.algo.lambda_ = lambda_
    cfg.algo.nb_iter_no_imp = nb_iter_no_imp
    cfg.algo.ga_time_limit = ga_time_limit
    cfg.algo.it_edu = it_edu
    cfg.algo.seed = seed

    instance = Instance(
        nb_client=nb_stns,
        inst_no=str(nb_inst),
        broken_proportion=broken_proportion,
        instance_dir=instance_dir,
    )
    return solve(instance, cfg)
