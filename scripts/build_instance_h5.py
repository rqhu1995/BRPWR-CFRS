#!/usr/bin/env python3
"""Build unified HDF5 instance file from raw Paper 1 / Paper 2 / Paper 3 MILP data.

Schema: paper3/docs/hdf5_schema.md (v1).

Usage:
    python build_instance_h5.py --source paper1 \\
        --from BRPWR-HGSADC-SBC/Instances/6_1 \\
        --to resources/h5/6_1.h5

    python build_instance_h5.py --source paper2 \\
        --from BRP-Cluster/data/canonical/n10 \\
        --to resources/h5/n10.h5 \\
        --depot-lat 40.746589 --depot-lon -73.943400

Paper 1 and Paper 3 MILP share identical txt layout; use --source paper1 for both.
"""
from __future__ import annotations

import argparse
import datetime as _dt
from pathlib import Path

import h5py
import numpy as np
import pandas as pd


SCHEMA_VERSION = 1


# ============================================================
# Paper 1 / Paper 3 MILP raw readers
# ============================================================

def _read_station_info_p1(path: Path) -> pd.DataFrame:
    """Read station_info_{N}.txt — tab separated, columns:
    station_id, capacity, curUsable, targetUsable, curBroken."""
    df = pd.read_csv(path, sep="\t")
    df.columns = [c.strip() for c in df.columns]
    return df


def _read_time_matrix_p1(path: Path) -> np.ndarray:
    """Read time_matrix_{N}.txt — tab separated, (N+1)x(N+1), seconds."""
    return np.loadtxt(path, delimiter="\t", dtype=np.float64)


def _read_square_table_p1(path: Path) -> np.ndarray:
    """Read a space-separated (C+1)x(C+1) table (dissat / BCRF / BCRFR)."""
    return np.loadtxt(path, dtype=np.float64)


def _read_linear_diss_p1(path: Path) -> np.ndarray:
    """Read linear_diss_{i}.txt — comma-separated, cols: p, b, alpha, beta, gamma, slack.
    Returns 2D array shape [K, 6], dtype float64 (int columns p, b stored as float)."""
    return np.loadtxt(path, delimiter=",", dtype=np.float64)


def _tri_sentinel_to_nan(table: np.ndarray, capacity: int) -> np.ndarray:
    """Paper 1 stores 0.0 as sentinel where p + b > C. Convert to NaN."""
    out = table.astype(np.float64, copy=True)
    for p in range(out.shape[0]):
        for b in range(out.shape[1]):
            if p + b > capacity:
                out[p, b] = np.nan
    return out


def _pad_to_cmax(table: np.ndarray, c_max: int) -> np.ndarray:
    """Pad a (C+1)x(C+1) table to (C_max+1)x(C_max+1) with NaN."""
    c_plus_1 = table.shape[0]
    if c_plus_1 == c_max + 1:
        return table
    out = np.full((c_max + 1, c_max + 1), np.nan, dtype=np.float64)
    out[:c_plus_1, :c_plus_1] = table
    return out


# ============================================================
# Paper 2 raw readers
# ============================================================

def _read_station_data_p2(path: Path) -> pd.DataFrame:
    """Read Paper 2 station_data.csv."""
    return pd.read_csv(path)


def _read_duration_matrix_p2(path: Path, num_stations: int) -> np.ndarray:
    """Read Paper 2 duration_matrix.csv (values in MINUTES).

    Returns numpy array shape [N+1, N+1] in SECONDS (already × 60).
    """
    df = pd.read_csv(path)
    # First column is From/To label, remaining are values.
    values = df.iloc[:, 1:].to_numpy(dtype=np.float64)
    assert values.shape == (num_stations + 1, num_stations + 1), (
        f"Expected {num_stations + 1}x{num_stations + 1} matrix, got {values.shape}"
    )
    return values * 60.0  # minutes to seconds


def _extract_univariate_udf(row: pd.Series, capacity: int) -> np.ndarray:
    """Extract F(0), F(1), ..., F(C) from Paper 2 station row. Returns shape [C+1]."""
    out = np.full(capacity + 1, np.nan, dtype=np.float64)
    for p in range(capacity + 1):
        col = f"UDF({p})"
        if col in row and not pd.isna(row[col]):
            out[p] = float(row[col])
    return out


