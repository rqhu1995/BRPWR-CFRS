"""Curate Paper 3 result files into manuscript-ready tables.

This script is deliberately non-destructive. It reads the result folders that
are currently considered paper-facing, writes compact CSV/JSON audit files to
``code/results/paper_final``, and generates LaTeX table snippets in
``manuscript/tables``.
"""
from __future__ import annotations

import csv
import json
import math
import re
import statistics as stats
from pathlib import Path
from typing import Any


CODE_ROOT = Path(__file__).resolve().parents[1]
REPO_ROOT = CODE_ROOT.parent
RESULTS = CODE_ROOT / "results"
OUT = RESULTS / "paper_final"
TABLE_OUT = OUT / "tables"
CHECK_OUT = OUT / "checks"
MANUSCRIPT_TABLES = REPO_ROOT / "manuscript" / "tables"

FINAL_TUNING = RESULTS / "final_tuning"
SMALL_BASE = RESULTS / "small_size_comparison_5inst"
LARGE_BASE = RESULTS / "main_comparison_equal_budget_5inst"
PROBLEM_CONFIGS = RESULTS / "problem_configs"
ARCHIVE_CONFIGS = (
    RESULTS / "_archive" / "2026-05-30_pre_final_cleanup" / "result_sets"
)
ARCHIVED_CONFIG_SETS = {
    "Q": ARCHIVE_CONFIGS / "sensitivity_Q",
    "T": ARCHIVE_CONFIGS / "sensitivity_T",
    "broken": ARCHIVE_CONFIGS / "sensitivity_broken",
    "cluster_size": ARCHIVE_CONFIGS / "sensitivity_cluster_size",
}

SMALL_SIZES = [200, 300]
LARGE_SIZES = [400, 500, 800, 1000, 2000]
INST_SEEDS = [100, 101, 102, 103, 104]
ALGO_SEEDS = list(range(1, 21))

METHOD_B_RE = re.compile(
    r"cell_n(?P<size>\d+)_inst(?P<inst>\d+)_algo(?P<algo>\d+)\.csv$"
)
METHOD_C_RE = re.compile(
    r"n(?P<size>\d+)_inst(?P<inst>\d+)_algo(?P<algo>\d+)$"
)

METHOD_B_COLS = [
    "size", "k", "inst_seed", "algo_seed",
    "obj_val", "is_feasible", "dissat", "emission",
    "route_truck", "route_repairer",
    "operation_time_truck", "operation_time_repairer",
    "capacity_excess", "elapsed_sec", "max_rss_kb",
    "ga_time_limit", "nb_iter_no_imp", "error",
]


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
    number = as_float(value)
    if number is None:
        return None
    return int(number)


def k_for_size(size: int) -> int:
    return max(2, math.ceil(size / 100))


def is_true(value: Any) -> bool:
    return str(value).strip().lower() in {"true", "1", "yes", "y"}


def mean(values: list[float]) -> float | None:
    return stats.fmean(values) if values else None


def sd(values: list[float]) -> float | None:
    if len(values) < 2:
        return 0.0 if values else None
    return stats.stdev(values)


def fmt(value: float | None, ndigits: int = 2) -> str:
    if value is None:
        return ""
    return f"{value:.{ndigits}f}"


def tex_escape(value: Any) -> str:
    text = str(value)
    return (
        text.replace("\\", r"\textbackslash{}")
        .replace("&", r"\&")
        .replace("%", r"\%")
        .replace("$", r"\$")
        .replace("#", r"\#")
        .replace("_", r"\_")
        .replace("{", r"\{")
        .replace("}", r"\}")
        .replace("~", r"\textasciitilde{}")
        .replace("^", r"\textasciicircum{}")
    )


def rel_gap(candidate: float | None, reference: float | None) -> float | None:
    if candidate is None or reference is None or abs(reference) < 1e-12:
        return None
    return 100.0 * (candidate - reference) / reference


def improvement(reference: float | None, candidate: float | None) -> float | None:
    if candidate is None or reference is None or abs(reference) < 1e-12:
        return None
    return 100.0 * (reference - candidate) / reference


def write_csv(path: Path, rows: list[dict[str, Any]], fieldnames: list[str]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=fieldnames)
        writer.writeheader()
        for row in rows:
            writer.writerow({name: row.get(name, "") for name in fieldnames})


def read_csv_one(path: Path) -> dict[str, str] | None:
    if not path.exists() or path.stat().st_size == 0:
        return None
    with path.open(newline="") as f:
        rows = [row for row in csv.DictReader(f)]
    return rows[-1] if rows else None


def read_method_b_cell(path: Path) -> dict[str, str] | None:
    if not path.exists() or path.stat().st_size == 0:
        return None
    with path.open(newline="") as f:
        rows = [row for row in csv.reader(f) if any(cell.strip() for cell in row)]
    if not rows:
        return None
    header = rows[0]
    if header == METHOD_B_COLS or "size" in header:
        if len(rows) < 2:
            return None
        return dict(zip(header, rows[-1]))
    return dict(zip(METHOD_B_COLS, rows[-1]))


