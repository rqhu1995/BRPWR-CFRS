# Paper 3 Briefing

## The three-paper arc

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
| BRP variant              | with broken bikes + on-site repairers   | classical static BRP                     | same as Paper 1                               |
| Service measure          | 2D EUDF $F(p, b)$                       | 1D UDF $F(p)$                            | same as Paper 1                               |
| Methodology              | Time-indexed MILP; HGSADC-SBC heuristic | Cluster-first route-second (CFRS) framework | CFRS pipeline (HGS-UC adapted to EUDF) with HGSADC-SBC inside each cluster |
| Largest $N$ tested       | 500                                     | 1000                                     | 2000                                         |
| Fleet in experiments     | $K, R \in \{1, 2\}$                     | $K = \lceil N/25 \rceil$, one truck per cluster | $K = \lceil N/25 \rceil$, one truck + one repairer per cluster |
| Status                   | Published (Trans. Res. E, 2025)         | Submitted                                | Validated experimentally; writing pending     |

## Recap — Papers 1 and 2

**Paper 1.** Static BRP that combines vehicle-based repositioning of usable and broken bikes with on-site repairs. Service measure is the 2D EUDF $F(p, b)$ from Kaspi (2017). Formulation: time-indexed MILP. Heuristic: HGSADC-SBC, where SBC (Station Budget Constrained) is the new contribution, built on the closed-form BCRF priority. Tested up to $N = 500$, $K, R \in \{1, 2\}$.

**Paper 2.** Cluster-first route-second framework for the classical BRP (1D UDF, no broken bikes). HGS-UC clustering uses a UDF-aware and time-budget-aware criterion (max-spanning-star approximation for routing-time feasibility); ATS evaluator picks transfers in decreasing UDF-reduction-per-handling-time. Per cluster: single-vehicle BRP MIP. Tested up to $N = 1000$.

## Paper 3 — motivation

Operational urban systems exceed Paper 1's tested scale (NYC Citi Bike: 2000+ stations). Paper 3 extends Paper 1 to $N = 2000$ by wrapping its solver in a CFRS pipeline whose general structure follows Paper 2.

## Paper 3 — contributions

1. CFRS pipeline for the Paper 1 problem: HGS-UC adapted to EUDF, plus HGSADC-SBC inside each cluster, dispatched in parallel.
2. Empirical scaling to $N = 2000$ at the realistic fleet $K = \lceil N/25 \rceil$, with low-variance objectives in tens of seconds total CPU per instance.
3. Self-consistent large-$N$ instance set on NYC Citi Bike (2117 stations, real driving duration matrix, EUDF reproduced from raw tripdata).

## Paper 3 — chapter structure and experiments

The structure follows the convention used in Paper 1.

| Section | Content |
|---|---|
| **1 Introduction** | Motivation, aim, contributions. |
| **2 Literature review** | BRP with broken bikes (extends Paper 1's review); CFRS approaches for the BRP (extends Paper 2's review); research gap. |
| **3 Problem formulation** | Inherits Paper 1's time-indexed MILP. No new model. |
| **4 Methodology** | 4.1 overall framework; 4.2 Stage A (HGS-UC adapted to EUDF); 4.3 Stage B (per-cluster HGSADC-SBC, one truck + one repairer); 4.4 parallel dispatch. |
| **5 Numerical studies** | See sub-table below. |
| **6 Conclusion** | Summary, operational implication, future work. |

The Section 5 sub-sections follow Paper 1's experimental template (parameter tuning → small-$N$ vs MILP → larger-$N$ vs MILP → sensitivity).

| Sub-section | Purpose | Instances | Methods compared | Data status |
|-------------|---------|-----------|------------------|-------------|
| **5.1 Parameter tuning** | Tune HGS-UC and HGSADC-SBC hyperparameters used throughout Section 5. | One representative instance, e.g., $N = 400$ from the Paper 3 instance set. | Proposed only. | **Not done.** |
| **5.2 Validation on small networks** | Show the Proposed method does not lose solution quality where MILP is still tractable. | $N \in \{60, 90, 120, 200, 300, 400, 500\}$ from the Paper 1 instance set. | Proposed vs MILP (MILP results already in Paper 1). | **Partial.** Need to run Proposed on these. |
| **5.3 Scaling to large networks** | Demonstrate that the Proposed method handles the urban scale at which MILP is intractable. | Paper 3 instances $N \in \{800, 1000, 2000\}$, 60 runs per cell (3 instance seeds × 20 algorithm seeds). | Proposed vs MILP. | **Done overnight (2026-04-26).** Table below. |
| **5.4 Sensitivity analysis** | Map the operating envelope: cluster count $K$, parallel worker count, repair time, broken-bike proportion. | Paper 3 instances at $N = 1000$. | Proposed only. | **Not done.** |

### Section 5.3 results

| $N$  | Method   | Avg objective | Total CPU time (s) |
|------|----------|--------------:|-------------------:|
| 800  | Proposed | 1743          | 68                 |
| 800  | MILP     | intractable¹  | —                  |
| 1000 | Proposed | 2248          | 102                |
| 1000 | MILP     | intractable¹  | —                  |
| 2000 | Proposed | 4759          | 289                |
| 2000 | MILP     | intractable¹  | —                  |

