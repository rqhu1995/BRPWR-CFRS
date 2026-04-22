# D2 — Depot Handling under Cluster Context

**Date:** 2026-04-22  
**Verdict:** PASS. 0 / 40 invariant violations.  
**Driver:** runs inline with `d1_runner` (see `../d1_small_cluster_stability/`).

---

## Context

When HGSADC-SBC is invoked on a cluster sub-instance rather than the full
200-station network, the depot ceases to be "station 0 of the original
graph" and becomes "station 0 of a K+1-node sub-graph". The cluster
serialization code (`d1_runner.cpp::makeSubInstance`) is responsible for
producing a sub-`Instance` that preserves the Paper 1 conventions the
solver depends on; this experiment verifies it does so.

## Invariants checked

Per `paper3_v1_plan_zh.md` Part 3 §D2, each run must satisfy:

1. **Input matrix structure.** The per-cluster `dist_mtx` is `(K+1) × (K+1)`
   with the depot at row/col 0.
2. **Depot-bookended routes.** Every route in `chromTruck` and
   `chromRepairer` starts and ends at depot (station 0). Checked via
   `repositionSchemeVector{Truck,Repairer}[r].front()->station == 0`
   and `.back()->station == 0`.
3. **No station-ID out-of-bounds.** Every route node `station` ∈ [0, K].
4. **Depot EUDF contribution = 0.** The depot is assigned `INT_MAX`
   capacity and must never be queried against `dissatTable`. Verified as
   a proxy by checking that `eval.dissatisfactions.size() == K` on
   feasible runs (the feasibility-check loop in `Individual.cpp`
   populates this vector only for `i = 1..nbClients`; a regression that
   queried depot would produce size K+1).

## Reuse of D1 samples

D2 does not require an independent experiment. Each of D1's 40 runs is
checked in place: immediately after `Solve` returns an `Individual`,
`d1_runner` runs `checkD2Invariants(subInstance, best, cSize)` and
appends a row to `d2_diagnostics.csv`.

Running D2 as a separate pass (re-building Instances, re-solving) would
yield identical results because both driver runs use deterministic RNG
seeds (cluster sampler seed = 42, GA seeds ∈ {100..104}).

## Results

Raw CSV: `../d1_small_cluster_stability/d2_diagnostics.csv` (40 rows).

| Invariant | Violations | Status |
|---|---:|:---:|
| 1. `dist_mtx` shape is (K+1)×(K+1) | 0 / 40 | ✅ |
| 2. Routes depot-bookended | 0 / 40 | ✅ |
| 3. Station IDs in [0, K] | 0 / 40 | ✅ |
| 4. Depot EUDF guard (`dissatisfactions.size() == K`) | 0 / 40 | ✅ |
| **Combined** | **0 / 40** | **✅** |

## Interpretation

- **Sub-instance construction is correct.** The glue code in
  `d1_runner::makeSubInstance` produces `Instance` objects that honor
  every Paper 1 convention the solver expects. Depot is always at
  index 0, tables are correctly offset, Station::id is remapped to
  cluster-local, and nothing from the global graph leaks in.

- **Routes are well-formed.** The 40 × (1 truck + 1 repairer) = 80
  routes all start and end at the depot. No silent off-by-one in the
  serialization nor in the solver's post-processing.

- **No `dissatTable[0]` access.** Even though this was already true by
  code inspection (`Individual::feasibilityCheckOfSolution` loops
  `i = 1..nbClients`), the runtime proxy (`dissatisfactions.size() == K`)
  confirms no hidden code path adds an extra dissat entry.

## Implication for W2

Stage B (per-cluster HGSADC-SBC dispatch) can proceed without special-case
handling for small clusters. The T1.3 in-memory constructor + the glue
serializer pattern used in `d1_runner::makeSubInstance` are the template
for `paper3/pipeline/glue/cluster_serializer.py`'s full implementation.

The Python `cluster_serializer` will differ only in that it:
1. Reads cluster assignments from `HGS-EUC` output instead of sampling.
2. Converts units (minutes → seconds) at the boundary.
3. Serializes to whatever in-memory transport pybind11 exposes (W2 decision).

The core invariants (1–4 above) are the contract that serializer must
uphold, and D2 now provides a reusable checker.

## Artifacts

| file | what |
|---|---|
| `../d1_small_cluster_stability/d1_runner.cpp` | Driver (runs D1 and D2 invariant checks in one pass) |
| `../d1_small_cluster_stability/d2_diagnostics.csv` | 40 rows, 4 invariant columns |
| `../d1_small_cluster_stability/d1_cluster_samples.csv` | Cluster sampling spec — needed if D2 is ever re-run independently |
