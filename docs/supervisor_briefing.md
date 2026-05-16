# Paper 3 Briefing

## Three-paper overview

```mermaid
flowchart LR
    P1["<b>Paper 1</b><br/>BRP with broken bikes<br/>+ on-site repairers<br/>Time-indexed MILP<br/>+ HGSADC-SBC heuristic<br/>2D EUDF service measure<br/>Tested up to N = 500"]
    P2["<b>Paper 2</b><br/>Classical static BRP<br/>(1D UDF, no broken bikes)<br/>Cluster-first route-second<br/>HGS-UC clustering<br/>+ per-cluster MIP routing<br/>Tested up to N = 1000"]
    P3["<b>Paper 3</b><br/>Same problem as Paper 1<br/>scaled up to N = 2000<br/>via a CFRS pipeline<br/>adapted from Paper 2"]
    P1 --> P3
    P2 -.->|"methodology<br/>reference (CFRS)"| P3
```

|                          | Paper 1                                 | Paper 2                                  | **Paper 3**                                  |
|--------------------------|-----------------------------------------|------------------------------------------|----------------------------------------------|
| BRP variant              | with broken bikes + on-site repairers   | classical static BRP                     | same as Paper 1                              |
| Service measure          | 2D EUDF $F(p, b)$                       | 1D UDF $F(p)$                            | same as Paper 1                              |
| Methodology              | Time-indexed MILP; HGSADC-SBC heuristic | Cluster-first route-second (CFRS) framework | CFRS pipeline (HGS-UC adapted to EUDF) with HGSADC-SBC inside each cluster |
| Per-cluster solver       | —                                       | Gurobi MILP                              | HGSADC-SBC (heuristic)                       |
| Cluster size             | —                                       | $\approx 25$ (set by Gurobi's scaling limit) | $\approx 100$ (set by HGSADC-SBC's scaling limit, Paper 1 verified up to $N = 500$) |
| Largest $N$ tested       | 500                                     | 1000                                     | 2000                                         |
| Fleet in experiments     | $K, R \in \{1, 2\}$                     | $K = \lceil N/25 \rceil$, one truck per cluster | $K = \lceil N/100 \rceil$, one truck + one repairer per cluster |
| Status                   | Published (Trans. Res. E, 2025)         | Submitted                                | In progress                                  |

## Papers 1 and 2

**Paper 1.** A static BRP that combines vehicle-based repositioning of usable and broken bikes with on-site repairs. Service measure: the 2D EUDF $F(p, b)$ from Kaspi (2017). Formulation: time-indexed MILP. Heuristic: HGSADC-SBC, where SBC (Station Budget Constrained) is the new contribution, built on the closed-form BCRF priority. Tested up to $N = 500$, $K, R \in \{1, 2\}$.

**Paper 2.** A cluster-first route-second framework for the classical BRP (1D UDF, no broken bikes). HGS-UC clustering uses a UDF-aware and time-budget-aware criterion (max-spanning-star approximation for routing-time feasibility); ATS evaluator picks transfers in decreasing UDF-reduction-per-handling-time. Per cluster: single-vehicle BRP MIP. Tested up to $N = 1000$.

## Paper 3 — motivation

Operational urban systems exceed Paper 1's tested scale (NYC Citi Bike: 2000+ stations). Paper 3 extends Paper 1 to $N = 2000$ by wrapping its solver in a CFRS pipeline whose general structure follows Paper 2.

## Paper 3 — contributions

1. CFRS pipeline for the Paper 1 problem: HGS-UC adapted to EUDF (extensions detailed below), plus HGSADC-SBC inside each cluster, dispatched in parallel.
2. **Cluster size and fleet decision: cluster size $\approx 100$, fleet $K = \lceil N/100 \rceil$.** Paper 2 used cluster size 25 because each cluster was solved by Gurobi MILP, which scales poorly past 25 stations. Paper 3's per-cluster solver is HGSADC-SBC, which Paper 1 validated up to $N = 500$. We therefore allow larger clusters, which (i) reduces the per-network fleet to a more operationally realistic level and (ii) makes fleet small enough for Paper 1's HGSADC-SBC to be runnable on the full network as a baseline, enabling a clean head-to-head comparison.
3. Self-consistent large-$N$ instance set on NYC Citi Bike (2117 stations, real driving duration matrix, EUDF reproduced from raw tripdata).

## Paper 3 — methodological extensions

The methodological work is concentrated in the cluster-evaluation procedure inside Stage A's clustering algorithm. Paper 2's evaluator (ATS, Activated Transfer Selection) selects only one type of operation within a cluster — moving a usable bike from a surplus station to a deficit station, by truck. Paper 3's evaluator (E-ATS, Extended ATS) selects among three operation types that compete in a single ranked candidate list, ordered by EUDF reduction per unit handling time:

