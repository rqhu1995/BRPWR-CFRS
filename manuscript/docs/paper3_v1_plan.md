# Paper 3 v1 Plan (Post Design-Decision Freeze)

**Date:** 2026-04-20 (revised 2026-04-21: U1/D4 answered by Kaspi 2017)  
**Based on:** `design-decision.md` (v1 freeze, 2026-04-15) + `paper3_architecture_sketch.md` (v0 exploration, 2026-04-15) + Kaspi et al. (2017)  
**Scope:** Architecture updates, W1 implementation checklist, Part D experiment plans, remaining open questions.

---

## Part 1 — Architecture Sketch Updates (v0 → v1)

The v0 sketch remains valid as a reference. The following are the diffs.

### 1.1 Decisions on Q7 and Q18 (engineering calls)

**Q7 — Dissimilarity matrix for bivariate state.**  
Keep Paper 2's structural formula unchanged:
```
D_ij = alpha * T_norm + (1 - alpha) * (1 - P_norm)
```
Redefine `P_ij` as the **bilateral EUDF reduction from a usable-only transfer** between stations `i` and `j` — i.e., the EUDF drop from moving `min(usable_surplus_i, usable_deficit_j)` usable bikes from `i` to `j`.

**Rationale:** Dissimilarity measures pair-level benefit of co-clustering. Among the three E-ATS transfer types, only usable transfers are pair-level — broken pickups are station-to-depot, and swaps are single-station. Broken-bike intensity and swap opportunities enter the clustering score through E-ATS evaluation at the cluster level (not through pairwise dissimilarity), and through post-hoc repairer allocation. This preserves Paper 2's dissimilarity-matrix design exactly, with only the UDF→EUDF swap in the potential computation.

**Q18 — EUDF precomputation pipeline location.**  
Create `paper3/data/preprocessing/` as a standalone Python module. Contains:
- The linearization LP (Paper 1 Appendix A) that fits hyperplanes `alpha·p + beta·b + gamma` to raw EUDF values.
- The script that writes `dissat_table_i.txt` and `linear_diss_i.txt`.
- A thin CLI so the pipeline is reproducible per-instance.

**Rationale:** Paper 3 only consumes existing Paper 1 instances (A7), so this pipeline does not run on the critical path for experiments. But it must be vendored in the repo for reproducibility, dissertation traceability, and the case where a reviewer asks for a new instance. `data/preprocessing/` isolates it from the runtime path.

### 1.2 E-ATS design (replaces the v0 "ATS generalization" sketch)

The evaluation chain changes in three specific places. Everything else in HGS-EUC is untouched.

**EdgeScoreCache (3 parallel caches, per B5):**
- `usable_scores[surplus_idx][deficit_idx]` — existing 2D matrix, reused as-is with EUDF-based first-marginal scoring.
- `broken_pickup_scores[station_idx]` — new 1D array, first-marginal EUDF gain from removing one broken bike (score = ΔEUDF / t_load).
- `swap_scores[station_idx]` — new 1D array, first-marginal EUDF gain from converting one broken → usable (score = ΔEUDF / repair_time).

