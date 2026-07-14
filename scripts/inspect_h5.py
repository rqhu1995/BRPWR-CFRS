#!/usr/bin/env python3
"""Inspect a unified instance .h5 file (schema v1).

Subcommands:
    --ls                 List file structure (tree view)
    --station <id>       Show one station's metadata + its dissat / BCRF tables
    --table <name>       Dump a full table as DataFrame
    --diff <other.h5>    Diff two .h5 files dataset by dataset

Examples:
    python inspect_h5.py 6_1.h5 --ls
    python inspect_h5.py 6_1.h5 --station 0
    python inspect_h5.py 6_1.h5 --station 382      # station_id lookup
    python inspect_h5.py 6_1.h5 --table dissat_table
    python inspect_h5.py 6_1.h5 --diff 6_1_alt.h5
"""
from __future__ import annotations

import argparse
from pathlib import Path

import h5py
import numpy as np
import pandas as pd


def _decode(v):
    if isinstance(v, bytes):
        return v.decode("utf-8", "replace")
    return v


def cmd_ls(h5_path: Path) -> None:
    with h5py.File(h5_path) as f:
        print(f"File: {h5_path}")
        print("Root attrs:")
        for k, v in f.attrs.items():
            print(f"  @{k} = {_decode(v)}")
        print("\nStructure:")

        def walk(name, obj):
            prefix = "  " * (name.count("/"))
            if isinstance(obj, h5py.Dataset):
                extra = f"  shape={obj.shape}  dtype={obj.dtype}"
                attrs = ""
                if "present" in obj.attrs:
                    present = bool(obj.attrs["present"])
                    attrs = f"  [present={present}]"
                print(f"{prefix}{name}{extra}{attrs}")
            else:
                attrs = ""
                if "present" in obj.attrs:
                    attrs = f"  [present={bool(obj.attrs['present'])}]"
                print(f"{prefix}{name}/{attrs}")

        f.visititems(walk)


_STATION_FIELDS = (
    "station_id", "name", "latitude", "longitude",
    "capacity", "current_usable", "target_usable", "current_broken",
)


def _resolve_station_index(f: h5py.File, id_or_index: str) -> int:
    try:
        idx = int(id_or_index)
        if 0 <= idx < f.attrs["num_stations"]:
            return idx
    except ValueError:
        pass
    ids = f["stations/station_id"][:]
    for i, sid in enumerate(ids):
        if _decode(sid) == id_or_index:
            return i
    raise KeyError(f"station_id '{id_or_index}' not found in /stations/station_id")


def cmd_station(h5_path: Path, id_or_index: str) -> None:
    with h5py.File(h5_path) as f:
        i = _resolve_station_index(f, id_or_index)
        print(
            f"Station index {i} "
            f"(station_id={_decode(f['stations/station_id'][i])})"
        )
        for name in _STATION_FIELDS:
            print(f"  {name}: {_decode(f[f'stations/{name}'][i])}")
        cap = int(f["stations/capacity"][i])
        print()
        print(f"dissat_table [0..{cap}, 0..{cap}]:")
        dissat = f["eudf/dissat_table"][i, : cap + 1, : cap + 1]
        print(pd.DataFrame(dissat).to_string(float_format=lambda x: f"{x:.3f}"))

        if bool(f["eudf/bcrf_truck"].attrs["present"]):
            print()
            print(f"bcrf_truck [0..{cap}, 0..{cap}]:")
            bt = f["eudf/bcrf_truck"][i, : cap + 1, : cap + 1]
            print(pd.DataFrame(bt).to_string(float_format=lambda x: f"{x:.5f}"))

        if bool(f["eudf/bcrf_repair"].attrs["present"]):
            print()
            print(f"bcrf_repair [0..{cap}, 0..{cap}]:")
            br = f["eudf/bcrf_repair"][i, : cap + 1, : cap + 1]
            print(pd.DataFrame(br).to_string(float_format=lambda x: f"{x:.5f}"))

        if bool(f["eudf/linear_diss"].attrs["present"]):
            ds_path = f"eudf/linear_diss/{i}"
            if ds_path in f:
                print()
                data = f[ds_path][:]
                cols = f[ds_path].attrs.get("columns", "p,b,a,b,g,s")
                col_list = cols.split(",") if isinstance(cols, str) else (
                    _decode(cols).split(",")
                )
                df = pd.DataFrame(data, columns=col_list)
                print(
                    f"linear_diss (K={data.shape[0]}):\n"
                    f"{df.head(10).to_string()}..."
                )