def read_method_a_small() -> dict[tuple[int, int], dict[str, Any]]:
    out: dict[tuple[int, int], dict[str, Any]] = {}
    for size in SMALL_SIZES:
        for inst in INST_SEEDS:
            path = SMALL_BASE / "method_a" / f"n{size}_inst{inst}_K{k_for_size(size)}" / "result.csv"
            row = read_csv_one(path)
            if row is None:
                continue
            status = (row.get("status") or "").strip().lower()
            dissat = as_float(row.get("dissat"))
            clean = dissat is not None and status in {"optimal", "feasible"}
            out[(size, inst)] = {
                "size": size,
                "inst_seed": inst,
                "dissat": dissat,
                "obj_val": as_float(row.get("obj_val")),
                "cpu": as_float(row.get("wall_sec")) or as_float(row.get("cpu_time")),
                "status": status,
                "mip_gap": as_float(row.get("mip_gap")),
                "clean": clean,
                "source_path": str(path),
            }
    return out


def read_method_b(base: Path, sizes: list[int]) -> list[dict[str, Any]]:
    rows: list[dict[str, Any]] = []
    for path in sorted((base / "method_b").glob("cell_n*_inst*_algo*.csv")):
        match = METHOD_B_RE.match(path.name)
        if not match:
            continue
        size = int(match.group("size"))
        if size not in sizes:
            continue
        inst = int(match.group("inst"))
        algo = int(match.group("algo"))
        row = read_method_b_cell(path)
        if row is None:
            continue
        error = (row.get("error") or "").strip()
        dissat = as_float(row.get("dissat"))
        feasible = is_true(row.get("is_feasible"))
        rows.append({
            "method": "B",
            "size": size,
            "k": as_int(row.get("k")) or k_for_size(size),
            "inst_seed": inst,
            "algo_seed": algo,
            "obj_val": as_float(row.get("obj_val")),
            "dissat": dissat,
            "elapsed_sec": as_float(row.get("elapsed_sec")),
            "is_feasible": feasible,
            "error": error,
            "clean": feasible and error == "" and dissat is not None,
            "source_path": str(path),
        })
    return rows


def read_method_c(base: Path, sizes: list[int]) -> list[dict[str, Any]]:
    rows: list[dict[str, Any]] = []
    for summary in sorted((base / "method_c").glob("n*_inst*_algo*/summary.json")):
        match = METHOD_C_RE.match(summary.parent.name)
        if not match:
            continue
        size = int(match.group("size"))
        if size not in sizes:
            continue
        inst = int(match.group("inst"))
        algo = int(match.group("algo"))
        try:
            doc = json.loads(summary.read_text())
        except json.JSONDecodeError as exc:
            rows.append({
                "method": "C",
                "size": size,
                "k": k_for_size(size),
                "inst_seed": inst,
                "algo_seed": algo,
                "obj_val": None,
                "dissat": None,
                "elapsed_sec": None,
                "is_feasible": False,
                "error": f"JSONDecodeError: {exc}",
                "clean": False,
                "source_path": str(summary),
            })
            continue
        stage_a = doc.get("stage_a", {})
        stage_b = doc.get("stage_b", {})
        agg = stage_b.get("aggregate", {})
        num_errors = int(agg.get("num_errors", 0) or 0)
        num_infeasible = int(agg.get("num_infeasible", 0) or 0)
        stage_a_elapsed = as_float(stage_a.get("elapsed_sec"))
        max_cluster_elapsed = as_float(agg.get("max_cluster_elapsed_sec"))
        elapsed = None
        if stage_a_elapsed is not None and max_cluster_elapsed is not None:
            elapsed = stage_a_elapsed + max_cluster_elapsed
        dissat = as_float(agg.get("total_dissat"))
        rows.append({
            "method": "C",
            "size": size,
            "k": as_int(agg.get("num_clusters")) or k_for_size(size),
            "inst_seed": inst,
            "algo_seed": algo,
            "obj_val": as_float(agg.get("total_obj")),
            "dissat": dissat,
            "elapsed_sec": elapsed,
            "is_feasible": num_errors == 0 and num_infeasible == 0,
            "error": "" if num_errors == 0 else f"stage_b num_errors={num_errors}",
            "clean": num_errors == 0 and num_infeasible == 0 and dissat is not None,
            "source_path": str(summary),
        })
    return rows


def group_clean(rows: list[dict[str, Any]]) -> dict[tuple[int, int], list[dict[str, Any]]]:
    grouped: dict[tuple[int, int], list[dict[str, Any]]] = {}
    for row in rows:
        if not row.get("clean"):
            continue
        grouped.setdefault((int(row["size"]), int(row["inst_seed"])), []).append(row)
    return grouped


def stats_for(rows: list[dict[str, Any]], require_n: int = 20) -> dict[str, Any]:
    if len(rows) < require_n:
        return {
            "count": len(rows),
            "avg": None,
            "best": None,
            "sd": None,
            "cpu": None,
            "complete": False,
        }
    values = [float(row["dissat"]) for row in rows]
    times = [
        float(row["elapsed_sec"]) for row in rows
        if row.get("elapsed_sec") is not None
    ]
    return {
        "count": len(rows),
        "avg": mean(values),
        "best": min(values),
        "sd": sd(values),
        "cpu": mean(times),
        "complete": True,
    }