**Cluster time formula (per B3, replaces Paper 2's MSS-only time bound):**
```
cluster_time = MSS_time + depot_penalty + repair_time
```
- `MSS_time`: Paper 2's max-spanning star over **{usable-transfer endpoints} ∪ {broken-pickup sources}**. Swap-only stations excluded.
- `depot_penalty = max(0, ⌈V_broken / truck_capacity⌉ − 1) × max_depot_round_trip`, where `V_broken` is the running sum of broken bikes activated for pickup, and `max_depot_round_trip` is the farthest depot round trip over current active stations.
- `repair_time`: independent repairer budget, does not compete with truck time.

Each of the three terms is **recomputed incrementally** each time E-ATS accepts a transfer, so time-feasibility is checked against the up-to-date cluster time.

**Two-phase E-ATS (per B4):**
- **Phase 1**: single unified priority queue over all three transfer types, sorted by `ΔEUDF / Δtime`. Per-type mutual exclusivity (one usable, one broken-pickup, one swap allowed per station simultaneously).
- **Phase 2**: dynamic m-th marginal rescoring on residual capacity, lazy re-evaluation with priority queue (same structural pattern as Paper 2's Phase 2, extended to handle bivariate state updates from swap operations).

No BCRF inside E-ATS (per B4). BCRF-style prioritization is left to Stage B's HGSADC-SBC.

### 1.3 Pipeline diagram (v1)

```
Instance data (stations with (p, b, target, capacity) + EUDF tables + travel times)
    │
    ▼
[Preprocessing — one-time per instance]
  - Load all EUDF tables (dissat_table_i.txt) into memory
  - Load polyhedral EUDF coefficients (linear_diss_i.txt)
  - Symmetrize travel-time matrix (max over two directions)
  - Build dissimilarity matrix: alpha * T_norm + (1 - alpha) * (1 - P_norm_usable)
  - Build three edge-score caches (usable 2D + broken-pickup 1D + swap 1D)
    │
    ▼
[Stage A — HGS-EUC clustering, 7200 s budget]
  Reused from Paper 2:
    - K-medoids++ init, crossover, cluster-size repair, population/diversity,
      local search operators LS1-LS6, diversification
  New in Paper 3:
    - E-ATS evaluates each cluster with three transfer types
    - cluster_time = MSS + depot_penalty + repair_time
    - Objective = sum of cluster EUDF drops (CO₂ not optimized here)
  Post-processing:
    - Proportional repairer allocation by cluster broken-bike volume
    - Export: metadata.json + per-cluster station CSVs + per-cluster duration CSVs
    │
    ▼
[Stage B — per-cluster HGSADC-SBC, parallel]
  Up to 20 workers (ProcessPoolExecutor). Each worker:
    - Unit-converts (min → sec) and re-indexes station IDs to 1..K
    - Builds an in-memory HGSADC-SBC instance (refactored library API)
    - Calls Solve(instance, params) → returns Individual
    - Per-cluster budget: 7200 s solver time, 1 truck, N_i repairers, global time budget
    - HGSADC-SBC optimizes EUDF + CO₂ weighted objective (Paper 1 original)
    │
    ▼
[Aggregation]
  - Total EUDF reduction, per-cluster breakdown
  - Truck + repairer routes per cluster
  - Total CO₂ (reporting metric)
  - Proxy-vs-actual time gap (diagnostic for C4)
```

### 1.4 Friction points — v0 → v1 status

| v0 friction | v1 status |
|---|---|
| F1. Univariate vs bivariate data model | **Still fundamental.** Resolved by planned modifications (see Part 2, Tier 2). |
| F2. Paper 1 no programmatic API | **Resolved by A8 library decision.** Work item T1.3. |
| F3. Paper 1 global Args state | **Resolved by A8 library decision.** Work item T1.1. |
| F4. Time units (min vs sec) | **Encapsulated in glue layer** (`unit_converter`). Not a research friction, just engineering. |
| F5. Station ID mapping | **Encapsulated in glue layer** (`cluster_serializer`). |
| F6. EUDF data availability at clustering | **Resolved: load all tables into memory at startup.** |
| F7. Per-cluster BRP solver replacement | **Resolved by A8.** `solve_all_clusters.py` dispatch pattern reused; solver swapped. |
| F8. Repairer-to-cluster assignment | **Resolved by B7 post-hoc proportional allocation.** Known gap (C3). |
| F9. Edge cache redesign for 3 types | **Resolved by B5: three parallel caches.** |

**Remaining research frictions** (i.e., where v1 design makes simplifying assumptions that Stage B and W3-W4 experiments must absorb): C1, C3, C4, C5, C6. These are documented as limitations, not blockers.

### 1.5 Reuse/modification — final v1 picture

Unchanged from v0 except for the following entries:

| Component | v1 status | Notes |
|---|---|---|
| `evaluation/ats.*` | **Parallel files** `evaluation/eats.*` | Do not replace; keep both for regression testing (D3) |
| `EdgeScoreCache` | **Extended with 2 extra 1D arrays** | Existing 2D matrix unchanged |
| `core/transfer.hpp` | **Add `TransferType` enum** | Backward-compatible extension |
| `problem/bike_clustering_problem.cpp` | **Dissimilarity uses usable-only EUDF bilateral** | Q7 decision |
| Paper 1 `Args` + hardcoded paths | **Library refactor** | Tier 1 work |
| Stage B routing (`brp_model.py`) | **Not used** | Replaced by HGSADC-SBC library call |
| Clustering MILP | **Extended** (A3) | Scope limited to 50-100 station instances |
| `BRPWR-Gurobi/` | **Vendored as exact baseline** | ≤50 stations only |

---

## Part 2 — W1 Implementation Checklist

W1 = first week after the architecture is frozen. Goal: de-risk HGSADC-SBC library refactoring + complete the two W1 validation experiments (D1, D2). E-ATS and bivariate data structures are W2+. (D4 is settled by Kaspi 2017; see Part 3.)

Ordering is by dependency, not strict chronological order. Items with `⊕` can run in parallel with library refactoring.

### Tier 0 — Prerequisites (0.5 day, parallel)

| # | Task | Files |
|---|---|---|
| T0.1 | Create `paper3/` top-level directory; set up CMake superbuild, Python env, `config/`, `data/`, `experiments/`, `results/`, `scripts/` | New: `paper3/CMakeLists.txt`, `paper3/pyproject.toml` or `requirements.txt`, `paper3/.gitignore` |
| T0.2 | Vendor Paper 1 (`BRPWR-HGSADC-SBC/Program/`) into `paper3/pipeline/routing/hgsadc_sbc/` as a dedicated CMake subdirectory | Copy Paper 1 sources; add new `CMakeLists.txt` for library target |
| T0.3 | Vendor Paper 2's HGS-UC into `paper3/pipeline/clustering/hgs_euc/` (unchanged at first; modifications happen in W2) | Copy Paper 2 sources; update paths |

### Tier 1 — HGSADC-SBC library refactoring (4-6 days, **critical path**)

This is W1's primary deliverable. Each sub-task is scoped so one can be completed and tested in isolation. Effort estimates assume one developer familiar with Paper 1's code.

| # | Task | Effort | Files to modify |
|---|---|---|---|
| T1.1 | **Remove `Args` namespace.** Delete `Args.h`/`Args.cpp`. Introduce a plain `struct SolverConfig` (header-only) carrying the ~17 parameters. `main.cpp` parses CLI into `SolverConfig`; library callers fill `SolverConfig` directly. | 1 day | Delete `helpers/Args.h`, `helpers/Args.cpp`. Modify `main.cpp` (lines 10-37). Add new `include/solver_config.hpp`. |
| T1.2 | **Parameterize instance path.** `Instance` constructor takes an explicit `std::string instance_dir` instead of computing `"../Instances/" + ...`. Keep the filename convention (`time_matrix_N.txt`, `dissat_table_i.txt`, etc.) unchanged. | 0.5 day | `Instance.cpp` (lines 11-23). |
| T1.3 | **Add in-memory Instance constructor.** Overload `Instance` to accept an already-populated `dist_mtx`, `networkInfo`, `dissatTable`, `priorityTable`, `priorityTableR` directly — skipping file I/O entirely. This is what the glue layer will use. | 0.5 day | `Instance.h`, `Instance.cpp`. |
| T1.4 | **Add library API wrapper.** Create `include/hgsadc_sbc.hpp` with a single free function `Individual Solve(const Instance&, const SolverConfig&)`. The function mirrors current `main.cpp` lines 13-22 but without file I/O and without touching any globals. | 0.5 day | New: `hgsadc_sbc.hpp`, `hgsadc_sbc.cpp`. Modify `main.cpp` to call into this wrapper. |
| T1.5 | **Parameterize solution output.** `FileHelper::saveResult` becomes opt-in (CLI still writes; library callers receive the `Individual` and decide what to do). Remove dependence on `../Solutions/<date>/` from the library path. | 0.5 day | `FileHelper.h`, `Genetic.cpp` (wherever `saveResult` is called). |
| T1.6 | **Thread-local RNG verification.** Verify `Params::ran` (`std::mt19937`) is fully encapsulated per `Params` instance. Check any static/global random usage in `Genetic.cpp`, `LocalSearch.cpp`, `Population.cpp`. Seed explicitly from `SolverConfig::seed` (new field). | 1 day | `Params.h`, `Params.cpp`, plus verification across `Genetic`, `LocalSearch`, `Population`. |
| T1.7 | **Station-subset instance validation.** Load a cluster subset of a Paper 1 instance via the in-memory constructor and confirm `Individual::buildIndividual`, `greedyAssignmentForTrucks`, `greedyAssignmentForRepairman` do not assume full-instance invariants (e.g., station IDs being contiguous 1..N relative to the global network). | 1 day | Read-through + targeted tests. Any 1..N iteration that assumes "N = total stations" rather than "N = cluster size" must be fixed. |
| T1.8 | **CMake library target.** Expose `hgsadc_sbc` as both a shared/static library target and the CLI executable in `CMakeLists.txt`. | 0.5 day | `pipeline/routing/hgsadc_sbc/CMakeLists.txt`. |
| T1.9 | **Smoke test: library call on a full Paper 1 instance.** Construct Instance from disk, call `Solve`, confirm output matches the CLI's result on the same instance (within RNG noise bounds using the same seed). | 0.5 day | New: `paper3/tests/hgsadc_sbc_smoke.cpp` or equivalent Python harness. |

**Total Tier 1 effort: 5-6 days.** This is the W1 bottleneck.

**Risk callouts for Tier 1:**
- **T1.7 is the highest-risk item.** Paper 1's `trkRouteInit` and `rpmRouteInit` iterate `1..nbClients` and assume `dissatTable[i]` is valid for every `i`. If a cluster's station indexing is 1..K (compact) vs. Paper 1 expecting a particular layout, subtle bugs can appear only under specific cluster shapes. D1 experiment is the gate that confirms correctness.
- **T1.1 removal of Args** touches ~17 variables. Use compiler errors as a checklist: delete `Args.h`, attempt to build, fix each error. Low intellectual risk, moderate tedium.

### Tier 2 — Glue layer scaffolding (1.5 days, parallel ⊕ with Tier 1)

These can proceed on stubs while Tier 1 finalizes the library API.

| # | Task | Files (new) |
|---|---|---|
| T2.1 | **EUDF loader.** Python module that loads all per-station `dissat_table_i.txt` + `linear_diss_i.txt` + `BCRF*.txt` into NumPy arrays, memoized. | `paper3/pipeline/glue/eudf_loader.py` |
| T2.2 | **Unit converter.** Single module handling min↔sec conversions for time data. Enforced at the clustering-output → HGSADC-SBC-input boundary. | `paper3/pipeline/glue/unit_converter.py` |
| T2.3 | **Cluster serializer stub.** Signature-only for now: takes a cluster (station subset + sub-matrix) and produces the in-memory instance struct needed by T1.3's new constructor. Actual implementation deferred to W2 after E-ATS lands. | `paper3/pipeline/glue/cluster_serializer.py` |

### Tier 3 — Project skeleton for downstream work (0.5 day, parallel ⊕)

| # | Task | Files |
|---|---|---|
| T3.1 | Create empty headers for `eats.hpp`, `eats_utils.hpp` in `hgs_euc/include/evaluation/`. Placeholder `SelectActivatedTransfersExtended(...)`. | Do not implement in W1. |
| T3.2 | Create `paper3/experiments/validation/` with empty directories for D1-D3 output. | Matching `results/` directories. |

### W1 output at end-of-week

1. `paper3/` repo compiles: HGSADC-SBC library target + CLI executable.
2. Library passes smoke test on a full Paper 1 instance (T1.9).
3. D1, D2 experiments run and reports filed (see Part 3).
4. Glue layer stubs compile/import; full implementation is W2 scope.

---

## Part 3 — Part D Validation Experiments (W1 Scope: D1, D2; D4 settled by literature)

D3 is a W2 task (requires E-ATS implementation); D4 is answered in the literature and no longer executed. The D4 section is retained below as provenance.

### D1 — HGSADC-SBC stability on small clusters

**Goal:** Confirm HGSADC-SBC produces stable, fast solutions when invoked on 40-station subsets (the regime per-cluster calls will live in).

**Prerequisite:** T1.9 complete (library smoke-tested on full instance).

**Setup:**
- Base instance: Paper 1's 200-station NYC instance (or the largest available with matching preprocessed EUDF tables).
- Fix a random seed for the cluster sampler (reproducibility). Sample 20 disjoint cluster candidates:
  - Each is 40 stations drawn uniformly without replacement from the non-depot stations.
  - Include the depot (index 0) in every cluster's travel sub-matrix.
- For each cluster: extract the 40×40 sub-time-matrix (plus depot row/column) + per-station EUDF tables + BCRF/BCRFR tables.
- Fix per-cluster parameters: 1 truck, 1 repairer, vehicle capacity 25, repair time 300 s, loading time 60 s, time budget 3600 s.
- For each cluster: run HGSADC-SBC library call with a 60-second wall-clock limit, 5 different RNG seeds → 20 × 5 = 100 runs.

**Measurements recorded per run:**
- Total wall-clock solve time.
- Final objective value (EUDF + CO₂ weighted).
- Was time limit hit? (i.e., did GA terminate on no-improvement or on timeout?)
- Route feasibility check (all routes start/end at depot 0; no capacity violations).

**Pass criteria (per B design doc D1):**
- Across 20 clusters, the median solve time < 20 s.
- Within each cluster, objective std across 5 seeds < 5 % of mean objective.
- Route feasibility: 100 % of runs produce valid routes.

**Output:** `paper3/experiments/validation/d1_small_cluster_stability/report.md` with summary table (per-cluster median time, objective std, feasibility count) + raw results CSV.

**Failure handling:** If solve time medians > 20 s, W2 must add a `max_iter_no_improvement` cap tuned for small clusters. If objective std > 5 %, investigate whether the GA's diversification logic is mis-calibrated for small populations (Paper 1's `mu=25, lambda=40` may be too large for n=40).

### D2 — Depot handling in cluster context

**Goal:** Confirm HGSADC-SBC treats the cluster's depot correctly when the cluster is a subset of a larger network.

**Setup:** Reuse D1's 20 cluster samples. No additional runs needed — D2 is a diagnostic on D1 outputs.

**Checks:**
1. **Input matrix structure.** For each cluster, assert the in-memory `dist_mtx` is `(K+1) × (K+1)` (41×41 for K=40), with row/column 0 being depot-to-station distances.
2. **Route start/end.** For each route in both `chromTRK` and `chromRPM`, assert the first and last elements are 0 (depot). Paper 1 doesn't explicitly encode depot in the chromosome (it's implicit), so verify via `repositionSchemeVectorTruck[r][0].station == 0` and `repositionSchemeVectorTruck[r][last].station == 0`.
3. **No station-ID aliasing.** For each cluster, confirm no internal index in the solution falls outside `[0, K]`.
4. **EUDF at depot.** Confirm depot's EUDF contribution is 0 in the evaluation — paper 1 uses `INT_MAX` capacity at depot; any dissat-table lookup for station 0 must be guarded.