def cmd_table(h5_path: Path, table_name: str) -> None:
    candidates = {
        "time_matrix": "time_matrix",
        "dissat_table": "eudf/dissat_table",
        "bcrf_truck": "eudf/bcrf_truck",
        "bcrf_repair": "eudf/bcrf_repair",
        "stations": "stations",
    }
    with h5py.File(h5_path) as f:
        key = candidates.get(table_name, table_name)
        if key not in f:
            print(f"Dataset {key} not found. Try: {list(candidates.keys())}")
            return
        obj = f[key]
        if isinstance(obj, h5py.Group):
            # /stations is a group of per-field 1D arrays.
            print(f"{key}/ (group)")
            cols = {}
            for name in _STATION_FIELDS if key == "stations" else obj.keys():
                arr = obj[name][:]
                cols[name] = [_decode(v) for v in arr] if arr.dtype == object else arr
            df = pd.DataFrame(cols)
            print(df.to_string())
            return
        ds = obj
        print(f"{key}: shape={ds.shape} dtype={ds.dtype}")
        for k, v in ds.attrs.items():
            print(f"  @{k} = {_decode(v)}")
        data = ds[:]
        if data.ndim == 2:
            print(pd.DataFrame(data).to_string(float_format=lambda x: f"{x:.3f}"))
        elif data.ndim == 3:
            print(
                f"(3D; showing slice [0, :10, :10] — use --station to inspect "
                f"per-station in detail)"
            )
            print(
                pd.DataFrame(data[0, :10, :10]).to_string(
                    float_format=lambda x: f"{x:.3f}"
                )
            )


def cmd_diff(a_path: Path, b_path: Path, tol: float = 1e-9) -> None:
    """Compare two .h5 files; print datasets where abs_max_delta > tol."""
    with h5py.File(a_path) as fa, h5py.File(b_path) as fb:
        keys_a: list[str] = []
        fa.visit(keys_a.append)
        keys_b: list[str] = []
        fb.visit(keys_b.append)
        set_a, set_b = set(keys_a), set(keys_b)
        only_a = sorted(set_a - set_b)
        only_b = sorted(set_b - set_a)
        common = sorted(set_a & set_b)

        print(f"A = {a_path}")
        print(f"B = {b_path}")
        if only_a:
            print(f"\nOnly in A: {only_a}")
        if only_b:
            print(f"\nOnly in B: {only_b}")

        diffs = []
        for k in common:
            oa = fa[k]
            ob = fb[k]
            if not isinstance(oa, h5py.Dataset):
                continue
            if oa.shape != ob.shape:
                diffs.append((k, "shape mismatch", oa.shape, ob.shape))
                continue
            try:
                da = oa[:]
                db = ob[:]
                if da.dtype != db.dtype:
                    diffs.append((k, "dtype mismatch", da.dtype, db.dtype))
                    continue
                if da.dtype.names is not None:
                    # Compound: per-field, NaN-aware for float fields.
                    mismatches = []
                    for field_name in da.dtype.names:
                        field_a = da[field_name]
                        field_b = db[field_name]
                        if field_a.dtype.kind in "fc":
                            if not np.allclose(
                                field_a, field_b, equal_nan=True, rtol=0, atol=tol
                            ):
                                mismatches.append(field_name)
                        else:
                            if not np.array_equal(field_a, field_b):
                                mismatches.append(field_name)
                    if mismatches:
                        diffs.append(
                            (k, f"compound fields differ: {mismatches}", "—", "—")
                        )
                elif da.dtype.kind in "fc":
                    delta = np.nanmax(np.abs(da - db)) if da.size > 0 else 0.0
                    if not np.isnan(delta) and delta > tol:
                        diffs.append((k, "numeric", delta, "—"))
                else:
                    if not np.array_equal(da, db):
                        diffs.append((k, "data mismatch", "—", "—"))
            except (TypeError, ValueError) as e:
                diffs.append((k, f"inspect failed: {e}", "—", "—"))

        if not diffs:
            print("\nAll common datasets equal (within tolerance).")
        else:
            print(f"\n{len(diffs)} differences:")
            for k, kind, va, vb in diffs:
                print(f"  {k}: {kind}  A={va} B={vb}")


def main() -> None:
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("h5", type=Path, help="Instance .h5 file")
    group = p.add_mutually_exclusive_group(required=True)
    group.add_argument("--ls", action="store_true")
    group.add_argument("--station", metavar="ID", help="index or station_id")
    group.add_argument("--table", metavar="NAME")
    group.add_argument("--diff", metavar="OTHER_H5", type=Path)
    args = p.parse_args()

    if args.ls:
        cmd_ls(args.h5)
    elif args.station is not None:
        cmd_station(args.h5, args.station)
    elif args.table is not None:
        cmd_table(args.h5, args.table)
    elif args.diff is not None:
        cmd_diff(args.h5, args.diff)


if __name__ == "__main__":
    main()