# ============================================================
# HDF5 writers
# ============================================================

def _write_common_metadata(
    f: h5py.File, source_raw: str, num_stations: int, capacity_max: int
) -> None:
    """Write root-level attrs."""
    f.attrs["schema_version"] = np.uint8(SCHEMA_VERSION)
    f.attrs["units_time"] = "seconds"
    f.attrs["source_raw"] = source_raw
    f.attrs["generated_at"] = _dt.datetime.now(_dt.timezone.utc).isoformat(
        timespec="seconds"
    )
    f.attrs["num_stations"] = np.int32(num_stations)
    f.attrs["capacity_max"] = np.int32(capacity_max)


def _write_depot(f: h5py.File, lat: float, lon: float) -> None:
    """Write /depot as a group with scalar datasets (C++-friendly)."""
    g = f.create_group("depot")
    g.create_dataset("latitude", data=np.float64(lat))
    g.create_dataset("longitude", data=np.float64(lon))
    g.create_dataset("name", data="depot", dtype=h5py.string_dtype())


def _write_stations(
    f: h5py.File,
    station_ids: list[str],
    names: list[str],
    latitudes: np.ndarray,
    longitudes: np.ndarray,
    capacities: np.ndarray,
    current_usable: np.ndarray,
    target_usable: np.ndarray,
    current_broken: np.ndarray,
) -> None:
    """Write /stations as a group with one 1D dataset per field (C++-friendly)."""
    g = f.create_group("stations")
    g.create_dataset(
        "station_id", data=np.array(station_ids, dtype=object),
        dtype=h5py.string_dtype(),
    )
    g.create_dataset(
        "name", data=np.array(names, dtype=object),
        dtype=h5py.string_dtype(),
    )
    g.create_dataset("latitude", data=latitudes.astype(np.float64))
    g.create_dataset("longitude", data=longitudes.astype(np.float64))
    g.create_dataset("capacity", data=capacities.astype(np.int32))
    g.create_dataset("current_usable", data=current_usable.astype(np.int32))
    g.create_dataset("target_usable", data=target_usable.astype(np.int32))
    g.create_dataset("current_broken", data=current_broken.astype(np.int32))


def _write_3d_padded(
    f: h5py.File,
    path: str,
    stack: np.ndarray,
    present: bool,
    sentinel_doc: str,
) -> None:
    """Write a 3D [N, C_max+1, C_max+1] dataset with chunking + compression."""
    n = stack.shape[0]
    c_plus_1 = stack.shape[1]
    ds = f.create_dataset(
        path,
        data=stack,
        chunks=(1, c_plus_1, c_plus_1) if n > 0 else None,
        compression="gzip",
        compression_opts=4,
    )
    ds.attrs["present"] = bool(present)
    ds.attrs["axis_0"] = "station_index"
    ds.attrs["axis_1"] = "usable_count_p"
    ds.attrs["axis_2"] = "broken_count_b"
    ds.attrs["sentinel"] = sentinel_doc


# ============================================================
# Paper 1 / Paper 3 MILP → HDF5
# ============================================================

