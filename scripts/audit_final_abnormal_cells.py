#!/usr/bin/env python3
"""Audit abnormal Method B/C cells used by the final effective tables.

The audit is seed-level. A cell is abnormal if the expected output file is
missing, malformed, reports an error, or reports an infeasible solution. The
script writes both detailed seed-level rows and row-level coverage summaries.
"""

from __future__ import annotations

import csv
import json
import math
from collections import defaultdict
from pathlib import Path
from typing import Iterable


CODE_ROOT = Path(__file__).resolve().parents[1]
B_ROOT = CODE_ROOT / "results" / "final_600s"
C_ROOT = CODE_ROOT / "results" / "final_600s_eatsguard"
OUT_DIR = C_ROOT / "tables"

BASE_INSTANCES = [100, 101, 102, 103, 104]
SMALL_SIZES = [60, 200, 300]
LARGE_SIZES = [400, 500, 800, 1000, 2000]
MAIN_ALGOS = list(range(1, 21))
SWEEP_ALGOS = list(range(1, 6))
Q_LEVELS = [15, 20, 25, 30, 35]
T_LEVELS = [3600, 5400, 7200, 9000, 10800]
BROKEN_LEVELS = [0.00, 0.25, 0.50, 0.75, 1.00, 1.25, 1.50, 1.75, 2.00]
CLUSTER_LEVELS = [50, 75, 100, 125, 150]


CSV_FIELDS = [
    "scope",
    "method",
    "dimension",
    "n",
    "instance_label",
    "inst_seed",
    "algo_seed",
    "level",
    "level_label",
    "path",
    "status",
    "is_feasible",
    "obj_val",
    "elapsed_sec",
    "ga_time_limit",
    "nb_iter_no_imp",
    "error",
]


SUMMARY_FIELDS = [
    "scope",
    "method",
    "dimension",
    "n",
    "instance_label",
    "inst_seed",
    "level",
    "level_label",
    "expected",
    "ok",
    "abnormal",
    "missing",
    "infeasible",
    "error",
    "malformed",
    "min_elapsed_sec",
    "max_elapsed_sec",
    "max_ga_time_limit",
]


def fmt_level(value: float | int | None) -> str:
    if value is None:
        return ""
    value_f = float(value)
    if abs(value_f - round(value_f)) < 1e-9:
        return str(int(round(value_f)))
    return f"{value_f:.2f}"


def level_label(dim: str, level: float | int | None) -> str:
    if level is None:
        return ""
    if dim == "Q":
        return f"Q{int(level)}"
    if dim == "T":
        return f"T{int(level)}"
    if dim == "broken":
        return f"r{float(level):.2f}".replace(".", "p")
    if dim == "cluster_size":
        return f"target{int(level)}"
    return ""


def k_for_size(n: int) -> int:
    return max(2, math.ceil(n / 100))


def qt_selected_instances() -> dict[int, list[int]]:
    selected: dict[int, list[int]] = {n: BASE_INSTANCES for n in LARGE_SIZES}
    path = B_ROOT / "tables" / "qt_monotonicity_by_size_final.csv"
    if not path.exists():
        return selected
    with path.open(newline="") as f:
        for row in csv.DictReader(f):
            selected[int(row["n"])] = [int(x) for x in row["selected_first5_both"].split()[:5]]
    return selected


def read_csv_row(path: Path) -> tuple[dict[str, str] | None, str]:
    if not path.exists():
        return None, "missing"
    if path.stat().st_size == 0:
        return None, "malformed"
    try:
        with path.open(newline="") as f:
            rows = list(csv.DictReader(f))
    except csv.Error:
        return None, "malformed"
    if not rows:
        return None, "malformed"
    return rows[-1], ""


def classify_b(path: Path) -> tuple[str, dict[str, str]]:
    row, status = read_csv_row(path)
    if row is None:
        return status, {}
    if (row.get("error") or "").strip():
        return "error", row
    if not (row.get("obj_val") or "").strip():
        return "malformed", row
    feasible = (row.get("is_feasible") or "").strip().lower()
    if feasible not in {"true", "1", "yes"}:
        return "infeasible", row
    return "ok", row


