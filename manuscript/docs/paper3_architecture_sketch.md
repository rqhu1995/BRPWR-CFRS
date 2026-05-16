# Paper 3 Architecture Sketch: CFRS with EUDF + Dual Fleet

## 1. Paper 1 Codebase Summary (`BRPWR-HGSADC-SBC/`)

Paper 1's codebase is a self-contained C++20 project (~3,200 LOC in `Program/`) built with CMake. It implements HGSADC-SBC for the static BRP with broken bikes and on-site repairers.

**Structure:** A flat `Program/` directory holds all source: `main.cpp` (entry), `Genetic.cpp/h` (evolutionary loop), `Individual.cpp/h` (solution representation + evaluation), `LocalSearch.cpp/h` (9 neighborhood operators), `Population.cpp/h` (feasible/infeasible subpopulations with diversity control), `Instance.cpp/h` (data loading), `Params.cpp/h` (algorithm parameters), `Station.h`, and `RepositionScheme.h`. A `helpers/` subdirectory contains `Args.h/.cpp` (CLI parsing into a **global namespace**), `Utils.cpp`, `FileHelper.h`, and `cmdparser.hpp`. Test instances live in `Instances/{n}_{seed}/`.

**EUDF computation:** EUDF is entirely **precomputed offline** and loaded from per-station files. `dissat_table_i.txt` stores a 2D array indexed by `[p_usable][b_broken]` (dimensions `(C+1) x (C+1)`). `linear_diss_i.txt` stores the polyhedral approximation as CSV rows `p, b, alpha, beta, gamma, epsilon` — the supporting hyperplanes `EUDF(p,b) ~ alpha*p + beta*b + gamma`. Benefit-cost ratio tables (`BCRF_i.txt` for trucks, `BCRFR_i.txt` for repairers) are also precomputed per station. No LP or EUDF computation happens at runtime — `Instance::readDissatisTable()` loads these into `std::vector<vector<vector<double>>>`.

**HGSADC-SBC interface:** The solver is a standalone executable. `main.cpp` calls `Args::parseArgs()` → constructs `Instance` (loads from `../Instances/{n}_{seed}/`) → constructs `Params` → constructs `Genetic` → calls `genetic.run()` → returns the best `Individual`. An `Individual` contains `chromTRK` and `chromRPM` (route sequences as `vector<vector<int>>`), `repositionSchemeVectorTruck` and `repositionSchemeVectorRepairman` (detailed per-stop operations: load/unload quantities for trucks, repair quantities for repairers), and `EvalIndiv eval` (dissatisfaction, emissions, objective value). Solutions are saved to `../Solutions/{date}/`.

**Dual-fleet coordination:** Trucks and repairers are initialized and assigned independently within each `Individual`. `trkRouteInit()` and `rpmRouteInit()` build initial routes; `greedyAssignmentForTrucks()` and `greedyAssignmentForRepairman()` determine per-station operations along the routes. The two fleets share state through the `curUsable`/`curBroken` vectors — repairers convert broken → usable, trucks move bikes between stations and depot. This coordination is tightly coupled within `Individual::buildIndividual()`.

---

## 2. Paper 2 Codebase Summary (`BRP-Cluster/`)

Paper 2 implements a Cluster-First Route-Second framework as a hybrid C++20 / Python project. The C++ component is HGS-UC (the metaheuristic clustering solver); Python handles the exact MILP clustering, baselines, and the Stage B BRP solver.

**Pipeline:** The end-to-end flow is: `station_data.csv + duration_matrix.csv` → **Stage A clustering** (HGS-UC, MILP, or baselines) → export `metadata.json` + per-cluster CSVs → **Stage B BRP** (per-cluster Gurobi MILP, optionally in parallel via `ProcessPoolExecutor`) → aggregated results. HGS-UC is the main method; the MILP and baselines are comparators.

**HGS-UC (C++):** Clean modular architecture under `pipeline/clustering/hgs_uc/`. Core data structures in `include/core/` (`Station` with single inventory `x_current`/`x_star`, `Cluster` as a set of station IDs, `Transfer` as `{surplus, deficit, quantity}`, `Solution` as a vector of clusters). The evolutionary loop lives in `hgs/hgs_algorithm.cpp`: k-medoids++ initialization → population seeding → generations of (tournament selection → crossover → cluster-size repair → local search education → survivor selection) → diversification on stagnation. Six local search operators (LS1-LS6) in `hgs/operators.cpp` range from single-station relocate to pair-for-pair swap. Population diversity uses broken-pairs partition distance.

