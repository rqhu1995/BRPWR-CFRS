"""Generate Paper 3 tuning summary figures (mirrors Paper 2 Fig 5.1 style).

Outputs to paper3/code/results/figures/:
  fig_tuning_summary.{png,pdf}      — 2×3 grid, all 6 phases at Paper 2 grid
  fig_alpha_sensitivity.{png,pdf}   — single panel, 21-alpha 0.05-step sweep
"""
from __future__ import annotations

import csv
import json
import os
import statistics
from pathlib import Path

import matplotlib.pyplot as plt

# Resolve paper3/code/results/ relative to this script so the plot can be
# rerun anywhere the repo lives (e.g. local writing machine vs experiment
# host). Override via PAPER3_RESULTS env var if needed.
ROOT = Path(
    os.environ.get(
        "PAPER3_RESULTS",
        Path(__file__).resolve().parents[1] / "results",
    )
)
TUNING_ROOT = ROOT / "tuning_v2_tier_b"
FIG_DIR = ROOT / "figures"
FIG_DIR.mkdir(parents=True, exist_ok=True)

# Phase config: (csv_dir, x_label, x_dtype, selected_value)
PHASES = [
    ("phase1_max_iter_ni", r"$it_{NI}$",      int,   100),
    ("phase2_mu",          r"$\mu$",          int,   10),
    ("phase3_lambda",      r"$\lambda$",      int,   50),
    ("phase4_n_elite",     r"$n_{elite}$",    int,   8),
    ("phase5_n_close",     r"$n_{close}$",    int,   3),
    ("phase6_alpha",       r"$\alpha$",       float, 0.9),  # Paper 2 grid winner
]


def load_phase(phase_dir):
    rows = []
    with (TUNING_ROOT / phase_dir / "phase_summary.csv").open() as f:
        for r in csv.DictReader(f):
            rows.append({
                "candidate": float(r["candidate"]),
                "mean_obj": float(r["mean_obj"]),
                "mean_wall": float(r["mean_wall"]),
            })
    return rows