def build_small_tables() -> tuple[list[dict[str, Any]], dict[str, Any]]:
    method_a = read_method_a_small()
    method_b = read_method_b(SMALL_BASE, SMALL_SIZES)
    method_c = read_method_c(SMALL_BASE, SMALL_SIZES)
    gb = group_clean(method_b)
    gc = group_clean(method_c)

    rows: list[dict[str, Any]] = []
    for size in SMALL_SIZES:
        for inst in INST_SEEDS:
            a = method_a.get((size, inst), {})
            b = stats_for(gb.get((size, inst), []))
            c = stats_for(gc.get((size, inst), []))
            incumbent = a.get("dissat") if a.get("clean") else None
            rows.append({
                "size": size,
                "inst_seed": inst,
                "gurobi_incumbent": incumbent,
                "gurobi_cpu": a.get("cpu"),
                "gurobi_status": a.get("status", ""),
                "gurobi_mip_gap": a.get("mip_gap"),
                "method_b_count": b["count"],
                "method_b_avg": b["avg"],
                "method_b_best": b["best"],
                "method_b_sd": b["sd"],
                "method_b_cpu": b["cpu"],
                "method_b_gap_vs_incumbent": rel_gap(b["avg"], incumbent),
                "method_c_count": c["count"],
                "method_c_avg": c["avg"],
                "method_c_best": c["best"],
                "method_c_sd": c["sd"],
                "method_c_cpu": c["cpu"],
                "method_c_gap_vs_incumbent": rel_gap(c["avg"], incumbent),
            })

    report = {
        "method_a_expected": len(SMALL_SIZES) * len(INST_SEEDS),
        "method_a_clean": sum(1 for value in method_a.values() if value.get("clean")),
        "method_b_expected": len(SMALL_SIZES) * len(INST_SEEDS) * len(ALGO_SEEDS),
        "method_b_files": len(list((SMALL_BASE / "method_b").glob("cell_n*_inst*_algo*.csv"))),
        "method_b_nonempty_files": sum(
            1 for p in (SMALL_BASE / "method_b").glob("cell_n*_inst*_algo*.csv")
            if p.stat().st_size > 0
        ),
        "method_b_clean": sum(1 for row in method_b if row.get("clean")),
        "method_c_expected": len(SMALL_SIZES) * len(INST_SEEDS) * len(ALGO_SEEDS),
        "method_c_clean": sum(1 for row in method_c if row.get("clean")),
        "method_a_complete": sum(1 for value in method_a.values() if value.get("clean"))
        == len(SMALL_SIZES) * len(INST_SEEDS),
        "method_b_complete": sum(1 for row in method_b if row.get("clean"))
        == len(SMALL_SIZES) * len(INST_SEEDS) * len(ALGO_SEEDS),
        "method_c_complete": sum(1 for row in method_c if row.get("clean"))
        == len(SMALL_SIZES) * len(INST_SEEDS) * len(ALGO_SEEDS),
    }
    return rows, report


def build_large_tables() -> tuple[list[dict[str, Any]], dict[str, Any]]:
    cell_rows: list[dict[str, Any]] = []
    for filename in ("method_b_cells.csv", "method_c_cells.csv"):
        path = LARGE_BASE / "aggregate" / filename
        if not path.exists():
            continue
        with path.open(newline="") as f:
            for row in csv.DictReader(f):
                error = (row.get("error") or "").strip()
                feasible = is_true(row.get("is_feasible"))
                dissat = as_float(row.get("dissat"))
                if error or not feasible or dissat is None:
                    continue
                cell_rows.append({
                    "method": row.get("method"),
                    "size": as_int(row.get("size")),
                    "inst_seed": as_int(row.get("inst_seed")),
                    "algo_seed": as_int(row.get("algo_seed")),
                    "dissat": dissat,
                    "elapsed_sec": as_float(row.get("elapsed_sec")),
                })

    rows: list[dict[str, Any]] = []
    for size in LARGE_SIZES:
        by_method: dict[str, dict[str, Any]] = {}
        for method in ("B", "C"):
            subset = [
                row for row in cell_rows
                if row.get("method") == method and row.get("size") == size
            ]
            values = [float(row["dissat"]) for row in subset]
            times = [
                float(row["elapsed_sec"]) for row in subset
                if row.get("elapsed_sec") is not None
            ]
            complete = len(subset) == len(INST_SEEDS) * len(ALGO_SEEDS)
            by_method[method] = {
                "count": len(subset),
                "avg": mean(values) if complete else None,
                "best": min(values) if complete and values else None,
                "sd": sd(values) if complete else None,
                "cpu": mean(times) if complete else None,
                "complete": complete,
            }
        b = by_method["B"]
        c = by_method["C"]
        rows.append({
            "size": size,
            "method_b_count": b["count"],
            "method_b_avg": b["avg"],
            "method_b_best": b["best"],
            "method_b_sd": b["sd"],
            "method_b_cpu": b["cpu"],
            "method_c_count": c["count"],
            "method_c_avg": c["avg"],
            "method_c_best": c["best"],
            "method_c_sd": c["sd"],
            "method_c_cpu": c["cpu"],
            "method_c_improvement_pct": improvement(b["avg"], c["avg"]),
        })

    completeness_path = LARGE_BASE / "aggregate" / "completeness.json"
    report = json.loads(completeness_path.read_text()) if completeness_path.exists() else {}
    return rows, report


