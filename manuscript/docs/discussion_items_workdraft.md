# Paper 3 — Discussion items

A short list of decisions where input is needed before Paper 3 (and Chapter 5) can be finalized. Each item is self-contained. Order is roughly by impact on Section 5.3 first, then on later sections and the dissertation as a whole.

## 1. Cluster size and headline fleet

**Question.** Confirm cluster size $\approx 100$ and fleet $K = \lceil N/100 \rceil$ as Paper 3's headline experimental configuration.

**Reasoning.** Paper 1 validated HGSADC-SBC at problem sizes up to $N = 500$, so a per-cluster size of 100 is comfortably inside that envelope. Meanwhile $K \leq 20$ keeps Direct's full-network HGSADC-SBC tractable as a baseline at the same fleet.

**Alternatives.**
- Cluster size $\approx 50$ (denser fleet, $K = \lceil N/50 \rceil$). Direct's initial-population phase scales super-linearly and becomes hard to run cleanly past $K \approx 16$.
- Cluster size $\approx 200$ (sparser fleet). May be too coarse for urban operations.

## 2. Objective: include the CO$_2$ emission term?

**Question.** Should Paper 3's objective be $c^p \cdot F + c^e \cdot e + \theta \cdot \text{time}$ (Paper 1's form) or $c^p \cdot F$ alone (current Section 5.3 setup)?

**Why it matters.** Section 5.3's preliminary numbers were generated with the dissatisfaction-only objective. Restoring the emission term changes every reported number.

**Trade-off.** Keeping dissatisfaction-only is cleaner; restoring Paper 1's three-term form maximizes continuity with Chapter 3 (Paper 1) of the dissertation.

## 3. Multi-seed scope for the final Section 5.3 numbers

**Question.** Confirm that the final reported Section 5.3 numbers should be averages over 3 instance seeds × 20 algorithm seeds = 60 runs per cell, matching the convention used in Papers 1 and 2.

**Why it matters.** Today's Section 5.3 numbers are single-seed each. Scaling to 60 runs per cell × 6 cells × Direct's long wall at $N = 2000$ implies non-trivial compute.

**Alternative.** A smaller grid (e.g., 1 instance seed × 10 algorithm seeds = 10 per cell) if the full scope is too costly; we would lose between-instance variance.

## 4. Section 5.2 fleet configuration

**Question.** When validating Proposed against Paper 1's MILP on Paper 1's small-$N$ instances ($N$ from 60 to 500), which fleet should Proposed use?

**Options.**
1. Paper 1's original $K, R \in \{1, 2\}$. Direct match with Paper 1's published numbers.
2. Paper 3's $K = \lceil N/100 \rceil$. Internally consistent with Section 5.3, but $K = 1$ for $N \leq 100$, which is effectively no clustering at the smaller end.
3. Both, side by side.

## 5. Older $K = \lceil N/25 \rceil$ overnight data — keep or cut?

**Context.** We have full multi-seed results from an earlier overnight run at cluster size 25 / fleet 32–80. Direct could not run at that fleet, so this data sits outside the apples-to-apples frame.

**Question.** Where should this appear in the paper, if at all?

**Options.**
1. Include as a "denser fleet" point in Section 5.4 sensitivity.
2. Cut entirely; mention only in passing.

The data was originally collected because cluster size 25 was Paper 2's convention. That convention is driven by Gurobi's per-cluster scaling limit and does not apply to Paper 3, since the per-cluster solver is heuristic.

## 6. Section 5.4 sensitivity dimensions

**Current proposed scope.** Cluster count $K$, parallel worker count, repair time $t_{\text{repair}}$, broken-bike proportion.

**Question.** Anything to add or drop? Candidates that could be added: vehicle capacity, repositioning time budget $T$, alternative EUDF assumptions (e.g., a higher $\phi$).

## 7. Dissertation title

| Option | Working title | Unifying thread |
|---|---|---|
| A | *User Dissatisfaction-Aware Static Bike Repositioning Problems* | UDF / EUDF as the common service measure across all three papers. |
| B | *Static Bike Repositioning Problems with Broken Bikes and Cluster-First Route-Second Decomposition* | Broken-bike modelling (Paper 1) + scaling via decomposition (Paper 3); Paper 2 positioned as the methodological reference. |