**ATS (Activated Transfer Selection):** Implemented in `evaluation/ats.cpp` + `ats_utils.cpp` (~870 lines). Phase 1: rank all surplus→deficit edges by first-marginal score `sigma_ij = (Delta_i^1 + Delta_j^1) / (2*t_load)`, greedily select mutually-exclusive pairs, check time-feasibility against MSS travel upper bound / gamma. Phase 2: residual flow matching using dynamic m-th marginal scoring via priority queue — captures one-to-many patterns with diminishing returns. The `EdgeScoreCache` (`edge_score_cache.hpp`) precomputes all first-marginal edge scores once at initialization, stores them in a 2D matrix for O(1) lookup by `(surplus_idx, deficit_idx)`, and supports binary file persistence.

**Clustering MILP (Python):** In `pipeline/clustering/milp/src/model_builder.py`. Decision variables: `z[i,v]` (assignment), `f[i,j,v]` (transfer flow), `a[i,v]` (activation), `s[v]` (travel time), `inv[i]` (final inventory), `g[i]` (final UDF). Objective: maximize total UDF reduction. UDF enters via supporting-hyperplane linearization of the convex UDF curve. Uses MSS-based travel time surrogate with big-M relaxation.

**BRP solver (Python/Gurobi):** Arc-indexed MILP with lazy DFJ subtour cuts in `pipeline/brp/brp_model.py`. `solve_all_clusters.py` reads `metadata.json`, constructs one BRP per cluster, solves sequentially or in parallel (`max_workers` processes), aggregates results.

---

## 3. Reuse / Modification Analysis

### Reusable as-is from Paper 2

| Component | Location | Why reusable |
|---|---|---|
| HGS evolutionary loop | `hgs/hgs_algorithm.cpp` | Operates on abstract clusterings; doesn't depend on station inventory model |
| Crossover operator | `hgs/hgs_utils.cpp` | Purely structural (inherit cluster memberships) |
| Population + diversity | `hgs/population.cpp` | Broken-pairs distance is inventory-agnostic |
| K-medoids initialization | `hgs/initialization.cpp` | Uses dissimilarity matrix; doesn't touch UDF/EUDF internals |
| Cluster-size repair | `hgs/hgs_utils.cpp` | Structural constraint enforcement |
| Export mechanism | `cluster_exporter.hpp`, `export_clusters.py` | Contract is metadata.json + CSVs — can be extended |
| Solve-all-clusters orchestration pattern | `pipeline/brp/solve_all_clusters.py` | The parallel-solve-and-aggregate pattern is reusable, but the inner solver changes |
| Build system / CMake structure | `cmake/` | Modular, can accommodate new source files |
| Config / INI loading | `problem/parameters.hpp` | Extendable for new parameters |

### Needs modification from Paper 2

| Component | Location | What changes |
|---|---|---|
| `Station` struct | `core/station.hpp` | `x_current: int` → `(p_usable: int, b_broken: int)`; `Surplus()`/`Deficit()` become multi-dimensional; new `StationStatus` categories needed |
| `Transfer` struct | `core/transfer.hpp` | Must encode transfer type: usable-transfer, broken-pickup, or swap. Currently only has `{surplus, deficit, quantity}` |
| UDF lookup function | `udf_at(station_id, inventory)` | → `eudf_at(station_id, p, b)` — signature change propagates to `ClusterEvaluator`, `ATS`, `EdgeScoreCache` |
| ATS scoring (Phase 1) | `evaluation/ats_utils.cpp:196+` | Single score formula → three formulas for three transfer types, each returning `DELTA_EUDF / time_cost` |
| ATS Phase 2 (residual flow) | `evaluation/ats_utils.cpp:385-586` | `MarginalCache` and `DynamicEdgePair` must handle three transfer types; priority queue mixes all three |
| `EdgeScoreCache` | `evaluation/edge_score_cache.hpp` | Currently stores surplus→deficit edges only. Needs additional edge types for broken-pickup and swap. Matrix structure may need to be redesigned or tripled |
| Dissimilarity matrix | `BikeClusteringProblem` | Bilateral transfer potential computation must use EUDF, not UDF |
| Local search evaluation | `hgs/operators.cpp` | Calls into `ClusterEvaluator` → flows through to E-ATS. Operator logic itself is structural, but the delta-evaluation path changes |
| Clustering MILP | `milp/src/model_builder.py` | `inv[i]` → `(p[i], b[i])`, UDF linearization → EUDF linearization (bivariate hyperplanes), new variable for broken-bike flows, repairer proxy constraints |