def build_large_instance_tables() -> list[dict[str, Any]]:
    cell_rows: list[dict[str, Any]] = []
    for filename in ("method_b_cells.csv", "method_c_cells.csv"):
        path = LARGE_BASE / "aggregate" / filename
        if not path.exists():
            continue
        with path.open(newline="") as f:
            for row in csv.DictReader(f):
                error = (row.get("error") or "").strip()
                feasible = is_true(row.get("is_feasible"))
                dissat = as_float(row.get("dissat"))
                if error or not feasible or dissat is None:
                    continue
                cell_rows.append({
                    "method": row.get("method"),
                    "size": as_int(row.get("size")),
                    "inst_seed": as_int(row.get("inst_seed")),
                    "algo_seed": as_int(row.get("algo_seed")),
                    "dissat": dissat,
                    "elapsed_sec": as_float(row.get("elapsed_sec")),
                })

    rows: list[dict[str, Any]] = []
    for size in LARGE_SIZES:
        for inst in INST_SEEDS:
            by_method: dict[str, dict[str, Any]] = {}
            for method in ("B", "C"):
                subset = [
                    row for row in cell_rows
                    if row.get("method") == method
                    and row.get("size") == size
                    and row.get("inst_seed") == inst
                ]
                values = [float(row["dissat"]) for row in subset]
                times = [
                    float(row["elapsed_sec"]) for row in subset
                    if row.get("elapsed_sec") is not None
                ]
                complete = len(subset) == len(ALGO_SEEDS)
                by_method[method] = {
                    "count": len(subset),
                    "avg": mean(values) if complete else None,
                    "best": min(values) if complete and values else None,
                    "sd": sd(values) if complete else None,
                    "cpu": mean(times) if complete else None,
                    "complete": complete,
                }
            b = by_method["B"]
            c = by_method["C"]
            rows.append({
                "size": size,
                "inst_seed": inst,
                "method_b_count": b["count"],
                "method_b_avg": b["avg"],
                "method_b_best": b["best"],
                "method_b_sd": b["sd"],
                "method_b_cpu": b["cpu"],
                "method_c_count": c["count"],
                "method_c_avg": c["avg"],
                "method_c_best": c["best"],
                "method_c_sd": c["sd"],
                "method_c_cpu": c["cpu"],
                "method_c_improvement_pct": improvement(b["avg"], c["avg"]),
            })
    return rows


def build_tuning_table() -> dict[str, Any]:
    params_path = FINAL_TUNING / "final_params.json"
    doc = json.loads(params_path.read_text())
    params = doc.get("final_params", {})
    return {
        "status": doc.get("status"),
        "created_at": doc.get("created_at"),
        "training_instance": doc.get("training_instance"),
        "algorithm_seeds": doc.get("algorithm_seeds"),
        "selection_rule": doc.get("selection_rule"),
        "params": params,
        "source_path": str(params_path),
    }


def level_sort_key(row: dict[str, Any]) -> tuple[float, str]:
    level = as_float(row.get("level_value"))
    if level is None:
        level = as_float(row.get("level"))
    if level is None:
        return (math.inf, str(row.get("level_label", "")))
    return (level, str(row.get("level_label", "")))


def config_label(dimension: str) -> str:
    if dimension == "Q":
        return "Vehicle capacity"
    if dimension == "T":
        return "Time budget"
    if dimension == "broken":
        return "Broken-bike rate"
    if dimension == "cluster_size":
        return "Target cluster size"
    return dimension


def collect_config_json_metrics(level_dir: Path) -> dict[str, Any]:
    vals_obj: list[float] = []
    vals_dissat: list[float] = []
    vals_wall: list[float] = []
    n_json = 0
    n_clean = 0
    for summary in sorted(level_dir.glob("*/summary.json")):
        n_json += 1
        try:
            doc = json.loads(summary.read_text())
        except json.JSONDecodeError:
            continue
        agg = doc.get("stage_b", {}).get("aggregate", {})
        total_obj = as_float(agg.get("total_obj"))
        total_dissat = as_float(agg.get("total_dissat"))
        num_errors = int(agg.get("num_errors", 0) or 0)
        num_infeasible = int(agg.get("num_infeasible", 0) or 0)
        if num_errors == 0 and num_infeasible == 0 and total_dissat is not None:
            n_clean += 1
        if total_obj is not None:
            vals_obj.append(total_obj)
        if total_dissat is not None:
            vals_dissat.append(total_dissat)
        stage_a_elapsed = as_float(doc.get("stage_a", {}).get("elapsed_sec"))
        max_cluster = as_float(agg.get("max_cluster_elapsed_sec"))
        if stage_a_elapsed is not None and max_cluster is not None:
            vals_wall.append(stage_a_elapsed + max_cluster)
    return {
        "json_files": n_json,
        "json_clean": n_clean,
        "raw_mean_obj": mean(vals_obj),
        "raw_std_obj": sd(vals_obj),
        "raw_min_obj": min(vals_obj) if vals_obj else None,
        "raw_max_obj": max(vals_obj) if vals_obj else None,
        "mean_dissat": mean(vals_dissat),
        "std_dissat": sd(vals_dissat),
        "min_dissat": min(vals_dissat) if vals_dissat else None,
        "max_dissat": max(vals_dissat) if vals_dissat else None,
        "raw_mean_wall": mean(vals_wall),
        "raw_std_wall": sd(vals_wall),
    }


