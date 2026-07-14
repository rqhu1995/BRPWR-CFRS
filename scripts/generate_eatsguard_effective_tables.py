#!/usr/bin/env python3
"""Generate final effective CSV tables and Q/T monotonicity checks.

Method A/B are read from the original 600s result tree. Method C is read from
the EATS-guard rerun tree. All reported objective values use the same objective
scale as the existing review tables: Gurobi/Method B ``obj_val`` and Method C
``stage_b.aggregate.total_obj``.
"""

from __future__ import annotations

import csv
import json
import math
from collections import defaultdict
from pathlib import Path
from typing import Callable


CODE_ROOT = Path(__file__).resolve().parents[1]
OLD_ROOT = CODE_ROOT / "results" / "final_600s"
C_ROOT = CODE_ROOT / "results" / "final_600s_eatsguard"
OUT_DIR = C_ROOT / "tables" / "effective_review_csv"
TABLE_DIR = C_ROOT / "tables"

BASE_INSTANCES = [100, 101, 102, 103, 104]
SMALL_SIZES = [60, 200, 300]
LARGE_SIZES = [400, 500, 800, 1000, 2000]
ALGO_SEEDS_MAIN = range(1, 21)
ALGO_SEEDS_SWEEP = range(1, 6)

AUDIT: list[dict[str, object]] = []


def fmt(value: float | None) -> str:
    if value is None or not math.isfinite(value):
        return ""
    return f"{value:.2f}"


def parse_float(text: str) -> float:
    return float(text.strip())


def read_last_csv_row(path: Path, context: str) -> dict[str, str] | None:
    if not path.exists():
        AUDIT.append({"context": context, "status": "missing_file", "path": str(path)})
        return None
    with path.open(newline="") as f:
        rows = list(csv.DictReader(f))
    if not rows:
        AUDIT.append({"context": context, "status": "empty_csv", "path": str(path)})
        return None
    return rows[-1]


def read_method_a(path: Path, context: str) -> dict[str, float] | None:
    row = read_last_csv_row(path, context)
    if row is None:
        return None
    try:
        return {
            "lower": float(row["lower_bound"]),
            "upper": float(row["obj_val"]),
            "gap_pct": float(row["mip_gap"]) * 100.0,
        }
    except (KeyError, TypeError, ValueError) as exc:
        AUDIT.append(
            {"context": context, "status": "bad_method_a_row", "path": str(path), "error": str(exc)}
        )
        return None


def read_method_b_obj(path: Path, context: str) -> float | None:
    row = read_last_csv_row(path, context)
    if row is None:
        return None
    error = row.get("error", "").strip()
    feasible = row.get("is_feasible", "").strip().lower()
    if error or feasible not in {"true", "1", "yes"}:
        AUDIT.append(
            {
                "context": context,
                "status": "bad_method_b_row",
                "path": str(path),
                "is_feasible": row.get("is_feasible", ""),
                "error": error,
            }
        )
        return None
    try:
        return float(row["obj_val"])
    except (KeyError, TypeError, ValueError) as exc:
        AUDIT.append(
            {"context": context, "status": "bad_method_b_obj", "path": str(path), "error": str(exc)}
        )
        return None


def read_method_c_obj(path: Path, context: str) -> float | None:
    if not path.exists():
        AUDIT.append({"context": context, "status": "missing_file", "path": str(path)})
        return None
    try:
        data = json.loads(path.read_text())
        aggregate = data["stage_b"]["aggregate"]
        if int(aggregate.get("num_errors", 0)) or int(aggregate.get("num_infeasible", 0)):
            AUDIT.append(
                {
                    "context": context,
                    "status": "bad_method_c_summary",
                    "path": str(path),
                    "num_errors": aggregate.get("num_errors", 0),
                    "num_infeasible": aggregate.get("num_infeasible", 0),
                }
            )
            return None
        return float(aggregate["total_obj"])
    except (KeyError, TypeError, ValueError, json.JSONDecodeError) as exc:
        AUDIT.append(
            {"context": context, "status": "bad_method_c_obj", "path": str(path), "error": str(exc)}
        )
        return None


def collect_stat(
    paths: list[Path],
    reader: Callable[[Path, str], float | None],
    context: str,
    expected: int,
) -> tuple[float | None, float | None, int]:
    values = [value for path in paths if (value := reader(path, context)) is not None]
    if len(values) != expected:
        AUDIT.append(
            {"context": context, "status": "incomplete_stat", "count": len(values), "expected": expected}
        )
    if not values:
        return None, None, 0
    return sum(values) / len(values), min(values), len(values)


