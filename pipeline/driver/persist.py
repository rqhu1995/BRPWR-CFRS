"""Clusters JSON persistence (Tier C-1).

Schema v1 (matches C++ `ClustersJsonExporter`):

    {
      "instance": "path/to/nX_Y.h5",
      "seed": int,
      "objective": float,
      "iterations": int,
      "clustering_time_sec": float,
      "clusters": [[station_id, ...], ...],
      "config": {
        "num_stations": int,
        "num_clusters": int,
        "alpha": float,
        "gamma": float,
        "time_budget": int,
        "load_time": float,
        "repair_time": float,
        "repairer_time_multiplier": float,
        "vehicle_capacity": int,
        "min_cluster_size": int,
        "max_cluster_size": int
      }
    }

This is the only persisted artifact of a Stage A run. All station/duration/
dissat/BCRF data is re-sliced from the source HDF5 by `adapter.py` when the
Python driver dispatches each cluster to Stage B, so the JSON stays small
(~1-10 KB per run regardless of instance size).
"""
from __future__ import annotations

import json
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Union

SCHEMA_VERSION = 1

PathLike = Union[str, Path]


@dataclass
class PersistedClusters:
    """In-memory representation of a clusters.json document."""

    instance: str
    seed: int
    objective: float
    iterations: int
    clustering_time_sec: float
    clusters: List[List[int]]
    config: Dict[str, Any] = field(default_factory=dict)

    @property
    def num_clusters(self) -> int:
        return len(self.clusters)

    @property
    def num_stations(self) -> int:
        return sum(len(c) for c in self.clusters)


def save_clusters_json(
    path: PathLike,
    *,
    instance_h5: PathLike,
    seed: int,
    objective: float,
    iterations: int,
    clustering_time_sec: float,
    clusters: Sequence[Sequence[int]],
    config: Optional[Dict[str, Any]] = None,
) -> Path:
    """Write clusters.json atomically (via temp file + rename)."""
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)

    doc = {
        "instance": str(instance_h5),
        "seed": int(seed),
        "objective": float(objective),
        "iterations": int(iterations),
        "clustering_time_sec": float(clustering_time_sec),
        "clusters": [[int(s) for s in c] for c in clusters],
        "config": dict(config or {}),
    }

    tmp = path.with_suffix(path.suffix + ".tmp")
    with tmp.open("w") as f:
        json.dump(doc, f, indent=2)
        f.write("\n")
    tmp.replace(path)
    return path


def load_clusters_json(path: PathLike) -> PersistedClusters:
    """Read clusters.json. Raises FileNotFoundError / JSONDecodeError on failure."""
    with Path(path).open() as f:
        doc = json.load(f)

    return PersistedClusters(
        instance=doc["instance"],
        seed=int(doc["seed"]),
        objective=float(doc["objective"]),
        iterations=int(doc["iterations"]),
        clustering_time_sec=float(doc["clustering_time_sec"]),
        clusters=[[int(s) for s in c] for c in doc["clusters"]],
        config=dict(doc.get("config", {})),
    )


def save_from_result(
    path: PathLike,
    *,
    instance_h5: PathLike,
    seed: int,
    result: Any,
    config: Optional[Dict[str, Any]] = None,
) -> Path:
    """Convenience: persist a `hgs_euc.ClusteringResult` directly.

    `result` must expose `.solution.clusters` (each with `.station_ids`),
    `.objective`, `.iterations`, `.elapsed_sec` — matching the pybind11
    `ClusteringResult` binding.
    """
    clusters = [list(c.station_ids) for c in result.solution.clusters]
    return save_clusters_json(
        path,
        instance_h5=instance_h5,
        seed=seed,
        objective=result.objective,
        iterations=result.iterations,
        clustering_time_sec=result.elapsed_sec,
        clusters=clusters,
        config=config,
    )
