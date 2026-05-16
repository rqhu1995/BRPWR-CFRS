"""Slice a sub-instance HDF5 from a full-instance HDF5 (Tier B-0 schema v1).

Given a cluster of station IDs (1-indexed, global), write a new HDF5 with the
same schema but containing only the stations in the cluster, plus the depot.

Used by Method C Gurobi: Paper 3 clustering → write K sub-instance h5 files →
subprocess BRPWR-Gurobi on each → collect UB/LB/MIP gap.

Key indexing convention (matches Tier B-0 schema):
  /stations/*       : 0-indexed arrays of length N, position i = global station (i+1)
  /time_matrix      : (N+1) × (N+1), row/col 0 = depot, rows/cols 1..N = stations
  /eudf/dissat_table, bcrf_truck, bcrf_repair : (N, maxC+1, maxC+1), 0-indexed
  /eudf/linear_diss/<i>  : keyed by 0-indexed station id (string key "0".."N-1")

Output sub-instance:
  /stations/*       : length K, position j = station cluster_ids[j]
  /time_matrix      : (K+1) × (K+1), depot row/col 0, stations 1..K in cluster order
  /eudf/dissat_table, bcrf_truck, bcrf_repair : (K, maxC+1, maxC+1)
  /eudf/linear_diss/<j>  : keyed by new 0-indexed j, copying from old key
                           (cluster_ids[j] - 1)
"""
from __future__ import annotations

from pathlib import Path
from typing import Sequence, Union

import h5py
import numpy as np

PathLike = Union[str, Path]


def slice_sub_instance(
    source_h5: PathLike,
    cluster_station_ids: Sequence[int],
    output_h5: PathLike,
) -> None:
    """Write a sub-instance HDF5 containing only the stations in the cluster.

    Parameters
    ----------
    source_h5 : full-instance HDF5 path (Tier B-0 schema v1)
    cluster_station_ids : 1-indexed global station IDs in the cluster. Order
        is preserved; sub-instance will have them at positions 1..K.
    output_h5 : sub-instance HDF5 path to create (overwrites if exists).
    """
    src = Path(source_h5)
    dst = Path(output_h5)
    dst.parent.mkdir(parents=True, exist_ok=True)

    ids = list(cluster_station_ids)
    K = len(ids)
    if K == 0:
        raise ValueError("cluster_station_ids must be non-empty")
    zero_idx = [s - 1 for s in ids]  # 0-indexed positions into /stations/*

    with h5py.File(src, "r") as fi, h5py.File(dst, "w") as fo:
        # ---- root attrs ----
        for k, v in fi.attrs.items():
            fo.attrs[k] = v
        fo.attrs["num_stations"] = np.int32(K)
        fo.attrs["source_sub_of"] = str(src)
        fo.attrs["cluster_station_ids"] = np.array(ids, dtype=np.int32)

        # ---- /depot ----
        depot_grp = fo.create_group("/depot")
        for name in ("latitude", "longitude", "name"):
            depot_grp.create_dataset(name, data=fi[f"/depot/{name}"][()])

        # ---- /stations/* ----
        # Note: h5py requires sorted ascending indices for fancy indexing
        # of multi-dim datasets. For 1-D we could use zero_idx directly,
        # but to be safe + uniform we read the full dataset and slice in
        # numpy-land where arbitrary ordering is fine.
        stn_grp = fo.create_group("/stations")
        for name in ("capacity", "current_broken", "current_usable",
                      "latitude", "longitude", "name", "station_id",
                      "target_usable"):
            src_ds = fi[f"/stations/{name}"][:]
            arr = src_ds[np.array(zero_idx, dtype=int)]
            stn_grp.create_dataset(name, data=arr)

        # ---- /time_matrix ----
        # Build (K+1) × (K+1) slice: row/col 0 = depot, 1..K = cluster stations
        global_rc = [0] + list(ids)
        full_tm = fi["/time_matrix"][:]
        sub_tm = full_tm[np.ix_(global_rc, global_rc)]
        fo.create_dataset("/time_matrix", data=sub_tm)

        # ---- /eudf/{dissat_table, bcrf_truck, bcrf_repair} ----
        # Same ordering constraint — read full dataset, then fancy-index in
        # numpy to preserve cluster order.
        eudf_grp = fo.create_group("/eudf")
        zi = np.array(zero_idx, dtype=int)
        for name in ("dissat_table", "bcrf_truck", "bcrf_repair"):
            src_ds = fi[f"/eudf/{name}"][:]
            arr = src_ds[zi, :, :]
            eudf_grp.create_dataset(name, data=arr)

        # ---- /eudf/linear_diss/<i> → re-keyed to new 0-indexed j ----
        ld_grp = fo.create_group("/eudf/linear_diss")
        src_ld = fi["/eudf/linear_diss"]
        for attr_k, attr_v in src_ld.attrs.items():
            ld_grp.attrs[attr_k] = attr_v
        if "present" not in ld_grp.attrs:
            # Some callers (BRPWR-Gurobi dataloader) gate on this attribute.
            ld_grp.attrs["present"] = True
        for new_j, old_i in enumerate(zero_idx):
            old_ds = fi[f"/eudf/linear_diss/{old_i}"]
            ld_grp.create_dataset(str(new_j), data=old_ds[:])
