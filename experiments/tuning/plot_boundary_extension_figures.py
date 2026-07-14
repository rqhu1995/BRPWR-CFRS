"""Generate boundary-extension tuning figures for fixed-budget OFAT."""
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
TUNING_ROOT = ROOT / "fixed_budget_ofat_n60_boundary_ext"
FIG_DIR = ROOT / "figures"
FIG_DIR.mkdir(parents=True, exist_ok=True)

PHASES = [
    ("phase3_lambda_ext", r"$\lambda$", int, 70),
    ("phase4_n_elite_ext", r"$n_{elite}$", int, 10),
]


def load_phase(phase_dir: str) -> list[dict[str, float]]:
    rows = []
    with (TUNING_ROOT / phase_dir / "phase_summary.csv").open(newline="") as f:
        for row in csv.DictReader(f):
            rows.append(
                {
                    "candidate": float(row["candidate"]),
                    "mean_rank": float(row["mean_rank"]),
                    "mean_obj": float(row["mean_obj"]),
                }
            )
    rows.sort(key=lambda r: r["candidate"])
    return rows


def plot_boundary_extension() -> None:
    fig, axes = plt.subplots(1, 2, figsize=(10.5, 4.4))

    for ax, (phase_dir, x_label, dtype, selected) in zip(axes, PHASES):
        rows = load_phase(phase_dir)
        candidates = [r["candidate"] for r in rows]
        positions = list(range(len(candidates)))
        ranks = [r["mean_rank"] for r in rows]
        objs = [r["mean_obj"] for r in rows]

        ax.plot(
            positions,
            ranks,
            "o-",
            color="#1f77b4",
            markersize=6.5,
            linewidth=1.8,
        )
        ax.set_xlabel(x_label, fontsize=11)
        ax.set_ylabel("Mean paired rank (lower better)", color="#1f77b4")
        ax.tick_params(axis="y", labelcolor="#1f77b4")
        ax.grid(axis="y", color="#d9d9d9", linewidth=0.6, alpha=0.65)

        ax2 = ax.twinx()
        ax2.plot(
            positions,
            objs,
            "^--",
            color="#7f7f7f",
            markersize=6,
            linewidth=1.25,
        )
        ax2.set_ylabel("Mean objective", color="#7f7f7f")
        ax2.tick_params(axis="y", labelcolor="#7f7f7f")

        if selected in candidates:
            sel_idx = candidates.index(selected)
            ax.plot(
                [positions[sel_idx]],
                [ranks[sel_idx]],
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
        if dtype is int:
            ax.set_xticklabels([str(int(c)) for c in candidates])
        else:
            ax.set_xticklabels([f"{c:.1f}" for c in candidates])

    legend_elements = [
        plt.Line2D(
            [0], [0], marker="o", color="#1f77b4", lw=1.8,
            markersize=7, label="Mean paired rank",
        ),
        plt.Line2D(
            [0], [0], marker="^", color="#7f7f7f", lw=1.25,
            linestyle="--", markersize=7, label="Mean objective",
        ),
        plt.Line2D(
            [0], [0], marker="o", color="red", lw=0,
            markerfacecolor="none", markeredgewidth=2,
            markersize=12, label="Selected value",
        ),
    ]
    fig.legend(
        handles=legend_elements,
        loc="lower center",
        bbox_to_anchor=(0.5, -0.03),
        ncol=3,
        fontsize=10,
        frameon=True,
    )
    fig.suptitle(
        "Boundary-extension check for fixed-budget OFAT tuning",
        fontsize=13,
        y=1.02,
    )
    plt.tight_layout(rect=[0, 0.08, 1, 0.98])

    for ext in ("png", "pdf"):
        out = FIG_DIR / f"fig_fixed_budget_ofat_boundary_extension.{ext}"
        plt.savefig(out, dpi=220, bbox_inches="tight")
        print(f"wrote {out}")
    plt.close(fig)


if __name__ == "__main__":
    plot_boundary_extension()
