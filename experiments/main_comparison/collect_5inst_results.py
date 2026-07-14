"""Collect and validate Paper 3 five-instance main-comparison results.

The experiment is split by algorithm seed across three machines:

  local    : seeds 1..7
  trsp-04  : seeds 8..14
  brp-rig  : seeds 15..20

This script can rsync the remote shards back to the local results directory,
then build cell-level Method B/C CSVs plus a compact completeness report.
"""
from __future__ import annotations

import argparse
import csv
import json
import re
import statistics as stats
import subprocess
import sys
from pathlib import Path
from typing import Any


ROOT = Path("/home/runqiu/brp-series/paper3/code")
BASE = ROOT / "results" / "main_comparison_5inst"
AGG = BASE / "aggregate"
SIZES = [400, 500, 800, 1000, 2000]
INST_SEEDS = [100, 101, 102, 103, 104]
ALGO_SEEDS = list(range(1, 21))
REMOTE_HOSTS = ["trsp-04", "brp-rig"]

METHOD_B_RE = re.compile(r"cell_n(?P<size>\d+)_inst(?P<inst>\d+)_algo(?P<algo>\d+)\.csv$")
METHOD_C_RE = re.compile(r"n(?P<size>\d+)_inst(?P<inst>\d+)_algo(?P<algo>\d+)$")
METHOD_B_COLS = [
    "size", "k", "inst_seed", "algo_seed",
    "obj_val", "is_feasible", "dissat", "emission",
    "route_truck", "route_repairer",
    "operation_time_truck", "operation_time_repairer",
    "capacity_excess", "elapsed_sec", "max_rss_kb",
    "ga_time_limit", "nb_iter_no_imp", "error",
]


def run(cmd: list[str]) -> None:
    print("$ " + " ".join(cmd), flush=True)
    subprocess.run(cmd, check=True)


def sync_remote(full: bool = False) -> None:
    (BASE / "method_b").mkdir(parents=True, exist_ok=True)
    (BASE / "method_c").mkdir(parents=True, exist_ok=True)
    (ROOT / "results" / "run_logs_5inst").mkdir(parents=True, exist_ok=True)
    for host in REMOTE_HOSTS:
        if full:
            run([
                "rsync", "-a",
                f"{host}:{BASE / 'method_b'}/",
                str(BASE / "method_b") + "/",
            ])
            run([
                "rsync", "-a",
                f"{host}:{BASE / 'method_c'}/",
                str(BASE / "method_c") + "/",
            ])
        else:
            run([
                "rsync", "-a", "--prune-empty-dirs",
                "--include", "*/",
                "--include", "cell_*.csv",
                "--exclude", "*",
                f"{host}:{BASE / 'method_b'}/",
                str(BASE / "method_b") + "/",
            ])
            run([
                "rsync", "-a", "--prune-empty-dirs",
                "--include", "*/",
                "--include", "summary.json",
                "--exclude", "*",
                f"{host}:{BASE / 'method_c'}/",
                str(BASE / "method_c") + "/",
            ])
        run([
            "rsync", "-a",
            f"{host}:{ROOT / 'results' / 'run_logs_5inst'}/",
            str(ROOT / "results" / "run_logs_5inst") + "/",
        ])


def as_float(value: Any) -> float | None:
    if value is None:
        return None
    text = str(value).strip()
    if text == "":
        return None
    try:
        return float(text)
    except ValueError:
        return None


def as_int(value: Any) -> int | None:
    if value is None:
        return None
    text = str(value).strip()
    if text == "":
        return None
    try:
        return int(float(text))
    except ValueError:
        return None


def expected_keys() -> list[tuple[int, int, int]]:
    return [(n, inst, algo) for n in SIZES for inst in INST_SEEDS for algo in ALGO_SEEDS]


def read_method_b() -> tuple[list[dict[str, Any]], dict[tuple[int, int, int], str]]:
    rows: list[dict[str, Any]] = []
    present: dict[tuple[int, int, int], str] = {}
    for path in sorted((BASE / "method_b").glob("cell_n*_inst*_algo*.csv")):
        match = METHOD_B_RE.match(path.name)
        if not match:
            continue
        key = (
            int(match.group("size")),
            int(match.group("inst")),
            int(match.group("algo")),
        )
        row = read_method_b_cell(path)
        if row is None:
            continue
        error = (row.get("error") or "").strip()
        clean = error == ""
        present[key] = "clean" if clean else "error"
        out = {
            "method": "B",
            "size": key[0],
            "k": as_int(row.get("k")),
            "inst_seed": key[1],
            "algo_seed": key[2],
            "obj_val": as_float(row.get("obj_val")),
            "is_feasible": row.get("is_feasible"),
            "dissat": as_float(row.get("dissat")),
            "emission": as_float(row.get("emission")),
            "route_truck": as_float(row.get("route_truck")),
            "route_repairer": as_float(row.get("route_repairer")),
            "operation_time_truck": as_float(row.get("operation_time_truck")),
            "operation_time_repairer": as_float(row.get("operation_time_repairer")),
            "elapsed_sec": as_float(row.get("elapsed_sec")),
            "stage_a_elapsed_sec": None,
            "stage_b_wall_clock_sec": None,
            "stage_b_max_cluster_elapsed_sec": None,
            "num_clusters": key[0] // 100,
            "num_errors": 0 if clean else 1,
            "num_infeasible": 0 if str(row.get("is_feasible")).lower() == "true" else 1,
            "error": error,
            "source_path": str(path),
        }
        rows.append(out)
    return rows, present


