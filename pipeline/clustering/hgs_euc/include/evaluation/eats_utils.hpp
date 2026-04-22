#pragma once

// E-ATS utilities — PLACEHOLDER for W2 implementation.
//
// Parallels evaluation/ats_utils.hpp but for the three-transfer-type world.
// Expected helpers (to be fleshed out in W2):
//   - MSS time computation over {usable transfer endpoints} ∪ {broken-pickup sources}
//   - depot_penalty = max(0, ceil(V_broken / capacity) - 1) × max_depot_round_trip
//   - Incremental recompute of MSS/depot_penalty on each accepted transfer
//   - First-marginal EUDF gain per transfer type (usable bilateral /
//     broken-pickup single-station / swap single-station)

namespace brpclust::evaluation {

namespace eats_utils {

// W2: implementations.

} // namespace eats_utils

} // namespace brpclust::evaluation
