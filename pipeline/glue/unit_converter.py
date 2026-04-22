"""Time-unit conversion (T2.2).

Paper 2 clustering outputs travel times in minutes; Paper 1 HGSADC-SBC ingests
them in seconds. Canonicalize at the clustering-output -> HGSADC-SBC-input
boundary.
"""

from __future__ import annotations

import numpy as np

SECONDS_PER_MINUTE: int = 60


def minutes_to_seconds(t_min: float) -> float:
    """Convert a scalar time from minutes to seconds."""
    return t_min * SECONDS_PER_MINUTE


def seconds_to_minutes(t_sec: float) -> float:
    """Convert a scalar time from seconds to minutes."""
    return t_sec / SECONDS_PER_MINUTE


def matrix_minutes_to_seconds(mat_min: np.ndarray) -> np.ndarray:
    """Convert a time matrix element-wise from minutes to seconds."""
    return mat_min * SECONDS_PER_MINUTE


def matrix_seconds_to_minutes(mat_sec: np.ndarray) -> np.ndarray:
    """Convert a time matrix element-wise from seconds to minutes."""
    return mat_sec / SECONDS_PER_MINUTE