def read_method_b_cell(path: Path) -> dict[str, str] | None:
    """Read a Method B per-cell CSV, accepting headered and row-only files."""
    with path.open(newline="") as f:
        file_rows = [row for row in csv.reader(f) if any(cell.strip() for cell in row)]
    if not file_rows:
        return None
    header = file_rows[0]
    if header == METHOD_B_COLS or "size" in header:
        if len(file_rows) < 2:
            return None
        return dict(zip(header, file_rows[-1]))
    return dict(zip(METHOD_B_COLS, file_rows[-1]))


def read_method_c() -> tuple[list[dict[str, Any]], dict[tuple[int, int, int], str]]:
    rows: list[dict[str, Any]] = []
    present: dict[tuple[int, int, int], str] = {}
    for summary in sorted((BASE / "method_c").glob("n*_inst*_algo*/summary.json")):
        match = METHOD_C_RE.match(summary.parent.name)
        if not match:
            continue
        key = (
            int(match.group("size")),
            int(match.group("inst")),
            int(match.group("algo")),
        )
        try:
            doc = json.loads(summary.read_text())
        except json.JSONDecodeError as exc:
            present[key] = "error"
            rows.append({
                "method": "C",
                "size": key[0],
                "k": key[0] // 100,
                "inst_seed": key[1],
                "algo_seed": key[2],
                "obj_val": None,
                "is_feasible": "",
                "dissat": None,
                "emission": None,
                "route_truck": None,
                "route_repairer": None,
                "operation_time_truck": None,
                "operation_time_repairer": None,
                "elapsed_sec": None,
                "stage_a_elapsed_sec": None,
                "stage_b_wall_clock_sec": None,
                "stage_b_max_cluster_elapsed_sec": None,
                "num_clusters": None,
                "num_errors": 1,
                "num_infeasible": None,
                "error": f"JSONDecodeError: {exc}",
                "source_path": str(summary),
            })
            continue
        stage_a = doc.get("stage_a", {})
        stage_b = doc.get("stage_b", {})
        agg = stage_b.get("aggregate", {})
        num_errors = int(agg.get("num_errors", 0) or 0)
        num_infeasible = int(agg.get("num_infeasible", 0) or 0)
        clean = num_errors == 0
        present[key] = "clean" if clean else "error"
        stage_a_elapsed = as_float(stage_a.get("elapsed_sec"))
        max_cluster_elapsed = as_float(agg.get("max_cluster_elapsed_sec"))
        elapsed = None
        if stage_a_elapsed is not None and max_cluster_elapsed is not None:
            elapsed = stage_a_elapsed + max_cluster_elapsed
        rows.append({
            "method": "C",
            "size": key[0],
            "k": as_int(agg.get("num_clusters")) or key[0] // 100,
            "inst_seed": key[1],
            "algo_seed": key[2],
            "obj_val": as_float(agg.get("total_obj")),
            "is_feasible": str(num_errors == 0 and num_infeasible == 0),
            "dissat": as_float(agg.get("total_dissat")),
            "emission": as_float(agg.get("total_emission")),
            "route_truck": as_float(agg.get("total_route_truck")),
            "route_repairer": as_float(agg.get("total_route_repairer")),
            "operation_time_truck": None,
            "operation_time_repairer": None,
            "elapsed_sec": elapsed,
            "stage_a_elapsed_sec": stage_a_elapsed,
            "stage_b_wall_clock_sec": as_float(stage_b.get("wall_clock_sec")),
            "stage_b_max_cluster_elapsed_sec": max_cluster_elapsed,
            "num_clusters": as_int(agg.get("num_clusters")),
            "num_errors": num_errors,
            "num_infeasible": num_infeasible,
            "error": "" if clean else f"stage_b num_errors={num_errors}",
            "source_path": str(summary),
        })
    return rows, present


FIELDNAMES = [
    "method", "size", "k", "inst_seed", "algo_seed",
    "obj_val", "is_feasible", "dissat", "emission",
    "route_truck", "route_repairer",
    "operation_time_truck", "operation_time_repairer",
    "elapsed_sec", "stage_a_elapsed_sec", "stage_b_wall_clock_sec",
    "stage_b_max_cluster_elapsed_sec",
    "num_clusters", "num_errors", "num_infeasible", "error", "source_path",
]


def write_csv(path: Path, rows: list[dict[str, Any]], fieldnames: list[str]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=fieldnames)
        writer.writeheader()
        for row in rows:
            writer.writerow(row)


