"""Generate deficit-based broken-bike variants of N=2000 inst=42.

Sensitivity dimension reformulated 2026-05-05 after discovering that
cap-based variants (rate = b/capacity) artificially deflated total dissat
at high b: the C++ evaluator skips stations with current_usable + b > cap,
and ~86% of stations were in that infeasible state at rate=0.90.

New formulation (deficit-based):
  deficit_i = max(0, target_orig[i] - current_usable[i])
  b_new[i]  = round(rate * deficit_i)
  b_new[i]  = min(b_new[i], cap[i] - current_usable[i])   # ensure p+b <= cap

Then x_star_new[i] = argmin_p F(p, b_new[i]) over p in [0, cap[i]-b_new[i]]
(NaN-safe). current_usable is left unchanged.

Physical interpretation: rate = (broken bikes) / (rebalancing demand).
  rate=0.0  no broken — pure delivery
  rate=1.0  broken count equals delivery deficit — repair and delivery
            workloads are balanced
  rate=2.0  broken twice the deficit — repair-bottlenecked

Over-supplied stations (target <= current) have deficit = 0 → b_new = 0,
which yields a clean unified definition (no per-station regime switching).

Output filenames: instance_seed42_broken_def_{rate:.2f}.h5
"""
from __future__ import annotations

import shutil
from pathlib import Path

import h5py
import numpy as np

ROOT = Path("/home/runqiu/brp-series/paper3/code")
SRC = ROOT / "data" / "large_instances" / "n2000" / "instance_seed42.h5"
OUT_DIR = SRC.parent

# 2026-05-05: extended to 21 levels (0.05 step over [0, 1.0]) for the
# repair-balance experiment. Range [0, 1.0] covers all expected argmins
# given (loading_time, repair_time) ratios in {1:2,1:3,1:5,1:8,1:10}
# (predicted argmins ≤ 0.5).
RATES = [round(0.05 * i, 2) for i in range(21)]


def measure_base(src: Path) -> None:
    with h5py.File(src, "r") as f:
        cap = f["/stations/capacity"][:]
        b = f["/stations/current_broken"][:]
        u = f["/stations/current_usable"][:]
        x_star = f["/stations/target_usable"][:]
    deficit = np.maximum(0, x_star - u)
    print(f"Base instance ({src.name}):")
    print(f"  N = {len(cap)}")
    print(f"  capacity         mean={cap.mean():6.2f}  max={cap.max()}")
    print(f"  current_usable   mean={u.mean():6.2f}")
    print(f"  current_broken   mean={b.mean():6.2f}")
    print(f"  target_usable    mean={x_star.mean():6.2f}")
    print(f"  deficit (>0)     mean={deficit.mean():6.2f}  "
          f"#stations w/ deficit>0: {(deficit > 0).sum()}/{len(cap)}")
    print(f"  cap-current      mean={(cap-u).mean():6.2f}  "
          f"(upper bound on b_new before clip)")


def generate_variant(src: Path, dst: Path, rate: float) -> dict:
    """Generate one deficit-based variant; returns diagnostic dict."""
    with h5py.File(src, "r") as f:
        cap = f["/stations/capacity"][:]
        usable_curr = f["/stations/current_usable"][:]
        x_star_orig = f["/stations/target_usable"][:]
        dissat_table = f["/eudf/dissat_table"][:]

    n = cap.shape[0]

    deficit = np.maximum(0, x_star_orig - usable_curr).astype(np.int64)
    b_proposed = np.round(rate * deficit).astype(np.int64)
    b_max_per_station = (cap - usable_curr).astype(np.int64)
    b_max_per_station = np.maximum(b_max_per_station, 0)
    b_new = np.minimum(b_proposed, b_max_per_station)
    n_clipped = int((b_proposed > b_new).sum())

    x_star_new = np.zeros(n, dtype=np.int64)
    for i in range(n):
        c = int(cap[i])
        b_i = int(b_new[i])
        p_max = c - b_i
        if p_max < 0:
            x_star_new[i] = 0
            continue
        sl = dissat_table[i, : p_max + 1, b_i]
        sl = np.where(np.isnan(sl), np.inf, sl)
        if np.all(np.isinf(sl)):
            x_star_new[i] = 0
        else:
            x_star_new[i] = int(np.argmin(sl))

    if dst.exists():
        dst.unlink()
    shutil.copy(src, dst)
    with h5py.File(dst, "r+") as f:
        del f["/stations/current_broken"]
        del f["/stations/target_usable"]
        f.create_dataset("/stations/current_broken", data=b_new)
        f.create_dataset("/stations/target_usable", data=x_star_new)

    return {
        "rate": rate,
        "b_mean": float(b_new.mean()),
        "b_max": int(b_new.max()),
        "n_clipped": n_clipped,
        "n_b_pos": int((b_new > 0).sum()),
        "x_star_mean": float(x_star_new.mean()),
    }


def main() -> None:
    measure_base(SRC)
    print()
    print(f"Generating {len(RATES)} variants (deficit-based)...")
    print(f"{'rate':>6}  {'b_mean':>8}  {'b_max':>6}  "
          f"{'#clipped':>10}  {'#b>0':>6}  {'x*_mean':>8}  filename")
    for rate in RATES:
        dst = OUT_DIR / f"instance_seed42_broken_def_{rate:.2f}.h5"
        d = generate_variant(SRC, dst, rate)
        print(f"{d['rate']:>6.2f}  {d['b_mean']:>8.2f}  {d['b_max']:>6}  "
              f"{d['n_clipped']:>10}  {d['n_b_pos']:>6}  {d['x_star_mean']:>8.2f}  {dst.name}")
    print("Done.")


if __name__ == "__main__":
    main()
