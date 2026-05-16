"""Tier C-2: instance.h5 + cluster station_ids → Stage B in-memory Instance kwargs.

Given a cluster (list of 1-indexed station IDs from the source instance HDF5),
slice out:

    - sub-time-matrix:   (k+1) × (k+1), depot at row/col 0
    - sub-network_info:  [depot_placeholder, Station_1, ..., Station_k]
    - sub-dissat_table:  len (k+1), [0]=empty, [i]=(cap_i+1)×(cap_i+1) F(p,b) table
    - sub-priority_table / _r: len k, 0-indexed, same shape as dissat_table (minus [0])

where station IDs inside the sub-instance are re-numbered 1..k in cluster order
(Stage B expects positional 1..nbClients IDs). The mapping back to the original
global IDs is kept *outside* the adapter (callers pass the cluster list in, use
its order to interpret results).

This function is the rootcause replacement for the old
`ClusterExporter`-then-parse-CSV round-trip: all data comes straight from the
unified Tier B-0 HDF5 schema, no glue files on disk.
"""
from __future__ import annotations

from pathlib import Path
from typing import Any, Dict, List, Sequence, Union

import h5py
import numpy as np

PathLike = Union[str, Path]

# Stage B depot placeholder — must match the C++ file-based ctor at
# instance.cpp:66: Station(0, INT_MAX, 0, INT_MAX, INT_MAX).
# We use INT32_MAX here because Stage B's Station fields are `int`.
_INT_MAX = (1 << 31) - 1


def _slice_and_depad(slab: np.ndarray, capacity: int) -> List[List[float]]:
    """Port of C++ SliceAndDepad (instance.cpp):

    - Take the (max_cap+1) × (max_cap+1) slab for one station.
    - Trim to (capacity+1) × (capacity+1).
    - Replace NaN padding (cells where p+b > capacity) with 0.0.
    - Return as a nested Python list (what pybind11's std::vector conversion wants).
    """
    trimmed = slab[: capacity + 1, : capacity + 1]
    out = np.where(np.isnan(trimmed), 0.0, trimmed)
    return out.tolist()


def build_subinstance(
    instance_h5: PathLike,
    station_ids: Sequence[int],
) -> Dict[str, Any]:
    """Build kwargs for `hgsadc_sbc.Instance(**kwargs)` (in-memory ctor).

    Parameters
    ----------
    instance_h5 : path to the unified Tier B-0 instance HDF5.
    station_ids : 1-indexed global station IDs (as they appear in
        clusters.json). Order matters: sub-instance position i (1..k)
        corresponds to global `station_ids[i-1]`.

    Returns
    -------
    dict with keys: nb_client, broken_proportion, dist_mtx, network_info,
    dissat_table, priority_table, priority_table_r — directly pluggable into
    the pybind11 in-memory ctor.

    Raises
    ------
    ValueError : if station_ids is empty or contains out-of-range IDs.
    FileNotFoundError / KeyError : underlying HDF5 issues.
    """
    # Lazy imports so adapter.py is importable even if hgsadc_sbc isn't built.
    from hgsadc_sbc import Station  # type: ignore

    ids = list(station_ids)
    if not ids:
        raise ValueError("station_ids must be non-empty")

    with h5py.File(instance_h5, "r") as f:
        cap_full = f["/stations/capacity"][:]
        cur_usable = f["/stations/current_usable"][:]
        cur_broken = f["/stations/current_broken"][:]
        target_usable = f["/stations/target_usable"][:]
        time_matrix = f["/time_matrix"][:]  # (N+1) × (N+1), seconds
        dissat_stack = f["/eudf/dissat_table"][:]    # N × (maxC+1) × (maxC+1)
        bcrf_truck_stack = f["/eudf/bcrf_truck"][:]
        bcrf_repair_stack = f["/eudf/bcrf_repair"][:]

    n_total = cap_full.shape[0]
    for s in ids:
        if s < 1 or s > n_total:
            raise ValueError(
                f"station_id {s} out of range [1, {n_total}] for {instance_h5}"
            )

    # 0-indexed positions into the per-station arrays.
    zero_idx = [s - 1 for s in ids]
    k = len(ids)

    # --- dist_mtx: (k+1) × (k+1), depot at 0, then station_ids in cluster order ---
    # Global row/col indices: [0] + station_ids (unchanged, since index 0 = depot
    # and index i (1..N) = station i in the full time matrix).
    global_rc = [0] + list(ids)
    sub_dist = time_matrix[np.ix_(global_rc, global_rc)]
    dist_mtx = sub_dist.astype(float).tolist()

    # --- network_info: [depot] + [Station(i+1, ...)] for i in cluster order ---
    network_info = [
        Station(id=0, usable_bike=_INT_MAX, broken_bike=0,
                target_usable=_INT_MAX, capacity=_INT_MAX)
    ]
    for i, orig in enumerate(zero_idx):
        network_info.append(
            Station(
                id=i + 1,  # re-indexed within sub-instance
                usable_bike=int(cur_usable[orig]),
                broken_bike=int(cur_broken[orig]),
                target_usable=int(target_usable[orig]),
                capacity=int(cap_full[orig]),
            )
        )

    # --- dissat/priority tables ---
    # Legacy indexing matches the C++ file-based ctor:
    #   dissat_table: len k+1, [0]=empty placeholder, [i] = (cap_i+1)×(cap_i+1)
    #   priority_table / priority_table_r: len k, 0-indexed
    dissat_table: List[List[List[float]]] = [[]]
    priority_table: List[List[List[float]]] = []
    priority_table_r: List[List[List[float]]] = []

    for orig in zero_idx:
        cap_i = int(cap_full[orig])
        dissat_table.append(_slice_and_depad(dissat_stack[orig], cap_i))
        priority_table.append(_slice_and_depad(bcrf_truck_stack[orig], cap_i))
        priority_table_r.append(_slice_and_depad(bcrf_repair_stack[orig], cap_i))

    return {
        "nb_client": k,
        "broken_proportion": None,
        "dist_mtx": dist_mtx,
        "network_info": network_info,
        "dissat_table": dissat_table,
        "priority_table": priority_table,
        "priority_table_r": priority_table_r,
    }
