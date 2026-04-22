#pragma once
#include <functional>
#include <span>
#include <vector>

#include "core/cluster.hpp"
#include "core/station.hpp"
#include "core/transfer.hpp"
#include "evaluation/edge_score_cache.hpp"
#include "evaluation/evaluation_types.hpp"
#include "problem/parameters.hpp"

// E-ATS (Extended ATS) — PLACEHOLDER for W2 implementation.
//
// Paper 3 v1 extends Paper 2's ATS to three transfer types per the frozen
// design decisions (B4/B5):
//   1. Usable transfers (pair-level, station ↔ station) — 2D cache, existing.
//   2. Broken-pickup transfers (single-station ↔ depot) — new 1D cache.
//   3. Swap operations (single-station, broken → usable) — new 1D cache.
//
// Evaluation chain differences vs ATS:
//   - Three parallel EdgeScoreCaches (one per transfer type).
//   - Per-type mutual exclusivity (one usable, one broken-pickup, one swap
//     active per station simultaneously).
//   - cluster_time = MSS + depot_penalty + repair_time (not just MSS).
//   - Bivariate station state (p, b) instead of univariate p.
//
// The intent is to preserve Paper 2's two-phase shape (edge ranking then
// residual m-th marginal rescoring) while handling the type multiplicity.
// See design-decision.md §B and paper3_v1_plan.md Part 1 §1.2 for the
// authoritative specification.

namespace brpclust::evaluation {

namespace eats {

// Entry point. Signature intentionally placeholder — real shape will depend on
// whether we reuse ATSResult or introduce an EATSResult with per-type break-
// down. Decision deferred to W2.
//
// Intended return: set of activated transfers (with TransferType tags) plus
// cluster time proxy (MSS + depot_penalty + repair_time).

void SelectActivatedTransfersExtended(); // W2: full signature

} // namespace eats

} // namespace brpclust::evaluation
