"""Two figures for the repair-balance experiment (2026-05-07).

  fig_repair_balance_curves.{png,pdf}  — 5 obj-vs-rate U-curves overlaid,
                                         each with quadratic-fit argmin marked
  fig_repair_balance_law.{png,pdf}     — r* vs T_load/T_repair scatter +
                                         linear regression line, R^2
"""
from __future__ import annotations

import csv
from pathlib import Path

import matplotlib.pyplot as plt
import numpy as np

ROOT = Path("/home/runqiu/brp-series/paper3/code/results")
SRC = ROOT / "sensitivity_repair_balance"
FIG = ROOT / "figures"
FIG.mkdir(parents=True, exist_ok=True)

RATIO_TIMES = {
    "1_2":  (60, 120),
    "1_3":  (60, 180),
    "1_5":  (60, 300),
    "1_8":  (60, 480),
    "1_10": (60, 600),
}
RATIO_LABEL = {
    "1_2":  r"$1{:}2$",
    "1_3":  r"$1{:}3$",
    "1_5":  r"$1{:}5$",
    "1_8":  r"$1{:}8$",
    "1_10": r"$1{:}10$",
}
COLORS = {"1_2": "#d62728", "1_3": "#ff7f0e", "1_5": "#2ca02c",
          "1_8": "#1f77b4", "1_10": "#9467bd"}


def load_ratio(label):
    f = SRC / f"ratio_{label}" / "summary.csv"
    rows = sorted([r for r in csv.DictReader(open(f)) if r["mean_obj"]],
                  key=lambda r: float(r["rate"]))
    rates = np.array([float(r["rate"]) for r in rows])
    objs = np.array([float(r["mean_obj"]) for r in rows])
    sems = np.array([float(r["std_obj"]) / max(1, int(r["n_ok"])) ** 0.5
                     for r in rows])
    return rates, objs, sems


def quadratic_argmin(rates, objs):
    """Fit a parabola to a 9-point window around the discrete argmin and
    return analytical minimum + minimum value."""
    pt_idx = int(objs.argmin())
    lo = max(0, pt_idx - 4)
    hi = min(len(rates), pt_idx + 5)
    a, b, c = np.polyfit(rates[lo:hi], objs[lo:hi], 2)
    if a <= 0:
        return rates[pt_idx], objs[pt_idx]
    arg = -b / (2 * a)
    val = a * arg * arg + b * arg + c
    return arg, val


def plot_curves():
    fig, ax = plt.subplots(figsize=(10, 6))
    for label in ["1_2", "1_3", "1_5", "1_8", "1_10"]:
        rates, objs, sems = load_ratio(label)
        Tl, Tr = RATIO_TIMES[label]
        c = COLORS[label]
        ax.errorbar(rates, objs, yerr=sems, fmt="o-", color=c,
                    markersize=5, linewidth=1.5, capsize=2, alpha=0.85,
                    label=f"Ratio {RATIO_LABEL[label]}  "
                          f"($T_{{load}}={Tl}$s, $T_{{repair}}={Tr}$s)")
        # mark quadratic-fit argmin
        argmin, argval = quadratic_argmin(rates, objs)
        ax.plot([argmin], [argval], "*", color=c,
                markersize=18, markeredgecolor="black",
                markeredgewidth=0.8, zorder=10)

    ax.set_xlabel(r"Broken/deficit ratio $r = b\,/\,\max(0,\ x^* - p_{\mathrm{cur}})$",
                  fontsize=11)
    ax.set_ylabel("Mean obj (over 20 algo seeds)", fontsize=11)
    ax.set_xlim(-0.02, 1.02)
    ax.set_xticks(np.arange(0, 1.05, 0.1))
    ax.grid(True, alpha=0.3)
    ax.set_title(r"Repair-balance experiment: obj vs $r$ across "
                 r"$T_{load}{:}T_{repair}$ ratios "
                 r"($N=2000$, $K=20$, 21 levels $\times$ 20 seeds per ratio)",
                 fontsize=10)
    ax.legend(loc="upper right", fontsize=9, frameon=True)
    plt.tight_layout()
    for ext in ("png", "pdf"):
        out = FIG / f"fig_repair_balance_curves.{ext}"
        plt.savefig(out, dpi=200, bbox_inches="tight")
        print(f"  wrote {out}")
    plt.close()


def plot_law():
    points = []  # (T_load/T_repair, r*_qfit)
    for label in ["1_2", "1_3", "1_5", "1_8", "1_10"]:
        rates, objs, _ = load_ratio(label)
        argmin, _ = quadratic_argmin(rates, objs)
        Tl, Tr = RATIO_TIMES[label]
        points.append((Tl / Tr, argmin, label))

    xs = np.array([p[0] for p in points])
    ys = np.array([p[1] for p in points])
    a, b = np.polyfit(xs, ys, 1)
    yhat = a * xs + b
    r2 = 1 - np.var(ys - yhat) / np.var(ys)

    fig, ax = plt.subplots(figsize=(8, 6))
    # 1:1 reference line (naive prediction)
    xline = np.linspace(0, 0.55, 100)
    ax.plot(xline, xline, "k--", linewidth=1.2, alpha=0.5,
            label=r"Naive: $r^* = T_{load}/T_{repair}$")
    # Linear fit
    ax.plot(xline, a * xline + b, "-", color="#d62728", linewidth=2.0,
            label=f"Fit: $r^*$ = {a:.3f} $\\cdot$ ($T_{{load}}/T_{{repair}}$) "
                  f"+ {b:.3f}    ($R^2$={r2:.4f})")
    # Data points
    for x, y, label in points:
        c = COLORS[label]
        ax.plot([x], [y], "o", color=c, markersize=12,
                markeredgecolor="black", markeredgewidth=1.0, zorder=5)
        ax.annotate(RATIO_LABEL[label], (x, y), textcoords="offset points",
                    xytext=(8, 6), fontsize=10, color=c, weight="bold")

    ax.set_xlabel(r"$T_{load}\,/\,T_{repair}$", fontsize=12)
    ax.set_ylabel(r"$r^*$ (quadratic-fit argmin)", fontsize=12)
    ax.set_xlim(0, 0.55)
    ax.set_ylim(0, 0.55)
    ax.grid(True, alpha=0.3)
    ax.set_title(r"Time-balance law: $r^*$ vs operational time ratio "
                 r"(5 ratios, $N=2000$)", fontsize=11)
    ax.legend(loc="upper left", fontsize=10, frameon=True)
    ax.set_aspect("equal")
    plt.tight_layout()
    for ext in ("png", "pdf"):
        out = FIG / f"fig_repair_balance_law.{ext}"
        plt.savefig(out, dpi=200, bbox_inches="tight")
        print(f"  wrote {out}")
    plt.close()


if __name__ == "__main__":
    print("Plotting U-curves...")
    plot_curves()
    print("Plotting r*-law fit...")
    plot_law()
    print("Done.")
