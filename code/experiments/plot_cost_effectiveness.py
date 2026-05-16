"""Cost-effectiveness analysis + Paper 1 Fig 5.2 style plot.

Reads results/cost_effectiveness/ell_X_rep_Y_R{0,1}/.../summary.json,
computes per (ℓ, repair_time):
  ν = c_p × Δdissat / (n_repairers × ϖ × T / 3600)

Δdissat = (F_R0 - F_R1) / 2  (since obj = 2 × dissat in HGSADC-SBC)

Constants from Paper 1 Table 5.1:
  c_p = 2 CNY (per dissatisfaction unit)
  ϖ = 33.33 CNY/h (hourly wage)
  T = 7200 s (operational time budget)

For our N=2000 with K=20 clusters, n_repairers = 20 (one per cluster) so
the wage cost reflects total fleet expenditure.
"""
from __future__ import annotations

import csv
import json
import statistics
from pathlib import Path

import matplotlib.pyplot as plt
import matplotlib.cm as cm
import numpy as np

ROOT = Path("/home/runqiu/brp-series/paper3/code/results")
SRC = ROOT / "cost_effectiveness"
FIG = ROOT / "figures"
FIG.mkdir(parents=True, exist_ok=True)

# Paper 1 Table 5.1 constants
CP = 2.0          # CNY per unit dissatisfaction
WAGE = 33.33      # CNY/h
T_SEC = 7200.0    # operational time budget
N_REPAIRERS = 20  # 1 per cluster, K=20

# Sweep grid
LEVELS = [round(0.1 * i, 2) for i in range(1, 11)]   # 0.10..1.00
REPAIRS = list(range(300, 1300, 100))                # 300..1200


def load_cell_objs(ell, rep, R):
    d = SRC / f"ell_{ell:.2f}_rep_{rep}_R{R}"
    objs = []
    for f in d.glob("n2000_inst42_algo*/summary.json"):
        try:
            doc = json.loads(f.read_text())
            objs.append(doc["stage_b"]["aggregate"]["total_obj"])
        except Exception:
            pass
    return objs


def compute_grid():
    """Returns (ν grid, F_R0, F_R1, sem_dissat) all 10×10 arrays."""
    nu = np.zeros((len(LEVELS), len(REPAIRS)))
    F_R0 = np.zeros_like(nu)
    F_R1 = np.zeros_like(nu)
    sem_d = np.zeros_like(nu)
    n_R0 = np.zeros_like(nu, dtype=int)
    n_R1 = np.zeros_like(nu, dtype=int)
    denom = N_REPAIRERS * WAGE * T_SEC / 3600.0

    for i, ell in enumerate(LEVELS):
        for j, rep in enumerate(REPAIRS):
            o0 = load_cell_objs(ell, rep, 0)
            o1 = load_cell_objs(ell, rep, 1)
            if not o0 or not o1:
                continue
            F_R0[i, j] = statistics.mean(o0)
            F_R1[i, j] = statistics.mean(o1)
            n_R0[i, j] = len(o0)
            n_R1[i, j] = len(o1)
            d_dissat = (F_R0[i, j] - F_R1[i, j]) / 2.0
            nu[i, j] = CP * d_dissat / denom
            sd0 = statistics.stdev(o0) if len(o0) > 1 else 0
            sd1 = statistics.stdev(o1) if len(o1) > 1 else 0
            # SEM of (R0 - R1)/2 dissat estimate
            sem_d[i, j] = (sd0**2/len(o0) + sd1**2/len(o1)) ** 0.5 / 2.0
    return nu, F_R0, F_R1, sem_d, n_R0, n_R1


