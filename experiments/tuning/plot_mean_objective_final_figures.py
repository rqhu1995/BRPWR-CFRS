"""Generate the canonical final OFAT tuning figure."""
from __future__ import annotations

import csv
import json
import math
from pathlib import Path

import matplotlib as mpl
import matplotlib.pyplot as plt
from matplotlib import font_manager
from matplotlib.ticker import FormatStrFormatter, MultipleLocator


ROOT = Path(__file__).resolve().parents[1]
FINAL_TUNING = ROOT / "results" / "final_tuning"
PHASE_DIR = FINAL_TUNING / "phase_summaries"
FIG_DIR = FINAL_TUNING / "figures"
FIG_DIR.mkdir(parents=True, exist_ok=True)

LINE_OBJECTIVE = "#1f77b4"
LINE_RANK = "#7f7f7f"
LINE_SELECTED = "red"
TEXT_COLOR = "black"

PHASES = [
    (
        "stage_a_cap_sec",
        "phase1_stage_a_cap_sec.csv",
        r"$T_{\mathrm{A}}$",
        int,
    ),
    (
        "mu",
        "phase2_mu.csv",
        r"$\mu$",
        int,
    ),
    (
        "lambda",
        "phase3_lambda.csv",
        r"$\lambda$",
        int,
    ),
    (
        "n_elite",
        "phase4_n_elite.csv",
        r"$n_{\mathrm{elite}}$",
        int,
    ),
    (
        "n_close",
        "phase5_n_close.csv",
        r"$n_{\mathrm{close}}$",
        int,
    ),
    (
        "alpha",
        "phase6_alpha.csv",
        r"$\alpha$",
        float,
    ),
]


def configure_style() -> None:
    font_manager.findfont("Arial", fallback_to_default=False)
    mpl.rcParams.update(
        {
            "font.family": "Arial",
            "font.sans-serif": ["Arial"],
            "mathtext.fontset": "custom",
            "mathtext.rm": "Arial",
            "mathtext.it": "DejaVu Sans:style=oblique",
            "mathtext.bf": "Arial:bold",
            "mathtext.default": "it",
            "text.color": TEXT_COLOR,
            "axes.labelcolor": TEXT_COLOR,
            "axes.edgecolor": TEXT_COLOR,
            "xtick.color": TEXT_COLOR,
            "ytick.color": TEXT_COLOR,
            "pdf.fonttype": 42,
            "ps.fonttype": 42,
        }
    )


def load_selected_params() -> dict[str, float]:
    with (FINAL_TUNING / "final_params.json").open() as f:
        data = json.load(f)
    return {k: float(v) for k, v in data["final_params"].items()}


def load_phase(filename: str) -> list[dict[str, float]]:
    rows = []
    with (PHASE_DIR / filename).open(newline="") as f:
        for row in csv.DictReader(f):
            rows.append(
                {
                    "candidate": float(row["candidate"]),
                    "mean_obj": float(row["mean_obj"]),
                    "mean_rank": float(row["mean_rank"]),
                }
            )
    rows.sort(key=lambda r: r["candidate"])
    return rows


def fmt_candidate(value: float, dtype: type) -> str:
    if dtype is int:
        return str(int(round(value)))
    return f"{value:.1f}"


def set_y_axis(ax: plt.Axes, values: list[float]) -> None:
    step = 1.0
    lower = min(values)
    upper = max(values)
    padding = max(step * 0.6, (upper - lower) * 0.12)
    ymin = math.floor((lower - padding) / step) * step
    ymax = math.ceil((upper + padding) / step) * step
    if math.isclose(ymin, ymax):
        ymin -= step
        ymax += step
    ax.set_ylim(ymin, ymax)
    ax.yaxis.set_major_locator(MultipleLocator(step))
    ax.yaxis.set_major_formatter(FormatStrFormatter("%.1f"))