def build_from_paper1(src_dir: Path, out: Path) -> None:
    """Convert Paper 1 or Paper 3 MILP instance directory to HDF5."""
    # Discover N from station_info_{N}.txt
    station_info_files = list(src_dir.glob("station_info_*.txt"))
    if len(station_info_files) != 1:
        raise RuntimeError(
            f"Expected exactly 1 station_info_*.txt in {src_dir}, "
            f"found {len(station_info_files)}"
        )
    station_info_path = station_info_files[0]
    n = int(station_info_path.stem.split("_")[-1])

    station_df = _read_station_info_p1(station_info_path)
    assert len(station_df) == n, (
        f"station_info rows ({len(station_df)}) != N ({n})"
    )

    time_matrix_path = src_dir / f"time_matrix_{n}.txt"
    time_matrix = _read_time_matrix_p1(time_matrix_path)
    assert time_matrix.shape == (n + 1, n + 1), (
        f"time_matrix shape {time_matrix.shape} != ({n+1}, {n+1})"
    )

    capacities = station_df["capacity"].to_numpy(dtype=np.int32)
    c_max = int(capacities.max())

    # Per-station tables: dissat, bcrf truck, bcrf repair, linear_diss
    dissat_stack = np.full(
        (n, c_max + 1, c_max + 1), np.nan, dtype=np.float64
    )
    bcrf_t_stack = np.full_like(dissat_stack, np.nan)
    bcrf_r_stack = np.full_like(dissat_stack, np.nan)
    linear_diss_per_station: list[np.ndarray] = []

    for i in range(n):
        cap_i = int(capacities[i])
        station_one_based = i + 1

        dissat_raw = _read_square_table_p1(
            src_dir / f"dissat_table_{station_one_based}.txt"
        )
        dissat_stack[i] = _pad_to_cmax(
            _tri_sentinel_to_nan(dissat_raw, cap_i), c_max
        )

        bcrf_t_raw = _read_square_table_p1(
            src_dir / f"BCRF_{station_one_based}.txt"
        )
        bcrf_t_stack[i] = _pad_to_cmax(
            _tri_sentinel_to_nan(bcrf_t_raw, cap_i), c_max
        )

        bcrf_r_raw = _read_square_table_p1(
            src_dir / f"BCRFR_{station_one_based}.txt"
        )
        bcrf_r_stack[i] = _pad_to_cmax(
            _tri_sentinel_to_nan(bcrf_r_raw, cap_i), c_max
        )

        linear_diss_per_station.append(
            _read_linear_diss_p1(src_dir / f"linear_diss_{station_one_based}.txt")
        )

    out.parent.mkdir(parents=True, exist_ok=True)
    with h5py.File(out, "w") as f:
        _write_common_metadata(
            f,
            source_raw=str(src_dir),
            num_stations=n,
            capacity_max=c_max,
        )
        # Paper 1 doesn't ship depot coords; store NaN + name.
        _write_depot(f, lat=float("nan"), lon=float("nan"))

        station_ids = station_df["station_id"].astype(str).tolist()
        names = ["" for _ in range(n)]
        latitudes = np.full(n, np.nan, dtype=np.float64)
        longitudes = np.full(n, np.nan, dtype=np.float64)
        current_usable = station_df["curUsable"].to_numpy(dtype=np.int32)
        target_usable = station_df["targetUsable"].to_numpy(dtype=np.int32)
        current_broken = station_df["curBroken"].to_numpy(dtype=np.int32)

        _write_stations(
            f,
            station_ids=station_ids,
            names=names,
            latitudes=latitudes,
            longitudes=longitudes,
            capacities=capacities,
            current_usable=current_usable,
            target_usable=target_usable,
            current_broken=current_broken,
        )

        tm_ds = f.create_dataset(
            "time_matrix",
            data=time_matrix,
            compression="gzip",
            compression_opts=4,
        )
        tm_ds.attrs["units"] = "seconds"
        tm_ds.attrs["asymmetric"] = True

        eudf = f.create_group("eudf")
        _write_3d_padded(
            f,
            "eudf/dissat_table",
            dissat_stack,
            present=True,
            sentinel_doc="NaN for p+b > capacity or out of station range",
        )
        _write_3d_padded(
            f,
            "eudf/bcrf_truck",
            bcrf_t_stack,
            present=True,
            sentinel_doc="NaN for p+b > capacity or out of station range",
        )
        _write_3d_padded(
            f,
            "eudf/bcrf_repair",
            bcrf_r_stack,
            present=True,
            sentinel_doc="NaN for p+b > capacity or out of station range",
        )

        lin_group = eudf.create_group("linear_diss")
        lin_group.attrs["present"] = True
        for i, rows in enumerate(linear_diss_per_station):
            ds = lin_group.create_dataset(
                str(i), data=rows, compression="gzip", compression_opts=4
            )
            ds.attrs["columns"] = "p,b,alpha,beta,gamma,slack"
            ds.attrs["num_rows"] = np.int32(rows.shape[0])


# ============================================================
# Paper 2 → HDF5
# ============================================================

