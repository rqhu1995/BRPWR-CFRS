"""EUDF data loader (T2.1 stub).

Loads per-station Paper 1 preprocessing files into memory-resident NumPy
arrays, memoized so that Stage A can query them without re-reading disk.

W1 scope: signatures only. Full implementation in W2.
"""

from __future__ import annotations

from dataclasses import dataclass
from functools import lru_cache
from pathlib import Path
from typing import Optional

import numpy as np


@dataclass
class StationEUDFData:
    """All preprocessed EUDF-related artifacts for a single station.

    Fields mirror Paper 1's per-station files:
      - dissat_table:   2D array F(p, b) indexed by (usable, broken).
      - linear_diss:    shape (K, 3..), each row = (alpha, beta, gamma, ...).
                        Supporting hyperplanes of the convex lower envelope
                        (proven by Kaspi et al. 2017 §3-§4).
      - bcrf:           BCRF table (truck, used by Paper 1 GA).
      - bcrfr:          BCRF table (repairer, same).
    """

    station_id: int
    dissat_table: np.ndarray
    linear_diss: np.ndarray
    bcrf: np.ndarray
    bcrfr: np.ndarray


def load_station_eudf(
    instance_dir: Path,
    n_stations: int,
    instance_id: int,
    station_id: int,
) -> StationEUDFData:
    """Load one station's EUDF bundle. W2 scope."""
    raise NotImplementedError("T2.1 stub: W2 implementation")


@lru_cache(maxsize=None)
def load_instance_eudf(
    instance_dir: Path,
    n_stations: int,
    instance_id: int,
) -> dict[int, StationEUDFData]:
    """Load all stations' EUDF bundles for one instance. Memoized. W2 scope."""
    raise NotImplementedError("T2.1 stub: W2 implementation")


def load_time_matrix(
    instance_dir: Path,
    n_stations: int,
    instance_id: int,
    symmetrize: bool = True,
) -> np.ndarray:
    """Load time_matrix_{n_stations}.txt. If symmetrize, use max over (i,j)/(j,i).

    Returns (n_stations + 1) x (n_stations + 1) array; index 0 = depot.
    W2 scope.
    """
    raise NotImplementedError("T2.1 stub: W2 implementation")
