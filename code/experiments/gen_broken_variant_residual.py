"""Paper 1 §5.4 residual-capacity broken-bike variants for cost-effectiveness.

Uses the same parameterization as Hu et al. (2025) TRE Paper 1:
  b_new[i] = floor(ℓ × (C_i - p0_i))

where p0_i is current usable, C_i is capacity. By construction
b_new[i] + p0_i ≤ C_i (feasibility guaranteed).

ℓ ∈ {0.1, 0.2, ..., 1.0} = 10 levels (matches Paper 1).

Output: instance_seed42_broken_ell_{ll:.2f}.h5
"""
from __future__ import annotations

import shutil
from pathlib import Path

import h5py
import numpy as np

ROOT = Path("/home/runqiu/brp-series/paper3/code")
SRC = ROOT / "data" / "large_instances" / "n2000" / "instance_seed42.h5"
OUT_DIR = SRC.parent

LEVELS = [round(0.1 * i, 2) for i in range(1, 11)]  # 0.1 .. 1.0


def measure_base(src: Path) -> None:
    with h5py.File(src, "r") as f:
        cap = f["/stations/capacity"][:]
        u = f["/stations/current_usable"][:]
    residual = cap - u
    print(f"Base instance ({src.name}):")
    print(f"  N = {len(cap)}")
    print(f"  capacity         mean={cap.mean():6.2f}  max={cap.max()}")
    print(f"  current_usable   mean={u.mean():6.2f}")
    print(f"  residual (C-p0)  mean={residual.mean():6.2f}  "
          f"min={residual.min()} max={residual.max()}")


def generate_variant(src: Path, dst: Path, ell: float) -> dict:
    with h5py.File(src, "r") as f:
        cap = f["/stations/capacity"][:]
        usable_curr = f["/stations/current_usable"][:]
        dissat_table = f["/eudf/dissat_table"][:]

    n = cap.shape[0]
    residual = (cap - usable_curr).astype(np.int64)
    residual = np.maximum(residual, 0)
    b_new = np.floor(ell * residual).astype(np.int64)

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

    return {"ell": ell, "b_mean": float(b_new.mean()),
            "b_max": int(b_new.max()), "x_star_mean": float(x_star_new.mean())}


def main() -> None:
    measure_base(SRC)
    print()
    print(f"Generating {len(LEVELS)} variants (residual-based, Paper 1 §5.4 style)...")
    print(f"{'ell':>5} {'b_mean':>8} {'b_max':>6} {'x*_mean':>8}  filename")
    for ell in LEVELS:
        dst = OUT_DIR / f"instance_seed42_broken_ell_{ell:.2f}.h5"
        d = generate_variant(SRC, dst, ell)
        print(f"{d['ell']:>5.2f} {d['b_mean']:>8.2f} {d['b_max']:>6} "
              f"{d['x_star_mean']:>8.2f}  {dst.name}")
    print("Done.")


if __name__ == "__main__":
    main()