def read_config_summary_rows(
    root: Path,
    dimension: str,
    source: str,
) -> list[dict[str, Any]]:
    summary_csv = root / "summary.csv"
    rows: list[dict[str, Any]] = []
    if not summary_csv.exists():
        return rows
    with summary_csv.open(newline="") as f:
        for row in csv.DictReader(f):
            label = str(row.get("level_label", "")).strip()
            level_dir = root / label
            raw = collect_config_json_metrics(level_dir)
            n_ok = as_int(row.get("n_ok"))
            n_fail = as_int(row.get("n_fail"))
            mean_obj_csv = as_float(row.get("mean_obj"))
            std_obj_csv = as_float(row.get("std_obj"))
            mean_wall_csv = as_float(row.get("mean_wall"))
            std_wall_csv = as_float(row.get("std_wall"))
            rows.append({
                "source": source,
                "dimension": dimension,
                "dimension_label": config_label(dimension),
                "method": "C",
                "level_label": label,
                "level_value": as_float(row.get("level_value")),
                "n_ok": n_ok,
                "n_fail": n_fail,
                "json_files": raw["json_files"],
                "json_clean": raw["json_clean"],
                "mean_dissat": raw["mean_dissat"],
                "std_dissat": raw["std_dissat"],
                "min_dissat": raw["min_dissat"],
                "max_dissat": raw["max_dissat"],
                "mean_obj": mean_obj_csv,
                "std_obj": std_obj_csv,
                "raw_mean_obj": raw["raw_mean_obj"],
                "raw_std_obj": raw["raw_std_obj"],
                "mean_wall": mean_wall_csv if mean_wall_csv is not None else raw["raw_mean_wall"],
                "std_wall": std_wall_csv if std_wall_csv is not None else raw["raw_std_wall"],
                "source_path": str(root),
            })
    return sorted(rows, key=level_sort_key)


def build_problem_config_tables() -> tuple[list[dict[str, Any]], dict[str, Any]]:
    rows: list[dict[str, Any]] = []
    active_t = PROBLEM_CONFIGS / "T"
    if active_t.exists():
        rows.extend(read_config_summary_rows(active_t, "T", "active"))
    for dimension, path in ARCHIVED_CONFIG_SETS.items():
        if path.exists():
            rows.extend(read_config_summary_rows(path, dimension, "archive"))

    report: dict[str, Any] = {
        "active_dimensions": ["T"] if active_t.exists() else [],
        "archived_dimensions": [
            dim for dim, path in ARCHIVED_CONFIG_SETS.items() if path.exists()
        ],
        "method_b_available": False,
        "method_c_available": bool(rows),
        "used_in_manuscript": True,
        "note": (
            "Problem-configuration results are exposed for inspection. "
            "Archive rows are retained as pre-final evidence, not accepted "
            "paper-grade results."
        ),
        "monotonicity": [],
    }

    checks = {
        ("active", "T"): "nonincreasing",
        ("archive", "T"): "nonincreasing",
        ("archive", "Q"): "nonincreasing",
    }
    for (source, dimension), direction in checks.items():
        subset = [
            row for row in rows
            if row.get("source") == source and row.get("dimension") == dimension
        ]
        subset = sorted(subset, key=level_sort_key)
        violations: list[dict[str, Any]] = []
        prev = None
        for row in subset:
            if prev is not None:
                before = prev.get("mean_dissat")
                after = row.get("mean_dissat")
                if (
                    direction == "nonincreasing"
                    and before is not None
                    and after is not None
                    and after > before + 1e-6
                ):
                    violations.append({
                        "metric": "mean_dissat",
                        "from_level": prev.get("level_label"),
                        "to_level": row.get("level_label"),
                        "from_mean": before,
                        "to_mean": after,
                        "increase": after - before,
                    })
            prev = row
        report["monotonicity"].append({
            "source": source,
            "dimension": dimension,
            "direction": direction,
            "n_levels": len(subset),
            "pass": len(violations) == 0,
            "violations": violations,
        })

    unchecked = sorted({
        (str(row.get("source")), str(row.get("dimension")))
        for row in rows
        if (row.get("source"), row.get("dimension")) not in checks
    })
    report["unchecked_dimensions"] = [
        {"source": source, "dimension": dimension}
        for source, dimension in unchecked
    ]
    return rows, report


