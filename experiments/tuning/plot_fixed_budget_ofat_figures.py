"""Generate fixed-budget OFAT tuning figures for Paper 3.

Outputs to paper3/code/results/figures/:
  fig_fixed_budget_ofat_tuning_selection.{png,pdf}
"""
from __future__ import annotations

import csv
import os
from pathlib import Path

import matplotlib.pyplot as plt


ROOT = Path(
    os.environ.get(
        "PAPER3_RESULTS",
        Path(__file__).resolve().parents[1] / "results",
    )
)
TUNING_ROOT = ROOT / "fixed_budget_ofat_n60"
FIG_DIR = ROOT / "figures"
FIG_DIR.mkdir(parents=True, exist_ok=True)

PHASES = [
    ("phase1_ta", r"$T_A$ cap (s)", float, 240.0),
    ("phase2_mu", r"$\mu$", int, 15),
    ("phase3_lambda", r"$\lambda$", int, 60),
    ("phase4_n_elite", r"$n_{elite}$", int, 12),
    ("phase5_n_close", r"$n_{close}$", int, 3),
    ("phase6_alpha", r"$\alpha$", float, 0.9),
]


def load_phase(phase_dir: str) -> list[dict[str, float]]:
    rows = []
    path = TUNING_ROOT / phase_dir / "phase_summary.csv"
    with path.open(newline="") as f:
        for row in csv.DictReader(f):
            rows.append(
                {
                    "candidate": float(row["candidate"]),
                    "mean_rank": float(row["mean_rank"]),
                    "mean_obj": float(row["mean_obj"]),
                    "n_ok": float(row["n_ok"]),
                    "n_fail": float(row["n_fail"]),
                }
            )
    rows.sort(key=lambda r: r["candidate"])
    return rows


def fmt_candidate(value: float, dtype: type) -> str:
    if dtype is int:
        return f"{int(value)}"
    if abs(value - round(value)) < 1e-9:
        return f"{int(value)}"
    return f"{value:.1f}"


def plot_tuning_selection() -> None:
    fig, axes = plt.subplots(2, 3, figsize=(13.2, 7.4))

    for idx, (phase_dir, x_label, dtype, selected) in enumerate(PHASES):
        ax = axes[idx // 3, idx % 3]
        rows = load_phase(phase_dir)
        candidates = [r["candidate"] for r in rows]
        positions = list(range(len(candidates)))
        mean_ranks = [r["mean_rank"] for r in rows]
        mean_objs = [r["mean_obj"] for r in rows]

        ax.plot(
            positions,
            mean_ranks,
            "o-",
            color="#1f77b4",
            markersize=6.5,
            linewidth=1.8,
            label="Mean paired rank",
        )
        ax.set_xlabel(x_label, fontsize=11)
        ax.set_ylabel("Mean paired rank (lower better)", color="#1f77b4")
        ax.tick_params(axis="y", labelcolor="#1f77b4")
        ax.grid(axis="y", color="#d9d9d9", linewidth=0.6, alpha=0.65)

        ax2 = ax.twinx()
        ax2.plot(
            positions,
            mean_objs,
            "^--",
            color="#7f7f7f",
            markersize=6.0,
            linewidth=1.25,
            label="Mean objective",
        )
        ax2.set_ylabel("Mean objective", color="#7f7f7f")
        ax2.tick_params(axis="y", labelcolor="#7f7f7f")

        if selected in candidates:
            sel_idx = candidates.index(selected)
            ax.plot(
                [positions[sel_idx]],
                [mean_ranks[sel_idx]],
                "o",
                markersize=15,
                markerfacecolor="none",
                markeredgecolor="red",
                markeredgewidth=2.0,
                zorder=5,
            )
            ax.axvline(
                positions[sel_idx],
                color="red",
                linestyle="--",
                alpha=0.45,
                linewidth=1.0,
            )

        ax.set_xticks(positions)
        ax.set_xticklabels([fmt_candidate(c, dtype) for c in candidates])
        ax.tick_params(axis="x", labelsize=9)

    legend_elements = [
        plt.Line2D(
            [0],
            [0],
            marker="o",
            color="#1f77b4",
            lw=1.8,
            markersize=7,
            label="Mean paired rank",
        ),
        plt.Line2D(
            [0],
            [0],
            marker="^",
            color="#7f7f7f",
            lw=1.25,
            linestyle="--",
            markersize=7,
            label="Mean objective",
        ),
        plt.Line2D(
            [0],
            [0],
            marker="o",
            color="red",
            lw=0,
            markerfacecolor="none",
            markeredgewidth=2,
            markersize=12,
            label="Selected value",
        ),
    ]
    fig.legend(
        handles=legend_elements,
        loc="lower center",
        bbox_to_anchor=(0.5, -0.015),
        ncol=3,
        fontsize=10,
        frameon=True,
    )
    fig.suptitle(
        "Fixed-budget OFAT parameter tuning (N=60, 20 seeds per candidate)",
        fontsize=13,
        y=1.01,
    )
    plt.tight_layout(rect=[0, 0.04, 1, 0.99])

    for ext in ("png", "pdf"):
        out = FIG_DIR / f"fig_fixed_budget_ofat_tuning_selection.{ext}"
        plt.savefig(out, dpi=220, bbox_inches="tight")
        print(f"wrote {out}")
    plt.close(fig)


if __name__ == "__main__":
    plot_tuning_selection()
