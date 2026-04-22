# D1 — HGSADC-SBC Small-Cluster Stability

**Date:** 2026-04-22  
**Verdict:** PASS on all three criteria.  
**Driver:** `d1_runner.cpp` (this directory), built as CMake target `d1_runner`.

---

## Context

W1 validation experiment. Question: does Paper 1's HGSADC-SBC — originally
tuned for full 200-station networks — behave stably when invoked on the
~25-station cluster scale used in Paper 3's Stage B?

Design decisions we are guarding against:
- **Correctness:** the in-memory `Instance` constructor (T1.3) + cluster
  slicing produce a valid sub-problem that HGSADC-SBC solves without UB
  or infeasible output.
- **Convergence quality:** the GA finds the same (or very nearly the same)
  objective across different RNG seeds.
- **Latency:** each cluster solves quickly enough that running 20 clusters
  in parallel (W2 Stage B) is practical.

## Deviation from v1 plan

The original plan called for **20 disjoint 40-station clusters × 5 seeds =
100 runs**, but 20 × 40 = 800 > 200 (base instance size), so strict
disjointness is impossible with the current largest Paper 1 instance.
After discussion we settled on:

- **8 disjoint 25-station clusters × 5 seeds = 40 runs**

200 / 25 = 8, so the clusters form an exact partition of the non-depot
stations. Cluster size 25 is still representative of the per-cluster
regime Paper 3 will face. Larger-base-instance generation is on the W3+
to-do list if statistical power ever needs to scale.

## Setup

- **Base instance:** Paper 1 NYC `200_1` (`BRPWR-HGSADC-SBC/Instances/200_1/`).
- **Cluster sampler:** seeded shuffle of the station pool `1..200`, split
  into 8 consecutive 25-station blocks; sorted within each block for
  reproducibility. Seed = 42.
- **Per-cluster extraction:**
  - `dist_mtx`: 26×26, index 0 = depot, rows/cols 1..25 = cluster stations.
  - `networkInfo`: 26 entries, local station IDs 1..25 remapped from the
    global IDs.
  - `dissatTable`/`priorityTable`/`priorityTableR`: per-station tables
    copied directly from the base instance, re-indexed.
  - In-memory `Instance` ctor (T1.3), no file I/O per cluster.
- **Per-cluster solver config:**
  | field | value |
  |---|---|
  | nbTrucks | 1 |
  | nbRepairers | 1 |
  | vehicleCapacity | 25 |
  | repairTime | 300 s |
  | loadingTime | 60 s |
  | routeTimeBudget | 3600 s |
  | gaTimeLimit | 60 s |
  | HgsParams | defaults (mu=25, lambda=40, nbIterNoImp=5000, itEDU=40, …) |
- **GA seeds per cluster:** 100, 101, 102, 103, 104.

## Pass criteria

Per `paper3_v1_plan_zh.md` Part 3 §D1:

1. 20 个 cluster 的 median 求解时间 < 20 s (adapted to 8 clusters).
2. 单个 cluster 内 5 个 seed 的 objective std < 5 % of mean.
3. Route feasibility:100 % 运行产生合法 route.

## Results

Raw CSV: `d1_results.csv` (40 rows).

### Per-cluster summary

| cluster | med_time (s) | obj_mean | obj_std | std % | feasible |
|---:|---:|---:|---:|---:|---:|
| 0 | 0.390 | 902.148 | 1.450 | 0.16 % | 5 / 5 |
| 1 | 0.236 | 1080.949 | 0.649 | 0.06 % | 5 / 5 |
| 2 | 0.285 | 812.437 | 0.000 | 0.00 % | 5 / 5 |
| 3 | 0.321 | 621.595 | 0.005 | 0.00 % | 5 / 5 |
| 4 | 0.300 | 1279.264 | 0.000 | 0.00 % | 5 / 5 |
| 5 | 0.280 | 651.722 | 0.000 | 0.00 % | 5 / 5 |
| 6 | 0.301 | 959.988 | 0.000 | 0.00 % | 5 / 5 |
| 7 | 0.332 | 666.454 | 0.000 | 0.00 % | 5 / 5 |

### Aggregate

| metric | value | criterion | status |
|---|---:|---|:---:|
| cluster-median of per-cluster median wall-clock | **0.301 s** | < 20 s | ✅ |
| max per-cluster obj std % | **0.16 %** | < 5 % | ✅ |
| feasibility | **40 / 40** | = 40 | ✅ |

### Termination causes

All 40 runs terminated via `no_improvement` (nbIterNonProd > nbIterNoImp).
No run hit the 60 s wall-clock cap.

## Interpretation

- **GA converges essentially deterministically on 25-station clusters.**
  Six of the eight clusters produce an identical objective across all
  five seeds (std = 0). The remaining two cluster show per-seed
  spread under 0.17 % — well inside the 5 % threshold.

- **Solve time is ~0.3 s / run.** Two orders of magnitude below the 20 s
  budget. At this latency, running 20 clusters in parallel for Stage B
  is trivially feasible; even serial execution would complete a full
  Paper 3 instance's Stage B in under 10 s.

- **Cluster-to-cluster objective magnitude varies by ~2× (620 → 1280).**
  This reflects heterogeneous EUDF demand across random station subsets,
  not algorithm behavior. Not a concern.

- **No route-feasibility failures.** Combined with D2's invariant checks
  (see `d2_diagnostics.csv`), this gives us confidence that the
  in-memory `Instance` ctor and cluster-slicing logic produce correct
  sub-problems.

## Next steps from here

- **W1 closure:** D2 report (depot handling diagnostic) is the only
  remaining W1 artifact; written alongside this one.
- **W2 impact:** The per-cluster latency budget can be tightened. If Stage
  B's parallel dispatch becomes a bottleneck, we can reduce `nbIterNoImp`
  or `gaTimeLimit` without visible quality loss at this scale. Decision
  deferred to W2 when we see full-pipeline timing.
- **Larger base instances:** On the research roadmap (W3+), generating an
  800-station instance would let us run the original 20-cluster plan and
  give stronger statistical power on cluster-shape variability. Not
  blocking for dissertation v1.

## Artifacts

| file | what |
|---|---|
| `d1_runner.cpp` | Driver source |
| `d1_cluster_samples.csv` | 8 × 25 = 200 rows, `(cluster_id, rank, global_station_id)` |
| `d1_results.csv` | 40 rows, one per run |
| `d2_diagnostics.csv` | 40 rows, one per run, 4 invariant columns |
| `../d2_depot_handling/report.md` | D2 diagnostic write-up |