| Operation | Description | Vehicle | Score (EUDF reduction per unit handling time) |
|---|---|---|---|
| Usable transfer | move one usable bike from surplus station $i$ to deficit station $j$ | truck | $[\Delta F_i + \Delta F_j] / (2 t_{\text{load}})$ |
| Broken pickup | take one broken bike from station $i$ to the depot | truck | $[F(p_i, b_i) - F(p_i, b_i{-}1)] / (2 t_{\text{load}})$ |
| On-site repair | repair one broken bike in place at station $i$ | repairer | $[F(p_i, b_i) - F(p_i{+}1, b_i{-}1)] / t_{\text{repair}}$ |

Two main extensions over Paper 2's evaluator:

1. **Three operation types share one ranked candidate list.** Each station contributes candidates of any applicable type; the evaluator selects the highest-score candidate first, regardless of type. A high-value on-site repair can be picked before a lower-value usable transfer, even though the two involve different vehicles.

2. **Cluster time accounts for two parallel work streams.** Paper 2's evaluator estimates only truck travel and loading time. In Paper 3 the truck and the repairer operate concurrently within the same time budget, so the cluster's time consumption is the maximum of (truck-side time) and (repairer-side time). The repairer side uses an e-tricycle whose speed is 1.68× that of the truck (matching the MILP setting in Paper 1).

Two additional bookkeeping rules emerge from having three operation types in one candidate list, both extending mechanisms already present in Paper 2's ATS rather than introducing new ones:

- A deficit station's combined usable imports plus on-site repairs cannot exceed its original deficit. This extends Paper 2's residual-deficit accounting to cover the new repair operation.
- After an on-site repair is accepted at station $i$, the broken-pickup candidates at the same station are re-scored, since both $p_i$ and $b_i$ have changed. This extends Paper 2's marginal-index recomputation in its Step 2 to handle cross-type interactions.

A regression test against Paper 2's evaluator (set all $b_i = 0$ and verify the operation set and cluster objective coincide) is planned at `paper3/experiments/validation/d3_ats_regression/`; not yet run.

## Paper 3 — chapter structure and planned experiments

The structure follows the convention used in Paper 1.

| Section | Content |
|---|---|
| **1 Introduction** | Motivation, aim, contributions. |
| **2 Literature review** | BRP with broken bikes; CFRS approaches for the BRP; research gap. |
| **3 Problem formulation** | Inherits Paper 1's time-indexed MILP. |
| **4 Methodology** | 4.1 overall framework; 4.2 Stage A (HGS-UC adapted to EUDF); 4.3 Stage B (per-cluster HGSADC-SBC, one truck + one repairer); 4.4 parallel dispatch. |
| **5 Numerical studies** | See sub-table below. |
| **6 Conclusion** | Summary, operational implication, future work. |