### Reusable as-is from Paper 1

| Component | Location | Why reusable |
|---|---|---|
| EUDF data files | `Instances/{n}_{seed}/dissat_table_i.txt`, `linear_diss_i.txt` | Precomputed per-station 2D EUDF tables + polyhedral coefficients |
| BCRF/BCRFR priority tables | `Instances/{n}_{seed}/BCRF_i.txt`, `BCRFR_i.txt` | Benefit-cost ratios for greedy heuristics |
| Station data format | `station_info_{n}.txt` | Already has `(capacity, curUsable, targetUsable, curBroken)` columns |
| EUDF offline computation scripts | *(presumably external to this repo)* | The pipeline that generates `dissat_table_i.txt` and `linear_diss_i.txt` |

### Needs modification from Paper 1 (for per-cluster routing)

| Component | Location | What changes |
|---|---|---|
| `Args` namespace (global state) | `helpers/Args.h/.cpp` | Must be eliminated or made instance-local. Cannot call HGSADC-SBC in parallel otherwise |
| `Instance` constructor | `Instance.cpp:11-13` | Hardcoded path `../Instances/{n}_{seed}/` must become configurable or accept in-memory data |
| Instance loading | `Instance.cpp` | Must support loading a subset of stations (cluster) with corresponding subset of travel-time matrix and dissatisfaction tables |
| Solution output | `FileHelper.h`, `Genetic.cpp` | Hardcoded `../Solutions/{date}/` path must be configurable; ideally return solution in-memory rather than writing files |
| `Params` constructor | `Params.cpp` | Currently depends on `Args::` globals; should accept all parameters directly (partly already does) |

---

## 4. Friction Points

### F1. Fundamental data model mismatch between Paper 1 and Paper 2

Paper 2's entire codebase is built around **univariate inventory** (`x_current`, a single int). Paper 1 models **bivariate state** (`usableBike`, `brokenBike`). This mismatch is not superficial — it permeates:
- `Station` struct (Paper 2: `Surplus() = max(0, x_current - x_star)`; Paper 1: surplus/deficit depend on both p and b relative to target)
- `Transfer` semantics (Paper 2: only surplus→deficit bike moves; Paper 1: also broken pickup, repair-swap)
- UDF function signature (Paper 2: `udf_at(id, inventory)` → scalar; Paper 1: `dissatTable[id][p][b]` → scalar from 2D lookup)
- Edge scoring (Paper 2: `Delta_i^1` is a 1D marginal; Paper 1: marginals are partial derivatives in 2D)

### F2. Paper 1's HGSADC-SBC has no programmatic API

The solver is a `main()` that reads files, runs the GA, and writes files. To call it as a per-cluster subroutine, you must either:
- **(a) Subprocess approach:** serialize each cluster to Paper 1's file format, invoke the binary, parse the output files. Simple but slow (process startup overhead per cluster, disk I/O).
- **(b) Library refactor:** strip out `main()`, `Args`, and hardcoded paths; expose a function like `SolveCluster(Instance&, Params&) → Individual`. Cleaner but requires significant refactoring of Paper 1's code.

### F3. Paper 1's global state prevents parallel execution

The `Args` namespace (`Args.h`) contains ~15 mutable global variables set once by `parseArgs()`. If two threads call HGSADC-SBC with different cluster parameters (different station counts, time budgets), they stomp on each other's `Args::nbStns`, `Args::timeBudget`, etc. `Params.ran` (the RNG `std::mt19937`) is also per-instance but not thread-safe if shared. **Both the subprocess and library approaches must address this.**

### F4. Time unit inconsistency

Paper 2: all operational times in **minutes** (duration matrices, time budgets, load times). Paper 1: travel times in **seconds** (`time_matrix_{n}.txt` contains values like `397.40`). A conversion layer is required at the Paper 1 ↔ Paper 2 boundary, and it must be applied consistently to travel times, load/unload times, repair times, and time budgets.