**Pass criterion:** All 100 D1 runs pass all four checks with zero violations.

**Output:** `paper3/experiments/validation/d2_depot_handling/report.md` — pass/fail per check + any edge-case failures for follow-up.

**Failure handling:** If any check fails, fix in Tier 1 (T1.7 is the most likely culprit) before committing W1.

### D4 — Polyhedral EUDF coefficient property (**settled by literature, experiment canceled**)

**Status (updated 2026-04-21):** U1 is answered. `linear_diss_i.txt` stores supporting hyperplanes of EUDF's convex lower envelope. **D4 experiment is not needed.**

**Provenance:** Kaspi et al. (2017), "Bike sharing systems: User dissatisfaction in the presence of unusable bicycles", §3–§4. Direct evidence:
- **Theorem 3 + Corollary 2:** Under Assumption 1 (`φ = 0`), EUDF is M♮-convex and thus convex-extensible.
- **LP constraints (4) and (6):** `α·I₀ + β·B₀ + γ ≤ F(I₀, B₀)` for all integer points in `θ` — each fitted plane is forced to be an **under-estimator** of EUDF.
- **LP objective (5) + constraints (7), (9):** minimize `s ≥ 0`, where `s = F(Ĩ₀, B̃₀) - (α·Ĩ₀ + β·B̃₀ + γ)`, strictly keeping the plane below EUDF.
- **Equation (3):** reconstruction `f̌(I, B) = max over all planes` — max of affine functions is convex; the constructed function is the convex lower envelope.
- **Table 5:** `gap = 0` at the vast majority of stations; even for `φ ≤ 5%` (which breaks Assumption 1), relative gap is typically < 0.0002. Kaspi: "for any practical purpose, the convex polyhedral function can be considered as an exact description."

