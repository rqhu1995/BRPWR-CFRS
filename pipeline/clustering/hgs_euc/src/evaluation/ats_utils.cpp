// src/evaluation/ats_utils.cpp

#include "evaluation/ats_utils.hpp"

#include <algorithm>
#include <limits>
#include <queue>
#include <set>
#include <unordered_map>
#include <vector>

#include "evaluation/time_utils.hpp"

namespace brpclust::evaluation::ats_utils {

namespace {

// Marginal UDF cache for efficient lookups during Phase 2
// Precomputes all marginal values for surplus/deficit stations
struct MarginalCache {
  // Cache: station_id -> vector of marginals [Δ^1, Δ^2, ..., Δ^max]
  std::unordered_map<int, std::vector<double>> surplus_marginals_;
  std::unordered_map<int, std::vector<double>> deficit_marginals_;

  // Precompute all marginals for stations in the cluster
  void Precompute(const std::vector<int>& surplus_ids,
                  const std::vector<int>& deficit_ids,
                  std::span<const core::Station> stations,
                  const std::function<double(int, int)>& udf_at) {
    // Precompute surplus marginals
    for (int sid : surplus_ids) {
      int surplus = stations[sid].Surplus();
      std::vector<double> marginals;
      marginals.reserve(surplus);

      for (int idx = 0; idx < surplus; ++idx) {
        int inv_before = stations[sid].x_current - idx;
        int inv_after = inv_before - 1;
        double marginal = udf_at(sid, inv_before) - udf_at(sid, inv_after);
        marginals.push_back(marginal);
      }
      surplus_marginals_[sid] = std::move(marginals);
    }

    // Precompute deficit marginals
    for (int did : deficit_ids) {
      int deficit = stations[did].Deficit();
      std::vector<double> marginals;
      marginals.reserve(deficit);

      for (int idx = 0; idx < deficit; ++idx) {
        int inv_before = stations[did].x_current + idx;
        int inv_after = inv_before + 1;
        double marginal = udf_at(did, inv_before) - udf_at(did, inv_after);
        marginals.push_back(marginal);
      }
      deficit_marginals_[did] = std::move(marginals);
    }
  }

  // Lookup idx-th marginal for a surplus station (0-indexed)
  // Returns 0 if idx is out of range
  double GetSurplusMarginal(int station_id, int idx) const {
    auto iter = surplus_marginals_.find(station_id);
    if (iter == surplus_marginals_.end() ||
        idx >= static_cast<int>(iter->second.size())) {
      return 0.0;
    }
    return iter->second[idx];
  }