def build_from_paper2(
    src_dir: Path, out: Path, depot_lat: float, depot_lon: float
) -> None:
    """Convert Paper 2 CFRS instance directory to HDF5 (univariate EUDF, b = 0)."""
    station_csv = src_dir / "station_data.csv"
    duration_csv = src_dir / "duration_matrix.csv"

    station_df = _read_station_data_p2(station_csv)
    n = len(station_df)
    capacities = station_df["Capacity"].to_numpy(dtype=np.int32)
    c_max = int(capacities.max())

    time_matrix = _read_duration_matrix_p2(duration_csv, num_stations=n)

    # Build bivariate dissat_table with only b=0 column populated; rest NaN.
    dissat_stack = np.full(
        (n, c_max + 1, c_max + 1), np.nan, dtype=np.float64
    )
    for i in range(n):
        cap_i = int(capacities[i])
        univariate = _extract_univariate_udf(station_df.iloc[i], cap_i)
        # F(p, b=0) = UDF(p), F(p, b>0) remains NaN.
        dissat_stack[i, : cap_i + 1, 0] = univariate

    # Paper 2 has no BCRF or linear_diss.
    empty_stack = np.full(
        (n, c_max + 1, c_max + 1), np.nan, dtype=np.float64
    )

    out.parent.mkdir(parents=True, exist_ok=True)
    with h5py.File(out, "w") as f:
        _write_common_metadata(
            f,
            source_raw=str(src_dir),
            num_stations=n,
            capacity_max=c_max,
        )
        _write_depot(f, lat=depot_lat, lon=depot_lon)

        _write_stations(
            f,
            station_ids=station_df["Station ID"].astype(str).tolist(),
            names=station_df["Station Name"].astype(str).tolist(),
            latitudes=station_df["Latitude"].to_numpy(dtype=np.float64),
            longitudes=station_df["Longitude"].to_numpy(dtype=np.float64),
            capacities=capacities,
            current_usable=station_df["Current Inventory"].to_numpy(dtype=np.int32),
            target_usable=station_df["Optimal Inventory"].to_numpy(dtype=np.int32),
            current_broken=np.zeros(n, dtype=np.int32),
        )

        tm_ds = f.create_dataset(
            "time_matrix",
            data=time_matrix,
            compression="gzip",
            compression_opts=4,
        )
        tm_ds.attrs["units"] = "seconds"
        tm_ds.attrs["asymmetric"] = True

        eudf = f.create_group("eudf")
        _write_3d_padded(
            f,
            "eudf/dissat_table",
            dissat_stack,
            present=True,
            sentinel_doc=(
                "Paper 2 univariate: only [i, p, 0] populated; b>0 all NaN"
            ),
        )
        _write_3d_padded(
            f,
            "eudf/bcrf_truck",
            empty_stack,
            present=False,
            sentinel_doc="Not present in Paper 2 source",
        )
        _write_3d_padded(
            f,
            "eudf/bcrf_repair",
            empty_stack,
            present=False,
            sentinel_doc="Not present in Paper 2 source",
        )

        lin_group = eudf.create_group("linear_diss")
        lin_group.attrs["present"] = False


# ============================================================
# CLI
# ============================================================

def main() -> None:
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument(
        "--source", choices=["paper1", "paper2"], required=True,
        help="Source format: paper1 (txt per station) or paper2 (CSV)"
    )
    p.add_argument(
        "--from", dest="src", required=True, type=Path,
        help="Source directory"
    )
    p.add_argument(
        "--to", dest="out", required=True, type=Path,
        help="Output .h5 path"
    )
    p.add_argument(
        "--depot-lat", type=float, default=40.746589,
        help="Depot latitude (paper2 only; default Manhattan HQ)"
    )
    p.add_argument(
        "--depot-lon", type=float, default=-73.943400,
        help="Depot longitude (paper2 only)"
    )
    args = p.parse_args()

    if args.source == "paper1":
        build_from_paper1(args.src, args.out)
    elif args.source == "paper2":
        build_from_paper2(args.src, args.out, args.depot_lat, args.depot_lon)
    else:
        raise AssertionError(args.source)

    print(f"Wrote {args.out}")


if __name__ == "__main__":
    main()
