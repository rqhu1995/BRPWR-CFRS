"""Type stubs for the pybind11 module _hgs_euc."""
from typing import List


class Parameters:
    station_data_path: str
    duration_matrix_path: str
    num_of_stations: int
    num_of_clusters: int
    alpha: float
    gamma: float
    time_budget: int
    load_time: float
    repair_time: float
    repairer_time_multiplier: float
    vehicle_capacity: int
    random_seed: int
    max_iteration: int
    max_iteration_without_improvement: int
    time_limit: float
    min_subpopulation_size: int
    offspring_number_in_one_generation: int
    n_elite: int
    n_close: int
    min_cluster_size: int
    max_cluster_size: int
    first_improvement: bool
    max_ats_edges: int
    max_ats_evaluations_per_operator: int
    max_swap_iterations: int
    max_education_time: float
    ats_single_pass_mode: bool
    diversity_sample_size: int
    convergence_log_path: str

    def __init__(self) -> None: ...
    def load_from_file(self, config_path: str) -> None: ...
    def print_config(self) -> None: ...


class Cluster:
    medoid_id: int
    station_ids: List[int]


class Solution:
    clusters: List[Cluster]


class ClusteringResult:
    solution: Solution
    objective: float
    iterations: int
    elapsed_sec: float


def solve_clustering(params: Parameters) -> ClusteringResult: ...