def write_small_tex(rows: list[dict[str, Any]], path: Path) -> None:
    lines = [
        r"\begin{table}[t]",
        r"  \centering",
        r"  \caption{Comparison with Gurobi feasible incumbents on small instances.}",
        r"  \label{tab:small-incumbent}",
        r"  \scriptsize",
        r"  \setlength{\tabcolsep}{3pt}",
        r"  \begin{tabular}{lrrrrrrrrrr}",
        r"    \toprule",
        r"    Instance & Gurobi & CPU & \multicolumn{4}{c}{HGSADC-SBC} & \multicolumn{4}{c}{CFRS} \\",
        r"    \cmidrule(lr){4-7} \cmidrule(lr){8-11}",
        r"    & Inc. & (s) & Avg & Best & Gap & CPU & Avg & Best & Gap & CPU \\",
        r"    \midrule",
    ]
    for row in rows:
        label = f"{int(row['size'])}-{int(row['inst_seed'])}"
        lines.append(
            "    "
            + " & ".join([
                label,
                fmt(row.get("gurobi_incumbent")),
                fmt(row.get("gurobi_cpu"), 0),
                fmt(row.get("method_b_avg")),
                fmt(row.get("method_b_best")),
                fmt(row.get("method_b_gap_vs_incumbent")),
                fmt(row.get("method_b_cpu"), 0),
                fmt(row.get("method_c_avg")),
                fmt(row.get("method_c_best")),
                fmt(row.get("method_c_gap_vs_incumbent")),
                fmt(row.get("method_c_cpu"), 0),
            ])
            + r" \\"
        )
    lines.extend([
        r"    \bottomrule",
        r"  \end{tabular}",
        r"  \par\footnotesize Gap is computed as "
        r"$(\mathrm{Avg}-\mathrm{Inc.})/\mathrm{Inc.}\times100$, where "
        r"Inc. is the best feasible Gurobi incumbent after two hours. "
        r"Negative values mean that the heuristic found a lower objective. "
        r"Blank cells indicate incomplete runs.",
        r"\end{table}",
        "",
    ])
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("\n".join(lines))


def write_large_tex(rows: list[dict[str, Any]], path: Path) -> None:
    lines = [
        r"\begin{table}[t]",
        r"  \centering",
        r"  \caption{Comparison between the monolithic HGSADC-SBC and CFRS on larger instances.}",
        r"  \label{tab:large-bc}",
        r"  \scriptsize",
        r"  \setlength{\tabcolsep}{3pt}",
        r"  \begin{tabular}{rrrrrrrrrr}",
        r"    \toprule",
        r"    $|V|$ & \multicolumn{4}{c}{HGSADC-SBC} & \multicolumn{5}{c}{CFRS} \\",
        r"    \cmidrule(lr){2-5} \cmidrule(lr){6-10}",
        r"    & Avg & Best & SD & CPU & Avg & Best & SD & CPU & Impr. \\",
        r"    \midrule",
    ]
    for row in rows:
        lines.append(
            "    "
            + " & ".join([
                str(int(row["size"])),
                fmt(row.get("method_b_avg")),
                fmt(row.get("method_b_best")),
                fmt(row.get("method_b_sd")),
                fmt(row.get("method_b_cpu"), 0),
                fmt(row.get("method_c_avg")),
                fmt(row.get("method_c_best")),
                fmt(row.get("method_c_sd")),
                fmt(row.get("method_c_cpu"), 0),
                fmt(row.get("method_c_improvement_pct")),
            ])
            + r" \\"
        )
    lines.extend([
        r"    \bottomrule",
        r"  \end{tabular}",
        r"  \par\footnotesize Impr. is "
        r"$(\mathrm{Avg}_{B}-\mathrm{Avg}_{C})/\mathrm{Avg}_{B}\times100$, "
        r"computed from the terminal EUDF objective. CPU is the mean wall-clock "
        r"time in seconds.",
        r"\end{table}",
        "",
    ])
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("\n".join(lines))


def write_large_instance_tex(rows: list[dict[str, Any]], path: Path) -> None:
    lines = [
        r"\begin{table}[t]",
        r"  \centering",
        r"  \caption{Per-instance comparison between the monolithic HGSADC-SBC and CFRS on larger instances.}",
        r"  \label{tab:large-bc}",
        r"  \scriptsize",
        r"  \setlength{\tabcolsep}{2.5pt}",
        r"  \begin{tabular}{lrrrrrrrrr}",
        r"    \toprule",
        r"    Instance & \multicolumn{4}{c}{HGSADC-SBC} & \multicolumn{5}{c}{CFRS} \\",
        r"    \cmidrule(lr){2-5} \cmidrule(lr){6-10}",
        r"    & Avg & Best & SD & CPU & Avg & Best & SD & CPU & Impr. \\",
        r"    \midrule",
    ]
    current_size = None
    for row in rows:
        size = int(row["size"])
        if current_size is not None and current_size != size:
            lines.append(r"    \addlinespace")
        current_size = size
        label = f"{size}-{int(row['inst_seed'])}"
        lines.append(
            "    "
            + " & ".join([
                label,
                fmt(row.get("method_b_avg")),
                fmt(row.get("method_b_best")),
                fmt(row.get("method_b_sd")),
                fmt(row.get("method_b_cpu"), 0),
                fmt(row.get("method_c_avg")),
                fmt(row.get("method_c_best")),
                fmt(row.get("method_c_sd")),
                fmt(row.get("method_c_cpu"), 0),
                fmt(row.get("method_c_improvement_pct")),
            ])
            + r" \\"
        )
    lines.extend([
        r"    \bottomrule",
        r"  \end{tabular}",
        r"  \par\footnotesize Each row contains one station sample and 20 "
        r"algorithmic seeds per method. Impr. is "
        r"$(\mathrm{Avg}_{B}-\mathrm{Avg}_{C})/\mathrm{Avg}_{B}\times100$, "
        r"computed from terminal EUDF dissatisfaction. CPU is the mean "
        r"wall-clock time in seconds.",
        r"\end{table}",
        "",
    ])
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("\n".join(lines))