def summarize(rows: list[dict[str, Any]]) -> list[dict[str, Any]]:
    out: list[dict[str, Any]] = []
    for method in ["B", "C"]:
        for size in SIZES:
            group = [
                r for r in rows
                if r["method"] == method and r["size"] == size
                and r.get("obj_val") is not None and not r.get("error")
            ]
            if not group:
                out.append({
                    "method": method, "size": size, "n": 0,
                    "obj_mean": "", "obj_sd": "",
                    "elapsed_mean": "", "elapsed_sd": "",
                    "dissat_mean": "", "emission_mean": "",
                })
                continue
            obj = [float(r["obj_val"]) for r in group if r.get("obj_val") is not None]
            elapsed = [
                float(r["elapsed_sec"]) for r in group
                if r.get("elapsed_sec") is not None
            ]
            dissat = [float(r["dissat"]) for r in group if r.get("dissat") is not None]
            emission = [float(r["emission"]) for r in group if r.get("emission") is not None]
            out.append({
                "method": method,
                "size": size,
                "n": len(group),
                "obj_mean": stats.fmean(obj) if obj else "",
                "obj_sd": stats.stdev(obj) if len(obj) > 1 else "",
                "elapsed_mean": stats.fmean(elapsed) if elapsed else "",
                "elapsed_sd": stats.stdev(elapsed) if len(elapsed) > 1 else "",
                "dissat_mean": stats.fmean(dissat) if dissat else "",
                "emission_mean": stats.fmean(emission) if emission else "",
            })
    return out


def completeness(
    b_present: dict[tuple[int, int, int], str],
    c_present: dict[tuple[int, int, int], str],
) -> dict[str, Any]:
    expected = expected_keys()
    missing_b = [key for key in expected if key not in b_present]
    missing_c = [key for key in expected if key not in c_present]
    error_b = [key for key, status in b_present.items() if status != "clean"]
    error_c = [key for key, status in c_present.items() if status != "clean"]
    return {
        "expected_per_method": len(expected),
        "method_b_present": len(expected) - len(missing_b),
        "method_c_present": len(expected) - len(missing_c),
        "method_b_clean": len(expected) - len(missing_b) - len(error_b),
        "method_c_clean": len(expected) - len(missing_c) - len(error_c),
        "missing_method_b": [list(x) for x in missing_b],
        "missing_method_c": [list(x) for x in missing_c],
        "error_method_b": [list(x) for x in error_b],
        "error_method_c": [list(x) for x in error_c],
        "complete": not missing_b and not missing_c and not error_b and not error_c,
    }


def main() -> int:
    global BASE, AGG

    parser = argparse.ArgumentParser()
    parser.add_argument("--base", type=Path, default=BASE,
                        help="Experiment result root containing method_b/ and method_c/.")
    parser.add_argument("--sync", action="store_true",
                        help="rsync remote CSV/summary shards from trsp-04 and brp-rig first.")
    parser.add_argument("--sync-full", action="store_true",
                        help="with --sync, rsync all Method C artifacts, not only summary.json.")
    parser.add_argument("--require-complete", action="store_true",
                        help="return exit code 2 until all expected cells are clean.")
    args = parser.parse_args()

    BASE = args.base
    AGG = BASE / "aggregate"

    if args.sync:
        sync_remote(full=args.sync_full)

    b_rows, b_present = read_method_b()
    c_rows, c_present = read_method_c()
    all_rows = sorted(
        b_rows + c_rows,
        key=lambda r: (r["method"], int(r["size"]), int(r["inst_seed"]), int(r["algo_seed"])),
    )
    report = completeness(b_present, c_present)

    AGG.mkdir(parents=True, exist_ok=True)
    write_csv(AGG / "method_b_cells.csv", sorted(
        b_rows, key=lambda r: (int(r["size"]), int(r["inst_seed"]), int(r["algo_seed"]))
    ), FIELDNAMES)
    write_csv(AGG / "method_c_cells.csv", sorted(
        c_rows, key=lambda r: (int(r["size"]), int(r["inst_seed"]), int(r["algo_seed"]))
    ), FIELDNAMES)
    write_csv(AGG / "combined_cells.csv", all_rows, FIELDNAMES)
    write_csv(AGG / "summary_by_size_method.csv", summarize(all_rows), [
        "method", "size", "n", "obj_mean", "obj_sd",
        "elapsed_mean", "elapsed_sd", "dissat_mean", "emission_mean",
    ])
    (AGG / "completeness.json").write_text(json.dumps(report, indent=2))

    print(json.dumps({
        "aggregate_dir": str(AGG),
        "expected_per_method": report["expected_per_method"],
        "method_b_present": report["method_b_present"],
        "method_c_present": report["method_c_present"],
        "method_b_clean": report["method_b_clean"],
        "method_c_clean": report["method_c_clean"],
        "complete": report["complete"],
        "first_missing_method_b": report["missing_method_b"][:5],
        "first_missing_method_c": report["missing_method_c"][:5],
        "first_error_method_b": report["error_method_b"][:5],
        "first_error_method_c": report["error_method_c"][:5],
    }, indent=2), flush=True)

    if args.require_complete and not report["complete"]:
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