def plot_main_tuning():
    fig, axes = plt.subplots(2, 3, figsize=(13, 7))
    for idx, (phase_dir, sym, dtype, sel_val) in enumerate(PHASES):
        ax = axes[idx // 3, idx % 3]
        rows = load_phase(phase_dir)
        cands = [r["candidate"] for r in rows]
        objs = [r["mean_obj"] for r in rows]
        walls = [r["mean_wall"] for r in rows]
        # Use categorical (positional) x-axis for uniform spacing,
        # matching Paper 2 Fig 5.1 style (avoids label overlap when
        # candidate values are non-uniformly distributed, e.g. it_NI).
        positions = list(range(len(cands)))

        # Left axis: mean obj (solid blue with circles)
        ax.plot(positions, objs, "o-", color="#1f77b4",
                markersize=7, linewidth=1.8, label="Mean obj")
        ax.set_xlabel(sym, fontsize=11)
        ax.set_ylabel("Mean obj", color="#1f77b4")
        ax.tick_params(axis='y', labelcolor="#1f77b4")

        # Right axis: mean CPU time (dashed gray with triangles)
        ax2 = ax.twinx()
        ax2.plot(positions, walls, "^--", color="#7f7f7f",
                 markersize=7, linewidth=1.5, label="Mean CPU time")
        ax2.set_ylabel("Mean CPU time (s)", color="#7f7f7f")
        ax2.tick_params(axis='y', labelcolor="#7f7f7f")

        # Selected value: red circle + vertical dashed line
        if sel_val in cands:
            sel_idx = cands.index(sel_val)
            ax.plot([positions[sel_idx]], [objs[sel_idx]], "o",
                    markersize=15, markerfacecolor="none",
                    markeredgecolor="red", markeredgewidth=2.0,
                    zorder=5)
            ax.axvline(positions[sel_idx], color="red", linestyle="--",
                       alpha=0.5, linewidth=1.0)

        # X ticks: positional, labeled with candidate values
        ax.set_xticks(positions)
        if dtype is float:
            ax.set_xticklabels([f"{c:.1f}" for c in cands])
        else:
            ax.set_xticklabels([f"{int(c)}" for c in cands])
        ax.tick_params(axis='x', labelsize=9)

    # Shared legend at bottom
    legend_elements = [
        plt.Line2D([0], [0], marker='o', color="#1f77b4", lw=1.8,
                   markersize=7, label="Mean obj"),
        plt.Line2D([0], [0], marker='^', color="#7f7f7f", lw=1.5,
                   linestyle='--', markersize=7, label="Mean CPU time"),
        plt.Line2D([0], [0], marker='o', color="red", lw=0,
                   markerfacecolor="none", markeredgewidth=2, markersize=12,
                   label="Selected value"),
    ]
    fig.legend(handles=legend_elements, loc="lower center",
               bbox_to_anchor=(0.5, -0.02), ncol=3, fontsize=10,
               frameon=True)

    plt.tight_layout(rect=[0, 0.04, 1, 1])
    for ext in ("png", "pdf"):
        out = FIG_DIR / f"fig_tuning_summary.{ext}"
        plt.savefig(out, dpi=200, bbox_inches="tight")
        print(f"  wrote {out}")
    plt.close()


def collect_alpha_all():
    """Merge 21-alpha data from 4 source dirs."""
    sources = [
        ("tuning_v2_tier_b/phase6_alpha/cand_{a}", "p6"),
        ("tuning_v2_alpha_fine/alpha_{a}", "fine"),
        ("tuning_v2_alpha_boundaries/alpha_{a}", "bd"),
        ("tuning_v2_alpha_midfill/alpha_{a}", "mid"),
    ]
    alphas = [round(0.05 * i, 2) for i in range(21)]
    out = []
    for a in alphas:
        objs, walls = [], []
        for pat, _ in sources:
            for d in ROOT.glob(pat.format(a=a)):
                for f in d.glob("seed_*/summary.json"):
                    doc = json.loads(f.read_text())
                    objs.append(doc["stage_b"]["aggregate"]["total_obj"])
                    sa = doc["stage_a"]["elapsed_sec"] or 0
                    sb = doc["stage_b"]["wall_clock_sec"]
                    walls.append(sa + sb)
        if not objs:
            continue
        n = len(objs)
        m = statistics.mean(objs)
        s = statistics.stdev(objs) if n > 1 else 0
        sem = s / (n ** 0.5)
        out.append({
            "alpha": a, "n": n,
            "mean_obj": m, "sem": sem,
            "mean_wall": statistics.mean(walls),
        })
    return out


def plot_alpha_sensitivity():
    rows = collect_alpha_all()
    alphas = [r["alpha"] for r in rows]
    objs = [r["mean_obj"] for r in rows]
    sems = [r["sem"] for r in rows]
    walls = [r["mean_wall"] for r in rows]

    fig, ax = plt.subplots(figsize=(9, 5))

    # Mean obj with SEM error bars (solid blue)
    ax.errorbar(alphas, objs, yerr=sems, fmt="o-", color="#1f77b4",
                markersize=6, linewidth=1.5, capsize=3,
                label=r"Mean obj $\pm$ SEM (left)")
    ax.set_xlabel(r"$\alpha$ (dissimilarity trade-off weight)", fontsize=11)
    ax.set_ylabel("Mean obj", color="#1f77b4", fontsize=11)
    ax.tick_params(axis='y', labelcolor="#1f77b4")

    # CPU time on right axis (dashed gray)
    ax2 = ax.twinx()
    ax2.plot(alphas, walls, "^--", color="#7f7f7f",
             markersize=6, linewidth=1.2,
             label="Mean CPU time (right)")
    ax2.set_ylabel("Mean CPU time (s)", color="#7f7f7f", fontsize=11)
    ax2.tick_params(axis='y', labelcolor="#7f7f7f")

    # Highlight argmin (alpha=0.25)
    argmin_idx = objs.index(min(objs))
    sel_alpha = alphas[argmin_idx]
    ax.plot([sel_alpha], [objs[argmin_idx]], "o", markersize=16,
            markerfacecolor="none", markeredgecolor="red",
            markeredgewidth=2.5, zorder=5)
    ax.axvline(sel_alpha, color="red", linestyle="--", alpha=0.6, linewidth=1.2)
    ax.annotate(f"adopted: $\\alpha$={sel_alpha}",
                xy=(sel_alpha, objs[argmin_idx]),
                xytext=(sel_alpha + 0.15, objs[argmin_idx] - 3),
                color="red", fontsize=10,
                arrowprops=dict(arrowstyle="->", color="red", lw=1))

    # X axis: 0.0 to 1.0, ticks at every 0.1 + label every 0.1
    ax.set_xticks([round(0.1 * i, 1) for i in range(11)])
    ax.set_xlim(-0.03, 1.03)

    # Legends
    lines1, labels1 = ax.get_legend_handles_labels()
    lines2, labels2 = ax2.get_legend_handles_labels()
    sel_line = plt.Line2D([0], [0], marker='o', color="red", lw=0,
                          markerfacecolor="none", markeredgewidth=2.5,
                          markersize=12, label="Selected value")
    ax.legend(lines1 + lines2 + [sel_line],
              labels1 + labels2 + ["Selected value"],
              loc="upper center", fontsize=9, frameon=True)

    ax.set_title(
        r"Dissimilarity weight $\alpha$ sensitivity ($|V|=200,\ |K|=2$, 20 seeds per $\alpha$)",
        fontsize=11)
    plt.tight_layout()
    for ext in ("png", "pdf"):
        out = FIG_DIR / f"fig_alpha_sensitivity.{ext}"
        plt.savefig(out, dpi=200, bbox_inches="tight")
        print(f"  wrote {out}")
    plt.close()


if __name__ == "__main__":
    print("Generating main tuning summary figure...")
    plot_main_tuning()
    print("Generating alpha sensitivity figure...")
    plot_alpha_sensitivity()
    print("Done.")
