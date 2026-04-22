"""Cluster -> in-memory HGSADC-SBC Instance serializer (T2.3 stub).

Takes a Stage A cluster (station subset + sub-time-matrix) and produces the
in-memory data structures expected by the HGSADC-SBC library's in-memory
Instance ctor (added in T1.3).

W1 scope: signatures only. Full implementation in W2 after E-ATS lands and
cluster output format is finalized.
"""

from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path
from typing import Sequence

import numpy as np


@dataclass
class ClusterInstance:
    """In-memory Instance payload, ready to hand to HGSADC-SBC library.

    Matches Paper 1 file-based convention exactly (see
    include/problem/instance.hpp header comment in hgsadc_sbc for the shape
    contract):
      - dist_mtx:       (K+1) x (K+1), index 0 = depot
      - network_info:   list of Station-like dicts, size K+1 (depot at 0)
      - dissat_table:   list of 2D EUDF surfaces, size K+1 (dissat_table[0]
                        is an empty placeholder)
      - priority_table: list of 2D BCRF arrays, size K (index 0 = station 1,
                        no depot slot -- Paper 1 convention)
      - priority_table_r: size K, same convention as priority_table
    """

    nb_clients: int  # K (cluster size, not global total)
    dist_mtx: np.ndarray
    network_info: list
    dissat_table: list
    priority_table: list
    priority_table_r: list


def serialize_cluster(
    cluster_station_ids: Sequence[int],
    global_instance_dir: Path,
    n_stations_global: int,
    instance_id: int,
) -> ClusterInstance:
    """Build a ClusterInstance from a station subset of a global instance.

    Responsibilities:
      - Extract (K+1)x(K+1) sub-time-matrix (depot + cluster stations).
      - Re-map global station IDs to cluster-local 1..K (depot stays 0).
      - Load per-station EUDF tables via eudf_loader.
      - Apply unit conversion if needed (minutes -> seconds).
      - Construct depot placeholder at index 0 matching Paper 1 convention.

    W2 scope.
    """
    raise NotImplementedError("T2.3 stub: W2 implementation")