### F5. Station ID mapping

Paper 1 re-indexes stations to `1..N` internally (depot = 0), reading from `station_info_{n}.txt` which has original IDs in column 1. Paper 2's C++ code uses `index_id` (0-based, depot at 0, stations at 1..n) but also tracks `sys_id` (original string ID). When a cluster is extracted from Paper 2's representation and fed to Paper 1's solver, station IDs must be re-mapped to a compact `1..K` range (where K = cluster size), and the travel-time submatrix must be re-indexed accordingly.

### F6. EUDF data availability at clustering time

Paper 1's EUDF tables are precomputed per station and stored as files. Paper 2's clustering MILP and ATS need to query EUDF values during optimization. Options:
- Load all `dissat_table_i.txt` files into memory at startup (feasible: ~500 stations x ~30x30 doubles ≈ a few MB)
- Compute EUDF on-the-fly from the polyhedral approximation (cheaper but approximate)
For E-ATS, which needs millions of EUDF lookups, the full table in memory is likely necessary.

### F7. Per-cluster BRP solver replacement

Paper 2's Stage B calls a Gurobi-based arc-indexed MILP (`brp_model.py`). Paper 3 replaces this with Paper 1's HGSADC-SBC. The current invocation pattern in `solve_all_clusters.py` passes file paths (station CSV + duration CSV) and receives a dict of results. Replacing Gurobi with HGSADC-SBC means:
- Different input format (Paper 1 expects `station_info`, `time_matrix`, `dissat_table_i`, `BCRF_i`, `BCRFR_i` — 5+ files per cluster vs. 2 CSVs)
- Different output format (Paper 1 returns truck/repairer route sequences + repositioning schemes vs. Paper 2's `{udf_reduction, status, gap}`)
- Different solver parameters (Paper 1 needs `nbTrk`, `nbRpm`, `repairTime`, `vehicleCapacity` in addition to Paper 2's parameters)

### F8. Repairer-to-cluster assignment

The design calls for "repairers allocated to clusters proportionally to broken bike volume" as a post-hoc step. But Paper 1's HGSADC-SBC optimizes truck and repairer routes **jointly** — separating them is non-trivial. Questions:
- Is the number of repairers per cluster fixed before calling HGSADC-SBC, or does the solver decide?
- If a cluster has no broken bikes, does it get zero repairers? What if the "proportional" allocation gives fractional repairers?

### F9. Edge score cache redesign for E-ATS

The current `EdgeScoreCache` stores one edge per (surplus, deficit) pair with a single score. For E-ATS with three transfer types, the cache must store:
- Usable transfer edges (surplus_usable → deficit_usable)
- Broken pickup edges (station_with_broken → depot proxy)
- Swap edges (station_with_broken, same station, via repairer)

The broken-pickup and swap edges are fundamentally different — they involve a single station, not a pair. The 2D matrix structure (`edge_matrix_[surplus_idx][deficit_idx]`) doesn't naturally accommodate single-station operations. This may require a separate cache structure rather than extending the existing one.

---

## 5. Proposed Architecture Sketch

### Top-level approach: New project importing both codebases

Paper 3 should be a **new top-level project** (`paper3/` or `BRPWR-Cluster/`) that treats Paper 1 and Paper 2 as dependencies rather than forking Paper 2. Rationale:
- Paper 2's HGS-UC needs significant data-structure changes (univariate → bivariate). A fork would drift quickly from upstream.
- Paper 1's solver needs refactoring for library use. Vendoring it in allows controlled modifications without breaking Paper 1's standalone functionality.
- A new project with clear dependency boundaries makes it easier to attribute which code came from where (important for dissertation).

### Proposed directory structure

```
paper3/
├── pipeline/
│   ├── clustering/
│   │   ├── hgs_euc/               # HGS for EUDF-aware Clustering (extended HGS-UC)
│   │   │   ├── include/
│   │   │   │   ├── core/
│   │   │   │   │   ├── station.hpp        # Extended: (p_usable, b_broken, target, capacity)
│   │   │   │   │   ├── cluster.hpp        # Mostly unchanged from Paper 2
│   │   │   │   │   ├── transfer.hpp       # Extended: TransferType enum + fields for 3 types
│   │   │   │   │   └── solution.hpp       # Unchanged from Paper 2
│   │   │   │   ├── evaluation/
│   │   │   │   │   ├── eats.hpp           # E-ATS: extended ATS with 3 transfer types
│   │   │   │   │   ├── eats_utils.hpp     # E-ATS internal utilities
│   │   │   │   │   ├── edge_score_cache.hpp  # Redesigned for multi-type edges
│   │   │   │   │   ├── cluster_evaluator.hpp # Updated for EUDF
│   │   │   │   │   └── ...
│   │   │   │   ├── hgs/                   # Largely reused from Paper 2
│   │   │   │   │   ├── hgs_algorithm.hpp
│   │   │   │   │   ├── operators.hpp
│   │   │   │   │   ├── population.hpp
│   │   │   │   │   └── ...
│   │   │   │   └── problem/
│   │   │   │       ├── parameters.hpp     # Extended with repairer/broken-bike params
│   │   │   │       └── bike_clustering_problem.hpp  # Extended for bivariate data
│   │   │   ├── src/                       # Corresponding .cpp files
│   │   │   └── CMakeLists.txt
│   │   └── milp/                          # Extended clustering MILP (Python)
│   │       └── src/
│   │           ├── model_builder.py       # Bivariate (p,b), EUDF hyperplanes, repairer proxy
│   │           └── ...
│   ├── routing/
│   │   ├── hgsadc_sbc/                    # Refactored Paper 1 solver as a library
│   │   │   ├── include/
│   │   │   │   ├── solver.hpp             # Clean API: SolveCluster(config, stations, ...) → Solution
│   │   │   │   ├── instance.hpp           # Refactored: accepts in-memory data, no hardcoded paths
│   │   │   │   ├── params.hpp             # Refactored: no dependency on Args namespace
│   │   │   │   └── ...                    # Genetic, Individual, LocalSearch, Population — minimally modified
│   │   │   ├── src/
│   │   │   └── CMakeLists.txt
│   │   └── solve_all_clusters.py          # Adapted from Paper 2: invokes HGSADC-SBC per cluster
│   └── glue/
│       ├── eudf_loader.py                 # Loads/caches EUDF tables + polyhedral coefficients
│       ├── cluster_serializer.py          # Converts cluster → Paper 1 instance format
│       ├── result_aggregator.py           # Aggregates per-cluster HGSADC-SBC results
│       └── unit_converter.py              # Minutes ↔ seconds, ID re-mapping
├── data/                                  # Instances (EUDF tables, station data, travel times)
├── config/
├── experiments/
├── scripts/
├── results/
└── CMakeLists.txt                         # Top-level: builds hgs_euc + hgsadc_sbc library
```

### End-to-end pipeline

```
Instance data (stations with p, b, target, capacity + EUDF tables + travel times)
    │
    ▼
[Preprocessing]
  - Load EUDF tables into memory (all stations)
  - Compute polyhedral EUDF approximation coefficients (if not precomputed)
  - Symmetrize travel-time matrix
  - Classify stations: surplus-usable, deficit-usable, has-broken, balanced
  - Build composite dissimilarity matrix (travel time + bilateral EUDF potential)
  - Build E-ATS edge score cache (three edge types)
    │
    ▼
[Stage A: Clustering via HGS-EUC]
  - K-medoids++ initialization (reused from Paper 2)
  - Evolutionary loop (reused from Paper 2):
      - Crossover → cluster-size repair → E-ATS education → survivor selection
  - E-ATS evaluates each cluster: estimates EUDF reduction from all three transfer types
  - Post-hoc repairer allocation: assign repairers to clusters proportional to broken-bike volume
  - Export: metadata.json + per-cluster station files + per-cluster EUDF tables
    │
    ▼
[Stage B: Per-cluster routing via HGSADC-SBC (parallel)]
  - For each cluster (in parallel):
      - Serialize cluster to HGSADC-SBC instance format
      - Call refactored HGSADC-SBC with cluster-specific (n_trucks, n_repairers, time_budget)
      - Receive truck routes + repairer routes + per-station EUDF changes
  - Aggregate results across clusters
    │
    ▼
[Output]
  - Total EUDF reduction, per-cluster breakdowns
  - Route plans (truck + repairer) per cluster
  - CO₂ emissions (if retained as secondary objective)
```

### Key design decisions for the sketch

**EUDF tables:** Precomputed once per station and loaded into memory at startup. Both the clustering phase (E-ATS) and the routing phase (HGSADC-SBC) read from this shared data. The polyhedral approximation coefficients are used in the clustering MILP's linearization constraints; the full 2D tables are used by E-ATS and HGSADC-SBC for exact lookups.

**E-ATS location:** New files `eats.hpp/.cpp` and `eats_utils.hpp/.cpp` alongside (not replacing) the original ATS files. Rationale: E-ATS's three transfer types make the scoring logic fundamentally different from ATS's single-type design. Trying to extend ATS via inheritance or flags would create a brittle abstraction. Parallel files with a clear naming convention (`eats_*`) are clearer. The surrounding infrastructure (ClusterEvaluator, SolutionEvaluator) can be adapted with minimal changes since they just call into ATS and aggregate results.

**HGSADC-SBC as library:** The refactored solver exposes a C++ function (or a thin Python binding via pybind11/subprocess) that accepts an in-memory instance and returns a solution struct. No global state, no file I/O requirements. The `pipeline/glue/cluster_serializer.py` handles conversion between Paper 3's cluster representation and the solver's expected input format.

**Files in Paper 2 that stay untouched vs. need modification:**

| Paper 2 file | Status |
|---|---|
| `hgs/hgs_algorithm.cpp` | Mostly untouched (calls into evaluator interface) |
| `hgs/population.cpp` | Untouched |
| `hgs/initialization.cpp` | Untouched |
| `hgs/hgs_utils.cpp` (crossover) | Untouched |
| `hgs/operators.cpp` (LS1-LS6) | Untouched (structural operators, evaluation via evaluator interface) |
| `hgs/local_search_engine.cpp` | Untouched |
| `core/station.hpp` | **Modified** (bivariate inventory) |
| `core/transfer.hpp` | **Modified** (transfer type enum) |
| `core/cluster.hpp` | Untouched |
| `evaluation/ats.cpp`, `ats_utils.cpp` | **Replaced** by `eats.cpp`, `eats_utils.cpp` |
| `evaluation/edge_score_cache.hpp/.cpp` | **Modified** (multi-type edges) |
| `evaluation/cluster_evaluator.cpp` | **Modified** (calls E-ATS instead of ATS) |
| `evaluation/solution_evaluator.cpp` | Minor update (objective aggregation logic same) |
| `problem/bike_clustering_problem.cpp` | **Modified** (EUDF-aware preprocessing) |
| `problem/parameters.hpp` | **Extended** (repairer count, repair time, broken-bike params) |
| `milp/src/model_builder.py` | **Heavily modified** (bivariate formulation) |
| `brp/solve_all_clusters.py` | **Replaced** (invokes HGSADC-SBC instead of Gurobi) |
| `brp/brp_model.py` | **Not used** (replaced by Paper 1's solver) |

---

## 6. Open Questions and Concerns

### On the clustering phase

1. **How should "surplus" and "deficit" be defined in the bivariate setting?** In Paper 2, surplus = `max(0, x_current - x_star)` is unambiguous. In Paper 1's bivariate model, a station with `(p=15, b=8, target=20, capacity=27)` has a usable-deficit of 5 and 8 broken bikes. Is "surplus" defined purely on usable bikes relative to target, or does the presence of broken bikes also create a "surplus" (since removing broken bikes frees capacity for usable ones)? This definition cascades into how E-ATS classifies stations and computes marginals.

2. **How are E-ATS's three transfer types prioritized against each other?** The design says each type is scored uniformly by `DELTA_EUDF / DELTA_time`. But the time costs differ: a usable transfer involves two stations (travel + 2x load time), a broken pickup involves a station and the depot (travel + load), and a swap involves one station + repairer time. Are all three types mixed into a single priority queue in Phase 1, or is there an ordering (e.g., swaps first because they don't consume travel time)?

3. **Does E-ATS Phase 1 still enforce mutual exclusivity?** In Paper 2's ATS, each station participates in at most one transfer in Phase 1 (one surplus→deficit edge). With three transfer types, a station might benefit from both a usable transfer AND a broken pickup simultaneously (these are independent operations). Should mutual exclusivity be per-station or per-transfer-type?

4. **How does the broken-pickup transfer type work in E-ATS?** A broken pickup moves broken bikes from a station to the depot. But in Paper 2's ATS framework, transfers are between two cluster-member stations. The depot is not a cluster member. Is the depot implicitly part of every cluster? If so, how does this affect the MSS travel-time surrogate (which computes a spanning star over active cluster stations)?

5. **What does the polyhedral EUDF approximation look like for the clustering MILP?** Paper 1's `linear_diss_i.txt` has one set of coefficients `(alpha, beta, gamma)` per `(p, b)` point. For the clustering MILP's linearization, you need supporting hyperplanes of the *convex envelope* of EUDF, not point-specific tangent planes. Are the coefficients in `linear_diss_i.txt` actually the convex envelope hyperplanes, or are they local tangent approximations? This matters for the MILP correctness.

6. **How does the repairer proxy work in the clustering MILP?** The design says "repairers are handled via a lightweight proxy — post-hoc allocated proportionally to broken bike volume." But the clustering MILP optimizes transfer flows to maximize EUDF reduction. If the MILP doesn't model repair operations, it can't account for the EUDF benefit of repairing broken bikes. Should the MILP include a simplified repair variable (e.g., `r[i,v]` = bikes repaired at station i in cluster v) even if repairer routing is deferred?

7. **How should the dissimilarity matrix incorporate broken bikes?** Paper 2 computes bilateral transfer potential as `UDF_reduction(transfer min(surplus_i, deficit_j) bikes from i to j)`. In the bivariate setting, bilateral potential must account for all three transfer types between stations i and j. What's the right composite score — sum of all possible EUDF improvements, or the maximum single-type improvement?

### On the routing phase (HGSADC-SBC integration)

8. **Should HGSADC-SBC be refactored into a library or invoked as a subprocess?** Library approach is cleaner but requires significant refactoring (removing global `Args`, parameterizing file paths, returning in-memory results). Subprocess approach is simpler but has overhead (serialize cluster to files, spawn process, parse output files). For clusters of 15-30 stations running in parallel, which overhead dominates — the per-process startup cost or the refactoring effort?

9. **If using the subprocess approach, how many files must be generated per cluster?** Each cluster needs: `station_info_{K}.txt`, `time_matrix_{K}.txt`, and per-station files `dissat_table_i.txt`, `BCRF_i.txt`, `BCRFR_i.txt` for every station in the cluster. For a 30-station cluster, that's 2 + 3×30 = 92 files. With 20 clusters in parallel, that's 1,840 temporary files. Is this acceptable, or does it argue for the library approach?

10. **Paper 1's `Individual` constructor calls `trkRouteInit()` and `rpmRouteInit()` which iterate over ALL stations to build initial routes.** For a cluster of K stations (where K << N), does the initialization logic correctly handle a small, compact instance? Or does it assume the instance has "enough" stations for certain heuristics (e.g., the greedy assignment fills routes until time budget is exhausted — does this still work well when there are only 10-15 stations)?

11. **How are truck and repairer counts determined per cluster?** Total trucks and repairers are instance-level resources. If the instance has 5 trucks and 3 repairers across 20 clusters, each cluster gets... 1 truck? The design mentions repairers allocated proportionally to broken bike volume, but what about trucks? Is it always 1 truck per cluster (matching Paper 2's single-vehicle BRP), or can a cluster get multiple trucks if it's large/important?

12. **Paper 1's time budget is currently set globally based on station count.** In `Args.cpp`, the default time budget depends on `nbStns`. For a per-cluster call, should the time budget be the cluster's share of the global budget, the full global budget (since clusters operate in parallel), or a cluster-specific budget determined during the clustering phase?

13. **Does HGSADC-SBC's evaluation correctly handle the cluster's "depot" vs. the global depot?** Paper 1 assumes depot is node 0 in the travel-time matrix. When a cluster is extracted, does the depot need to be included in the cluster's travel submatrix? (Almost certainly yes — trucks/repairers start and end at the depot.) Is the depot always the same physical location regardless of cluster?

### On E-ATS design

14. **How should the `EdgeScoreCache` be restructured for three transfer types?** Current structure: 2D matrix `[surplus_idx][deficit_idx]`. For broken-pickup edges, there's no "deficit" station — it's `station → depot`. For swap edges, source and target are the same station. Options:
    - Three separate caches (one per type, different structures)
    - One unified cache with a type tag per edge
    - Keep the 2D matrix for usable transfers, add 1D arrays for pickup and swap scores
    Which minimizes memory while preserving O(1) lookup?

15. **How does the MSS travel-time surrogate change with three transfer types?** Currently, ATS computes an upper bound based on a maximum spanning star over activated stations. Broken-pickup edges require a depot visit (station → depot → station routing). Swap edges don't require inter-station travel (repairer works at the station). How should the travel estimator account for mixed-type operations in a single cluster tour?

16. **Can E-ATS's Phase 2 residual flow handle mixed transfer types?** Phase 2 currently uses a priority queue of `DynamicEdgePair` with lazy re-evaluation of marginal UDF gains. If usable transfers, broken pickups, and swaps all compete in the same queue, the "diminishing returns" interaction becomes complex: a swap at station i changes i's `(p, b)` state, which changes the marginal value of a usable transfer involving i. Is the lazy evaluation pattern still valid, or does it need eager re-evaluation after each acceptance?

### On overall architecture

17. **Should Paper 3 use Paper 1's instance format or Paper 2's?** Paper 1 uses per-station files (`dissat_table_i.txt`) in a rigid directory structure. Paper 2 uses columnar CSVs (`station_data.csv` with UDF columns). For Paper 3 with bivariate EUDF, Paper 1's per-station 2D table format seems more natural. But Paper 2's CSV-based pipeline is more ergonomic for Python orchestration. Decision: adopt Paper 1's table format for EUDF data + Paper 2's CSV format for station metadata?

18. **Where should the EUDF precomputation pipeline live?** The offline computation that generates `dissat_table_i.txt` and `linear_diss_i.txt` from raw demand data is not in either codebase (or at least not prominently). For Paper 3, this pipeline needs to exist and be reproducible. Is there an external script/notebook that generates these files? If so, should Paper 3 vendor it?

19. **How does CO₂ emission enter the picture?** Paper 1 has emissions as a secondary objective (weighted sum with dissatisfaction). Paper 2 doesn't model emissions at all. Does Paper 3 retain the bi-objective (EUDF + CO₂), or is it purely EUDF-minimizing? If bi-objective, does the clustering phase need to consider emissions too, or only the routing phase?

20. **Is Paper 2's clustering MILP actually needed for Paper 3?** Paper 2 uses the MILP for benchmarking HGS-UC on small instances. If Paper 3's experiments are at city scale (200+ stations), the bivariate MILP will be even harder to solve than Paper 2's univariate one. Is it worth extending the MILP formulation, or should Paper 3 drop it and focus on HGS-EUC + baselines?

21. **What about the `BRPWR-Gurobi/` codebase in this directory?** This appears to be the exact Gurobi formulation for Paper 1's problem (time-indexed MILP for the BRP with repairers). Should this serve as the per-cluster routing solver for small clusters (where Gurobi can solve optimally), with HGSADC-SBC as the fallback for larger clusters? Or is it strictly HGSADC-SBC everywhere?

22. **How will Paper 3 handle instances that don't have precomputed EUDF tables?** Paper 1's instances come with pre-generated `dissat_table_i.txt` files. If Paper 3 needs to run on new city-scale instances, there needs to be a pipeline to generate these tables from raw station demand profiles. Is this pipeline available, and what are its inputs (historical demand distributions, Poisson rates, etc.)?

23. **Does the "proportional repairer allocation" interact badly with the clustering objective?** If E-ATS assumes a certain level of repair activity when computing EUDF gains (to account for swap operations), but the actual repairer allocation happens post-hoc and might differ from what E-ATS assumed, the clustering objective becomes an unreliable proxy. Should E-ATS receive a "repairer budget" per cluster as input, or should it compute an optimistic bound assuming unlimited repair capacity?

24. **What's the algorithm time limit budget for Paper 3?** Paper 1 defaults to 7200s for HGSADC-SBC. Paper 2 presumably has its own HGS time limit. For Paper 3, the total budget must be split between Stage A (clustering) and Stage B (K parallel routing solves). If Stage B runs K instances of HGSADC-SBC in parallel, each with a 600s limit, that's 600s wall-clock for Stage B. How much time is allocated to Stage A?

25. **Will the experiments compare Paper 3 against Paper 1 (no clustering) on the same instances?** If so, Paper 1's instances need to be solvable by both the standalone HGSADC-SBC (whole instance) and the CFRS pipeline (clustered). This requires that Paper 3's input format is a strict superset of Paper 1's, or that a converter exists.