The user confirms Paper 1's `linear_diss_i.txt` was generated from this LP, not from any other approximation.

**Downstream impact:**
- Tier 6 (W2+) clustering MILP can use **hyperplane constraints directly**:
  ```
  z_i ≥ α_k·p_i + β_k·b_i + γ_k     ∀ plane k ∈ {1, ..., K_i}
  minimize sum(z_i)
  ```
  At the minimizer, `z_i = max_k(...)` holds automatically. Linear constraints, no SOS2 needed.
- **No grid-based SOS2 fallback required.**
- W1 gains back ~1 day; reallocate to T1.7 (station-subset invariants, highest-risk item in Tier 1).

### D3 — placeholder (W2 task)

After E-ATS is prototyped in W2, run on Paper 2's original 50-station instance with `broken_bike = 0` forced. Compare E-ATS activated transfer set and cluster objective to Paper 2's ATS. **Pass criterion:** exact activated-transfer match (or numerically equivalent) and objective within 0.1 %.

If match fails, switch Phase 2 to eager re-evaluation (per C5).

---

## Part 4 — Remaining Unresolved Questions (4)

After the v1 freeze, these 4 items are all **answerable only by running experiments** — no more armchair deliberation will help.

> **History:** Original U1 (polyhedral EUDF coefficient semantics) was resolved on 2026-04-21 by the LP formulation in Kaspi et al. (2017) — `linear_diss_i.txt` is the convex lower envelope. See the D4 section in Part 3. The numbering below is preserved; U1 is skipped.