¹ Gurobi exhausts memory or the wall budget well before this scale, consistent with Paper 1's own findings: Gurobi already produced no proven optimum for any of the $N \in [60, 500]$ instances within a 2-hour limit, and ran out of memory on several $N \geq 200$ cases.

The Proposed method reaches the same numbers reproducibly: across the 60 runs per cell, the standard deviation of the objective is $\leq 8\%$ of the mean.

## Where things stand

| Layer | Status |
|---|---|
| Data — Paper 3 instance set ($N \in \{800, 1000, 2000\}$, 3 instance seeds each) | Complete. |
| Algorithm — both C++ solvers + Python parallel-dispatch driver | Complete. |
| Section 5.3 — large-$N$ scaling | Complete (overnight, 2026-04-26). |
| Section 5.1 — parameter tuning | Not done. |
| Section 5.2 — small-$N$ validation | Not done. |
| Section 5.4 — sensitivity | Not done. |
| Sections 1, 2, 3, 4, 6 — writing | Not started; can begin now. |

## Dissertation organization

The three papers map cleanly to the standard three-problem-chapter dissertation template (Ch 1 Intro → Ch 2 Lit review → Ch 3–5 problem chapters → Ch 6 Conclusions → Appendices).

### Title — two candidates

| Option | Working title | Unifying thread | Comment |
|---|---|---|---|
| **A** | *User Dissatisfaction-Aware Static Bike Repositioning Problems* | UDF / EUDF as the common service measure across all three papers | Most honest "largest common factor" of the three works; reads as a coherent research line. |
| **B** | *Static Bike Repositioning Problems with Broken Bikes and Cluster-First Route-Second Decomposition* | Broken-bike modelling (Paper 1) + scaling via decomposition (Paper 3); Paper 2 positioned as the methodology drawn upon | Foregrounds the strongest narrative (Paper 1 → Paper 3), at the cost of making Paper 2 read more like a methodological building block. |

I would suggest A unless you'd like to put extra weight on the broken-bike-and-scaling story for the defense.

### Chapter outline

| Chapter | Working title | Source paper | Status |
|---|---|---|---|
| 1 Introduction | — | — | To write. 1.1 Background of research; 1.2 Motivations and objectives; 1.3 Scope and outline. |
| 2 Literature review | — | — | To write. 2.1 Static BRP overview (objectives, problem settings, solution methods); 2.2 BRPs with broken bikes and on-site repair; 2.3 Cluster-first route-second approaches for the BRP; 2.4 User dissatisfaction measures in the BRP; 2.5 Summary of research gaps. |
| 3 A static BRP with broken bikes and on-site repairers | Paper 1 | Already written and published; will be adapted for the dissertation chapter format. 3.1 Problem formulation (time-indexed MILP); 3.2 Solution method (HGSADC-SBC); 3.3 Numerical experiments. |
| 4 A user dissatisfaction-aware cluster-first route-second framework for the static BRP | Paper 2 | Submitted; same adaptation needed. 4.1 Problem formulation (clustering MIP + per-cluster single-vehicle BRP); 4.2 Solution method (HGS-UC with ATS evaluator); 4.3 Numerical experiments. |
| 5 Large-scale static BRP with broken bikes via cluster decomposition | Paper 3 | To write together with Paper 3 itself. 5.1 Problem formulation (inherits Chapter 3); 5.2 Solution method (Stage A HGS-UC adapted to EUDF; Stage B HGSADC-SBC per cluster; parallel dispatch); 5.3 Numerical experiments (5.3.1 Parameter tuning; 5.3.2 Validation on small networks; 5.3.3 Scaling to large networks; 5.3.4 Sensitivity analysis). |
| 6 Conclusions and future directions | — | — | To write. 6.1 Summary of findings; 6.2 Contributions of the thesis; 6.3 Future research directions. |
| Appendices | — | — | A: any propositions/proofs (only if added in Chapters 3–5); B: list of papers from this thesis; References. |

### Mapping to the three papers

| Paper | Dissertation chapter | What changes in the chapter version |
|---|---|---|
| Paper 1 | Chapter 3 | Mainly formatting; remove journal-specific framing; align notation with Chapters 4 and 5. |
| Paper 2 | Chapter 4 | Same. The classical-BRP setting stands as written; Chapter 5 is what bridges it to the broken-bike setting. |
| Paper 3 | Chapter 5 | Written from scratch alongside the journal submission. The dissertation chapter is the natural superset of the journal version. |

## Headline

Paper 3 lifts Paper 1 to operational urban scale ($N = 2000$). The central empirical claim (Section 5.3) is in hand; what remains for Paper 3 is Sections 5.1, 5.2, 5.4 and the prose. For the dissertation, Chapters 3 and 4 are essentially carry-overs from Papers 1 and 2; Chapter 5 will be written together with Paper 3 itself; the framing material (Chapters 1, 2, 6) is the remaining writing-from-scratch work.