def plot_fig52_style(nu):
    fig, ax = plt.subplots(figsize=(10, 6.5))
    cmap = cm.get_cmap("plasma", len(LEVELS))

    for i, ell in enumerate(LEVELS):
        ax.plot(REPAIRS, nu[i], "o-", color=cmap(i),
                markersize=6, linewidth=1.6,
                label=fr"$\ell = {ell:.1f}$  ($b/(C-p_0)$)")

    ax.axhline(1.0, color="black", linestyle="--", linewidth=1.2, alpha=0.7,
               label=r"$\nu = 1.0$ break-even")

    ax.set_xlabel(r"Repair time per bike $T_{repair}$ (s)", fontsize=11)
    ax.set_ylabel(r"Cost-effectiveness ratio $\nu$", fontsize=11)
    ax.set_xticks(REPAIRS)
    ax.tick_params(axis='x', labelsize=9)
    ax.grid(True, alpha=0.3)
    ax.set_title(
        r"Cost-effectiveness of introducing repairers ($N=2000$, $K=20$, "
        r"$|R|=20$, $c_p=2$ CNY, $\varpi=33.33$ CNY/h, $T=2$ h)",
        fontsize=10)
    ax.legend(loc="upper right", fontsize=8.5, frameon=True, ncol=2)
    plt.tight_layout()
    for ext in ("png", "pdf"):
        out = FIG / f"fig_cost_effectiveness.{ext}"
        plt.savefig(out, dpi=200, bbox_inches="tight")
        print(f"  wrote {out}")
    plt.close()


def find_thresholds(nu):
    """For each ℓ, find the repair_time T* where ν crosses 1.0 (linear interp)."""
    thresholds = {}
    for i, ell in enumerate(LEVELS):
        crossings = []
        for j in range(len(REPAIRS) - 1):
            v0, v1 = nu[i, j], nu[i, j + 1]
            r0, r1 = REPAIRS[j], REPAIRS[j + 1]
            if (v0 - 1.0) * (v1 - 1.0) < 0:  # sign change
                t_star = r0 + (r1 - r0) * (v0 - 1.0) / (v0 - v1)
                crossings.append(t_star)
        thresholds[ell] = crossings
    return thresholds


def main():
    nu, F_R0, F_R1, sem_d, n0, n1 = compute_grid()

    # Print full data table
    print("\n=== ν grid (rows: ℓ, cols: repair_time) ===")
    print(f"{'ℓ':>5}  " + " ".join(f"{r:>7d}" for r in REPAIRS))
    for i, ell in enumerate(LEVELS):
        cells = []
        for j in range(len(REPAIRS)):
            mark = "*" if nu[i, j] >= 1.0 else " "
            cells.append(f"{nu[i, j]:>6.3f}{mark}")
        print(f"{ell:>5.2f}  " + " ".join(cells))
    print("(* marks ν ≥ 1.0)")

    # Print F_R0 - F_R1 (raw obj reduction) sanity check
    print("\n=== F_R0 - F_R1 (obj reduction from introducing repairer) ===")
    print(f"{'ℓ':>5}  " + " ".join(f"{r:>8d}" for r in REPAIRS))
    for i, ell in enumerate(LEVELS):
        cells = [f"{F_R0[i, j] - F_R1[i, j]:>8.1f}" for j in range(len(REPAIRS))]
        print(f"{ell:>5.2f}  " + " ".join(cells))

    print("\n=== Cell counts (n_R0 / n_R1, should both be 20) ===")
    for i, ell in enumerate(LEVELS):
        cells = [f"{n0[i, j]:>2}/{n1[i, j]:<2}" for j in range(len(REPAIRS))]
        print(f"{ell:>5.2f}  " + " ".join(cells))

    # Find ν=1 turning points per ℓ
    thresholds = find_thresholds(nu)
    print("\n=== Turning point T* (where ν crosses 1.0) per ℓ ===")
    for ell in LEVELS:
        t = thresholds[ell]
        if not t:
            # Determine which side
            row_idx = LEVELS.index(ell)
            row = nu[row_idx]
            if (row >= 1.0).all():
                print(f"  ℓ={ell:.2f}: ν > 1.0 across full repair range — repairer always cost-effective")
            elif (row < 1.0).all():
                print(f"  ℓ={ell:.2f}: ν < 1.0 across full repair range — repairer never cost-effective")
            else:
                print(f"  ℓ={ell:.2f}: no crossing detected (?)")
        else:
            print(f"  ℓ={ell:.2f}: T* ≈ {', '.join(f'{x:.0f}s' for x in t)}")

    # Plot
    print("\n=== Plotting ===")
    plot_fig52_style(nu)


if __name__ == "__main__":
    main()
