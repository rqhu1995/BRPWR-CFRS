#pragma once

#include <fmt/format.h>

#include <vector>

#include "core/solution.hpp"
#include "core/station.hpp"
#include "evaluation/evaluation_cache.hpp"
#include "problem/parameters.hpp"

using DurationMatrix = std::vector<std::vector<double>>;

namespace brpclust::hgs::operators {

using core::Cluster;
using core::Solution;
using core::Station;
using evaluation::ClusterEvaluatorCache;

// Debug print utility that respects the enable_operator_debug parameter
// Type-safe wrapper around fmt::print with compile-time format string checking
template<typename... Args>
inline void DebugPrint(const Parameters& params, 
                       fmt::format_string<Args...> format_str, 
                       Args&&... args) {
  if (params.GetEnableOperatorDebug()) {
    fmt::print(format_str, std::forward<Args>(args)...);
  }
}

// Station-level operators for clustering solutions
// the return type is a pair of boolean values which represents <improved,
// feasible>, respectively.

// ============================================================================
// Inter-Cluster Transfer Operators
// ============================================================================

// A. Relocation Operators (Size-Altering)

// LS_1: Relocate a single station to a different cluster
// Uses Granular Search: only checks clusters containing nearest neighbors
std::pair<bool, bool> RelocateStation(
    Solution& solution,
    const std::vector<std::vector<double>>& dissimilarity_matrix,
    const std::vector<std::vector<double>>& similarity_matrix,
    const std::vector<std::vector<double>>& duration_matrix,
    ClusterEvaluatorCache& evaluator, const std::vector<Station>& stations,
    const Parameters& params,
    const std::vector<std::vector<int>>& nearest_neighbors);

// LS_4: Relocate a tightly-linked pair of stations to a different cluster
std::pair<bool, bool> RelocatePair(
    Solution& solution,
    const std::vector<std::vector<double>>& dissimilarity_matrix,
    const std::vector<std::vector<double>>& similarity_matrix,
    const std::vector<std::vector<double>>& duration_matrix,
    ClusterEvaluatorCache& evaluator, const std::vector<Station>& stations,
    const Parameters& params);

// B. Swap Operators (Size-Preserving & Size-Altering)

// LS_2: Swap two single stations between different clusters
// Uses Granular Search: only checks clusters containing nearest neighbors
std::pair<bool, bool> SwapStations(
    Solution& solution,
    const std::vector<std::vector<double>>& dissimilarity_matrix,
    const std::vector<std::vector<double>>& similarity_matrix,
    const std::vector<std::vector<double>>& duration_matrix,
    ClusterEvaluatorCache& evaluator, const std::vector<Station>& stations,
    const Parameters& params,
    const std::vector<std::vector<int>>& nearest_neighbors);

// LS_5: Swap a pair of stations for a single station
std::pair<bool, bool> SwapPairForSingle(
    Solution& solution,
    const std::vector<std::vector<double>>& dissimilarity_matrix,
    const std::vector<std::vector<double>>& similarity_matrix,
    const std::vector<std::vector<double>>& duration_matrix,
    ClusterEvaluatorCache& evaluator, const std::vector<Station>& stations,
    const Parameters& params);

// LS_6: Swap a pair of stations for another pair
std::pair<bool, bool> SwapPairForPair(
    Solution& solution,
    const std::vector<std::vector<double>>& dissimilarity_matrix,
    const std::vector<std::vector<double>>& similarity_matrix,
    const std::vector<std::vector<double>>& duration_matrix,
    ClusterEvaluatorCache& evaluator, const std::vector<Station>& stations,
    const Parameters& params);

// ============================================================================
// Structural Recombination Operator
// ============================================================================

// LS_3: Merge two clusters and split using farthest-pair seeding
std::pair<bool, bool> MergeSplitClusters(
    Solution& solution, int cluster1_id, int cluster2_id,
    const std::vector<std::vector<double>>& dissimilarity_matrix,
    const std::vector<std::vector<double>>& similarity_matrix,
    const std::vector<std::vector<double>>& duration_matrix,
    ClusterEvaluatorCache& evaluator, const std::vector<Station>& stations,
    const Parameters& params);

}  // namespace brpclust::hgs::operators