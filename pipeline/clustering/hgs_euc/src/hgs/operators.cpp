#include "hgs/operators.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <ranges>

#include "utils/random_utils.hpp"

namespace brpclust::hgs::operators {

// Helper functions to format numeric values for display
std::string FormatValue(double value) {
  if (std::isinf(value) || value >= std::numeric_limits<double>::max()) {
    return "INF";
  }
  return fmt::format("{:.6f}", value);
}

// Adaptive sampling helper for scalability
// Implements first-improvement with optional computational budget
// Uses random sampling to avoid expensive shuffling of large candidate lists
template <typename CandidateType, typename EvaluatorFunc>
std::pair<bool, std::optional<CandidateType>> AdaptiveCandidateSearch(
    std::vector<CandidateType>& candidates, const Parameters& params,
    EvaluatorFunc&& evaluate_and_check_improvement) {
  if (candidates.empty()) {
    return {false, std::nullopt};
  }

  // Apply computational budget if set (0 or negative means unlimited)
  const int max_evals = params.GetMaxAtsEvaluationsPerOperator();
  const int candidates_to_check =
      (max_evals > 0) ? std::min(max_evals, static_cast<int>(candidates.size()))
                      : static_cast<int>(candidates.size());

  // OPTIMIZATION: Use random sampling instead of full shuffle
  // Shuffling 10k+ candidates is expensive; random sampling is O(budget)
  // instead of O(n)
  std::vector<int> sampled_indices;
  if (candidates_to_check < static_cast<int>(candidates.size())) {
    // Need sampling - generate random unique indices
    sampled_indices.reserve(candidates_to_check);
    std::vector<int> all_indices(candidates.size());
    std::iota(all_indices.begin(), all_indices.end(), 0);
    std::ranges::shuffle(all_indices, utils::GetThreadLocalRNG());
    sampled_indices.assign(all_indices.begin(),
                           all_indices.begin() + candidates_to_check);
  } else {
    // Evaluate all candidates - no sampling needed
    sampled_indices.resize(candidates.size());
    std::iota(sampled_indices.begin(), sampled_indices.end(), 0);
  }

  // First-improvement search: accept first move that improves
  for (int idx : sampled_indices) {
    if (evaluate_and_check_improvement(candidates[idx])) {
      // Found an improving move - return it (first-improvement)
      return {true, candidates[idx]};
    }
  }

  // No improving move found
  return {false, std::nullopt};
}

// Helper function: Compute Complementary FitScore for a station evaluating a
// cluster Returns average similarity to complementary stations
// (surplus→deficit, deficit→surplus) Returns 0.0 if no complementary stations
// exist or if the station is balanced
// HIGHER FitScore = BETTER fit
double ComputeFitScore(
    const int station_id, const Cluster& cluster,
    const std::vector<Station>& stations,
    [[maybe_unused]] const std::vector<std::vector<double>>&
        dissimilarity_matrix,
    const std::vector<std::vector<double>>& similarity_matrix) {
  const auto station_status = stations[station_id].Status();

  // Balanced stations are not used in operator candidate selection
  if (station_status == core::StationStatus::kBalanced) {
    return 0.0;
  }

  // Find complementary stations in the cluster
  std::vector<int> complementary_stations;

  for (const int other_id : cluster.station_ids) {
    const auto other_status = stations[other_id].Status();

    if ((station_status == core::StationStatus::kSurplus &&
         other_status == core::StationStatus::kDeficit) ||
        (station_status == core::StationStatus::kDeficit &&
         other_status == core::StationStatus::kSurplus)) {
      complementary_stations.push_back(other_id);
    }
  }

  // If no complementary stations exist, return 0.0 (no fit)
  if (complementary_stations.empty()) {
    return 0.0;
  }

  // Compute average similarity to complementary stations
  double sum_similarity = 0.0;

  for (const int comp_id : complementary_stations) {
    const double similarity_value = similarity_matrix[station_id][comp_id];
    sum_similarity += similarity_value;

    // Debug check for negative similarity
    if (similarity_value < 0.0) {
      fmt::print(
          "  [FitScore ERROR] NEGATIVE similarity detected! station {} -> "
          "station {}: {:.6f}\n",
          station_id, comp_id, similarity_value);
    }
  }

  const double average_similarity =
      sum_similarity / static_cast<double>(complementary_stations.size());

  return average_similarity;
}

// Helper function: Find the Nearest Cluster Neighbor (NCN) using dissimilarity
// matrix Returns the station in the cluster with minimum dissimilarity to
// station_id Returns -1 if no other station found in cluster
int FindNearestClusterNeighbor(
    const int station_id, const Cluster& cluster,
    const std::vector<std::vector<double>>& dissimilarity_matrix) {
  double min_dissimilarity = std::numeric_limits<double>::infinity();
  int ncn = -1;

  for (const int other_id : cluster.station_ids) {
    if (other_id == station_id) {
      continue;
    }

    const double dist = dissimilarity_matrix[station_id][other_id];
    if (dist < min_dissimilarity) {
      min_dissimilarity = dist;
      ncn = other_id;
    }
  }

  return ncn;
}

// Relocate a station to a different cluster using Complementary FitScore
// Uses Granular Search: only checks clusters containing nearest neighbors
std::pair<bool, bool> RelocateStation(
    Solution& solution,
    const std::vector<std::vector<double>>& dissimilarity_matrix,
    const std::vector<std::vector<double>>& similarity_matrix,
    const std::vector<std::vector<double>>& duration_matrix,
    ClusterEvaluatorCache& evaluator, const std::vector<Station>& stations,
    const Parameters& params,
    const std::vector<std::vector<int>>& nearest_neighbors) {
  auto& clusters = solution.clusters;
  constexpr double k_eps = 1e-9;

  // Build station-to-cluster mapping for Granular Search (O(N))
  std::vector<int> station_to_cluster(stations.size(), -1);
  for (size_t c = 0; c < clusters.size(); ++c) {
    for (int s : clusters[c].station_ids) {
      station_to_cluster[static_cast<size_t>(s)] = static_cast<int>(c);
    }
  }

  // Step 1: Find heuristic candidates - stations with better fit elsewhere
  struct RelocateCandidate {
    int station_id;
    int from_cluster;
    int to_cluster;
    double current_fit;
    double best_fit;
  };

  std::vector<RelocateCandidate> candidates;

  DebugPrint(params,
             "\n[RelocateStation] Searching for relocation candidates "
             "(Granular Search)...\n");

  // Limit search: examine at most N stations to control computational cost
  const int max_stations_to_examine = params.GetMaxAtsEvaluationsPerOperator();
  int stations_examined = 0;

  // Granular Search: only check top-k nearest neighbors
  // Reduced from 20 to 10 for faster convergence when population is stable
  constexpr int kGranularLimit = 10;

  // Randomize cluster iteration order to avoid sequential bias
  std::vector<int> cluster_order(clusters.size());
  std::iota(cluster_order.begin(), cluster_order.end(), 0);
  std::ranges::shuffle(cluster_order, utils::GetThreadLocalRNG());

  // Get cluster size constraints
  const int min_cluster_size = params.GetMinClusterSize();
  const int max_cluster_size = params.GetMaxClusterSize();

  for (int cluster_idx : cluster_order) {
    const auto& cluster_u = clusters[cluster_idx];
    // Check min_cluster_size constraint: can't move from cluster at minimum
    if (static_cast<int>(cluster_u.station_ids.size()) <= min_cluster_size) {
      continue;  // Can't move from a cluster at or below min size
    }

    DebugPrint(params, "[RelocateStation] Examining cluster {} (size={})\n",
               cluster_idx, cluster_u.station_ids.size());

    for (const int station_id : cluster_u.station_ids) {
      // Early-stop: limit stations examined to control FitScore calls
      if (max_stations_to_examine > 0 &&
          ++stations_examined > max_stations_to_examine) {
        goto relocate_search_done;
      }
      // Skip balanced stations
      if (stations[station_id].Status() == core::StationStatus::kBalanced) {
        continue;
      }

      DebugPrint(params,
                 "[RelocateStation] Evaluating station {} from cluster {}\n",
                 station_id, cluster_idx);

      // Compute current fit (using similarity - higher is better)
      const double current_fit =
          ComputeFitScore(station_id, cluster_u, stations, dissimilarity_matrix,
                          similarity_matrix);

      DebugPrint(params, "  Current fit in cluster {}: {}\n", cluster_idx,
                 FormatValue(current_fit));

      // GRANULAR SEARCH: Only check clusters containing nearest neighbors
      std::vector<int> candidate_clusters;
      candidate_clusters.reserve(kGranularLimit);

      const auto& neighbors =
          nearest_neighbors[static_cast<size_t>(station_id)];
      int neighbors_checked = 0;

      for (int neighbor_id : neighbors) {
        if (neighbors_checked >= kGranularLimit) break;
        int target_c = station_to_cluster[static_cast<size_t>(neighbor_id)];
        if (target_c != -1 && target_c != cluster_idx) {
          candidate_clusters.push_back(target_c);
        }
        neighbors_checked++;
      }

      // Remove duplicates
      std::sort(candidate_clusters.begin(), candidate_clusters.end());
      auto last =
          std::unique(candidate_clusters.begin(), candidate_clusters.end());
      candidate_clusters.erase(last, candidate_clusters.end());

      // Find the best alternative cluster among candidates only
      double best_fit = -std::numeric_limits<double>::infinity();
      int best_cluster = -1;

      for (int other_cluster : candidate_clusters) {
        // Check max_cluster_size constraint: skip clusters at maximum
        if (static_cast<int>(clusters[static_cast<size_t>(other_cluster)]
                                 .station_ids.size()) >= max_cluster_size) {
          continue;  // Can't add to a cluster already at max size
        }

        const double fit = ComputeFitScore(
            station_id, clusters[static_cast<size_t>(other_cluster)], stations,
            dissimilarity_matrix, similarity_matrix);

        DebugPrint(params, "  Fit in cluster {}: {}\n", other_cluster,
                   FormatValue(fit));

        if (fit > best_fit) {
          best_fit = fit;
          best_cluster = other_cluster;
        }
      }

      DebugPrint(params, "  Best alternative: cluster {} with fit {}\n",
                 best_cluster, FormatValue(best_fit));

      // Add to candidates if best_fit > current_fit (station has better fit
      // elsewhere)
      if (best_cluster != -1 && best_fit > current_fit) {
        const double improvement = best_fit - current_fit;
        DebugPrint(params,
                   "  ✓ CANDIDATE: station {} from cluster {} to cluster {} "
                   "(current={}, best={}, improvement={})\n",
                   station_id, cluster_idx, best_cluster,
                   FormatValue(current_fit), FormatValue(best_fit),
                   FormatValue(improvement));
        candidates.push_back(
            {station_id, cluster_idx, best_cluster, current_fit, best_fit});
      } else {
        DebugPrint(params,
                   "  ✗ Not a candidate (best_fit={} <= current_fit={})\n",
                   FormatValue(best_fit), FormatValue(current_fit));
      }
    }
  }

relocate_search_done:
  DebugPrint(params,
             "[RelocateStation] Found {} candidates (examined {} stations)\n",
             candidates.size(), stations_examined);

  // Step 2: First-Improvement Evaluation (no sub-sampling needed)
  // Since we already limited generation, evaluate all generated candidates
  if (!candidates.empty()) {
    DebugPrint(
        params,
        "[RelocateStation] Evaluating {} candidates (first-improvement)\n",
        candidates.size());

    // Evaluate candidates sequentially, accept first improvement
    for (size_t eval_idx = 0; eval_idx < candidates.size(); ++eval_idx) {
      const auto& cand = candidates[eval_idx];

      Cluster& cluster_from = clusters[cand.from_cluster];
      Cluster& cluster_to = clusters[cand.to_cluster];

      // Evaluate before relocation
      const auto& eval_from_before = evaluator.GetEvaluation(
          cluster_from, stations, duration_matrix, dissimilarity_matrix);
      const auto& eval_to_before = evaluator.GetEvaluation(
          cluster_to, stations, duration_matrix, dissimilarity_matrix);
      const double obj_before =
          eval_from_before.udf_drop + eval_to_before.udf_drop;

      // Apply relocation tentatively
      std::erase(cluster_from.station_ids, cand.station_id);
      cluster_to.station_ids.push_back(cand.station_id);

      // Note: No InvalidateCluster here - the cache key is based on station_ids,
      // so modified clusters will naturally miss the cache

      // Evaluate after relocation
      const auto& eval_from_after = evaluator.GetEvaluation(
          cluster_from, stations, duration_matrix, dissimilarity_matrix);
      const auto& eval_to_after = evaluator.GetEvaluation(
          cluster_to, stations, duration_matrix, dissimilarity_matrix);
      const double obj_after =
          eval_from_after.udf_drop + eval_to_after.udf_drop;

      // Check if this move improves (first-improvement)
      if (obj_after > obj_before + k_eps) {
        DebugPrint(params, "RelocateStation ACCEPTED: delta={:.6f}\n",
                   obj_after - obj_before);

        // Recenter medoids
        for (const int affected_cluster :
             {cand.from_cluster, cand.to_cluster}) {
          Cluster& cluster = clusters[affected_cluster];
          if (cluster.station_ids.empty()) {
            continue;
          }

          double best_sum = std::numeric_limits<double>::infinity();
          int best_medoid = -1;
          for (const int station : cluster.station_ids) {
            double sum_dissimilarity = 0.0;
            for (const int other_station : cluster.station_ids) {
              sum_dissimilarity += dissimilarity_matrix[station][other_station];
            }
            if (sum_dissimilarity < best_sum ||
                (std::abs(sum_dissimilarity - best_sum) < k_eps &&
                 station < best_medoid)) {
              best_sum = sum_dissimilarity;
              best_medoid = station;
            }
          }
          cluster.medoid_id = best_medoid;
        }

        return {true, true};  // Accept first improvement
      }

      // Revert relocation - no need to invalidate, original state is restored
      std::erase(cluster_to.station_ids, cand.station_id);
      cluster_from.station_ids.push_back(cand.station_id);
    }

    // No improvement found
    DebugPrint(
        params,
        "RelocateStation: No improvement found in {} evaluated candidates\n",
        candidates.size());
    return {false, true};
  }

  // Step 2b: Fallback path if no heuristic candidates found
  {
    int station_id = 0;
    int from_cluster = 0;
    int to_cluster = 0;
    // Fallback path: random station from random cluster to random destination
    // Filter balanced stations consistent with heuristic path
    std::vector<std::pair<int, int>> valid_moves;  // (cluster_idx, station_id)
    for (int cidx = 0; cidx < static_cast<int>(clusters.size()); ++cidx) {
      if (clusters[cidx].station_ids.size() > 1) {
        for (int sid : clusters[cidx].station_ids) {
          // Skip balanced stations (consistent with markdown specification)
          if (stations[sid].Status() != core::StationStatus::kBalanced) {
            valid_moves.emplace_back(cidx, sid);
          }
        }
      }
    }

    if (valid_moves.empty()) {
      DebugPrint(params,
                 "RelocateStation: No valid moves available (no non-balanced "
                 "stations in multi-station clusters)\n");
      return {false, true};
    }

    // Pick a random (cluster, station) pair from valid_moves
    const int move_idx =
        utils::RandomInt(0, static_cast<int>(valid_moves.size()) - 1);
    from_cluster = valid_moves[move_idx].first;
    station_id = valid_moves[move_idx].second;

    // Pick random destination cluster
    to_cluster = utils::RandomInt(0, static_cast<int>(clusters.size()) - 1);
    while (to_cluster == from_cluster && clusters.size() > 1) {
      to_cluster = utils::RandomInt(0, static_cast<int>(clusters.size()) - 1);
    }

    DebugPrint(params,
               "RelocateStation: Random fallback - selected station={}, "
               "from={}, to={}\n",
               station_id, from_cluster, to_cluster);

    // Evaluate the random fallback move
    Cluster& cluster_from = clusters[from_cluster];
    Cluster& cluster_to = clusters[to_cluster];

    const auto& eval_from_before = evaluator.GetEvaluation(
        cluster_from, stations, duration_matrix, dissimilarity_matrix);
    const auto& eval_to_before = evaluator.GetEvaluation(
        cluster_to, stations, duration_matrix, dissimilarity_matrix);
    const double obj_before =
        eval_from_before.udf_drop + eval_to_before.udf_drop;

    // Apply move
    std::erase(cluster_from.station_ids, station_id);
    cluster_to.station_ids.push_back(station_id);

    const auto& eval_from_after = evaluator.GetEvaluation(
        cluster_from, stations, duration_matrix, dissimilarity_matrix);
    const auto& eval_to_after = evaluator.GetEvaluation(
        cluster_to, stations, duration_matrix, dissimilarity_matrix);
    const double obj_after = eval_from_after.udf_drop + eval_to_after.udf_drop;

    if (obj_after > obj_before + k_eps) {
      DebugPrint(params, "RelocateStation ACCEPTED (fallback): delta={:.6f}\n",
                 obj_after - obj_before);

      // Recenter medoids
      for (const int affected_cluster : {from_cluster, to_cluster}) {
        Cluster& cluster = clusters[affected_cluster];
        if (cluster.station_ids.empty()) {
          continue;
        }

        double best_sum = std::numeric_limits<double>::infinity();
        int best_medoid = -1;
        for (const int station : cluster.station_ids) {
          double sum_dissimilarity = 0.0;
          for (const int other_station : cluster.station_ids) {
            sum_dissimilarity += dissimilarity_matrix[station][other_station];
          }
          if (sum_dissimilarity < best_sum ||
              (std::abs(sum_dissimilarity - best_sum) < k_eps &&
               station < best_medoid)) {
            best_sum = sum_dissimilarity;
            best_medoid = station;
          }
        }
        cluster.medoid_id = best_medoid;
      }
      return {true, true};
    }

    // Revert move
    std::erase(cluster_to.station_ids, station_id);
    cluster_from.station_ids.push_back(station_id);

    DebugPrint(params, "RelocateStation REJECTED (fallback): delta={:.6f}\n",
               obj_after - obj_before);
    return {false, true};
  }
}

// Relocate a tightly linked pair of stations to a different cluster
// Parameter-free: uses heuristic candidate selection with random fallback
std::pair<bool, bool> RelocatePair(
    Solution& solution,
    const std::vector<std::vector<double>>& dissimilarity_matrix,
    const std::vector<std::vector<double>>& similarity_matrix,
    const std::vector<std::vector<double>>& duration_matrix,
    ClusterEvaluatorCache& evaluator, const std::vector<Station>& stations,
    const Parameters& params) {
  auto& clusters = solution.clusters;
  constexpr double k_eps = 1e-9;

  // Step 1: Find heuristic candidates - pairs with better fit elsewhere
  struct RelocatePairCandidate {
    int station_i;
    int station_j;
    int from_cluster;
    int to_cluster;
    double current_fit;
    double best_fit;
  };

  std::vector<RelocatePairCandidate> candidates;

  DebugPrint(params,
             "\n[RelocatePair] Searching for pair relocation candidates...\n");

  // Limit search: examine at most N stations
  const int max_stations_to_examine = params.GetMaxAtsEvaluationsPerOperator();
  int stations_examined = 0;

  // Randomize cluster iteration order to avoid sequential bias
  std::vector<int> cluster_order(clusters.size());
  std::iota(cluster_order.begin(), cluster_order.end(), 0);
  std::ranges::shuffle(cluster_order, utils::GetThreadLocalRNG());

  // Get cluster size constraints
  const int min_cluster_size = params.GetMinClusterSize();
  const int max_cluster_size = params.GetMaxClusterSize();

  for (int cluster_idx : cluster_order) {
    const auto& cluster_u = clusters[cluster_idx];
    // Need at least min_cluster_size + 2 stations to move a pair
    if (static_cast<int>(cluster_u.station_ids.size()) <=
        min_cluster_size + 1) {
      continue;  // Can't move a pair - would leave cluster below min size
    }

    for (const int station_i : cluster_u.station_ids) {
      // Early-stop: limit stations examined
      if (max_stations_to_examine > 0 &&
          ++stations_examined > max_stations_to_examine) {
        goto relocate_pair_search_done;
      }

      // Skip balanced stations
      if (stations[station_i].Status() == core::StationStatus::kBalanced) {
        continue;
      }

      // Find station_i's Nearest Cluster Neighbor (NCN)
      const int station_j = FindNearestClusterNeighbor(station_i, cluster_u,
                                                       dissimilarity_matrix);
      if (station_j == -1) {
        continue;  // No neighbor found
      }

      // Compute the current average fit for the pair
      const double fit_i =
          ComputeFitScore(station_i, cluster_u, stations, dissimilarity_matrix,
                          similarity_matrix);
      const double fit_j =
          ComputeFitScore(station_j, cluster_u, stations, dissimilarity_matrix,
                          similarity_matrix);
      const double current_fit = (fit_i + fit_j) / 2.0;

      // Find the best alternative cluster for the pair
      double best_fit = -std::numeric_limits<double>::infinity();
      int best_cluster = -1;

      for (int other_cluster = 0;
           other_cluster < static_cast<int>(clusters.size()); ++other_cluster) {
        if (other_cluster == cluster_idx) {
          continue;
        }
        // Check max_cluster_size constraint: skip clusters that can't fit 2
        // more
        if (static_cast<int>(clusters[other_cluster].station_ids.size()) + 2 >
            max_cluster_size) {
          continue;  // Can't add a pair - would exceed max size
        }

        const double fit_i_v =
            ComputeFitScore(station_i, clusters[other_cluster], stations,
                            dissimilarity_matrix, similarity_matrix);
        const double fit_j_v =
            ComputeFitScore(station_j, clusters[other_cluster], stations,
                            dissimilarity_matrix, similarity_matrix);
        const double avg_fit = (fit_i_v + fit_j_v) / 2.0;

        if (avg_fit > best_fit) {
          best_fit = avg_fit;
          best_cluster = other_cluster;
        }
      }

      // Add to candidates if best_fit > current_fit
      if (best_cluster != -1 && best_fit > current_fit) {
        DebugPrint(params,
                   "  ✓ CANDIDATE: pair ({}, {}) from cluster {} to cluster {} "
                   "(current={:.6f}, best={:.6f}, improvement={:.6f})\n",
                   station_i, station_j, cluster_idx, best_cluster, current_fit,
                   best_fit, best_fit - current_fit);
        candidates.push_back({station_i, station_j, cluster_idx, best_cluster,
                              current_fit, best_fit});
      }
    }
  }

relocate_pair_search_done:
  DebugPrint(params,
             "[RelocatePair] Found {} candidates (examined {} stations)\n",
             candidates.size(), stations_examined);

  // Step 2: First-Improvement Evaluation
  if (!candidates.empty()) {
    DebugPrint(params,
               "[RelocatePair] Evaluating {} candidates (first-improvement)\n",
               candidates.size());

    // Evaluate all generated candidates sequentially, accept first improvement
    for (size_t eval_idx = 0; eval_idx < candidates.size(); ++eval_idx) {
      const auto& cand = candidates[eval_idx];

      Cluster& cluster_from = clusters[cand.from_cluster];
      Cluster& cluster_to = clusters[cand.to_cluster];

      // Evaluate before relocation
      const auto& eval_from_before = evaluator.GetEvaluation(
          cluster_from, stations, duration_matrix, dissimilarity_matrix);
      const auto& eval_to_before = evaluator.GetEvaluation(
          cluster_to, stations, duration_matrix, dissimilarity_matrix);
      const double obj_before =
          eval_from_before.udf_drop + eval_to_before.udf_drop;

      // Apply relocation tentatively
      std::erase(cluster_from.station_ids, cand.station_i);
      std::erase(cluster_from.station_ids, cand.station_j);
      cluster_to.station_ids.push_back(cand.station_i);
      cluster_to.station_ids.push_back(cand.station_j);

      // Evaluate after relocation
      const auto& eval_from_after = evaluator.GetEvaluation(
          cluster_from, stations, duration_matrix, dissimilarity_matrix);
      const auto& eval_to_after = evaluator.GetEvaluation(
          cluster_to, stations, duration_matrix, dissimilarity_matrix);
      const double obj_after =
          eval_from_after.udf_drop + eval_to_after.udf_drop;

      // Check if this move improves (first-improvement)
      if (obj_after > obj_before + k_eps) {
        DebugPrint(params, "RelocatePair ACCEPTED: delta={:.6f}\n",
                   obj_after - obj_before);

        // Recenter medoids
        for (const int affected_cluster :
             {cand.from_cluster, cand.to_cluster}) {
          Cluster& cluster = clusters[affected_cluster];
          if (cluster.station_ids.empty()) {
            continue;
          }

          double best_sum = std::numeric_limits<double>::infinity();
          int best_medoid = -1;
          for (const int station : cluster.station_ids) {
            double sum_dissimilarity = 0.0;
            for (const int other_station : cluster.station_ids) {
              sum_dissimilarity += dissimilarity_matrix[station][other_station];
            }
            if (sum_dissimilarity < best_sum ||
                (std::abs(sum_dissimilarity - best_sum) < k_eps &&
                 station < best_medoid)) {
              best_sum = sum_dissimilarity;
              best_medoid = station;
            }
          }
          cluster.medoid_id = best_medoid;
        }

        return {true, true};  // Accept first improvement
      }

      // Revert relocation
      std::erase(cluster_to.station_ids, cand.station_i);
      std::erase(cluster_to.station_ids, cand.station_j);
      cluster_from.station_ids.push_back(cand.station_i);
      cluster_from.station_ids.push_back(cand.station_j);
    }

    // No improvement found
    DebugPrint(
        params,
        "RelocatePair: No improvement found in {} evaluated candidates\n",
        candidates.size());
    return {false, true};
  }

  // Step 2b: Fallback path if no heuristic candidates found
  {
    int station_i = 0;
    int station_j = 0;
    int from_cluster = 0;
    int to_cluster = 0;
    // Fallback path: random pair from random cluster to random destination
    std::vector<int> valid_clusters;
    for (int cidx = 0; cidx < static_cast<int>(clusters.size()); ++cidx) {
      if (clusters[cidx].station_ids.size() > 2) {
        valid_clusters.push_back(cidx);
      }
    }

    if (valid_clusters.empty()) {
      DebugPrint(params, "RelocatePair: No valid moves available\n");
      return {false, true};
    }

    const int cluster_idx =
        utils::RandomInt(0, static_cast<int>(valid_clusters.size()) - 1);
    from_cluster = valid_clusters[cluster_idx];

    const int station_idx = utils::RandomInt(
        0, static_cast<int>(clusters[from_cluster].station_ids.size()) - 1);
    station_i = clusters[from_cluster].station_ids[station_idx];
    station_j = FindNearestClusterNeighbor(station_i, clusters[from_cluster],
                                           dissimilarity_matrix);

    if (station_j == -1) {
      DebugPrint(params, "RelocatePair: No NCN found for random fallback\n");
      return {false, true};
    }

    // Pick random destination cluster
    to_cluster = utils::RandomInt(0, static_cast<int>(clusters.size()) - 1);
    while (to_cluster == from_cluster && clusters.size() > 1) {
      to_cluster = utils::RandomInt(0, static_cast<int>(clusters.size()) - 1);
    }

    DebugPrint(
        params,
        "RelocatePair: Random fallback - pair ({}, {}), from={}, to={}\n",
        station_i, station_j, from_cluster, to_cluster);

    // Evaluate the random fallback move
    Cluster& cluster_from = clusters[from_cluster];
    Cluster& cluster_to = clusters[to_cluster];

    const auto& eval_from_before = evaluator.GetEvaluation(
        cluster_from, stations, duration_matrix, dissimilarity_matrix);
    const auto& eval_to_before = evaluator.GetEvaluation(
        cluster_to, stations, duration_matrix, dissimilarity_matrix);
    const double obj_before =
        eval_from_before.udf_drop + eval_to_before.udf_drop;

    // Apply move
    std::erase(cluster_from.station_ids, station_i);
    std::erase(cluster_from.station_ids, station_j);
    cluster_to.station_ids.push_back(station_i);
    cluster_to.station_ids.push_back(station_j);

    const auto& eval_from_after = evaluator.GetEvaluation(
        cluster_from, stations, duration_matrix, dissimilarity_matrix);
    const auto& eval_to_after = evaluator.GetEvaluation(
        cluster_to, stations, duration_matrix, dissimilarity_matrix);
    const double obj_after = eval_from_after.udf_drop + eval_to_after.udf_drop;

    if (obj_after > obj_before + k_eps) {
      DebugPrint(params, "RelocatePair ACCEPTED (fallback): delta={:.6f}\n",
                 obj_after - obj_before);

      // Recenter medoids
      for (const int affected_cluster : {from_cluster, to_cluster}) {
        Cluster& cluster = clusters[affected_cluster];
        if (cluster.station_ids.empty()) {
          continue;
        }

        double best_sum = std::numeric_limits<double>::infinity();
        int best_medoid = -1;
        for (const int station : cluster.station_ids) {
          double sum_dissimilarity = 0.0;
          for (const int other_station : cluster.station_ids) {
            sum_dissimilarity += dissimilarity_matrix[station][other_station];
          }
          if (sum_dissimilarity < best_sum ||
              (std::abs(sum_dissimilarity - best_sum) < k_eps &&
               station < best_medoid)) {
            best_sum = sum_dissimilarity;
            best_medoid = station;
          }
        }
        cluster.medoid_id = best_medoid;
      }
      return {true, true};
    }

    // Revert move
    std::erase(cluster_to.station_ids, station_i);
    std::erase(cluster_to.station_ids, station_j);
    cluster_from.station_ids.push_back(station_i);
    cluster_from.station_ids.push_back(station_j);

    DebugPrint(params, "RelocatePair REJECTED (fallback): delta={:.6f}\n",
               obj_after - obj_before);
    return {false, true};
  }
}

// Swap two stations between clusters using Complementary FitScore
// Uses Granular Search: only checks clusters containing nearest neighbors
std::pair<bool, bool> SwapStations(
    Solution& solution,
    const std::vector<std::vector<double>>& dissimilarity_matrix,
    const std::vector<std::vector<double>>& similarity_matrix,
    const std::vector<std::vector<double>>& duration_matrix,
    ClusterEvaluatorCache& evaluator, const std::vector<Station>& stations,
    const Parameters& params,
    const std::vector<std::vector<int>>& nearest_neighbors) {
  auto& clusters = solution.clusters;
  constexpr double k_eps = 1e-9;

  if (clusters.size() < 2) {
    return {false, true};  // Need at least 2 clusters
  }

  // Build station-to-cluster mapping for Granular Search (O(N))
  std::vector<int> station_to_cluster(stations.size(), -1);
  for (size_t c = 0; c < clusters.size(); ++c) {
    for (int s : clusters[c].station_ids) {
      station_to_cluster[static_cast<size_t>(s)] = static_cast<int>(c);
    }
  }

  // Step 1: Candidate Generation - Find mutually beneficial swaps
  struct SwapCandidate {
    int station_i;
    int cluster_u;
    int station_j;
    int cluster_v;
    double fit_i_current;
    double fit_i_potential;
    double fit_j_current;
    double fit_j_potential;
  };

  std::vector<SwapCandidate> candidates;

  DebugPrint(params,
             "\n[SwapStations] Searching for mutually beneficial swap "
             "candidates (Granular Search)...\n");

  // Limit search: examine at most N stations
  const int max_stations_to_examine = params.GetMaxAtsEvaluationsPerOperator();
  int stations_examined = 0;

  // Granular Search: only check top-k nearest neighbors
  // Reduced from 20 to 10 for faster convergence
  constexpr int kGranularLimit = 10;

  // Randomize cluster iteration order
  std::vector<int> cluster_order(clusters.size());
  std::iota(cluster_order.begin(), cluster_order.end(), 0);
  std::ranges::shuffle(cluster_order, utils::GetThreadLocalRNG());

  for (int cluster_u_idx : cluster_order) {
    const auto& cluster_u = clusters[cluster_u_idx];

    for (const int station_i : cluster_u.station_ids) {
      // Early-stop: limit stations examined
      if (max_stations_to_examine > 0 &&
          ++stations_examined > max_stations_to_examine) {
        goto swap_stations_search_done;
      }
      // Skip balanced stations
      if (stations[station_i].Status() == core::StationStatus::kBalanced) {
        continue;
      }

      // Compute current fit for station_i in cluster_u (higher is better)
      const double fit_i_current =
          ComputeFitScore(station_i, cluster_u, stations, dissimilarity_matrix,
                          similarity_matrix);

      // GRANULAR SEARCH: Only check clusters containing nearest neighbors
      std::vector<int> candidate_clusters;
      candidate_clusters.reserve(kGranularLimit);

      const auto& neighbors = nearest_neighbors[static_cast<size_t>(station_i)];
      int neighbors_checked = 0;

      for (int neighbor_id : neighbors) {
        if (neighbors_checked >= kGranularLimit) break;
        int target_c = station_to_cluster[static_cast<size_t>(neighbor_id)];
        if (target_c != -1 && target_c != cluster_u_idx) {
          candidate_clusters.push_back(target_c);
        }
        neighbors_checked++;
      }

      // Remove duplicates
      std::sort(candidate_clusters.begin(), candidate_clusters.end());
      auto last =
          std::unique(candidate_clusters.begin(), candidate_clusters.end());
      candidate_clusters.erase(last, candidate_clusters.end());

      // Check candidate clusters only
      for (int cluster_v_idx : candidate_clusters) {
        const auto& cluster_v = clusters[static_cast<size_t>(cluster_v_idx)];

        // Compute potential fit for station_i in cluster_v
        const double fit_i_potential =
            ComputeFitScore(station_i, cluster_v, stations,
                            dissimilarity_matrix, similarity_matrix);

        // Check if station_i would benefit from moving to cluster_v
        if (fit_i_potential > fit_i_current) {
          // Station_i wants to move to cluster_v
          // Now check if any station_j in cluster_v wants to move to cluster_u

          for (const int station_j : cluster_v.station_ids) {
            // Skip balanced stations
            if (stations[station_j].Status() ==
                core::StationStatus::kBalanced) {
              continue;
            }

            // Compute current fit for station_j in cluster_v
            const double fit_j_current =
                ComputeFitScore(station_j, cluster_v, stations,
                                dissimilarity_matrix, similarity_matrix);

            // Compute potential fit for station_j in cluster_u
            const double fit_j_potential =
                ComputeFitScore(station_j, cluster_u, stations,
                                dissimilarity_matrix, similarity_matrix);

            // Check if station_j would benefit from moving to cluster_u
            if (fit_j_potential > fit_j_current) {
              // Mutually beneficial swap found!
              candidates.push_back({station_i, cluster_u_idx, station_j,
                                    cluster_v_idx, fit_i_current,
                                    fit_i_potential, fit_j_current,
                                    fit_j_potential});

              const double improvement_i = fit_i_potential - fit_i_current;
              const double improvement_j = fit_j_potential - fit_j_current;

              DebugPrint(
                  params,
                  "[SwapStations] Mutually beneficial swap found:\n"
                  "  Station {} (cluster {} -> {}): fit {} -> {} (improvement: "
                  "{})\n"
                  "  Station {} (cluster {} -> {}): fit {} -> {} (improvement: "
                  "{})\n",
                  station_i, cluster_u_idx, cluster_v_idx,
                  FormatValue(fit_i_current), FormatValue(fit_i_potential),
                  FormatValue(improvement_i), station_j, cluster_v_idx,
                  cluster_u_idx, FormatValue(fit_j_current),
                  FormatValue(fit_j_potential), FormatValue(improvement_j));
            }
          }
        }
      }
    }
  }

swap_stations_search_done:
  DebugPrint(params,
             "[SwapStations] Found {} candidates (examined {} stations)\n",
             candidates.size(), stations_examined);

  // Step 2: First-Improvement Evaluation
  if (!candidates.empty()) {
    DebugPrint(params,
               "[SwapStations] Evaluating {} candidates (first-improvement)\n",
               candidates.size());

    // Evaluate all generated candidates sequentially, accept first improvement
    for (size_t eval_idx = 0; eval_idx < candidates.size(); ++eval_idx) {
      const auto& cand = candidates[eval_idx];

      Cluster& cluster_u = clusters[cand.cluster_u];
      Cluster& cluster_v = clusters[cand.cluster_v];

      // Evaluate before swap
      const auto& eval_u_before = evaluator.GetEvaluation(
          cluster_u, stations, duration_matrix, dissimilarity_matrix);
      const auto& eval_v_before = evaluator.GetEvaluation(
          cluster_v, stations, duration_matrix, dissimilarity_matrix);
      const double obj_before = eval_u_before.udf_drop + eval_v_before.udf_drop;

      // Apply swap tentatively
      std::erase(cluster_u.station_ids, cand.station_i);
      std::erase(cluster_v.station_ids, cand.station_j);
      cluster_u.station_ids.push_back(cand.station_j);
      cluster_v.station_ids.push_back(cand.station_i);

      // Evaluate after swap
      const auto& eval_u_after = evaluator.GetEvaluation(
          cluster_u, stations, duration_matrix, dissimilarity_matrix);
      const auto& eval_v_after = evaluator.GetEvaluation(
          cluster_v, stations, duration_matrix, dissimilarity_matrix);
      const double obj_after = eval_u_after.udf_drop + eval_v_after.udf_drop;

      // Check if this move improves (first-improvement)
      if (obj_after > obj_before + k_eps) {
        DebugPrint(params, "SwapStations ACCEPTED: delta={:.6f}\n",
                   obj_after - obj_before);

        // Recenter medoids
        for (const int affected_cluster : {cand.cluster_u, cand.cluster_v}) {
          Cluster& cluster = clusters[affected_cluster];
          if (cluster.station_ids.empty()) {
            continue;
          }

          double best_sum = std::numeric_limits<double>::infinity();
          int best_medoid = -1;
          for (const int station : cluster.station_ids) {
            double sum_dissimilarity = 0.0;
            for (const int other_station : cluster.station_ids) {
              sum_dissimilarity += dissimilarity_matrix[station][other_station];
            }
            if (sum_dissimilarity < best_sum ||
                (std::abs(sum_dissimilarity - best_sum) < k_eps &&
                 station < best_medoid)) {
              best_sum = sum_dissimilarity;
              best_medoid = station;
            }
          }
          cluster.medoid_id = best_medoid;
        }

        return {true, true};  // Accept first improvement
      }

      // Revert swap
      std::erase(cluster_u.station_ids, cand.station_j);
      std::erase(cluster_v.station_ids, cand.station_i);
      cluster_u.station_ids.push_back(cand.station_i);
      cluster_v.station_ids.push_back(cand.station_j);
    }

    // No improvement found
    DebugPrint(
        params,
        "SwapStations: No improvement found in {} evaluated candidates\n",
        candidates.size());
    return {false, true};
  }

  // Step 2b: Fallback path if no heuristic candidates found
  {
    int station_i = 0;
    int cluster_u_fallback = 0;
    int station_j = 0;
    int cluster_v_fallback = 0;
    // Fallback path: random selection
    DebugPrint(params,
               "[SwapStations] No mutually beneficial candidates found, using "
               "random fallback\n");

    // Pick two different clusters at random
    cluster_u_fallback =
        utils::RandomInt(0, static_cast<int>(clusters.size()) - 1);
    cluster_v_fallback =
        utils::RandomInt(0, static_cast<int>(clusters.size()) - 1);
    while (cluster_v_fallback == cluster_u_fallback && clusters.size() > 1) {
      cluster_v_fallback =
          utils::RandomInt(0, static_cast<int>(clusters.size()) - 1);
    }

    Cluster& cluster_u = clusters[cluster_u_fallback];
    Cluster& cluster_v = clusters[cluster_v_fallback];

    // Check that both clusters have at least one station
    if (cluster_u.station_ids.empty() || cluster_v.station_ids.empty()) {
      DebugPrint(params,
                 "SwapStations: One or both selected clusters are empty\n");
      return {false, true};
    }

    // Filter non-balanced stations in both clusters (consistent with markdown)
    std::vector<int> non_balanced_u, non_balanced_v;
    for (int sid : cluster_u.station_ids) {
      if (stations[sid].Status() != core::StationStatus::kBalanced) {
        non_balanced_u.push_back(sid);
      }
    }
    for (int sid : cluster_v.station_ids) {
      if (stations[sid].Status() != core::StationStatus::kBalanced) {
        non_balanced_v.push_back(sid);
      }
    }

    if (non_balanced_u.empty() || non_balanced_v.empty()) {
      DebugPrint(params,
                 "SwapStations: No non-balanced stations available for swap\n");
      return {false, true};
    }

    // Select random non-balanced stations
    station_i = non_balanced_u[utils::RandomInt(
        0, static_cast<int>(non_balanced_u.size()) - 1)];
    station_j = non_balanced_v[utils::RandomInt(
        0, static_cast<int>(non_balanced_v.size()) - 1)];

    DebugPrint(params,
               "SwapStations: Random fallback - selected clusters u={}, v={}, "
               "stations i={}, j={}\n",
               cluster_u_fallback, cluster_v_fallback, station_i, station_j);

    // Evaluate the random fallback move (cluster_u and cluster_v already
    // declared above)
    const auto& eval_u_before = evaluator.GetEvaluation(
        cluster_u, stations, duration_matrix, dissimilarity_matrix);
    const auto& eval_v_before = evaluator.GetEvaluation(
        cluster_v, stations, duration_matrix, dissimilarity_matrix);
    const double obj_before = eval_u_before.udf_drop + eval_v_before.udf_drop;

    // Apply swap
    std::erase(cluster_u.station_ids, station_i);
    std::erase(cluster_v.station_ids, station_j);
    cluster_u.station_ids.push_back(station_j);
    cluster_v.station_ids.push_back(station_i);

    const auto& eval_u_after = evaluator.GetEvaluation(
        cluster_u, stations, duration_matrix, dissimilarity_matrix);
    const auto& eval_v_after = evaluator.GetEvaluation(
        cluster_v, stations, duration_matrix, dissimilarity_matrix);
    const double obj_after = eval_u_after.udf_drop + eval_v_after.udf_drop;

    if (obj_after > obj_before + k_eps) {
      DebugPrint(params, "SwapStations ACCEPTED (fallback): delta={:.6f}\n",
                 obj_after - obj_before);

      // Recenter medoids
      for (const int affected_cluster :
           {cluster_u_fallback, cluster_v_fallback}) {
        Cluster& cluster = clusters[affected_cluster];
        if (cluster.station_ids.empty()) {
          continue;
        }

        double best_sum = std::numeric_limits<double>::infinity();
        int best_medoid = -1;
        for (const int station : cluster.station_ids) {
          double sum_dissimilarity = 0.0;
          for (const int other_station : cluster.station_ids) {
            sum_dissimilarity += dissimilarity_matrix[station][other_station];
          }
          if (sum_dissimilarity < best_sum ||
              (std::abs(sum_dissimilarity - best_sum) < k_eps &&
               station < best_medoid)) {
            best_sum = sum_dissimilarity;
            best_medoid = station;
          }
        }
        cluster.medoid_id = best_medoid;
      }
      return {true, true};
    }

    // Revert swap
    std::erase(cluster_u.station_ids, station_j);
    std::erase(cluster_v.station_ids, station_i);
    cluster_u.station_ids.push_back(station_i);
    cluster_v.station_ids.push_back(station_j);

    DebugPrint(params, "SwapStations REJECTED (fallback): delta={:.6f}\n",
               obj_after - obj_before);
    return {false, true};
  }
}

// Swap a tightly linked pair of stations for a single station
// Parameter-free: FitScore-based mutual benefit candidate generation with
// random fallback
std::pair<bool, bool> SwapPairForSingle(
    Solution& solution,
    const std::vector<std::vector<double>>& dissimilarity_matrix,
    const std::vector<std::vector<double>>& similarity_matrix,
    const std::vector<std::vector<double>>& duration_matrix,
    ClusterEvaluatorCache& evaluator, const std::vector<Station>& stations,
    const Parameters& params) {
  auto& clusters = solution.clusters;
  constexpr double k_eps = 1e-9;

  if (clusters.size() < 2) {
    return {false, true};  // Need at least 2 clusters
  }

  // Step 1: Candidate Generation
  struct SwapPairForSingleCandidate {
    int station_i;
    int station_j;
    int cluster_from;
    int station_k;
    int cluster_to;
    double pair_fit_current;
    double pair_fit_potential;
    double single_fit_current;
    double single_fit_potential;
  };

  std::vector<SwapPairForSingleCandidate> candidates;

  DebugPrint(params,
             "\n[SwapPairForSingle] Searching for pair-for-single swap "
             "candidates...\n");

  // Limit search: examine at most N stations
  const int max_stations_to_examine = params.GetMaxAtsEvaluationsPerOperator();
  int stations_examined = 0;

  // Randomize cluster iteration order
  std::vector<int> cluster_order(clusters.size());
  std::iota(cluster_order.begin(), cluster_order.end(), 0);
  std::ranges::shuffle(cluster_order, utils::GetThreadLocalRNG());

  // Get cluster size constraints for LS-5 admission
  const int min_cluster_size = params.GetMinClusterSize();
  const int max_cluster_size = params.GetMaxClusterSize();

  for (int cluster_u_idx : cluster_order) {
    const auto& cluster_u = clusters[cluster_u_idx];
    // C_u gives single k, receives pair (i,j): |C_u'| = |C_u| + 1
    // Require |C_u| + 1 <= N_max
    if (static_cast<int>(cluster_u.station_ids.size()) + 1 > max_cluster_size) {
      continue;  // Can't accept a pair — would exceed max size
    }
    if (cluster_u.station_ids.size() <= 1) {
      continue;  // Need at least one station to give away
    }

    for (const int station_k : cluster_u.station_ids) {
      // Early-stop: limit stations examined
      if (max_stations_to_examine > 0 &&
          ++stations_examined > max_stations_to_examine) {
        goto swap_pair_single_search_done;
      }
      // Skip balanced stations
      if (stations[station_k].Status() == core::StationStatus::kBalanced) {
        continue;
      }

      // Compute current fit for station_k in cluster_u
      const double fit_k_current =
          ComputeFitScore(station_k, cluster_u, stations, dissimilarity_matrix,
                          similarity_matrix);

      // Check all other clusters
      for (int cluster_v_idx = 0;
           cluster_v_idx < static_cast<int>(clusters.size()); ++cluster_v_idx) {
        if (cluster_v_idx == cluster_u_idx) {
          continue;
        }
        // C_v gives pair (i,j), receives single k: |C_v'| = |C_v| - 1
        // Require |C_v| - 1 >= N_min, i.e. |C_v| > N_min
        if (static_cast<int>(clusters[cluster_v_idx].station_ids.size()) <=
            std::max(2, min_cluster_size)) {
          continue;  // Can't take a pair — would drop below min size
        }

        const auto& cluster_v = clusters[cluster_v_idx];

        // Compute potential fit for station_k in cluster_v
        const double fit_k_potential =
            ComputeFitScore(station_k, cluster_v, stations,
                            dissimilarity_matrix, similarity_matrix);

        // Check if station_k would benefit from moving to cluster_v
        if (fit_k_potential > fit_k_current) {
          // Station_k wants to move to cluster_v
          // Now find a pair in cluster_v that wants to move to cluster_u

          for (const int station_i : cluster_v.station_ids) {
            // Skip balanced stations
            if (stations[station_i].Status() ==
                core::StationStatus::kBalanced) {
              continue;
            }

            // Find station_i's NCN
            const int station_j = FindNearestClusterNeighbor(
                station_i, cluster_v, dissimilarity_matrix);
            if (station_j == -1) {
              continue;
            }

            // Compute current fit for the pair in cluster_v
            const double fit_i_current =
                ComputeFitScore(station_i, cluster_v, stations,
                                dissimilarity_matrix, similarity_matrix);
            const double fit_j_current =
                ComputeFitScore(station_j, cluster_v, stations,
                                dissimilarity_matrix, similarity_matrix);
            const double pair_fit_current =
                (fit_i_current + fit_j_current) / 2.0;

            // Compute potential fit for the pair in cluster_u
            const double fit_i_potential =
                ComputeFitScore(station_i, cluster_u, stations,
                                dissimilarity_matrix, similarity_matrix);
            const double fit_j_potential =
                ComputeFitScore(station_j, cluster_u, stations,
                                dissimilarity_matrix, similarity_matrix);
            const double pair_fit_potential =
                (fit_i_potential + fit_j_potential) / 2.0;

            // Check if the pair would benefit from moving to cluster_u
            if (pair_fit_potential > pair_fit_current) {
              // Mutually beneficial swap found!
              candidates.push_back({station_i, station_j, cluster_v_idx,
                                    station_k, cluster_u_idx, pair_fit_current,
                                    pair_fit_potential, fit_k_current,
                                    fit_k_potential});

              DebugPrint(params,
                         "[SwapPairForSingle] Mutually beneficial swap found:\n"
                         "  Pair ({}, {}) from cluster {} -> {}: fit {:.6f} -> "
                         "{:.6f} (improvement: {:.6f})\n"
                         "  Single {} from cluster {} -> {}: fit {:.6f} -> "
                         "{:.6f} (improvement: {:.6f})\n",
                         station_i, station_j, cluster_v_idx, cluster_u_idx,
                         pair_fit_current, pair_fit_potential,
                         pair_fit_potential - pair_fit_current, station_k,
                         cluster_u_idx, cluster_v_idx, fit_k_current,
                         fit_k_potential, fit_k_potential - fit_k_current);
            }
          }
        }
      }
    }
  }

swap_pair_single_search_done:
  DebugPrint(params,
             "[SwapPairForSingle] Found {} candidates (examined {} stations)\n",
             candidates.size(), stations_examined);

  // Step 2: First-Improvement Evaluation
  if (!candidates.empty()) {
    DebugPrint(
        params,
        "[SwapPairForSingle] Evaluating {} candidates (first-improvement)\n",
        candidates.size());

    // Evaluate all generated candidates sequentially, accept first improvement
    for (size_t eval_idx = 0; eval_idx < candidates.size(); ++eval_idx) {
      const auto& cand = candidates[eval_idx];

      Cluster& cluster_from = clusters[cand.cluster_from];
      Cluster& cluster_to = clusters[cand.cluster_to];

      // Evaluate before swap
      const auto& eval_from_before = evaluator.GetEvaluation(
          cluster_from, stations, duration_matrix, dissimilarity_matrix);
      const auto& eval_to_before = evaluator.GetEvaluation(
          cluster_to, stations, duration_matrix, dissimilarity_matrix);
      const double obj_before =
          eval_from_before.udf_drop + eval_to_before.udf_drop;

      // Apply swap tentatively
      std::erase(cluster_from.station_ids, cand.station_i);
      std::erase(cluster_from.station_ids, cand.station_j);
      std::erase(cluster_to.station_ids, cand.station_k);
      cluster_from.station_ids.push_back(cand.station_k);
      cluster_to.station_ids.push_back(cand.station_i);
      cluster_to.station_ids.push_back(cand.station_j);

      // Evaluate after swap
      const auto& eval_from_after = evaluator.GetEvaluation(
          cluster_from, stations, duration_matrix, dissimilarity_matrix);
      const auto& eval_to_after = evaluator.GetEvaluation(
          cluster_to, stations, duration_matrix, dissimilarity_matrix);
      const double obj_after =
          eval_from_after.udf_drop + eval_to_after.udf_drop;

      // Check if this move improves (first-improvement)
      if (obj_after > obj_before + k_eps) {
        DebugPrint(params, "SwapPairForSingle ACCEPTED: delta={:.6f}\n",
                   obj_after - obj_before);

        // Recenter medoids
        for (const int affected_cluster :
             {cand.cluster_from, cand.cluster_to}) {
          Cluster& cluster = clusters[affected_cluster];
          if (cluster.station_ids.empty()) {
            continue;
          }

          double best_sum = std::numeric_limits<double>::infinity();
          int best_medoid = -1;
          for (const int station : cluster.station_ids) {
            double sum_dissimilarity = 0.0;
            for (const int other_station : cluster.station_ids) {
              sum_dissimilarity += dissimilarity_matrix[station][other_station];
            }
            if (sum_dissimilarity < best_sum ||
                (std::abs(sum_dissimilarity - best_sum) < k_eps &&
                 station < best_medoid)) {
              best_sum = sum_dissimilarity;
              best_medoid = station;
            }
          }
          cluster.medoid_id = best_medoid;
        }

        return {true, true};  // Accept first improvement
      }

      // Revert swap
      std::erase(cluster_from.station_ids, cand.station_k);
      std::erase(cluster_to.station_ids, cand.station_i);
      std::erase(cluster_to.station_ids, cand.station_j);
      cluster_from.station_ids.push_back(cand.station_i);
      cluster_from.station_ids.push_back(cand.station_j);
      cluster_to.station_ids.push_back(cand.station_k);
    }

    // No improvement found
    DebugPrint(
        params,
        "SwapPairForSingle: No improvement found in {} evaluated candidates\n",
        candidates.size());
    return {false, true};
  }

  // Step 2b: Fallback path if no heuristic candidates found
  {
    int station_i = 0;
    int station_j = 0;
    int cluster_from_idx = 0;
    int station_k = 0;
    int cluster_to_idx = 0;
    // Fallback path: random selection
    DebugPrint(params,
               "[SwapPairForSingle] No mutually beneficial candidates, using "
               "random fallback\n");

    // Find clusters suitable for taking a pair from
    // C_v gives pair: |C_v| - 1 >= N_min → |C_v| > max(2, N_min)
    std::vector<int> pair_clusters;
    for (int cidx = 0; cidx < static_cast<int>(clusters.size()); ++cidx) {
      if (static_cast<int>(clusters[cidx].station_ids.size()) >
          std::max(2, min_cluster_size)) {
        pair_clusters.push_back(cidx);
      }
    }

    // Find clusters suitable for taking a single from (and receiving a pair)
    // C_u receives pair: |C_u| + 1 <= N_max
    std::vector<int> single_clusters;
    for (int cidx = 0; cidx < static_cast<int>(clusters.size()); ++cidx) {
      if (!clusters[cidx].station_ids.empty() &&
          static_cast<int>(clusters[cidx].station_ids.size()) + 1 <=
              max_cluster_size) {
        single_clusters.push_back(cidx);
      }
    }

    if (pair_clusters.empty() || single_clusters.empty()) {
      DebugPrint(params, "SwapPairForSingle: No valid moves available\n");
      return {false, true};
    }

    // Pick random clusters
    cluster_from_idx = pair_clusters[utils::RandomInt(
        0, static_cast<int>(pair_clusters.size()) - 1)];
    cluster_to_idx = single_clusters[utils::RandomInt(
        0, static_cast<int>(single_clusters.size()) - 1)];
    while (cluster_to_idx == cluster_from_idx && single_clusters.size() > 1) {
      cluster_to_idx = single_clusters[utils::RandomInt(
          0, static_cast<int>(single_clusters.size()) - 1)];
    }

    // Filter non-balanced stations for pair (consistent with markdown)
    std::vector<int> non_balanced_from;
    for (int sid : clusters[cluster_from_idx].station_ids) {
      if (stations[sid].Status() != core::StationStatus::kBalanced) {
        non_balanced_from.push_back(sid);
      }
    }

    if (non_balanced_from.empty()) {
      DebugPrint(
          params,
          "SwapPairForSingle: No non-balanced stations in pair cluster\n");
      return {false, true};
    }

    // Pick a random non-balanced station and find its NCN for the pair
    station_i = non_balanced_from[utils::RandomInt(
        0, static_cast<int>(non_balanced_from.size()) - 1)];
    station_j = FindNearestClusterNeighbor(
        station_i, clusters[cluster_from_idx], dissimilarity_matrix);

    if (station_j == -1) {
      DebugPrint(params,
                 "SwapPairForSingle: No NCN found for random fallback\n");
      return {false, true};
    }

    // Filter non-balanced stations for single (consistent with markdown)
    std::vector<int> non_balanced_to;
    for (int sid : clusters[cluster_to_idx].station_ids) {
      if (stations[sid].Status() != core::StationStatus::kBalanced) {
        non_balanced_to.push_back(sid);
      }
    }

    if (non_balanced_to.empty()) {
      DebugPrint(
          params,
          "SwapPairForSingle: No non-balanced stations in single cluster\n");
      return {false, true};
    }

    // Pick a random non-balanced single station
    station_k = non_balanced_to[utils::RandomInt(
        0, static_cast<int>(non_balanced_to.size()) - 1)];

    DebugPrint(params,
               "SwapPairForSingle: Random fallback - pair ({}, {}) from {} <-> "
               "single {} from {}\n",
               station_i, station_j, cluster_from_idx, station_k,
               cluster_to_idx);

    // Evaluate the random fallback move
    Cluster& cluster_from = clusters[cluster_from_idx];
    Cluster& cluster_to = clusters[cluster_to_idx];

    const auto& eval_from_before = evaluator.GetEvaluation(
        cluster_from, stations, duration_matrix, dissimilarity_matrix);
    const auto& eval_to_before = evaluator.GetEvaluation(
        cluster_to, stations, duration_matrix, dissimilarity_matrix);
    const double obj_before =
        eval_from_before.udf_drop + eval_to_before.udf_drop;

    // Apply swap
    std::erase(cluster_from.station_ids, station_i);
    std::erase(cluster_from.station_ids, station_j);
    std::erase(cluster_to.station_ids, station_k);
    cluster_from.station_ids.push_back(station_k);
    cluster_to.station_ids.push_back(station_i);
    cluster_to.station_ids.push_back(station_j);

    const auto& eval_from_after = evaluator.GetEvaluation(
        cluster_from, stations, duration_matrix, dissimilarity_matrix);
    const auto& eval_to_after = evaluator.GetEvaluation(
        cluster_to, stations, duration_matrix, dissimilarity_matrix);
    const double obj_after = eval_from_after.udf_drop + eval_to_after.udf_drop;

    if (obj_after > obj_before + k_eps) {
      DebugPrint(params,
                 "SwapPairForSingle ACCEPTED (fallback): delta={:.6f}\n",
                 obj_after - obj_before);

      // Recenter medoids
      for (const int affected_cluster : {cluster_from_idx, cluster_to_idx}) {
        Cluster& cluster = clusters[affected_cluster];
        if (cluster.station_ids.empty()) {
          continue;
        }

        double best_sum = std::numeric_limits<double>::infinity();
        int best_medoid = -1;
        for (const int station : cluster.station_ids) {
          double sum_dissimilarity = 0.0;
          for (const int other_station : cluster.station_ids) {
            sum_dissimilarity += dissimilarity_matrix[station][other_station];
          }
          if (sum_dissimilarity < best_sum ||
              (std::abs(sum_dissimilarity - best_sum) < k_eps &&
               station < best_medoid)) {
            best_sum = sum_dissimilarity;
            best_medoid = station;
          }
        }
        cluster.medoid_id = best_medoid;
      }
      return {true, true};
    }

    // Revert swap
    std::erase(cluster_from.station_ids, station_k);
    std::erase(cluster_to.station_ids, station_i);
    std::erase(cluster_to.station_ids, station_j);
    cluster_from.station_ids.push_back(station_i);
    cluster_from.station_ids.push_back(station_j);
    cluster_to.station_ids.push_back(station_k);

    DebugPrint(params, "SwapPairForSingle REJECTED (fallback): delta={:.6f}\n",
               obj_after - obj_before);
    return {false, true};
  }
}

// Swap a tightly linked pair of stations for another pair
// Parameter-free: FitScore-based mutual benefit candidate generation with
// random fallback
std::pair<bool, bool> SwapPairForPair(
    Solution& solution,
    const std::vector<std::vector<double>>& dissimilarity_matrix,
    const std::vector<std::vector<double>>& similarity_matrix,
    const std::vector<std::vector<double>>& duration_matrix,
    ClusterEvaluatorCache& evaluator, const std::vector<Station>& stations,
    const Parameters& params) {
  auto& clusters = solution.clusters;
  constexpr double k_eps = 1e-9;

  if (clusters.size() < 2) {
    return {false, true};  // Need at least 2 clusters
  }

  // Step 1: Candidate Generation
  struct SwapPairForPairCandidate {
    int station_i_u;
    int station_j_u;
    int cluster_u;
    int station_i_v;
    int station_j_v;
    int cluster_v;
    double pair_u_fit_current;
    double pair_u_fit_potential;
    double pair_v_fit_current;
    double pair_v_fit_potential;
  };

  std::vector<SwapPairForPairCandidate> candidates;

  DebugPrint(
      params,
      "\n[SwapPairForPair] Searching for pair-for-pair swap candidates...\n");

  // Limit search: examine at most N stations
  const int max_stations_to_examine = params.GetMaxAtsEvaluationsPerOperator();
  int stations_examined = 0;

  // Randomize cluster iteration order
  std::vector<int> cluster_order(clusters.size());
  std::iota(cluster_order.begin(), cluster_order.end(), 0);
  std::ranges::shuffle(cluster_order, utils::GetThreadLocalRNG());

  for (int cluster_u_idx : cluster_order) {
    const auto& cluster_u = clusters[cluster_u_idx];
    if (cluster_u.station_ids.size() <= 1) {
      continue;  // Need at least 1 station to form a pair
    }

    for (const int station_i_u : cluster_u.station_ids) {
      // Early-stop: limit stations examined
      if (max_stations_to_examine > 0 &&
          ++stations_examined > max_stations_to_examine) {
        goto swap_pair_pair_search_done;
      }
      // Skip balanced stations
      if (stations[station_i_u].Status() == core::StationStatus::kBalanced) {
        continue;
      }

      // Find station_i_u's NCN
      const int station_j_u = FindNearestClusterNeighbor(station_i_u, cluster_u,
                                                         dissimilarity_matrix);
      if (station_j_u == -1) {
        continue;
      }

      // Compute current fit for pair_u
      const double fit_i_u_current =
          ComputeFitScore(station_i_u, cluster_u, stations,
                          dissimilarity_matrix, similarity_matrix);
      const double fit_j_u_current =
          ComputeFitScore(station_j_u, cluster_u, stations,
                          dissimilarity_matrix, similarity_matrix);
      const double pair_u_fit_current =
          (fit_i_u_current + fit_j_u_current) / 2.0;

      // Check all other clusters
      for (int cluster_v_idx = 0;
           cluster_v_idx < static_cast<int>(clusters.size()); ++cluster_v_idx) {
        if (cluster_v_idx == cluster_u_idx ||
            clusters[cluster_v_idx].station_ids.size() <= 1) {
          continue;  // Need different cluster with at least 1 station
        }

        const auto& cluster_v = clusters[cluster_v_idx];

        // Compute potential fit for pair_u in cluster_v
        const double fit_i_u_potential =
            ComputeFitScore(station_i_u, cluster_v, stations,
                            dissimilarity_matrix, similarity_matrix);
        const double fit_j_u_potential =
            ComputeFitScore(station_j_u, cluster_v, stations,
                            dissimilarity_matrix, similarity_matrix);
        const double pair_u_fit_potential =
            (fit_i_u_potential + fit_j_u_potential) / 2.0;

        // Check if pair_u would benefit from moving to cluster_v
        if (pair_u_fit_potential > pair_u_fit_current) {
          // Pair_u wants to move to cluster_v
          // Now find a pair in cluster_v that wants to move to cluster_u

          for (const int station_i_v : cluster_v.station_ids) {
            // Skip balanced stations
            if (stations[station_i_v].Status() ==
                core::StationStatus::kBalanced) {
              continue;
            }

            // Find station_i_v's NCN
            const int station_j_v = FindNearestClusterNeighbor(
                station_i_v, cluster_v, dissimilarity_matrix);
            if (station_j_v == -1) {
              continue;
            }

            // Compute current fit for pair_v
            const double fit_i_v_current =
                ComputeFitScore(station_i_v, cluster_v, stations,
                                dissimilarity_matrix, similarity_matrix);
            const double fit_j_v_current =
                ComputeFitScore(station_j_v, cluster_v, stations,
                                dissimilarity_matrix, similarity_matrix);
            const double pair_v_fit_current =
                (fit_i_v_current + fit_j_v_current) / 2.0;

            // Compute potential fit for pair_v in cluster_u
            const double fit_i_v_potential =
                ComputeFitScore(station_i_v, cluster_u, stations,
                                dissimilarity_matrix, similarity_matrix);
            const double fit_j_v_potential =
                ComputeFitScore(station_j_v, cluster_u, stations,
                                dissimilarity_matrix, similarity_matrix);
            const double pair_v_fit_potential =
                (fit_i_v_potential + fit_j_v_potential) / 2.0;

            // Check if pair_v would benefit from moving to cluster_u
            if (pair_v_fit_potential > pair_v_fit_current) {
              // Mutually beneficial swap found!
              candidates.push_back({station_i_u, station_j_u, cluster_u_idx,
                                    station_i_v, station_j_v, cluster_v_idx,
                                    pair_u_fit_current, pair_u_fit_potential,
                                    pair_v_fit_current, pair_v_fit_potential});

              DebugPrint(params,
                         "[SwapPairForPair] Mutually beneficial swap found:\n"
                         "  Pair ({}, {}) from cluster {} -> {}: fit {:.6f} -> "
                         "{:.6f} (improvement: {:.6f})\n"
                         "  Pair ({}, {}) from cluster {} -> {}: fit {:.6f} -> "
                         "{:.6f} (improvement: {:.6f})\n",
                         station_i_u, station_j_u, cluster_u_idx, cluster_v_idx,
                         pair_u_fit_current, pair_u_fit_potential,
                         pair_u_fit_potential - pair_u_fit_current, station_i_v,
                         station_j_v, cluster_v_idx, cluster_u_idx,
                         pair_v_fit_current, pair_v_fit_potential,
                         pair_v_fit_potential - pair_v_fit_current);
            }
          }
        }
      }
    }
  }

swap_pair_pair_search_done:
  DebugPrint(params,
             "[SwapPairForPair] Found {} candidates (examined {} stations)\n",
             candidates.size(), stations_examined);

  // Step 2: First-Improvement Evaluation
  if (!candidates.empty()) {
    DebugPrint(
        params,
        "[SwapPairForPair] Evaluating {} candidates (first-improvement)\n",
        candidates.size());

    // Evaluate all generated candidates sequentially, accept first improvement
    for (size_t eval_idx = 0; eval_idx < candidates.size(); ++eval_idx) {
      const auto& cand = candidates[eval_idx];

      Cluster& cluster_u = clusters[cand.cluster_u];
      Cluster& cluster_v = clusters[cand.cluster_v];

      // Evaluate before swap
      const auto& eval_u_before = evaluator.GetEvaluation(
          cluster_u, stations, duration_matrix, dissimilarity_matrix);
      const auto& eval_v_before = evaluator.GetEvaluation(
          cluster_v, stations, duration_matrix, dissimilarity_matrix);
      const double obj_before = eval_u_before.udf_drop + eval_v_before.udf_drop;

      // Apply swap tentatively
      std::erase(cluster_u.station_ids, cand.station_i_u);
      std::erase(cluster_u.station_ids, cand.station_j_u);
      std::erase(cluster_v.station_ids, cand.station_i_v);
      std::erase(cluster_v.station_ids, cand.station_j_v);
      cluster_u.station_ids.push_back(cand.station_i_v);
      cluster_u.station_ids.push_back(cand.station_j_v);
      cluster_v.station_ids.push_back(cand.station_i_u);
      cluster_v.station_ids.push_back(cand.station_j_u);

      // Evaluate after swap
      const auto& eval_u_after = evaluator.GetEvaluation(
          cluster_u, stations, duration_matrix, dissimilarity_matrix);
      const auto& eval_v_after = evaluator.GetEvaluation(
          cluster_v, stations, duration_matrix, dissimilarity_matrix);
      const double obj_after = eval_u_after.udf_drop + eval_v_after.udf_drop;

      // Check if this move improves (first-improvement)
      if (obj_after > obj_before + k_eps) {
        DebugPrint(params,
                   "SwapPairForPair ACCEPTED: obj_before={:.6f}, "
                   "obj_after={:.6f}, delta={:.6f}\n",
                   obj_before, obj_after, obj_after - obj_before);

        // Recenter medoids
        for (const int affected_cluster : {cand.cluster_u, cand.cluster_v}) {
          Cluster& cluster = clusters[affected_cluster];
          if (cluster.station_ids.empty()) {
            continue;
          }

          double best_sum = std::numeric_limits<double>::infinity();
          int best_medoid = -1;
          for (const int station : cluster.station_ids) {
            double sum_dissimilarity = 0.0;
            for (const int other_station : cluster.station_ids) {
              sum_dissimilarity += dissimilarity_matrix[station][other_station];
            }
            if (sum_dissimilarity < best_sum ||
                (std::abs(sum_dissimilarity - best_sum) < k_eps &&
                 station < best_medoid)) {
              best_sum = sum_dissimilarity;
              best_medoid = station;
            }
          }
          cluster.medoid_id = best_medoid;
        }

        return {true, true};  // Accept first improvement
      }

      // Revert swap
      std::erase(cluster_u.station_ids, cand.station_i_v);
      std::erase(cluster_u.station_ids, cand.station_j_v);
      std::erase(cluster_v.station_ids, cand.station_i_u);
      std::erase(cluster_v.station_ids, cand.station_j_u);
      cluster_u.station_ids.push_back(cand.station_i_u);
      cluster_u.station_ids.push_back(cand.station_j_u);
      cluster_v.station_ids.push_back(cand.station_i_v);
      cluster_v.station_ids.push_back(cand.station_j_v);

      // Continue to next candidate
    }

    // No improvement found
    DebugPrint(
        params,
        "SwapPairForPair: No improvement found in {} evaluated candidates\n",
        candidates.size());
    return {false, true};
  }

  // Step 2b: Fallback path if no heuristic candidates found
  {
    DebugPrint(params,
               "[SwapPairForPair] No mutually beneficial candidates, using "
               "random fallback\n");

    int station_i_u = 0;
    int station_j_u = 0;
    int cluster_u_fallback = 0;
    int station_i_v = 0;
    int station_j_v = 0;
    int cluster_v_fallback = 0;

    // Find clusters suitable for taking a pair from
    std::vector<int> valid_clusters;
    for (int cidx = 0; cidx < static_cast<int>(clusters.size()); ++cidx) {
      if (clusters[cidx].station_ids.size() > 1) {
        valid_clusters.push_back(cidx);
      }
    }

    if (valid_clusters.size() < 2) {
      DebugPrint(params, "SwapPairForPair: Not enough valid clusters\n");
      return {false, true};
    }

    // Pick two different clusters
    cluster_u_fallback = valid_clusters[utils::RandomInt(
        0, static_cast<int>(valid_clusters.size()) - 1)];
    cluster_v_fallback = valid_clusters[utils::RandomInt(
        0, static_cast<int>(valid_clusters.size()) - 1)];
    while (cluster_v_fallback == cluster_u_fallback) {
      cluster_v_fallback = valid_clusters[utils::RandomInt(
          0, static_cast<int>(valid_clusters.size()) - 1)];
    }

    // Filter non-balanced stations for pair from cluster_u
    std::vector<int> non_balanced_u;
    for (int sid : clusters[cluster_u_fallback].station_ids) {
      if (stations[sid].Status() != core::StationStatus::kBalanced) {
        non_balanced_u.push_back(sid);
      }
    }

    if (non_balanced_u.empty()) {
      DebugPrint(params,
                 "SwapPairForPair: No non-balanced stations in cluster_u\n");
      return {false, true};
    }

    station_i_u = non_balanced_u[utils::RandomInt(
        0, static_cast<int>(non_balanced_u.size()) - 1)];
    station_j_u = FindNearestClusterNeighbor(
        station_i_u, clusters[cluster_u_fallback], dissimilarity_matrix);

    if (station_j_u == -1) {
      DebugPrint(params, "SwapPairForPair: No NCN found for cluster_u\n");
      return {false, true};
    }

    // Filter non-balanced stations for pair from cluster_v
    std::vector<int> non_balanced_v;
    for (int sid : clusters[cluster_v_fallback].station_ids) {
      if (stations[sid].Status() != core::StationStatus::kBalanced) {
        non_balanced_v.push_back(sid);
      }
    }

    if (non_balanced_v.empty()) {
      DebugPrint(params,
                 "SwapPairForPair: No non-balanced stations in cluster_v\n");
      return {false, true};
    }

    station_i_v = non_balanced_v[utils::RandomInt(
        0, static_cast<int>(non_balanced_v.size()) - 1)];
    station_j_v = FindNearestClusterNeighbor(
        station_i_v, clusters[cluster_v_fallback], dissimilarity_matrix);

    if (station_j_v == -1) {
      DebugPrint(params, "SwapPairForPair: No NCN found for cluster_v\n");
      return {false, true};
    }

    DebugPrint(params,
               "SwapPairForPair: Random fallback - evaluating pair ({}, {}) "
               "<-> ({}, {})\n",
               station_i_u, station_j_u, station_i_v, station_j_v);

    // Evaluate the random fallback move
    Cluster& cluster_u = clusters[cluster_u_fallback];
    Cluster& cluster_v = clusters[cluster_v_fallback];

    const auto& eval_u_before = evaluator.GetEvaluation(
        cluster_u, stations, duration_matrix, dissimilarity_matrix);
    const auto& eval_v_before = evaluator.GetEvaluation(
        cluster_v, stations, duration_matrix, dissimilarity_matrix);
    const double obj_before = eval_u_before.udf_drop + eval_v_before.udf_drop;

    // Apply swap
    std::erase(cluster_u.station_ids, station_i_u);
    std::erase(cluster_u.station_ids, station_j_u);
    std::erase(cluster_v.station_ids, station_i_v);
    std::erase(cluster_v.station_ids, station_j_v);
    cluster_u.station_ids.push_back(station_i_v);
    cluster_u.station_ids.push_back(station_j_v);
    cluster_v.station_ids.push_back(station_i_u);
    cluster_v.station_ids.push_back(station_j_u);

    const auto& eval_u_after = evaluator.GetEvaluation(
        cluster_u, stations, duration_matrix, dissimilarity_matrix);
    const auto& eval_v_after = evaluator.GetEvaluation(
        cluster_v, stations, duration_matrix, dissimilarity_matrix);
    const double obj_after = eval_u_after.udf_drop + eval_v_after.udf_drop;

    if (obj_after > obj_before + k_eps) {
      DebugPrint(params, "SwapPairForPair ACCEPTED (fallback): delta={:.6f}\n",
                 obj_after - obj_before);

      // Recenter medoids
      for (const int affected_cluster :
           {cluster_u_fallback, cluster_v_fallback}) {
        Cluster& cluster = clusters[affected_cluster];
        if (cluster.station_ids.empty()) {
          continue;
        }

        double best_sum = std::numeric_limits<double>::infinity();
        int best_medoid = -1;
        for (const int station : cluster.station_ids) {
          double sum_dissimilarity = 0.0;
          for (const int other_station : cluster.station_ids) {
            sum_dissimilarity += dissimilarity_matrix[station][other_station];
          }
          if (sum_dissimilarity < best_sum ||
              (std::abs(sum_dissimilarity - best_sum) < k_eps &&
               station < best_medoid)) {
            best_sum = sum_dissimilarity;
            best_medoid = station;
          }
        }
        cluster.medoid_id = best_medoid;
      }
      return {true, true};
    }

    // Revert swap
    std::erase(cluster_u.station_ids, station_i_v);
    std::erase(cluster_u.station_ids, station_j_v);
    std::erase(cluster_v.station_ids, station_i_u);
    std::erase(cluster_v.station_ids, station_j_u);
    cluster_u.station_ids.push_back(station_i_u);
    cluster_u.station_ids.push_back(station_j_u);
    cluster_v.station_ids.push_back(station_i_v);
    cluster_v.station_ids.push_back(station_j_v);

    DebugPrint(params, "SwapPairForPair REJECTED (fallback): delta={:.6f}\n",
               obj_after - obj_before);
    return {false, true};
  }
}

// Merge two clusters and split using farthest-pair seeding and randomized
// Complementary FitScore assignment Parameter-free: single deterministic
// seeding with randomized assignment
std::pair<bool, bool> MergeSplitClusters(
    Solution& solution, const int cluster1_id, const int cluster2_id,
    const std::vector<std::vector<double>>& dissimilarity_matrix,
    const std::vector<std::vector<double>>& similarity_matrix,
    const std::vector<std::vector<double>>& duration_matrix,
    ClusterEvaluatorCache& evaluator, const std::vector<Station>& stations,
    const Parameters& params) {
  auto& clusters = solution.clusters;
  constexpr double k_eps = 1e-9;

  // Validate cluster indices
  if (cluster1_id < 0 || cluster1_id >= static_cast<int>(clusters.size()) ||
      cluster2_id < 0 || cluster2_id >= static_cast<int>(clusters.size()) ||
      cluster1_id == cluster2_id) {
    return {false, false};
  }

  Cluster& cluster1 = clusters[cluster1_id];
  Cluster& cluster2 = clusters[cluster2_id];

  // Cache original state for revert
  const auto old1 = cluster1.station_ids;
  const auto old2 = cluster2.station_ids;
  const int old_m1 = cluster1.medoid_id;
  const int old_m2 = cluster2.medoid_id;

  // Step 1: Evaluate BEFORE the merge-split
  const double obj_before =
      evaluator
          .GetEvaluation(cluster1, stations, duration_matrix,
                         dissimilarity_matrix)
          .udf_drop +
      evaluator
          .GetEvaluation(cluster2, stations, duration_matrix,
                         dissimilarity_matrix)
          .udf_drop;

  // Step 2: Merge stations
  std::vector<int> merged_stations;
  merged_stations.reserve(cluster1.station_ids.size() +
                          cluster2.station_ids.size());
  merged_stations.insert(merged_stations.end(), cluster1.station_ids.begin(),
                         cluster1.station_ids.end());
  merged_stations.insert(merged_stations.end(), cluster2.station_ids.begin(),
                         cluster2.station_ids.end());

  if (merged_stations.size() < 2) {
    return {false, false};  // Can't split less than 2 stations
  }

  // Step 3: Seed with farthest pair (medoid1, medoid2) = argmax D_ij
  int medoid1 = -1, medoid2 = -1;
  double max_dist = -1.0;

  for (size_t i = 0; i < merged_stations.size(); ++i) {
    for (size_t j = i + 1; j < merged_stations.size(); ++j) {
      const double dist =
          dissimilarity_matrix[merged_stations[i]][merged_stations[j]];
      if (dist > max_dist) {
        max_dist = dist;
        medoid1 = merged_stations[i];
        medoid2 = merged_stations[j];
      }
    }
  }

  if (medoid1 == -1 || medoid2 == -1) {
    // Fallback: pick the first two stations
    medoid1 = merged_stations[0];
    medoid2 = merged_stations[1];
  }

  DebugPrint(params,
             "MergeSplitClusters: Farthest pair seeds medoid1={}, medoid2={}, "
             "max_dist={:.6f}\n",
             medoid1, medoid2, max_dist);

  // Initialize new clusters with seeds
  std::vector<int> new_cluster1_stations = {medoid1};
  std::vector<int> new_cluster2_stations = {medoid2};

  // Step 4: Randomize remaining stations
  std::vector<int> remaining_stations;
  for (const int station_id : merged_stations) {
    if (station_id != medoid1 && station_id != medoid2) {
      remaining_stations.push_back(station_id);
    }
  }

  std::ranges::shuffle(remaining_stations, utils::GetThreadLocalRNG());

  // Get cluster size constraints
  const int max_cluster_size = params.GetMaxClusterSize();

  // Step 5: Iteratively assign by Complementary FitScore (respecting max size)
  for (const int station_id : remaining_stations) {
    // Check if either cluster has reached max size
    const bool cluster1_full =
        static_cast<int>(new_cluster1_stations.size()) >= max_cluster_size;
    const bool cluster2_full =
        static_cast<int>(new_cluster2_stations.size()) >= max_cluster_size;

    // If both are full, we can't assign (shouldn't happen if sizes are
    // reasonable)
    if (cluster1_full && cluster2_full) {
      // Force assign to smaller cluster
      if (new_cluster1_stations.size() <= new_cluster2_stations.size()) {
        new_cluster1_stations.push_back(station_id);
      } else {
        new_cluster2_stations.push_back(station_id);
      }
      continue;
    }

    // If one cluster is full, assign to the other
    if (cluster1_full) {
      new_cluster2_stations.push_back(station_id);
      continue;
    }
    if (cluster2_full) {
      new_cluster1_stations.push_back(station_id);
      continue;
    }

    // Create temporary clusters for FitScore evaluation
    Cluster temp_cluster1;
    temp_cluster1.station_ids = new_cluster1_stations;
    temp_cluster1.medoid_id = medoid1;

    Cluster temp_cluster2;
    temp_cluster2.station_ids = new_cluster2_stations;
    temp_cluster2.medoid_id = medoid2;

    const double fit1 =
        ComputeFitScore(station_id, temp_cluster1, stations,
                        dissimilarity_matrix, similarity_matrix);
    const double fit2 =
        ComputeFitScore(station_id, temp_cluster2, stations,
                        dissimilarity_matrix, similarity_matrix);

    // Assign to the cluster with a better (higher) FitScore
    if (fit1 > fit2 ||
        (std::abs(fit1 - fit2) < k_eps &&
         new_cluster1_stations.size() <= new_cluster2_stations.size())) {
      new_cluster1_stations.push_back(station_id);
    } else {
      new_cluster2_stations.push_back(station_id);
    }
  }

  DebugPrint(params,
             "MergeSplitClusters: After assignment - cluster1_size={}, "
             "cluster2_size={}\n",
             new_cluster1_stations.size(), new_cluster2_stations.size());

  // Check min_cluster_size constraint
  const int min_cluster_size = params.GetMinClusterSize();
  if (static_cast<int>(new_cluster1_stations.size()) < min_cluster_size ||
      static_cast<int>(new_cluster2_stations.size()) < min_cluster_size) {
    DebugPrint(
        params,
        "MergeSplitClusters: Rejected - cluster size below minimum ({})\n",
        min_cluster_size);
    return {false, false};  // Reject: would create cluster below min size
  }

  // Step 6: Recalculate medoids
  auto find_medoid = [&](const std::vector<int>& cluster_stations) -> int {
    if (cluster_stations.empty()) {
      return -1;
    }

    double best_sum = std::numeric_limits<double>::infinity();
    int best_medoid = cluster_stations[0];

    for (const int candidate : cluster_stations) {
      double sum_dist = 0.0;
      for (const int station : cluster_stations) {
        sum_dist += dissimilarity_matrix[candidate][station];
      }
      if (sum_dist < best_sum ||
          (std::abs(sum_dist - best_sum) < k_eps && candidate < best_medoid)) {
        best_sum = sum_dist;
        best_medoid = candidate;
      }
    }

    return best_medoid;
  };

  const int new_m1 = find_medoid(new_cluster1_stations);
  const int new_m2 = find_medoid(new_cluster2_stations);

  // Update clusters with new assignments
  cluster1.station_ids = new_cluster1_stations;
  cluster1.medoid_id = new_m1;
  cluster2.station_ids = new_cluster2_stations;
  cluster2.medoid_id = new_m2;

  // Step 7: Evaluate AFTER the merge-split
  const double obj_after =
      evaluator
          .GetEvaluation(cluster1, stations, duration_matrix,
                         dissimilarity_matrix)
          .udf_drop +
      evaluator
          .GetEvaluation(cluster2, stations, duration_matrix,
                         dissimilarity_matrix)
          .udf_drop;

  // Step 8: Accept if ΔF > 0
  if (obj_after > obj_before + k_eps) {
    DebugPrint(
        params,
        "MergeSplitClusters ACCEPTED: obj_before={:.6f}, obj_after={:.6f}, "
        "delta={:.6f}\n",
        obj_before, obj_after, obj_after - obj_before);
    return {true, true};
  }

  // Revert to the original state
  cluster1.station_ids = old1;
  cluster1.medoid_id = old_m1;
  cluster2.station_ids = old2;
  cluster2.medoid_id = old_m2;

  DebugPrint(
      params,
      "MergeSplitClusters REJECTED: obj_before={:.6f}, obj_after={:.6f}, "
      "delta={:.6f}\n",
      obj_before, obj_after, obj_after - obj_before);

  return {false, true};
}

}  // namespace brpclust::hgs::operators