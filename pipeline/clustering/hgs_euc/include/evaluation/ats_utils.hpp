#pragma once

#include <functional>
#include <span>
#include <vector>

#include "core/cluster.hpp"
#include "core/station.hpp"
#include "core/transfer.hpp"
#include "evaluation/evaluation_types.hpp"

namespace brpclust::evaluation::ats_utils {

// Edge candidate between a surplus and deficit station
// Score is computed as: σ_ij = (Δ_i^1 + Δ_j^1) / (2 * t_load)
// where Δ^1 is the first marginal UDF reduction
struct EdgeData {
  int surplus_id_;
  int deficit_id_;
  int capacity_;  // min(surplus, deficit)
  double score_;  // Edge ranking score for Phase 1
};

std::pair<std::vector<int>, std::vector<int>> SplitClusterIntoSurplusAndDeficit(
    const core::Cluster& cluster, std::span<const core::Station> stations);

std::vector<EdgeData> ComputeAllEdgeData(
    const core::Cluster& cluster, std::span<const core::Station> stations,
    const std::function<double(int, int)>& udf_at, double t_load,
    int max_edges = -1);

std::pair<std::vector<core::Transfer>, double> BuildTransfersFromCandidates(
    const std::vector<EdgeData>& sorted_edges,
    std::span<const core::Station> stations,
    const DurationMatrix& travel_time_matrix,
    const DurationMatrix& dissimilarity_matrix, double time_budget,
    double t_load, const std::function<double(int, int)>& udf_at);

/**
 * Single-pass transfer selection (no Phase 2).
 *
 * This simplified version uses only first marginals and skips the residual
 * flow optimization with m-th marginals. Benefits:
 * - Faster execution (no MarginalCache, no priority queue)
 * - All edge scores can be pre-computed externally
 * - Time budget constraint is still enforced
 *
 * Trade-off: May produce slightly lower UDF reduction compared to two-phase,
 * but the difference is typically small since first marginals capture most
 * of the value (due to convex UDF).
 */
std::pair<std::vector<core::Transfer>, double>
BuildTransfersFromCandidatesSinglePass(
    const std::vector<EdgeData>& sorted_edges,
    std::span<const core::Station> stations,
    const DurationMatrix& travel_time_matrix, double time_budget,
    double t_load);

}  // namespace brpclust::evaluation::ats_utils