def write_problem_config_tex(rows: list[dict[str, Any]], path: Path) -> None:
    display_rows = [
        row for row in rows
        if row.get("source") == "active"
        or row.get("dimension") in {"Q", "T", "broken", "cluster_size"}
    ]
    lines = [
        r"\begin{table}[t]",
        r"  \centering",
        r"  \caption{Available problem-configuration result data.}",
        r"  \label{tab:problem-config-visible}",
        r"  \scriptsize",
        r"  \setlength{\tabcolsep}{3pt}",
        r"  \begin{tabular}{lllrrrrr}",
        r"    \toprule",
        r"    Source & Setting & Level & Runs & Avg & Best & Obj. & CPU \\",
        r"    \midrule",
    ]
    last_group = None
    for row in display_rows:
        group = (row.get("source"), row.get("dimension"))
        if last_group is not None and last_group != group:
            lines.append(r"    \addlinespace")
        last_group = group
        source = "active" if row.get("source") == "active" else "archive"
        lines.append(
            "    "
            + " & ".join([
                tex_escape(source),
                tex_escape(row.get("dimension_label", "")),
                tex_escape(row.get("level_label", "")),
                str(row.get("json_clean") or row.get("n_ok") or ""),
                fmt(row.get("mean_dissat")),
                fmt(row.get("min_dissat")),
                fmt(row.get("mean_obj")),
                fmt(row.get("mean_wall"), 0),
            ])
            + r" \\"
        )
    lines.extend([
        r"    \bottomrule",
        r"  \end{tabular}",
        r"  \par\footnotesize Avg and Best report terminal EUDF "
        r"dissatisfaction from raw summary files where available. Obj. keeps "
        r"the mean objective value recorded in the original summary CSV. "
        r"Archive rows are retained for inspection and are not treated as "
        r"final paper-grade evidence.",
        r"\end{table}",
        "",
    ])
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("\n".join(lines))


def write_tuning_tex(info: dict[str, Any], path: Path) -> None:
    params = info["params"]
    rows = [
        ("Stage A time cap", "$T_A$", fmt(as_float(params.get("stage_a_cap_sec")), 0) + " s"),
        ("Subpopulation size", r"$\mu$", str(params.get("mu", ""))),
        ("Offspring per generation", r"$\lambda$", str(params.get("lambda", ""))),
        ("Elite count", r"$n_{\mathrm{elite}}$", str(params.get("n_elite", ""))),
        ("Closest-individual count", r"$n_{\mathrm{close}}$", str(params.get("n_close", ""))),
        ("Dissimilarity weight", r"$\alpha$", fmt(as_float(params.get("alpha")), 2)),
    ]
    lines = [
        r"\begin{table}[t]",
        r"  \centering",
        r"  \caption{Final Stage A parameters selected by fixed-budget OFAT tuning.}",
        r"  \label{tab:tuning-final}",
        r"  \begin{tabular}{llr}",
        r"    \toprule",
        r"    Parameter & Symbol & Value \\",
        r"    \midrule",
    ]
    for name, symbol, value in rows:
        lines.append(f"    {name} & {symbol} & {value} " + r"\\")
    lines.extend([
        r"    \bottomrule",
        r"  \end{tabular}",
        r"  \par\footnotesize Selection used mean objective, then mean paired "
        r"rank, then mean wall time over 20 algorithmic seeds.",
        r"\end{table}",
        "",
    ])
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("\n".join(lines))


def write_manifest(problem_report: dict[str, Any]) -> None:
    manifest_rows = [
        {
            "source": "code/results/final_tuning",
            "status": "accepted",
            "use": "Stage A final parameter table and tuning prose",
        },
        {
            "source": "code/results/main_comparison_equal_budget_5inst",
            "status": "accepted",
            "use": "Main Method B vs Method C benchmark, equal wall-clock budget",
        },
        {
            "source": "code/results/small_size_comparison_5inst",
            "status": "partial",
            "use": "Method A and Method C complete; Method B currently running, cells remain blank",
        },
        {
            "source": "code/results/problem_configs/T",
            "status": "visible-audit",
            "use": "Active Method C time-budget sweep; displayed with monotonicity audit",
        },
        {
            "source": "code/results/_archive/2026-05-30_pre_final_cleanup/result_sets/sensitivity_Q",
            "status": "archived-visible",
            "use": "Archived Method C vehicle-capacity sweep; displayed for inspection",
        },
        {
            "source": "code/results/_archive/2026-05-30_pre_final_cleanup/result_sets/sensitivity_T",
            "status": "archived-visible",
            "use": "Archived Method C time-budget sweep; displayed for inspection",
        },
        {
            "source": "code/results/_archive/2026-05-30_pre_final_cleanup/result_sets/sensitivity_broken",
            "status": "archived-visible",
            "use": "Archived Method C broken-bike-rate sweep; displayed for inspection",
        },
        {
            "source": "code/results/_archive/2026-05-30_pre_final_cleanup/result_sets/sensitivity_cluster_size",
            "status": "archived-visible",
            "use": "Archived Method C target-cluster-size sweep; displayed for inspection",
        },
        {
            "source": "code/results/main_comparison_5inst",
            "status": "superseded",
            "use": "Older five-instance benchmark; replaced by equal-budget result set",
        },
        {
            "source": "code/results/main_comparison",
            "status": "superseded",
            "use": "Older single-instance / seven-seed benchmark",
        },
        {
            "source": "code/results/archive and code/results/_archive",
            "status": "archival",
            "use": "Retained for traceability; selected sensitivity summaries are surfaced separately",
        },
        {
            "source": "code/results/tmp_method_b_cap_test",
            "status": "excluded",
            "use": "Temporary diagnostic output",
        },
    ]
    write_csv(OUT / "manifest.csv", manifest_rows, ["source", "status", "use"])
    readme = [
        "# Paper-Final Result Curation",
        "",
        "Generated by `code/experiments/curate_paper_results.py`.",
        "",
        "This directory contains compact CSV tables, LaTeX table snippets, and",
        "data-audit reports. It does not delete or move raw experiment folders.",
        "",
        "Use the result folders marked `accepted` in `manifest.csv` for the",
        "current manuscript. Sources marked `partial` may be used only where",
        "blank cells are acceptable. Sources marked `superseded`, `excluded`,",
        "or `archival` should not be used in paper tables.",
        "",
    ]
    (OUT / "README.md").write_text("\n".join(readme))


