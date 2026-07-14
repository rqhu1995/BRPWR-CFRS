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

namespace brpclust::evaluation {

namespace ats {

/**
 * Activated Transfer Selection (ATS) Algorithm
 *
 * Selects optimal bike transfers within a cluster to maximize UDF improvement
 * while respecting time budget constraints.
 *
 * The algorithm operates in two phases:
 * 1. Edge Ranking & Sequential Selection (Static First-Marginal Scoring):
 *    Ranks all potential transfers by first-marginal UDF efficiency
 *    (σ_ij = (Δ_i^1 + Δ_j^1) / (2*t_load)) and selects them greedily while
 *    maintaining mutual exclusivity (each station participates in at most one
 *    transfer in Phase 1).
 *
 * 2. Residual Flow Optimization (Dynamic m-th Marginal Scoring):
 *    After Phase 1, matches remaining capacity among active stations using
 *    dynamic UDF-based greedy matching. Edge scores are recomputed iteratively
 *    using m-th marginals (σ_ij = (Δ_i^m + Δ_j^m) / (2*t_load)) where m
 * accounts for units already transferred, capturing diminishing returns. This
 * captures one-to-many transfer patterns while maximizing marginal UDF gain per
 * unit time.
 *
 * Note: The dissimilarity_matrix parameter is retained for backward
 * compatibility but is not used in the current implementation (marked
 * [[maybe_unused]]).
 *
 * @param cluster The cluster to evaluate (contains station assignments)
 * @param stations All station data (inventory, capacity, target levels)
 * @param travel_time_matrix N×N matrix of travel times between stations
 * @param dissimilarity_matrix N×N composite distance matrix (unused, legacy
 * parameter)
 * @param params Problem parameters (time budget, load time, etc.)
 * @param udf_at UDF function: udf_at(station_id, inventory) → UDF value
 * @return Pair of {activated_transfers, travel_time_upper_bound}
 */
std::pair<std::vector<core::Transfer>, double> SelectActivatedTransfers(
    const core::Cluster& cluster, std::span<const core::Station> stations,
    const DurationMatrix& travel_time_matrix,
    const DurationMatrix& dissimilarity_matrix, const Parameters& params,
    const std::function<double(int, int)>& udf_at);

/**
 * Optimized ATS using pre-computed edge score cache.
 *
 * This version uses the EdgeScoreCache to avoid redundant edge generation
 * and sorting. Edge scores are pre-computed once at initialization and
 * reused across all ATS calls.
 *
 * @param cluster The cluster to evaluate
 * @param stations All station data
 * @param travel_time_matrix N×N matrix of travel times
 * @param dissimilarity_matrix N×N distance matrix (unused, legacy)
 * @param params Problem parameters
 * @param udf_at UDF function
 * @param edge_cache Pre-computed edge score cache
 * @return Pair of {activated_transfers, travel_time_upper_bound}
 */
std::pair<std::vector<core::Transfer>, double>
SelectActivatedTransfersWithCache(const core::Cluster& cluster,
                                  std::span<const core::Station> stations,
                                  const DurationMatrix& travel_time_matrix,
                                  const DurationMatrix& dissimilarity_matrix,
                                  const Parameters& params,
                                  const std::function<double(int, int)>& udf_at,
                                  const EdgeScoreCache& edge_cache);

}  // namespace ats

}  // namespace brpclust::evaluation