  // Lookup idx-th marginal for a deficit station (0-indexed)
  // Returns 0 if idx is out of range
  double GetDeficitMarginal(int station_id, int idx) const {
    auto iter = deficit_marginals_.find(station_id);
    if (iter == deficit_marginals_.end() ||
        idx >= static_cast<int>(iter->second.size())) {
      return 0.0;
    }
    return iter->second[idx];
  }
};

// Compute first marginal UDF reduction for a surplus station
// Returns Δ^1 = UDF(x_current) - UDF(x_current - 1)
double ComputeFirstMarginalSurplus(
    int station_id, const core::Station& station,
    const std::function<double(int, int)>& udf_at) {
  if (station.Surplus() == 0) {
    return 0.0;
  }
  int inv_before = station.x_current;
  int inv_after = station.x_current - 1;
  return udf_at(station_id, inv_before) - udf_at(station_id, inv_after);
}

// Compute first marginal UDF reduction for a deficit station
// Returns Δ^1 = UDF(x_current) - UDF(x_current + 1)
double ComputeFirstMarginalDeficit(
    int station_id, const core::Station& station,
    const std::function<double(int, int)>& udf_at) {
  if (station.Deficit() == 0) {
    return 0.0;
  }
  int inv_before = station.x_current;
  int inv_after = station.x_current + 1;
  return udf_at(station_id, inv_before) - udf_at(station_id, inv_after);
}

// Compute marginal UDF reduction for the m-th bike removed from a surplus
// station Returns Δ^m = UDF(x_current - (m-1)) - UDF(x_current - m) Example:
// m=1 gives first marginal, m=2 gives second marginal, etc.
double ComputeMarginalSurplus(int station_id, const core::Station& station,
                              int units_already_sent,
                              const std::function<double(int, int)>& udf_at) {
  const int current_surplus = station.Surplus();
  if (units_already_sent >= current_surplus) {
    return 0.0;  // No more surplus to send
  }

  // Inventory before sending the next unit
  int inv_before = station.x_current - units_already_sent;
  // Inventory after sending the next unit
  int inv_after = inv_before - 1;

  return udf_at(station_id, inv_before) - udf_at(station_id, inv_after);
}

// Compute marginal UDF reduction for the m-th bike added to a deficit station
// Returns Δ^m = UDF(x_current + (m-1)) - UDF(x_current + m)
// Example: m=1 gives first marginal, m=2 gives second marginal, etc.
double ComputeMarginalDeficit(int station_id, const core::Station& station,
                              int units_already_received,
                              const std::function<double(int, int)>& udf_at) {
  const int current_deficit = station.Deficit();
  if (units_already_received >= current_deficit) {
    return 0.0;  // No more deficit to fill
  }

  // Inventory before receiving the next unit
  int inv_before = station.x_current + units_already_received;
  // Inventory after receiving the next unit
  int inv_after = inv_before + 1;

  return udf_at(station_id, inv_before) - udf_at(station_id, inv_after);
}
}  // namespace

// Compute all edge candidates with simple first-marginal scoring
// Score formula: σ_ij = (Δ_i^1 + Δ_j^1) / (2 * t_load)
// Supports top-k edge sampling when max_edges > 0
std::vector<EdgeData> ComputeAllEdgeData(
    const core::Cluster& cluster, std::span<const core::Station> stations,
    const std::function<double(int, int)>& udf_at, double t_load,
    int max_edges) {
  std::vector<EdgeData> edges;

  // Split stations by role
  auto [surplus_ids, deficit_ids] =
      SplitClusterIntoSurplusAndDeficit(cluster, stations);

  if (surplus_ids.empty() || deficit_ids.empty()) {
    return edges;
  }

  // Pre-compute first marginals for all surplus stations
  std::unordered_map<int, double> surplus_marginals;
  for (int surplus_id : surplus_ids) {
    surplus_marginals[surplus_id] =
        ComputeFirstMarginalSurplus(surplus_id, stations[surplus_id], udf_at);
  }

  // Pre-compute first marginals for all deficit stations
  std::unordered_map<int, double> deficit_marginals;
  for (int deficit_id : deficit_ids) {
    deficit_marginals[deficit_id] =
        ComputeFirstMarginalDeficit(deficit_id, stations[deficit_id], udf_at);
  }

  // Build edge candidates for all surplus-deficit pairs
  edges.reserve(surplus_ids.size() * deficit_ids.size());

  for (int surplus_id : surplus_ids) {
    int q_surplus = stations[surplus_id].Surplus();
    double delta_surplus = surplus_marginals[surplus_id];

    for (int deficit_id : deficit_ids) {
      int q_deficit = stations[deficit_id].Deficit();
      double delta_deficit = deficit_marginals[deficit_id];

      int capacity = std::min(q_surplus, q_deficit);
      if (capacity == 0) {
        continue;
      }

      // Compute edge score: σ_ij = (Δ_i^1 + Δ_j^1) / (2 * t_load)
      double score = (delta_surplus + delta_deficit) / (2.0 * t_load);

      edges.push_back(EdgeData{.surplus_id_ = surplus_id,
                               .deficit_id_ = deficit_id,
                               .capacity_ = capacity,
                               .score_ = score});
    }
  }

  // Apply top-k edge sampling if max_edges is set (> 0)
  // This reduces computational overhead for large clusters while preserving
  // high-quality edges (empirical studies show top 20-30% captures 80%+ of
  // optimal value)
  if (max_edges > 0 && static_cast<int>(edges.size()) > max_edges) {
    // Sort edges by score descending (higher score = better)
    std::ranges::sort(edges, [](const EdgeData& lhs, const EdgeData& rhs) {
      return lhs.score_ > rhs.score_;
    });

    // Keep only top-k edges
    edges.resize(max_edges);
  }

  return edges;
}

/**
 * Two-Phase Activated Transfer Selection (ATS) Algorithm
 *
 * Given a ranked list of edge candidates, this function selects transfers that
 * maximize UDF improvement while respecting the time budget constraint.
 *
 * Phase 1: Sequential Edge Selection (Mutual Exclusivity)
 * -------------------------------------------------------
 * - Process edges in descending order of score
 * - For each edge (i,j):
 *   1. Check mutual exclusivity: skip if either station i or j is already
 * active
 *   2. Determine transfer quantity: q_ij = min(remaining_surplus_i,
 * remaining_deficit_j)
 *   3. Incrementally update travel time upper bound:
 *      TravelUB(A') = s(A') + 2*b(A')
 *      where s(A') = max spanning star, b(A') = max depot distance
 *   4. Check time feasibility: TravelUB(A') + LoadTime + q_ij*t_load ≤ T
 *   5. If feasible, accept transfer and mark both stations as active
 *
 * Phase 2: Residual Flow Optimization (Dynamic UDF-Based Matching)
 * -----------------------------------------------------------------
 * - For active stations with remaining capacity:
 *   1. Compute DYNAMIC marginal UDF gains for each station (accounts for units
 * already transferred) Δ_i^m = UDF(current_inv - (m-1)) - UDF(current_inv - m)
 * for surplus station i Δ_j^m = UDF(current_inv + (m-1)) - UDF(current_inv + m)
 * for deficit station j
 *   2. Find best pair (i*,j*) by MAXIMUM edge score: σ_ij = (Δ_i + Δ_j) /
 * (2*t_load) This prioritizes pairs with highest marginal UDF reduction per
 * unit time
 *   3. Determine quantity: q = min(remaining_surplus, remaining_deficit)
 *   4. Check time feasibility: TotalTime + q*t_load ≤ T
 *   5. If feasible, add transfer and update remaining capacities and tracking
 * counters
 *   6. Continue until no more feasible/beneficial transfers (edge_score > 0)
 *
 * Key Improvement: Phase 2 now uses objective-aligned UDF-based scoring instead
 * of dissimilarity-based selection, ensuring consistency with the UDF
 * maximization objective.
 *
 * Output:
 * - Vector of accepted transfers: {(surplus_id, deficit_id, quantity)}
 * - Travel time upper bound: s(A) + 2*b(A) (excludes load time)
 *
 * @param sorted_edges Edge candidates sorted by descending score
 * @param stations All station data (for capacity and UDF)
 * @param travel_time_matrix N×N travel time matrix
 * @param dissimilarity_matrix N×N composite distance matrix (unused in current
 * version)
 * @param time_budget Maximum allowed total time (travel + load)
 * @param t_load Time to load/unload one bike
 * @param udf_at UDF function: udf_at(station_id, inventory) → UDF value
 * @return Pair of {accepted_transfers, travel_time_upper_bound}
 */
std::pair<std::vector<core::Transfer>, double> BuildTransfersFromCandidates(
    const std::vector<EdgeData>& sorted_edges,
    std::span<const core::Station> stations,
    const DurationMatrix& travel_time_matrix,
    [[maybe_unused]] const DurationMatrix& dissimilarity_matrix,
    double time_budget, double t_load,
    const std::function<double(int, int)>& udf_at) {
  std::vector<core::Transfer> accepted_transfers;
  std::set<int> active_stations;

  // Track remaining capacity for each station
  std::unordered_map<int, int> remaining_surplus;
  std::unordered_map<int, int> remaining_deficit;

  // Initialize remaining capacity from all stations in sorted edges
  for (const auto& edge : sorted_edges) {
    if (!remaining_surplus.contains(edge.surplus_id_)) {
      remaining_surplus[edge.surplus_id_] =
          stations[edge.surplus_id_].Surplus();
    }
    if (!remaining_deficit.contains(edge.deficit_id_)) {
      remaining_deficit[edge.deficit_id_] =
          stations[edge.deficit_id_].Deficit();
    }
  }

  // State for incremental time calculation
  std::vector<int> current_nodes;
  std::vector<double> sum_to_current_nodes;
  double current_star = 0.0;
  double current_depot_bounds = 0.0;
  double current_load_time = 0.0;

  // ===== ROUND 1: Sequential edge addition (mutually exclusive) =====
  for (const auto& edge : sorted_edges) {
    constexpr int depot = 0;
    int surplus_id = edge.surplus_id_;
    int deficit_id = edge.deficit_id_;

    // Skip if either station already active (maintain mutual exclusivity)
    if (active_stations.contains(surplus_id) ||
        active_stations.contains(deficit_id)) {
      continue;
    }

    // Compute maximum transfer quantity based on remaining capacity
    int max_quantity =
        std::min(remaining_surplus[surplus_id], remaining_deficit[deficit_id]);
    if (max_quantity <= 0) {
      continue;
    }

    // Incrementally update travel time bounds (independent of quantity)
    double test_star = current_star;
    double test_depot_bounds = current_depot_bounds;
    std::vector<int> test_nodes = current_nodes;
    std::vector<double> test_sums = sum_to_current_nodes;

    UpdateMaxSpanningStarIncremental(surplus_id, travel_time_matrix, test_nodes,
                                     test_sums, test_star);
    UpdateDepotBoundsIncremental(surplus_id, travel_time_matrix, depot,
                                 test_depot_bounds);
    UpdateMaxSpanningStarIncremental(deficit_id, travel_time_matrix, test_nodes,
                                     test_sums, test_star);
    UpdateDepotBoundsIncremental(deficit_id, travel_time_matrix, depot,
                                 test_depot_bounds);

    double test_travel_time = test_star + (2 * test_depot_bounds);

    // Calculate maximum feasible quantity based on remaining time budget
    double remaining_time_budget =
        time_budget - (current_load_time + test_travel_time);
    if (remaining_time_budget <= 0) {
      continue;
    }  // No time left for any transfers

    int feasible_quantity =
        static_cast<int>(remaining_time_budget / (2 * t_load));
    int quantity = std::min(max_quantity, feasible_quantity);

    if (quantity <= 0) {
      continue;
    }  // No feasible quantity

    // Check time feasibility with the calculated quantity
    double incremental_load_time = 2 * quantity * t_load;
    double test_load_time = current_load_time + incremental_load_time;
    double test_total_time = test_travel_time + test_load_time;
    if (test_total_time <= time_budget) {
      // Accept this transfer
      accepted_transfers.push_back(
          core::Transfer::MakeUsable(surplus_id, deficit_id, quantity));

      active_stations.insert(surplus_id);
      active_stations.insert(deficit_id);

      remaining_surplus[surplus_id] -= quantity;
      remaining_deficit[deficit_id] -= quantity;

      // Commit the incremental time updates
      current_nodes = std::move(test_nodes);
      sum_to_current_nodes = std::move(test_sums);
      current_star = test_star;
      current_depot_bounds = test_depot_bounds;
      current_load_time = test_load_time;
    }
  }

  // ===== ROUND 2: Residual flow matching (one-to-many capture) =====
  // Collect ALL stations with remaining capacity (not just those activated in
  // Phase 1) Per proposal Section 3.2.2: "R+ = { i in C_v^+ : r_i^+ > 0 }, R^-
  // = { j in C_v^- : r_j^- > 0 } (all stations with remaining capacity, not
  // just those activated in Phase 1)"
  std::vector<int> surplus_with_remaining;
  std::vector<int> deficit_with_remaining;

  for (const auto& [sid, remaining] : remaining_surplus) {
    if (remaining > 0) {
      surplus_with_remaining.push_back(sid);
    }
  }
  for (const auto& [sid, remaining] : remaining_deficit) {
    if (remaining > 0) {
      deficit_with_remaining.push_back(sid);
    }
  }

  // Track how many units have been transferred from/to each station
  // This is needed to compute dynamic marginal gains
  std::unordered_map<int, int> units_already_sent;
  std::unordered_map<int, int> units_already_received;

  // Initialize with units transferred in Phase 1
  for (const auto& edge : sorted_edges) {
    if (!units_already_sent.contains(edge.surplus_id_)) {
      units_already_sent[edge.surplus_id_] =
          stations[edge.surplus_id_].Surplus() -
          remaining_surplus[edge.surplus_id_];
    }
    if (!units_already_received.contains(edge.deficit_id_)) {
      units_already_received[edge.deficit_id_] =
          stations[edge.deficit_id_].Deficit() -
          remaining_deficit[edge.deficit_id_];
    }
  }

  // OPTIMIZATION: Precompute marginal UDF values for O(1) lookups
  // This avoids repeated UDF function calls in Phase 2
  MarginalCache marginal_cache;
  marginal_cache.Precompute(surplus_with_remaining, deficit_with_remaining,
                            stations, udf_at);

  // OPTIMIZATION: Use priority queue for O(R log R) instead of O(R²) per
  // iteration Key insight: We only need to recompute scores for pairs involving
  // modified stations, but for simplicity and correctness, we use a "lazy"
  // priority queue where scores are recomputed on-demand when a pair is popped

  struct DynamicEdgePair {
    int surplus_id;
    int deficit_id;
    double score;  // Edge score at time of insertion

    // Note: std::priority_queue is a max-heap by default with operator<
    // We want max score, so we reverse the comparison
    bool operator<(const DynamicEdgePair& other) const {
      return score < other.score;  // Higher score = higher priority
    }
  };

  // Lambda to compute current edge score for a pair using cached marginals
  auto compute_edge_score = [&](int s_id, int d_id) -> double {
    // Use cached marginals instead of calling ComputeMarginalSurplus/Deficit
    const double delta_surplus =
        marginal_cache.GetSurplusMarginal(s_id, units_already_sent[s_id]);
    const double delta_deficit =
        marginal_cache.GetDeficitMarginal(d_id, units_already_received[d_id]);
    return (delta_surplus + delta_deficit) / (2.0 * t_load);
  };

  // Initialize priority queue with all pairs
  std::priority_queue<DynamicEdgePair> edge_queue;
  for (int s_id : surplus_with_remaining) {
    for (int d_id : deficit_with_remaining) {
      double score = compute_edge_score(s_id, d_id);
      if (score > 0.0) {  // Only add beneficial pairs
        edge_queue.push({s_id, d_id, score});
      }
    }
  }

  // Continue adding transfers while queue has beneficial pairs
  while (!edge_queue.empty()) {
    // Pop best candidate pair
    auto best_pair = edge_queue.top();
    edge_queue.pop();

    // Lazy evaluation: recompute score to check if still valid
    // (stations may have been exhausted or marginals changed)
    if (remaining_surplus[best_pair.surplus_id] == 0 ||
        remaining_deficit[best_pair.deficit_id] == 0) {
      continue;  // Station exhausted, skip
    }

    double current_score =
        compute_edge_score(best_pair.surplus_id, best_pair.deficit_id);

    // If score degraded significantly due to other transfers, re-insert with
    // updated score
    constexpr double kScoreToleranceRatio = 0.9;  // 10% degradation tolerance
    if (current_score < best_pair.score * kScoreToleranceRatio &&
        current_score > 0.0) {
      edge_queue.push(
          {best_pair.surplus_id, best_pair.deficit_id, current_score});
      continue;  // Try next pair
    }

    int best_surplus = best_pair.surplus_id;
    int best_deficit = best_pair.deficit_id;
    double best_edge_score = current_score;

    // Skip if edge score is non-positive (no benefit)
    if (best_edge_score <= 0.0) {
      break;  // No more beneficial pairs
    }

    // Compute maximum transfer quantity based on remaining capacity
    int max_quantity = std::min(remaining_surplus[best_surplus],
                                remaining_deficit[best_deficit]);
    if (max_quantity <= 0) {
      break;
    }

    // Update travel time if engaging previously inactive stations
    constexpr int depot = 0;
    double test_star = current_star;
    double test_depot_bounds = current_depot_bounds;
    std::vector<int> test_nodes = current_nodes;
    std::vector<double> test_sums = sum_to_current_nodes;

    if (!active_stations.contains(best_surplus)) {
      UpdateMaxSpanningStarIncremental(best_surplus, travel_time_matrix,
                                       test_nodes, test_sums, test_star);
      UpdateDepotBoundsIncremental(best_surplus, travel_time_matrix, depot,
                                   test_depot_bounds);
    }
    if (!active_stations.contains(best_deficit)) {
      UpdateMaxSpanningStarIncremental(best_deficit, travel_time_matrix,
                                       test_nodes, test_sums, test_star);
      UpdateDepotBoundsIncremental(best_deficit, travel_time_matrix, depot,
                                   test_depot_bounds);
    }

    double test_travel_time = test_star + (2 * test_depot_bounds);

    // Calculate maximum feasible quantity based on remaining time budget
    double remaining_time_budget =
        time_budget - (test_travel_time + current_load_time);
    if (remaining_time_budget <= 0) {
      // Can't accommodate these stations due to travel time, try other pairs
      // Remove this pair from consideration for this iteration
      // by marking them as infeasible (set score threshold)
      break;
    }

    int feasible_quantity =
        static_cast<int>(remaining_time_budget / (2 * t_load));
    int quantity = std::min(max_quantity, feasible_quantity);

    if (quantity <= 0) {
      break;
    }  // No feasible quantity

    // Check time feasibility with the calculated quantity
    double incremental_load_time = 2 * quantity * t_load;
    double test_total_time =
        test_travel_time + current_load_time + incremental_load_time;

    if (test_total_time <= time_budget) {
      // Accept this residual transfer
      accepted_transfers.push_back(
          core::Transfer::MakeUsable(best_surplus, best_deficit, quantity));

      // Mark stations as active and commit travel time updates
      if (!active_stations.contains(best_surplus)) {
        active_stations.insert(best_surplus);
      }
      if (!active_stations.contains(best_deficit)) {
        active_stations.insert(best_deficit);
      }
      current_nodes = std::move(test_nodes);
      sum_to_current_nodes = std::move(test_sums);
      current_star = test_star;
      current_depot_bounds = test_depot_bounds;

      remaining_surplus[best_surplus] -= quantity;
      remaining_deficit[best_deficit] -= quantity;
      current_load_time += incremental_load_time;

      // Update tracking of units transferred (for dynamic marginal gain
      // computation)
      units_already_sent[best_surplus] += quantity;
      units_already_received[best_deficit] += quantity;

      // Note: No need to manually remove from lists - priority queue handles
      // this via lazy evaluation (exhausted stations are skipped when popped)
    } else {
      // Can't add any more transfers within time budget
      break;
    }
  }

  // Calculate final travel time (NOT total time)
  double final_travel_time = current_star + (2 * current_depot_bounds);

  return {accepted_transfers, final_travel_time};
}

std::pair<std::vector<int>, std::vector<int>> SplitClusterIntoSurplusAndDeficit(
    const core::Cluster& cluster,
    const std::span<const core::Station> stations) {
  std::vector<int> surplus_ids;
  surplus_ids.reserve(cluster.station_ids.size());
  std::vector<int> deficit_ids;
  deficit_ids.reserve(cluster.station_ids.size());

  for (int sid : cluster.station_ids) {
    if (stations[sid].Surplus() > 0) {
      surplus_ids.push_back(sid);
    } else if (stations[sid].Deficit() > 0) {
      deficit_ids.push_back(sid);
    }
  }
  return {surplus_ids, deficit_ids};
}

/**
 * Single-pass transfer selection using only first marginals.
 *
 * This is a simplified version that:
 * 1. Iterates through pre-sorted edges (by first-marginal score)
 * 2. Greedily allocates transfers while respecting time budget
 * 3. Allows multiple transfers per station (no mutual exclusivity)
 * 4. Skips Phase 2 entirely (no m-th marginal recomputation)
 *
 * Key differences from two-phase:
 * - No MarginalCache precomputation
 * - No priority queue for dynamic re-scoring
 * - Single linear pass through edges
 * - All computation can be done with pre-computed edge scores
 *
 * Optimization: Uses in-place modification with undo pattern instead of
 * expensive vector copies. This reduces O(N) copies per edge to O(N) undo
 * operations only when rejected.
 */
std::pair<std::vector<core::Transfer>, double>
BuildTransfersFromCandidatesSinglePass(
    const std::vector<EdgeData>& sorted_edges,
    std::span<const core::Station> stations,
    const DurationMatrix& travel_time_matrix, double time_budget,
    double t_load) {
  std::vector<core::Transfer> accepted_transfers;
  std::set<int> active_stations;

  // Track remaining capacity for each station
  std::unordered_map<int, int> remaining_surplus;
  std::unordered_map<int, int> remaining_deficit;

  // Initialize remaining capacity from all stations in sorted edges
  for (const auto& edge : sorted_edges) {
    if (!remaining_surplus.contains(edge.surplus_id_)) {
      remaining_surplus[edge.surplus_id_] =
          stations[edge.surplus_id_].Surplus();
    }
    if (!remaining_deficit.contains(edge.deficit_id_)) {
      remaining_deficit[edge.deficit_id_] =
          stations[edge.deficit_id_].Deficit();
    }
  }

  // State for incremental time calculation
  std::vector<int> current_nodes;
  std::vector<double> sum_to_current_nodes;
  double current_star = 0.0;
  double current_depot_bounds = 0.0;
  double current_load_time = 0.0;

  // Single greedy pass through sorted edges
  for (const auto& edge : sorted_edges) {
    constexpr int depot = 0;
    int surplus_id = edge.surplus_id_;
    int deficit_id = edge.deficit_id_;

    // Check remaining capacity
    int max_quantity =
        std::min(remaining_surplus[surplus_id], remaining_deficit[deficit_id]);
    if (max_quantity <= 0) {
      continue;
    }

    // Check if stations are new (need time update)
    bool surplus_new = !active_stations.contains(surplus_id);
    bool deficit_new = !active_stations.contains(deficit_id);

    // Tentative time values (start from current committed values)
    double test_star = current_star;
    double test_depot_bounds = current_depot_bounds;

    // Track which stations were added for potential undo (LIFO order)
    // first_added is added first, second_added (if any) is added second
    int first_added = -1;
    int second_added = -1;

    // Update in-place (will undo if rejected)
    if (surplus_new) {
      UpdateMaxSpanningStarIncremental(surplus_id, travel_time_matrix,
                                       current_nodes, sum_to_current_nodes,
                                       test_star);
      UpdateDepotBoundsIncremental(surplus_id, travel_time_matrix, depot,
                                   test_depot_bounds);
      first_added = surplus_id;
    }
    if (deficit_new) {
      UpdateMaxSpanningStarIncremental(deficit_id, travel_time_matrix,
                                       current_nodes, sum_to_current_nodes,
                                       test_star);
      UpdateDepotBoundsIncremental(deficit_id, travel_time_matrix, depot,
                                   test_depot_bounds);
      if (first_added == -1) {
        first_added = deficit_id;
      } else {
        second_added = deficit_id;
      }
    }

    double test_travel_time = test_star + (2 * test_depot_bounds);

    // Calculate maximum feasible quantity based on remaining time budget
    double remaining_time_budget =
        time_budget - (current_load_time + test_travel_time);

    bool accepted = false;
    int quantity = 0;

    if (remaining_time_budget > 0) {
      int feasible_quantity =
          static_cast<int>(remaining_time_budget / (2 * t_load));
      quantity = std::min(max_quantity, feasible_quantity);

      if (quantity > 0) {
        // Check time feasibility with the calculated quantity
        double incremental_load_time = 2 * quantity * t_load;
        double test_total_time =
            test_travel_time + current_load_time + incremental_load_time;

        if (test_total_time <= time_budget) {
          accepted = true;
        }
      }
    }

    if (accepted) {
      // Accept this transfer - commit the state
      accepted_transfers.push_back(
          core::Transfer::MakeUsable(surplus_id, deficit_id, quantity));

      active_stations.insert(surplus_id);
      active_stations.insert(deficit_id);
      remaining_surplus[surplus_id] -= quantity;
      remaining_deficit[deficit_id] -= quantity;

      // Commit time updates (current_nodes/sum_to_current_nodes already
      // updated)
      current_star = test_star;
      current_depot_bounds = test_depot_bounds;
      current_load_time += 2 * quantity * t_load;
    } else {
      // Reject - undo any stations we added (reverse order: LIFO)
      if (second_added != -1) {
        UndoMaxSpanningStarUpdate(second_added, travel_time_matrix,
                                  current_nodes, sum_to_current_nodes);
      }
      if (first_added != -1) {
        UndoMaxSpanningStarUpdate(first_added, travel_time_matrix,
                                  current_nodes, sum_to_current_nodes);
      }
      // Note: test_depot_bounds is local and doesn't need undo
      // current_depot_bounds retains its pre-modification value
    }
  }

  double final_travel_time = current_star + (2 * current_depot_bounds);
  return {accepted_transfers, final_travel_time};
}

}  // namespace brpclust::evaluation::ats_utils