def mark_selected(
    ax: plt.Axes,
    positions: list[int],
    candidates: list[float],
    values: list[float],
    selected: float,
) -> None:
    for idx, candidate in enumerate(candidates):
        if math.isclose(candidate, selected, rel_tol=0.0, abs_tol=1e-9):
            ax.plot(
                [positions[idx]],
                [values[idx]],
                "o",
                markersize=14,
                markerfacecolor="none",
                markeredgecolor=LINE_SELECTED,
                markeredgewidth=2.0,
                zorder=5,
            )
            ax.vlines(
                x=positions[idx],
                ymin=ax.get_ylim()[0],
                ymax=values[idx],
                color=LINE_SELECTED,
                linestyle="--",
                alpha=0.45,
                linewidth=1.0,
                zorder=4,
            )
            return


def draw_panel(
    ax: plt.Axes,
    key: str,
    filename: str,
    x_label: str,
    dtype: type,
    selected_params: dict[str, float],
) -> None:
    rows = load_phase(filename)
    candidates = [r["candidate"] for r in rows]
    positions = list(range(len(candidates)))
    mean_objs = [r["mean_obj"] for r in rows]
    mean_ranks = [r["mean_rank"] for r in rows]

    ax.plot(
        positions,
        mean_objs,
        "o-",
        color=LINE_OBJECTIVE,
        markersize=6.5,
        linewidth=1.8,
    )
    ax.set_xlabel(x_label, fontsize=11, color=TEXT_COLOR)
    ax.set_ylabel("Mean objective", fontsize=10, color=TEXT_COLOR)
    ax.tick_params(axis="both", labelsize=9, colors=TEXT_COLOR)
    ax.grid(axis="y", color="#d9d9d9", linewidth=0.6, alpha=0.65)
    set_y_axis(ax, mean_objs)

    ax2 = ax.twinx()
    ax2.plot(
        positions,
        mean_ranks,
        "^--",
        color=LINE_RANK,
        markersize=6,
        linewidth=1.25,
    )
    ax2.set_ylabel("Mean paired rank", fontsize=10, color=TEXT_COLOR)
    ax2.tick_params(axis="y", labelsize=9, colors=TEXT_COLOR)
    set_y_axis(ax2, mean_ranks)

    mark_selected(ax, positions, candidates, mean_objs, selected_params[key])

    ax.set_xticks(positions)
    ax.set_xticklabels([fmt_candidate(c, dtype) for c in candidates])
    for label in ax.get_xticklabels() + ax.get_yticklabels() + ax2.get_yticklabels():
        label.set_fontfamily("Arial")
        label.set_color(TEXT_COLOR)


def plot_final_tuning() -> None:
    configure_style()
    selected_params = load_selected_params()

    fig, axes = plt.subplots(2, 3, figsize=(13.4, 7.8))
    for ax, phase in zip(axes.flat, PHASES):
        draw_panel(ax, *phase, selected_params=selected_params)

    legend_elements = [
        plt.Line2D(
            [0],
            [0],
            marker="o",
            color=LINE_OBJECTIVE,
            lw=1.8,
            markersize=7,
            label="Mean objective",
        ),
        plt.Line2D(
            [0],
            [0],
            marker="^",
            color=LINE_RANK,
            lw=1.25,
            linestyle="--",
            markersize=7,
            label="Mean paired rank",
        ),
        plt.Line2D(
            [0],
            [0],
            marker="o",
            color=LINE_SELECTED,
            lw=0,
            markerfacecolor="none",
            markeredgewidth=2,
            markersize=12,
            label="Selected value",
        ),
    ]
    legend = fig.legend(
        handles=legend_elements,
        loc="lower center",
        bbox_to_anchor=(0.5, -0.005),
        ncol=3,
        fontsize=10,
        frameon=True,
    )
    for text in legend.get_texts():
        text.set_color(TEXT_COLOR)
        text.set_fontfamily("Arial")

    fig.tight_layout(rect=[0, 0.055, 1, 1])
    for ext in ("png", "pdf"):
        out = FIG_DIR / f"tuning_result.{ext}"
        fig.savefig(out, dpi=300, bbox_inches="tight")
        print(f"wrote {out}")
    plt.close(fig)


if __name__ == "__main__":
    plot_final_tuning()