| Sub-section | Purpose | Instances | Methods compared | Status |
|-------------|---------|-----------|------------------|--------|
| **5.1 Parameter tuning** | Tune HGS-UC and HGSADC-SBC hyperparameters used throughout Section 5. | One representative instance, e.g., $N = 400$ from the Paper 3 instance set. | Proposed only. | Not done. |
| **5.2 Validation on small networks** | Show the Proposed method does not lose solution quality where MILP is still tractable. | $N \in \{60, 90, 120, 200, 300, 400, 500\}$ from the Paper 1 instance set. | Proposed vs MILP (MILP results already in Paper 1). | Not done. |
| **5.3 Scaling to large networks** | Apples-to-apples comparison between Proposed (CFRS pipeline) and Direct (Paper 1's HGSADC-SBC on the full network) at the same fleet size $K = \lceil N/100 \rceil$. | Paper 3 instances $N \in \{800, 1000, 2000\}$, single instance and algorithm seed in this preliminary round. | Proposed vs Direct. | Preliminary results in for $N \in \{800, 1000\}$; $N = 2000$ Direct run still in progress. |
| **5.4 Sensitivity analysis** | Map the operating envelope: cluster count $K$, parallel worker count, repair time, broken-bike proportion. | Paper 3 instances at $N = 1000$. | Proposed only. | Not done. |

### Section 5.3 — preliminary results

These numbers were generated with default hyperparameters before Section 5.1 tuning; reported values will be regenerated after tuning. Single instance seed (42) and single algorithm seed (42) per row in this preliminary round.

| $N$  | $K$ | Method   | Avg objective | Wall time (s)                                |
|------|----:|----------|--------------:|---------------------------------------------:|
| 800  | 8  | Proposed | 2899.80       | 201   (Stage A 198, Stage B 3)               |
| 800  | 8  | Direct   | 3401.24       | 33                                           |
| 1000 | 10 | Proposed | 4241.46       | 66    (Stage A 63, Stage B 4)                |
| 1000 | 10 | Direct   | 4698.92       | 97                                           |
| 2000 | 20 | Proposed | 7240.94       | 470   (Stage A 463, Stage B 8)               |
| 2000 | 20 | Direct   | —             | initial-population phase took $\approx 55$ min; GA main loop in progress at the time of writing |

Three observations:

1. **Proposed produces lower objective than Direct at every size measured.** $-14.7\%$ at $N = 800$, $-9.7\%$ at $N = 1000$. The advantage stems from the clustering stage: Stage A pre-vets cluster compositions for routing-time feasibility and EUDF reduction, so each cluster's HGSADC-SBC is operating on a more coherent sub-problem than full-network Direct on the same fleet.
2. **Wall-time crossover.** Direct is faster than Proposed at $N = 800$ (33 s vs 201 s) because Stage A clustering itself takes time and fleet-size 8 is well within Direct's comfortable range. Crossover happens around $N = 1000$, where Proposed already wins on wall time as well (66 s vs 97 s).
3. **Direct's $N = 2000$ initial-population phase alone took $\approx 55$ min** — already $7\times$ Proposed's full wall time, and the GA main loop has only just started as of writing. Direct's initial-population phase has super-linear cost in $K$: it regenerates a full set of $4\mu = 100$ random individuals per attempt and only proceeds once at least one is feasible after local search; at $K = 20$, that per-attempt cost dominates the run. We will report Direct's eventual $N = 2000$ objective once the GA terminates; for the meeting, the headline is that even getting Direct to its first GA iteration costs $\approx 55$ min.

The classical MILP (Gurobi) is intractable at this scale: Paper 1 already reports that Gurobi did not produce a proven optimum for any of the $N \in [60, 500]$ instances within a 2-hour limit and ran out of memory on several $N \geq 200$ cases.

## Current progress

| Layer | Status |
|---|---|
| Data — Paper 3 instance set ($N \in \{800, 1000, 2000\}$, 3 instance seeds each) | Complete. |
| Algorithm — both C++ solvers + Python parallel-dispatch driver | Complete. |
| Section 5.1 — parameter tuning | Not done. |
| Section 5.2 — small-$N$ validation | Not done. |
| Section 5.3 — large-$N$ scaling | Preliminary apples-to-apples at $N \in \{800, 1000\}$ obtained (2026-04-26); $N = 2000$ Direct run ongoing; full multi-seed re-run after Section 5.1. |
| Section 5.4 — sensitivity | Not done. |
| Sections 1, 2, 3, 4, 6 — writing | Not started. |

## Dissertation organization

The three papers map to the standard three-problem-chapter dissertation template (Ch 1 Intro → Ch 2 Lit review → Ch 3–5 problem chapters → Ch 6 Conclusions → Appendices), as used in recent dissertations from the group.

### Title — two candidates for discussion

| Option | Working title | Unifying thread |
|---|---|---|
| A | *User Dissatisfaction-Aware Static Bike Repositioning Problems* | UDF / EUDF as the common service measure across all three papers. |
| B | *Static Bike Repositioning Problems with Broken Bikes and Cluster-First Route-Second Decomposition* | Broken-bike modelling (Paper 1) + scaling via decomposition (Paper 3); Paper 2 positioned as the methodological reference. |

### Chapter outline

| Chapter | Working title | Source paper | Sub-sections |
|---|---|---|---|
| 1 Introduction | — | — | 1.1 Background of research; 1.2 Motivations and objectives; 1.3 Scope and outline. |
| 2 Literature review | — | — | 2.1 Static BRP overview; 2.2 BRPs with broken bikes and on-site repair; 2.3 Cluster-first route-second approaches for the BRP; 2.4 User dissatisfaction measures in the BRP; 2.5 Summary of research gaps. |
| 3 A static BRP with broken bikes and on-site repairers | Paper 1 | 3.1 Problem formulation; 3.2 Solution method (HGSADC-SBC); 3.3 Numerical experiments. |
| 4 A user dissatisfaction-aware cluster-first route-second framework for the static BRP | Paper 2 | 4.1 Problem formulation; 4.2 Solution method (HGS-UC with ATS); 4.3 Numerical experiments. |
| 5 Large-scale static BRP with broken bikes via cluster decomposition | Paper 3 | 5.1 Parameter tuning; 5.2 Validation on small networks; 5.3 Scaling to large networks; 5.4 Sensitivity analysis. |
| 6 Conclusions and future directions | — | — | 6.1 Summary of findings; 6.2 Contributions; 6.3 Future research directions. |
| Appendices | — | — | A: any propositions/proofs from Chapters 3–5; B: list of papers from this thesis; References. |

### Mapping to the three papers

| Paper | Dissertation chapter | Adaptation |
|---|---|---|
| Paper 1 | Chapter 3 | Reformatting and notation alignment with Chapters 4 and 5. |
| Paper 2 | Chapter 4 | Same. |
| Paper 3 | Chapter 5 | Drafted alongside the journal submission. |

## Summary

Paper 3 has preliminary apples-to-apples results at $N = 800$ and $N = 1000$ showing the Proposed method's objective $10$–$15\%$ below Direct's at the same fleet, with Proposed wall time crossing below Direct by $N = 1000$. The $N = 2000$ Direct run is still ongoing. Remaining work for Paper 3: Sections 5.1, 5.2, 5.4, and prose. For the dissertation, Chapters 3 and 4 are based on Papers 1 and 2; Chapter 5 will be written together with Paper 3; Chapters 1, 2, 6 are written from scratch.

---

Files referenced:

- Apples-to-apples raw data: `paper3/results/large_n/apples_proposed.csv`, `apples_direct.csv`.
- Per-size summaries: `paper3/results/large_n/apples_proposed_n{800,1000,2000}/summary.json`.
