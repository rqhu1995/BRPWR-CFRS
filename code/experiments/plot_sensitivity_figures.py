"""Plot 4 sensitivity figures (Method C @ N=2000), mirroring alpha sensitivity layout."""
from __future__ import annotations

import csv
import os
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
FIG = ROOT / "figures"
FIG.mkdir(parents=True, exist_ok=True)

CONFIGS = [
    {
        "dim": "T",
        "csv": ROOT / "sensitivity_T" / "summary.csv",
        "x_label": r"Operational time budget $T$ (s)",
        "default_value": "7200",
        "value_to_x": lambda v: int(v),
        "title": r"Sensitivity: time budget $T$ ($N=2000$, $K=20$, 20 seeds per level)",
    },
    {
        "dim": "Q",
        "csv": ROOT / "sensitivity_Q" / "summary.csv",
        "x_label": r"Vehicle capacity $Q$",
        "default_value": "25",
        "value_to_x": lambda v: int(v),
        "title": r"Sensitivity: vehicle capacity $Q$ ($N=2000$, $K=20$, 20 seeds per level)",
    },
    {
        "dim": "broken",
        "csv": ROOT / "sensitivity_broken" / "summary.csv",
        "x_label": r"Broken/deficit ratio  ($b\ /\ \max(0,\ x^* - p_{\mathrm{cur}})$)",
        "default_value": None,
        "value_to_x": lambda v: float(v),
        "title": r"Sensitivity: broken-to-deficit ratio ($N=2000$, $K=20$, 20 seeds per level)",
    },
    {
        "dim": "cluster_size",
        "csv": ROOT / "sensitivity_cluster_size" / "summary.csv",
        "x_label": r"Cluster size target",
        "default_value": "100",
        "value_to_x": lambda v: int(v),
        "title": r"Sensitivity: cluster size ($N=2000$, $K$ varies, 20 seeds per level)",
    },
]


def load_csv(path):
    rows = []
    with path.open() as f:
        for r in csv.DictReader(f):
            rows.append(r)
    return rows


def plot_one(cfg):
    rows = load_csv(cfg["csv"])
    rows = [r for r in rows if r.get("mean_obj") not in ("", None)]
    if not rows:
        print(f"  no data in {cfg['csv']}, skip")
        return

    if cfg["value_to_x"] is None:
        # Positional axis (e.g., broken)
        rows.sort(key=lambda r: ("base" if r["level_value"] == "base" else
                                 float(r["level_value"])))
        positions = list(range(len(rows)))
        labels = [r["level_value"] for r in rows]
        xs = positions
        use_positional = True
    else:
        rows.sort(key=lambda r: cfg["value_to_x"](r["level_value"]))
        xs = [cfg["value_to_x"](r["level_value"]) for r in rows]
        labels = [str(x) for x in xs]
        use_positional = False

    objs = [float(r["mean_obj"]) for r in rows]
    sems = [float(r["std_obj"]) / max(1, int(r["n_ok"])) ** 0.5 for r in rows]
    walls = [float(r["mean_wall"]) for r in rows]

    fig, ax = plt.subplots(figsize=(8, 4.8))

    ax.errorbar(xs, objs, yerr=sems, fmt="o-", color="#1f77b4",
                markersize=7, linewidth=1.8, capsize=3,
                label=r"Mean obj $\pm$ SEM")
    ax.set_xlabel(cfg["x_label"], fontsize=11)
    ax.set_ylabel("Mean obj", color="#1f77b4", fontsize=11)
    ax.tick_params(axis='y', labelcolor="#1f77b4")

    ax2 = ax.twinx()
    ax2.plot(xs, walls, "^--", color="#7f7f7f",
             markersize=7, linewidth=1.5, label="Mean CPU time")
    ax2.set_ylabel("Mean CPU time (s)", color="#7f7f7f", fontsize=11)
    ax2.tick_params(axis='y', labelcolor="#7f7f7f")

    if use_positional:
        ax.set_xticks(xs)
        ax.set_xticklabels(labels)

    # Mark default (skip if None — sweep has no natural reference state)
    default = cfg["default_value"]
    sel_idx = -1
    if default is not None:
        for i, r in enumerate(rows):
            if r["level_value"] == default:
                sel_idx = i
                break
    if sel_idx >= 0:
        ax.plot([xs[sel_idx]], [objs[sel_idx]], "o", markersize=15,
                markerfacecolor="none", markeredgecolor="red",
                markeredgewidth=2.0, zorder=5)
        ax.axvline(xs[sel_idx], color="red", linestyle="--",
                   alpha=0.5, linewidth=1.0)

    lines1, labels1 = ax.get_legend_handles_labels()
    lines2, labels2 = ax2.get_legend_handles_labels()
    if sel_idx >= 0:
        sel_handle = plt.Line2D([0], [0], marker='o', color="red", lw=0,
                                markerfacecolor="none", markeredgewidth=2,
                                markersize=12, label="Default")
        ax.legend(lines1 + lines2 + [sel_handle],
                  labels1 + labels2 + ["Default"],
                  loc="best", fontsize=9, frameon=True)
    else:
        ax.legend(lines1 + lines2, labels1 + labels2,
                  loc="best", fontsize=9, frameon=True)

    plt.title(cfg["title"], fontsize=10)
    plt.tight_layout()
    for ext in ("png", "pdf"):
        out = FIG / f"fig_sensitivity_{cfg['dim']}.{ext}"
        plt.savefig(out, dpi=200, bbox_inches="tight")
        print(f"  wrote {out}")
    plt.close()


def main():
    for cfg in CONFIGS:
        if not cfg["csv"].exists():
            print(f"Skip {cfg['dim']}: {cfg['csv']} not found")
            continue
        print(f"Plotting {cfg['dim']}...")
        plot_one(cfg)


if __name__ == "__main__":
    main()