def classify_c(path: Path) -> tuple[str, dict[str, str]]:
    if not path.exists():
        return "missing", {}
    try:
        data = json.loads(path.read_text())
        agg = data["stage_b"]["aggregate"]
    except (json.JSONDecodeError, KeyError, TypeError):
        return "malformed", {}
    row = {
        "is_feasible": "True" if int(agg.get("num_errors", 0) or 0) == 0 and int(agg.get("num_infeasible", 0) or 0) == 0 else "False",
        "obj_val": str(agg.get("total_obj", "")),
        "elapsed_sec": str(agg.get("max_cluster_elapsed_sec", "")),
        "ga_time_limit": str(data.get("stage_b_config", {}).get("ga_time_limit", "")),
        "nb_iter_no_imp": str(data.get("stage_b_config", {}).get("nb_iter_no_imp", "")),
        "error": "",
    }
    if int(agg.get("num_errors", 0) or 0):
        row["error"] = f"num_errors={agg.get('num_errors')}"
        return "error", row
    if int(agg.get("num_infeasible", 0) or 0):
        return "infeasible", row
    if not row["obj_val"]:
        return "malformed", row
    return "ok", row


def b_path(scope: str, dim: str, n: int, inst: int, algo: int, level: float | int | None) -> Path:
    if scope == "small":
        return B_ROOT / "gurobi_benchmark" / "method_b" / f"cell_n{n}_inst{inst}_algo{algo}.csv"
    if scope == "large":
        return B_ROOT / "large_comparison" / "method_b" / f"cell_n{n}_inst{inst}_algo{algo}.csv"
    if scope == "sweep" and dim == "cluster_size":
        return B_ROOT / "large_comparison" / "method_b" / f"cell_n{n}_inst{inst}_algo{algo}.csv"
    assert level is not None
    return B_ROOT / "problem_configs" / "method_b" / dim / f"n{n}_inst{inst}_algo{algo}_{level_label(dim, level)}.csv"


def c_path(scope: str, dim: str, n: int, inst: int, algo: int, level: float | int | None) -> Path:
    if scope == "small":
        return C_ROOT / "gurobi_benchmark" / "method_c" / f"n{n}_inst{inst}_algo{algo}" / "summary.json"
    if scope == "large":
        return C_ROOT / "large_comparison" / "method_c" / f"n{n}_inst{inst}_algo{algo}" / "summary.json"
    assert level is not None
    return C_ROOT / "problem_configs" / dim / f"n{n}_inst{inst}_algo{algo}_{level_label(dim, level)}" / "summary.json"


def emit_cell(
    rows: list[dict[str, str]],
    scope: str,
    method: str,
    dim: str,
    n: int,
    instance_label: str,
    inst: int,
    algo: int,
    level: float | int | None,
) -> None:
    path = b_path(scope, dim, n, inst, algo, level) if method == "B" else c_path(scope, dim, n, inst, algo, level)
    status, source = classify_b(path) if method == "B" else classify_c(path)
    rows.append({
        "scope": scope,
        "method": method,
        "dimension": dim,
        "n": str(n),
        "instance_label": instance_label,
        "inst_seed": str(inst),
        "algo_seed": str(algo),
        "level": fmt_level(level),
        "level_label": level_label(dim, level),
        "path": str(path),
        "status": status,
        "is_feasible": source.get("is_feasible", ""),
        "obj_val": source.get("obj_val", ""),
        "elapsed_sec": source.get("elapsed_sec", ""),
        "ga_time_limit": source.get("ga_time_limit", ""),
        "nb_iter_no_imp": source.get("nb_iter_no_imp", ""),
        "error": (source.get("error", "") or "").replace("\n", "\\n")[:500],
    })