### U2. HGSADC-SBC stability on small clusters (Q10 / D1)

Median 40-station solve time and across-seed objective variance are unknown. If the GA is mis-tuned for small clusters, per-cluster parameters need adjustment (likely `mu`, `lambda`, `nbIterNoImp`). **Gate:** D1 experiment (W1). **Downstream impact:** per-cluster solver config in Stage B.

### U3. E-ATS Phase 2 lazy re-evaluation correctness under mixed transfer types (C5 / D3)

Whether swap-induced `(p, b)` changes break Paper 2's lazy re-evaluation pattern is unverified. Fall-back is eager re-evaluation, which is slower but obviously correct. **Gate:** D3 experiment (W2, after E-ATS is coded). **Downstream impact:** Phase 2 implementation choice and HGS-EUC generation wall-clock time.

### U4. Magnitude of post-hoc repairer allocation's suboptimality (C3)

Proportional-to-broken-volume allocation is a heuristic; its gap vs. a joint optimization (which we are not building) is unknown. The dissertation's "limitations" section needs a quantitative characterization. **Gate:** W3-W4 experiments comparing Paper 3 vs Paper 1 holistic on instances designed to stress the heuristic (broken-bike distribution uncorrelated with station demand intensity). **Downstream impact:** dissertation framing, not implementation.

