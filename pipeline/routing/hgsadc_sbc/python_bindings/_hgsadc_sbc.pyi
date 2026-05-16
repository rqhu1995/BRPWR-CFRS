"""Type stubs for the pybind11 module _hgsadc_sbc."""
from typing import List, Optional


class InstanceConfig:
    nb_stns: int
    nb_inst: int
    broken_proportion: Optional[float]
    instance_dir: str
    def __init__(self) -> None: ...


class OperationsConfig:
    nb_trucks: int
    nb_repairers: int
    vehicle_capacity: int
    loading_time: int
    repair_time: int
    route_time_budget: Optional[float]
    def __init__(self) -> None: ...


class AlgorithmConfig:
    mu: int
    lambda_: int
    nb_iter_penalty_management: int
    target_feasible: float
    nb_iter_no_imp: int
    ga_time_limit: float
    penalty_capacity: int
    it_edu: int
    seed: Optional[int]
    def __init__(self) -> None: ...


class SolverConfig:
    instance: InstanceConfig
    ops: OperationsConfig
    algo: AlgorithmConfig
    def __init__(self) -> None: ...
    def is_proportion(self) -> bool: ...
    def effective_route_time_budget(self) -> float: ...


class Station:
    id: int
    usable_bike: int
    broken_bike: int
    target_usable: int
    capacity: int
    def __init__(
        self, id: int, usable_bike: int, broken_bike: int,
        target_usable: int, capacity: int,
    ) -> None: ...


class Instance:
    nb_clients: int
    proportion_ratio: float
    is_proportion: bool
    dist_mtx: List[List[float]]
    network_info: List[Station]

    def __init__(
        self,
        nb_client: int,
        inst_no: str,
        broken_proportion: Optional[float],
        instance_dir: str,
    ) -> None: ...


class EvalIndiv:
    capacity_excess: float
    is_feasible: bool
    dissat: float
    emission: float
    obj_val: float
    route_truck: float
    route_repairer: float
    operation_time_truck: float
    operation_time_repairer: float
    dissatisfactions: List[float]


class Individual:
    eval: EvalIndiv
    chrom_truck: List[List[int]]
    chrom_repairer: List[List[int]]


def solve(instance: Instance, cfg: SolverConfig) -> Individual: ...