def build_rows() -> list[dict[str, str]]:
    rows: list[dict[str, str]] = []
    qt = qt_selected_instances()

    for n in SMALL_SIZES:
        for label, inst in enumerate(BASE_INSTANCES, start=1):
            instance_label = f"{n}_{label}"
            for algo in MAIN_ALGOS:
                for method in ["B", "C"]:
                    emit_cell(rows, "small", method, "", n, instance_label, inst, algo, None)

    for n in LARGE_SIZES:
        for label, inst in enumerate(BASE_INSTANCES, start=1):
            instance_label = f"{n}_{label}"
            for algo in MAIN_ALGOS:
                for method in ["B", "C"]:
                    emit_cell(rows, "large", method, "", n, instance_label, inst, algo, None)

    sweep_specs: list[tuple[str, Iterable[float | int], dict[int, list[int]] | None]] = [
        ("Q", Q_LEVELS, qt),
        ("T", T_LEVELS, qt),
        ("broken", BROKEN_LEVELS, None),
        ("cluster_size", CLUSTER_LEVELS, None),
    ]
    for dim, levels, selected in sweep_specs:
        for n in LARGE_SIZES:
            insts = selected[n] if selected is not None else BASE_INSTANCES
            for label, inst in enumerate(insts, start=1):
                instance_label = f"{n}_{label}"
                for level in levels:
                    for algo in SWEEP_ALGOS:
                        for method in ["B", "C"]:
                            emit_cell(rows, "sweep", method, dim, n, instance_label, inst, algo, level)
    return rows


def group_key(row: dict[str, str]) -> tuple[str, ...]:
    return (
        row["scope"],
        row["method"],
        row["dimension"],
        row["n"],
        row["instance_label"],
        row["inst_seed"],
        row["level"],
        row["level_label"],
    )


def summarize(rows: list[dict[str, str]]) -> list[dict[str, str]]:
    groups: dict[tuple[str, ...], list[dict[str, str]]] = defaultdict(list)
    for row in rows:
        groups[group_key(row)].append(row)
    summaries: list[dict[str, str]] = []
    for key, group in sorted(groups.items()):
        counts = defaultdict(int)
        elapsed: list[float] = []
        limits: list[float] = []
        for row in group:
            counts[row["status"]] += 1
            try:
                elapsed.append(float(row["elapsed_sec"]))
            except ValueError:
                pass
            try:
                limits.append(float(row["ga_time_limit"]))
            except ValueError:
                pass
        scope, method, dim, n, instance_label, inst, level, label = key
        summaries.append({
            "scope": scope,
            "method": method,
            "dimension": dim,
            "n": n,
            "instance_label": instance_label,
            "inst_seed": inst,
            "level": level,
            "level_label": label,
            "expected": str(len(group)),
            "ok": str(counts["ok"]),
            "abnormal": str(len(group) - counts["ok"]),
            "missing": str(counts["missing"]),
            "infeasible": str(counts["infeasible"]),
            "error": str(counts["error"]),
            "malformed": str(counts["malformed"]),
            "min_elapsed_sec": f"{min(elapsed):.2f}" if elapsed else "",
            "max_elapsed_sec": f"{max(elapsed):.2f}" if elapsed else "",
            "max_ga_time_limit": f"{max(limits):.2f}" if limits else "",
        })
    return summaries


def write_csv(path: Path, fields: list[str], rows: list[dict[str, str]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=fields)
        writer.writeheader()
        writer.writerows(rows)


def main() -> None:
    rows = build_rows()
    abnormal = [row for row in rows if row["status"] != "ok"]
    summaries = summarize(rows)
    summary_abnormal = [row for row in summaries if int(row["abnormal"]) > 0]

    detail_path = OUT_DIR / "abnormal_cells_detail.csv"
    abnormal_path = OUT_DIR / "abnormal_cells_only.csv"
    summary_path = OUT_DIR / "abnormal_cells_summary.csv"
    summary_bad_path = OUT_DIR / "abnormal_cells_summary_only.csv"
    write_csv(detail_path, CSV_FIELDS, rows)
    write_csv(abnormal_path, CSV_FIELDS, abnormal)
    write_csv(summary_path, SUMMARY_FIELDS, summaries)
    write_csv(summary_bad_path, SUMMARY_FIELDS, summary_abnormal)

    by_status: dict[tuple[str, str], int] = defaultdict(int)
    for row in rows:
        by_status[(row["method"], row["status"])] += 1
    print("Wrote:")
    for path in [detail_path, abnormal_path, summary_path, summary_bad_path]:
        print(f"  {path}")
    print("Status counts:")
    for (method, status), count in sorted(by_status.items()):
        print(f"  Method {method} {status}: {count}")
    print(f"Abnormal seed-level cells: {len(abnormal)}")
    print(f"Abnormal row-level groups: {len(summary_abnormal)}")


if __name__ == "__main__":
    main()
