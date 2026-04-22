#include "evaluation/ats.hpp"

#include <unordered_set>

#include "evaluation/ats_utils.hpp"
#include "evaluation/edge_score_cache.hpp"
#include "utils/sort_utils.hpp"

namespace brpclust::evaluation {

std::pair<std::vector<core::Transfer>, double> ats::SelectActivatedTransfers(
    const core::Cluster& cluster, const std::span<const core::Station> stations,
    const DurationMatrix& travel_time_matrix,
    const DurationMatrix& dissimilarity_matrix, const Parameters& params,
    const std::function<double(int, int)>& udf_at) {
  // Apply edge sampling if configured (improves scalability for large clusters)
  auto candidates = ats_utils::ComputeAllEdgeData(
      cluster, stations, udf_at, params.GetLoadTime(), params.GetMaxAtsEdges());

  if (candidates.empty()) {
    return {std::vector<core::Transfer>{}, 0.0};
  }

  // Sort by descending score (higher score = better edge)
  // Note: If max_ats_edges > 0, edges are already sorted by ComputeAllEdgeData
  utils::SortByKey(
      candidates, [](const ats_utils::EdgeData& edge) { return edge.score_; },
      /*descending=*/true);

  // Apply gamma relaxation: gamma * estimated_time <= time_budget
  // Equivalent to: estimated_time <= time_budget / gamma
  // This compensates for MST overestimation of actual tour length
  const double effective_time_budget =
      static_cast<double>(params.GetTimeBudget()) / params.GetGamma();

  // Choose between single-pass and two-phase based on parameter
  if (params.GetAtsSinglePassMode()) {
    // Single-pass: uses only first marginals, no Phase 2
    return ats_utils::BuildTransfersFromCandidatesSinglePass(
        candidates, stations, travel_time_matrix, effective_time_budget,
        params.GetLoadTime());
  } else {
    // Two-phase: includes Phase 2 with m-th marginal re-computation
    return ats_utils::BuildTransfersFromCandidates(
        candidates, stations, travel_time_matrix, dissimilarity_matrix,
        effective_time_budget, params.GetLoadTime(), udf_at);
  }
}

std::pair<std::vector<core::Transfer>, double>
ats::SelectActivatedTransfersWithCache(
    const core::Cluster& cluster, const std::span<const core::Station> stations,
    const DurationMatrix& travel_time_matrix,
    const DurationMatrix& dissimilarity_matrix, const Parameters& params,
    const std::function<double(int, int)>& udf_at,
    const EdgeScoreCache& edge_cache) {
  // Use pre-computed cache instead of generating edges from scratch
  // This avoids:
  // 1. Recomputing first marginals (already done at initialization)
  // 2. Generating all S×D edges (just filter from cache)
  // 3. Sorting edges (already sorted in cache)

  // Build station set for O(1) membership check
  std::unordered_set<int> cluster_stations(cluster.station_ids.begin(),
                                           cluster.station_ids.end());

  // Get edges from cache (already sorted by score descending)
  auto candidates =
      edge_cache.GetEdgesForCluster(cluster_stations, params.GetMaxAtsEdges());

  if (candidates.empty()) {
    return {std::vector<core::Transfer>{}, 0.0};
  }

  // No need to sort - cache returns edges already sorted by score

  // Apply gamma relaxation: gamma * estimated_time <= time_budget
  // Equivalent to: estimated_time <= time_budget / gamma
  // This compensates for MST overestimation of actual tour length
  const double effective_time_budget =
      static_cast<double>(params.GetTimeBudget()) / params.GetGamma();

  // Choose between single-pass and two-phase based on parameter
  if (params.GetAtsSinglePassMode()) {
    // Single-pass: uses only first marginals, no Phase 2
    return ats_utils::BuildTransfersFromCandidatesSinglePass(
        candidates, stations, travel_time_matrix, effective_time_budget,
        params.GetLoadTime());
  } else {
    // Two-phase: includes Phase 2 with m-th marginal re-computation
    return ats_utils::BuildTransfersFromCandidates(
        candidates, stations, travel_time_matrix, dissimilarity_matrix,
        effective_time_budget, params.GetLoadTime(), udf_at);
  }
}

}  // namespace brpclust::evaluation