def main() -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    TABLE_OUT.mkdir(parents=True, exist_ok=True)
    CHECK_OUT.mkdir(parents=True, exist_ok=True)
    MANUSCRIPT_TABLES.mkdir(parents=True, exist_ok=True)

    small_rows, small_report = build_small_tables()
    large_rows, large_report = build_large_tables()
    large_instance_rows = build_large_instance_tables()
    tuning_info = build_tuning_table()
    problem_rows, problem_report = build_problem_config_tables()

    small_fields = [
        "size", "inst_seed", "gurobi_incumbent", "gurobi_cpu",
        "gurobi_status", "gurobi_mip_gap",
        "method_b_count", "method_b_avg", "method_b_best", "method_b_sd",
        "method_b_cpu", "method_b_gap_vs_incumbent",
        "method_c_count", "method_c_avg", "method_c_best", "method_c_sd",
        "method_c_cpu", "method_c_gap_vs_incumbent",
    ]
    large_fields = [
        "size",
        "method_b_count", "method_b_avg", "method_b_best", "method_b_sd",
        "method_b_cpu",
        "method_c_count", "method_c_avg", "method_c_best", "method_c_sd",
        "method_c_cpu", "method_c_improvement_pct",
    ]
    large_instance_fields = [
        "size", "inst_seed",
        "method_b_count", "method_b_avg", "method_b_best", "method_b_sd",
        "method_b_cpu",
        "method_c_count", "method_c_avg", "method_c_best", "method_c_sd",
        "method_c_cpu", "method_c_improvement_pct",
    ]
    problem_fields = [
        "source", "dimension", "dimension_label", "method",
        "level_label", "level_value", "n_ok", "n_fail",
        "json_files", "json_clean",
        "mean_dissat", "std_dissat", "min_dissat", "max_dissat",
        "mean_obj", "std_obj", "raw_mean_obj", "raw_std_obj",
        "mean_wall", "std_wall", "source_path",
    ]
    write_csv(TABLE_OUT / "benchmark_small_by_instance.csv", small_rows, small_fields)
    write_csv(TABLE_OUT / "benchmark_large_by_size.csv", large_rows, large_fields)
    write_csv(
        TABLE_OUT / "benchmark_large_by_instance.csv",
        large_instance_rows,
        large_instance_fields,
    )
    write_csv(TABLE_OUT / "problem_config_visible.csv", problem_rows, problem_fields)

    (CHECK_OUT / "small_completeness.json").write_text(json.dumps(small_report, indent=2))
    (CHECK_OUT / "large_completeness.json").write_text(json.dumps(large_report, indent=2))
    (CHECK_OUT / "problem_config_audit.json").write_text(json.dumps(problem_report, indent=2))
    (CHECK_OUT / "tuning_final_params.json").write_text(json.dumps(tuning_info, indent=2))

    write_small_tex(small_rows, TABLE_OUT / "benchmark_small.tex")
    write_large_tex(large_rows, TABLE_OUT / "benchmark_large.tex")
    write_large_instance_tex(large_instance_rows, TABLE_OUT / "benchmark_large_by_instance.tex")
    write_problem_config_tex(problem_rows, TABLE_OUT / "problem_config_visible.tex")
    write_tuning_tex(tuning_info, TABLE_OUT / "tuning_params.tex")
    write_small_tex(small_rows, MANUSCRIPT_TABLES / "benchmark_small.tex")
    write_large_instance_tex(
        large_instance_rows,
        MANUSCRIPT_TABLES / "benchmark_large_by_instance.tex",
    )
    write_problem_config_tex(problem_rows, MANUSCRIPT_TABLES / "problem_config_visible.tex")
    write_tuning_tex(tuning_info, MANUSCRIPT_TABLES / "tuning_params.tex")
    write_manifest(problem_report)

    print(json.dumps({
        "curated_dir": str(OUT),
        "manuscript_tables": str(MANUSCRIPT_TABLES),
        "small": small_report,
        "large_complete": large_report.get("complete"),
        "large_instance_rows": len(large_instance_rows),
        "problem_config_used": problem_report.get("used_in_manuscript"),
        "problem_config_sources": {
            "active": problem_report.get("active_dimensions"),
            "archive": problem_report.get("archived_dimensions"),
        },
    }, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