### U5. Cluster-time proxy vs. real routing-time gap (C4)

`MSS + depot_penalty + repair_time` is a principled proxy, not a strict upper bound. The frequency and magnitude of per-cluster feasibility mismatches is unknown. **Gate:** W3-W4 experiments, by logging per-cluster (proxy time, HGSADC-SBC actual time) pairs across all Stage A runs. **Downstream impact:** dissertation "limitations + future work" — and, if the gap is very large, a W5+ tighter proxy (out of scope for Paper 3).

---

## Summary

- **Architecture v1** is frozen. v0 sketch stands as the reference; this document is the delta.
- **W1** is primarily HGSADC-SBC library refactoring (5-6 days) + D1/D2 experiments. Deliverables are concrete: a working library, a passing smoke test, two experiment reports.
- **4 questions remain unresolved** — all answerable only by running experiments (W1, W2, or W3-W4). The original U1 (polyhedral coefficient semantics) was resolved by Kaspi 2017.
- Most of the v0 friction points have been resolved by the design decisions. The ones that remain (C1, C3, C4, C5, C6) are documented limitations, not blockers.
- **Q7 decision:** keep Paper 2's dissimilarity formula; redefine `P_ij` as usable-only EUDF bilateral reduction.
- **Q18 decision:** EUDF precomputation pipeline lives in `paper3/data/preprocessing/` as a vendored Python module — off the runtime critical path but reproducible.