def improvement(reference: float | None, candidate: float | None) -> float | None:
    if reference is None or candidate is None or reference == 0.0:
        return None
    return (reference - candidate) / reference * 100.0


def write_table(filename: str, header: list[str], rows: list[list[str]]) -> Path:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    path = OUT_DIR / filename
    with path.open("w", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(header)
        writer.writerows(rows)
    return path


def k_for_size(n: int) -> int:
    return max(2, math.ceil(n / 100))


def b_main_path(kind: str, n: int, inst: int, algo: int) -> Path:
    if kind == "small":
        return OLD_ROOT / "gurobi_benchmark" / "method_b" / f"cell_n{n}_inst{inst}_algo{algo}.csv"
    if kind == "large":
        return OLD_ROOT / "large_comparison" / "method_b" / f"cell_n{n}_inst{inst}_algo{algo}.csv"
    raise ValueError(kind)


def c_main_path(kind: str, n: int, inst: int, algo: int) -> Path:
    if kind == "small":
        base = C_ROOT / "gurobi_benchmark" / "method_c"
    elif kind == "large":
        base = C_ROOT / "large_comparison" / "method_c"
    else:
        raise ValueError(kind)
    return base / f"n{n}_inst{inst}_algo{algo}" / "summary.json"


def level_suffix(dim: str, level: float | int) -> str:
    if dim == "Q":
        return f"Q{int(level)}"
    if dim == "T":
        return f"T{int(level)}"
    if dim == "broken":
        return f"r{float(level):.2f}".replace(".", "p")
    if dim == "cluster_size":
        return f"target{int(level)}"
    raise ValueError(dim)


def b_sweep_path(dim: str, n: int, inst: int, algo: int, level: float | int) -> Path:
    if dim == "cluster_size":
        return b_main_path("large", n, inst, algo)
    suffix = level_suffix(dim, level)
    return OLD_ROOT / "problem_configs" / "method_b" / dim / f"n{n}_inst{inst}_algo{algo}_{suffix}.csv"


def c_sweep_path(dim: str, n: int, inst: int, algo: int, level: float | int) -> Path:
    suffix = level_suffix(dim, level)
    return C_ROOT / "problem_configs" / dim / f"n{n}_inst{inst}_algo{algo}_{suffix}" / "summary.json"


def read_qt_selected_instances() -> dict[int, list[int]]:
    path = OLD_ROOT / "tables" / "qt_monotonicity_by_size_final.csv"
    selected: dict[int, list[int]] = {}
    if path.exists():
        with path.open(newline="") as f:
            for row in csv.DictReader(f):
                values = [int(x) for x in row["selected_first5_both"].split()]
                selected[int(row["n"])] = values[:5]
    for n in LARGE_SIZES:
        selected.setdefault(n, BASE_INSTANCES)
    return selected


def generate_small_table() -> Path:
    rows: list[list[str]] = []
    for n in SMALL_SIZES:
        for label, inst in enumerate(BASE_INSTANCES, start=1):
            instance = f"{n}_{label}"
            k = k_for_size(n)
            a_path = OLD_ROOT / "gurobi_benchmark" / "method_a" / f"n{n}_inst{inst}_K{k}" / "result.csv"
            a = read_method_a(a_path, f"small A {instance}")
            b_avg, b_best, _ = collect_stat(
                [b_main_path("small", n, inst, algo) for algo in ALGO_SEEDS_MAIN],
                read_method_b_obj,
                f"small B {instance}",
                expected=len(ALGO_SEEDS_MAIN),
            )
            c_avg, c_best, _ = collect_stat(
                [c_main_path("small", n, inst, algo) for algo in ALGO_SEEDS_MAIN],
                read_method_c_obj,
                f"small C {instance}",
                expected=len(ALGO_SEEDS_MAIN),
            )
            a_upper = a["upper"] if a is not None else None
            rows.append(
                [
                    instance,
                    fmt(a["lower"] if a is not None else None),
                    fmt(a_upper),
                    fmt(a["gap_pct"] if a is not None else None),
                    fmt(b_avg),
                    fmt(b_best),
                    fmt(c_avg),
                    fmt(c_best),
                    fmt(improvement(a_upper, c_avg)),
                    fmt(improvement(b_avg, c_avg)),
                ]
            )
    return write_table(
        "table_1_small_instance_comparison.csv",
        [
            "Instance",
            "A lower bound",
            "A upper bound",
            "A MIP gap (%)",
            "B average",
            "B best",
            "C average",
            "C best",
            "C improvement over A (%)",
            "C improvement over B (%)",
        ],
        rows,
    )


def generate_large_table() -> Path:
    rows: list[list[str]] = []
    for n in LARGE_SIZES:
        for label, inst in enumerate(BASE_INSTANCES, start=1):
            instance = f"{n}_{label}"
            b_avg, b_best, _ = collect_stat(
                [b_main_path("large", n, inst, algo) for algo in ALGO_SEEDS_MAIN],
                read_method_b_obj,
                f"large B {instance}",
                expected=len(ALGO_SEEDS_MAIN),
            )
            c_avg, c_best, _ = collect_stat(
                [c_main_path("large", n, inst, algo) for algo in ALGO_SEEDS_MAIN],
                read_method_c_obj,
                f"large C {instance}",
                expected=len(ALGO_SEEDS_MAIN),
            )
            rows.append(
                [
                    instance,
                    fmt(b_avg),
                    fmt(b_best),
                    fmt(c_avg),
                    fmt(c_best),
                    fmt(improvement(b_avg, c_avg)),
                ]
            )
    return write_table(
        "table_2_large_instance_comparison.csv",
        ["Instance", "B average", "B best", "C average", "C best", "C improvement over B (%)"],
        rows,
    )


def sweep_instances(dim: str, n: int, qt_selected: dict[int, list[int]]) -> list[int]:
    if dim in {"Q", "T"}:
        return qt_selected[n]
    return BASE_INSTANCES


def generate_sweep_table(dim: str, column: str, levels: list[float | int], filename: str) -> Path:
    qt_selected = read_qt_selected_instances()
    rows: list[list[str]] = []
    for n in LARGE_SIZES:
        for label, inst in enumerate(sweep_instances(dim, n, qt_selected), start=1):
            instance = f"{n}_{label}"
            for level in levels:
                b_avg, b_best, _ = collect_stat(
                    [b_sweep_path(dim, n, inst, algo, level) for algo in ALGO_SEEDS_SWEEP],
                    read_method_b_obj,
                    f"sweep {dim} B {instance} {level_suffix(dim, level)}",
                    expected=len(ALGO_SEEDS_SWEEP),
                )
                c_avg, c_best, _ = collect_stat(
                    [c_sweep_path(dim, n, inst, algo, level) for algo in ALGO_SEEDS_SWEEP],
                    read_method_c_obj,
                    f"sweep {dim} C {instance} {level_suffix(dim, level)}",
                    expected=len(ALGO_SEEDS_SWEEP),
                )
                rows.append(
                    [
                        instance,
                        fmt(float(level)),
                        fmt(b_avg),
                        fmt(b_best),
                        fmt(c_avg),
                        fmt(c_best),
                        fmt(improvement(b_avg, c_avg)),
                    ]
                )
    return write_table(
        filename,
        ["Instance", column, "B average", "B best", "C average", "C best", "C improvement over B (%)"],
        rows,
    )


def compact_level(value: float) -> str:
    if abs(value - round(value)) < 1e-9:
        return str(int(round(value)))
    return f"{value:.2f}".rstrip("0").rstrip(".")


def check_monotonicity(path: Path, config: str, level_column: str) -> tuple[list[dict[str, str]], dict[str, object]]:
    with path.open(newline="") as f:
        rows = list(csv.DictReader(f))
    grouped: dict[str, list[dict[str, str]]] = defaultdict(list)
    for row in rows:
        grouped[row["Instance"]].append(row)

    violations: list[dict[str, str]] = []
    violating_sequences: set[tuple[str, str, str]] = set()
    checked_sequences = 0
    skipped_sequences = 0
    for instance, group in sorted(grouped.items()):
        group.sort(key=lambda row: parse_float(row[level_column]))
        for method in ["B", "C"]:
            for metric, metric_id in [("average", "avg"), ("best", "best")]:
                column = f"{method} {metric}"
                if any(not row[column].strip() for row in group):
                    skipped_sequences += 1
                    AUDIT.append(
                        {
                            "context": f"monotonicity {config} {instance} {method} {metric_id}",
                            "status": "skipped_missing_monotonicity_value",
                            "table": str(path),
                        }
                    )
                    continue
                checked_sequences += 1
                previous = group[0]
                previous_value = parse_float(previous[column])
                for row in group[1:]:
                    value = parse_float(row[column])
                    if value > previous_value + 1e-9:
                        violating_sequences.add((instance, method, metric))
                        current_level = parse_float(row[level_column])
                        previous_level = parse_float(previous[level_column])
                        violations.append(
                            {
                                "problematic_id": (
                                    f"n{instance}_{config}{compact_level(current_level)}_"
                                    f"{method}_{metric_id}"
                                ),
                                "config": config,
                                "instance": instance,
                                "method": method,
                                "metric": metric_id,
                                "from_level": compact_level(previous_level),
                                "to_level": compact_level(current_level),
                                "from_value": fmt(previous_value),
                                "to_value": fmt(value),
                                "delta": fmt(value - previous_value),
                            }
                        )
                    previous = row
                    previous_value = value
    summary = {
        "config": config,
        "checked_sequences": checked_sequences,
        "skipped_sequences": skipped_sequences,
        "violating_sequences": len(violating_sequences),
        "violation_steps": len(violations),
        "status": "PASS" if not violations else "FAIL",
    }
    return violations, summary


def write_monotonicity_outputs(paths: dict[str, Path]) -> tuple[Path, Path, Path]:
    TABLE_DIR.mkdir(parents=True, exist_ok=True)
    all_violations: list[dict[str, str]] = []
    summaries: list[dict[str, object]] = []
    for config, level_column in [("Q", "Truck capacity"), ("T", "Route time limit")]:
        violations, summary = check_monotonicity(paths[config], config, level_column)
        all_violations.extend(violations)
        summaries.append(summary)

    summary_path = TABLE_DIR / "monotonicity_summary_QT.csv"
    with summary_path.open("w", newline="") as f:
        writer = csv.DictWriter(
            f,
            fieldnames=[
                "config",
                "checked_sequences",
                "skipped_sequences",
                "violating_sequences",
                "violation_steps",
                "status",
            ],
        )
        writer.writeheader()
        writer.writerows(summaries)

    violations_path = TABLE_DIR / "monotonicity_violations_QT.csv"
    violation_fields = [
        "problematic_id",
        "config",
        "instance",
        "method",
        "metric",
        "from_level",
        "to_level",
        "from_value",
        "to_value",
        "delta",
    ]
    with violations_path.open("w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=violation_fields)
        writer.writeheader()
        writer.writerows(all_violations)

    ids_path = TABLE_DIR / "monotonicity_problematic_ids_QT.txt"
    ids_path.write_text("\n".join(v["problematic_id"] for v in all_violations) + ("\n" if all_violations else ""))
    return summary_path, violations_path, ids_path


def write_audit() -> Path:
    TABLE_DIR.mkdir(parents=True, exist_ok=True)
    path = TABLE_DIR / "effective_table_generation_audit.json"
    path.write_text(json.dumps(AUDIT, indent=2, sort_keys=True))
    return path


def main() -> None:
    paths: dict[str, Path] = {}
    paths["small"] = generate_small_table()
    paths["large"] = generate_large_table()
    paths["Q"] = generate_sweep_table("Q", "Truck capacity", [15, 20, 25, 30, 35], "table_3_sweep_Q.csv")
    paths["T"] = generate_sweep_table(
        "T", "Route time limit", [3600, 5400, 7200, 9000, 10800], "table_3_sweep_T.csv"
    )
    paths["broken"] = generate_sweep_table(
        "broken",
        "Broken-bike rate",
        [0.00, 0.25, 0.50, 0.75, 1.00, 1.25, 1.50, 1.75, 2.00],
        "table_3_sweep_broken.csv",
    )
    paths["cluster_size"] = generate_sweep_table(
        "cluster_size",
        "Cluster target size",
        [50, 75, 100, 125, 150],
        "table_3_sweep_cluster_target_size.csv",
    )
    summary_path, violations_path, ids_path = write_monotonicity_outputs(paths)
    audit_path = write_audit()

    print("Generated tables:")
    for key in ["small", "large", "Q", "T", "broken", "cluster_size"]:
        print(f"  {key}: {paths[key]}")
    print("Monotonicity outputs:")
    print(f"  summary: {summary_path}")
    print(f"  violations: {violations_path}")
    print(f"  ids: {ids_path}")
    print(f"Audit entries: {len(AUDIT)} ({audit_path})")
    if AUDIT:
        bad_statuses: defaultdict[str, int] = defaultdict(int)
        for item in AUDIT:
            bad_statuses[str(item["status"])] += 1
        print("Audit status counts:")
        for status, count in sorted(bad_statuses.items()):
            print(f"  {status}: {count}")


if __name__ == "__main__":
    main()
