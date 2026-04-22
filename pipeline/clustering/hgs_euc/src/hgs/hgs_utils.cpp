#include "hgs/hgs_utils.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <limits>
#include <numeric>

#include "core/cluster_ops.hpp"
#include "utils/random_utils.hpp"

namespace brpclust::hgs::utils {

Solution Crossover(const Solution& parent1, const Solution& parent2,
                   const std::vector<std::vector<double>>& dissimilarity_matrix,
                   const int num_stations, const bool debug_logging) {
  const int matrix_size = static_cast<int>(dissimilarity_matrix.size());
  const auto safe_dissimilarity = [&](int from, int target) -> double {
    if (from < 0 || target < 0 || from >= matrix_size ||
        target >= static_cast<int>(dissimilarity_matrix[from].size())) {
      return std::numeric_limits<double>::max();
    }
    return dissimilarity_matrix[from][target];
  };

  if (debug_logging) {
    fmt::print("DEBUG: Crossover - Entry, parent1 clusters size: {}\n",
               parent1.clusters.size());
  }

  const int num_clusters = static_cast<int>(parent1.clusters.size());
  if (debug_logging) {
    fmt::print("DEBUG: Crossover - num_clusters: {}\n", num_clusters);
    fmt::print("DEBUG: Crossover - Getting dissimilarity matrix\n");
    fmt::print("DEBUG: Crossover - Dissimilarity matrix size: {}\n",
               dissimilarity_matrix.size());
  }

  // Step 1: Sample random half of clusters from parent1
  std::vector<int> cluster_indices(num_clusters);
  std::iota(cluster_indices.begin(), cluster_indices.end(), 0);
  brpclust::utils::Shuffle(cluster_indices);

  const int half_size = num_clusters / 2;
  std::vector<bool> inherited_from_parent1(num_clusters, false);
  for (int i = 0; i < half_size; ++i) {
    inherited_from_parent1[cluster_indices[i]] = true;
  }

  // Initialize child solution
  Solution child;
  child.clusters.resize(num_clusters);

  // Create station-to-cluster mapping for parent2
  std::vector<int> parent2_station_to_cluster(num_stations + 1, -1);
  for (int cluster_idx = 0; cluster_idx < num_clusters; ++cluster_idx) {
    for (const auto station_id : parent2.clusters[cluster_idx].station_ids) {
      if (station_id >= 0 &&
          station_id < static_cast<int>(parent2_station_to_cluster.size())) {
        parent2_station_to_cluster[station_id] = cluster_idx;
      }
    }
  }

  // Copy inherited clusters from parent1 and collect their medoids
  std::vector<int> inherited_medoids;
  for (int cluster_idx = 0; cluster_idx < num_clusters; ++cluster_idx) {
    if (inherited_from_parent1[cluster_idx]) {
      child.clusters[cluster_idx] = parent1.clusters[cluster_idx];
      inherited_medoids.push_back(parent1.clusters[cluster_idx].medoid_id);
    }
  }

  // Step 2: Fill remaining stations
  std::vector<bool> station_assigned(num_stations + 1, false);

  // Mark stations in inherited clusters as assigned
  for (int cluster_idx = 0; cluster_idx < num_clusters; ++cluster_idx) {
    if (inherited_from_parent1[cluster_idx]) {
      for (const auto station_id : child.clusters[cluster_idx].station_ids) {
        if (station_id >= 0 &&
            station_id < static_cast<int>(station_assigned.size())) {
          station_assigned[station_id] = true;
        }
      }
    }
  }

  // Process unassigned stations
  // Skip station 0 (depot) - it should not participate in clustering
  for (int station_id = 1; station_id <= num_stations; ++station_id) {
    if (station_assigned[station_id]) {
      continue;
    }

    // Try to use parent2's assignment if target cluster not inherited
    const int parent2_cluster = parent2_station_to_cluster[station_id];
    if (parent2_cluster != -1 && !inherited_from_parent1[parent2_cluster]) {
      auto& target_cluster = child.clusters[parent2_cluster];
      target_cluster.station_ids.push_back(station_id);
      if (target_cluster.medoid_id < 0) {
        if (!parent2.clusters[parent2_cluster].station_ids.empty()) {
          target_cluster.medoid_id =
              parent2.clusters[parent2_cluster].medoid_id;
        } else {
          target_cluster.medoid_id = station_id;
        }
      }
      station_assigned[station_id] = true;
    } else {
      // Assign to the nearest inherited medoid by dissimilarity
      double min_dissimilarity = std::numeric_limits<double>::max();
      int best_cluster = -1;

      for (int cluster_idx = 0; cluster_idx < num_clusters; ++cluster_idx) {
        if (inherited_from_parent1[cluster_idx]) {
          const int medoid_id = child.clusters[cluster_idx].medoid_id;
          int medoid_index = medoid_id;
          if (medoid_index < 0 ||
              medoid_index >= static_cast<int>(dissimilarity_matrix.size())) {
            medoid_index = core::FindMedoid(
                child.clusters[cluster_idx].station_ids, dissimilarity_matrix);
            child.clusters[cluster_idx].medoid_id = medoid_index;
          }
          const double dissimilarity =
              safe_dissimilarity(station_id, medoid_index);
          if (dissimilarity < min_dissimilarity) {
            min_dissimilarity = dissimilarity;
            best_cluster = cluster_idx;
          }
        }
      }

      if (best_cluster != -1) {
        child.clusters[best_cluster].station_ids.push_back(station_id);
        station_assigned[station_id] = true;
      }
    }
  }

  // Step 3: Reseed empty clusters
  ReseedEmptyClusters(child, dissimilarity_matrix);

  // Step 4: Update medoids for all clusters
  core::UpdateAllMedoids(child, dissimilarity_matrix);

  return child;
}

void ReseedEmptyClusters(
    Solution& solution,
    const std::vector<std::vector<double>>& dissimilarity_matrix) {
  const int num_clusters = static_cast<int>(solution.clusters.size());
  const int matrix_size = static_cast<int>(dissimilarity_matrix.size());
  const auto safe_dissimilarity = [&](int from, int target) -> double {
    if (from < 0 || target < 0 || from >= matrix_size ||
        target >= static_cast<int>(dissimilarity_matrix[from].size())) {
      return std::numeric_limits<double>::max();
    }
    return dissimilarity_matrix[from][target];
  };

  // Find empty clusters
  std::vector<int> empty_clusters;
  for (int cluster_idx = 0; cluster_idx < num_clusters; ++cluster_idx) {
    if (solution.clusters[cluster_idx].station_ids.empty()) {
      empty_clusters.push_back(cluster_idx);
    }
  }

  // Process empty clusters in ascending order (deterministic)
  std::ranges::sort(empty_clusters);

  for (const int empty_cluster_idx : empty_clusters) {
    // Find eligible donors (clusters with size >= 2)
    std::vector<int> eligible_donors;
    for (int cluster_idx = 0; cluster_idx < num_clusters; ++cluster_idx) {
      if (solution.clusters[cluster_idx].station_ids.size() >= 2) {
        eligible_donors.push_back(cluster_idx);
      }
    }

    if (eligible_donors.empty()) {
      // Should not happen in practice unless K > |V|
      continue;
    }

    // Choose the largest donor cluster; tie-break by the smallest index
    int donor_cluster = eligible_donors[0];
    for (const int candidate : eligible_donors) {
      if (solution.clusters[candidate].station_ids.size() >
              solution.clusters[donor_cluster].station_ids.size() ||
          (solution.clusters[candidate].station_ids.size() ==
               solution.clusters[donor_cluster].station_ids.size() &&
           candidate < donor_cluster)) {
        donor_cluster = candidate;
      }
    }

    // Find most outlying station in the donor cluster
    auto& donor_stations = solution.clusters[donor_cluster].station_ids;
    int donor_medoid = solution.clusters[donor_cluster].medoid_id;
    if (donor_medoid < 0 ||
        donor_medoid >= static_cast<int>(dissimilarity_matrix.size())) {
      donor_medoid = core::FindMedoid(donor_stations, dissimilarity_matrix);
      solution.clusters[donor_cluster].medoid_id = donor_medoid;
    }

    // Calculate the average dissimilarity to medoid for this cluster
    double avg_dissimilarity = 0.0;
    for (const int station_id : donor_stations) {
      avg_dissimilarity += safe_dissimilarity(station_id, donor_medoid);
    }
    avg_dissimilarity /= static_cast<double>(donor_stations.size());

    // Find the station with maximal positive deviation
    int most_outlying_station = -1;
    double max_deviation = -std::numeric_limits<double>::max();
    double max_dissimilarity = -1.0;

    for (const int station_id : donor_stations) {
      const double dissimilarity = safe_dissimilarity(station_id, donor_medoid);
      const double deviation = dissimilarity - avg_dissimilarity;

      // Tiebreaking: (1) larger deviation, (2) larger dissimilarity, (3)
      // smaller station index
      if (deviation > max_deviation ||
          (deviation == max_deviation && dissimilarity > max_dissimilarity) ||
          (deviation == max_deviation && dissimilarity == max_dissimilarity &&
           (most_outlying_station == -1 ||
            station_id < most_outlying_station))) {
        max_deviation = deviation;
        max_dissimilarity = dissimilarity;
        most_outlying_station = station_id;
      }
    }

    // Move the outlying station to an empty cluster
    if (most_outlying_station != -1) {
      // Remove from donor
      auto iter = std::ranges::find(donor_stations, most_outlying_station);
      if (iter != donor_stations.end()) {
        donor_stations.erase(iter);
      }

      // Add to an empty cluster
      solution.clusters[empty_cluster_idx].station_ids.push_back(
          most_outlying_station);
      solution.clusters[empty_cluster_idx].medoid_id = most_outlying_station;

      // Recompute donor medoid
      core::UpdateClusterMedoid(solution.clusters[donor_cluster],
                                dissimilarity_matrix);
    }
  }
}

void RepairClusterSizes(
    Solution& solution,
    const std::vector<std::vector<double>>& dissimilarity_matrix,
    const int min_size, const int max_size) {
  auto& clusters = solution.clusters;
  const int num_clusters = static_cast<int>(clusters.size());
  const int matrix_size = static_cast<int>(dissimilarity_matrix.size());

  const auto safe_dissimilarity = [&](int from, int target) -> double {
    if (from < 0 || target < 0 || from >= matrix_size ||
        target >= static_cast<int>(dissimilarity_matrix[from].size())) {
      return std::numeric_limits<double>::max();
    }
    return dissimilarity_matrix[from][target];
  };

  // Phase 1: Fix OVERSIZED clusters (most important for performance)
  for (int i = 0; i < num_clusters; ++i) {
    while (static_cast<int>(clusters[i].station_ids.size()) > max_size) {
      // Find station furthest from medoid
      int furthest_station = -1;
      double max_dist = -1.0;

      for (const int sid : clusters[i].station_ids) {
        if (clusters[i].medoid_id < 0) break;
        const double dist = safe_dissimilarity(sid, clusters[i].medoid_id);
        if (dist > max_dist) {
          max_dist = dist;
          furthest_station = sid;
        }
      }

      if (furthest_station < 0) break;

      // Find nearest cluster that can accept this station
      int best_target = -1;
      double best_dist = std::numeric_limits<double>::max();

      for (int j = 0; j < num_clusters; ++j) {
        if (j == i) continue;
        if (static_cast<int>(clusters[j].station_ids.size()) >= max_size)
          continue;
        if (clusters[j].medoid_id < 0) continue;

        const double dist =
            safe_dissimilarity(furthest_station, clusters[j].medoid_id);
        if (dist < best_dist) {
          best_dist = dist;
          best_target = j;
        }
      }

      if (best_target >= 0) {
        // Move station
        std::erase(clusters[i].station_ids, furthest_station);
        clusters[best_target].station_ids.push_back(furthest_station);
      } else {
        break;  // No valid target found
      }
    }
  }

  // Phase 2: Fix UNDERSIZED clusters (steal from clusters that can afford it)
  for (int i = 0; i < num_clusters; ++i) {
    while (static_cast<int>(clusters[i].station_ids.size()) < min_size &&
           !clusters[i].station_ids.empty()) {
      // Find nearest station from a cluster that has more than min_size
      int best_station = -1;
      int best_source = -1;
      double best_dist = std::numeric_limits<double>::max();

      for (int j = 0; j < num_clusters; ++j) {
        if (j == i) continue;
        // Source must have enough to donate
        if (static_cast<int>(clusters[j].station_ids.size()) <= min_size)
          continue;

        for (const int sid : clusters[j].station_ids) {
          const double dist = (clusters[i].medoid_id >= 0)
                                  ? safe_dissimilarity(sid, clusters[i].medoid_id)
                                  : 0.0;
          if (dist < best_dist) {
            best_dist = dist;
            best_station = sid;
            best_source = j;
          }
        }
      }

      if (best_station >= 0 && best_source >= 0) {
        std::erase(clusters[best_source].station_ids, best_station);
        clusters[i].station_ids.push_back(best_station);
      } else {
        break;  // No valid source
      }
    }
  }

  // Update all medoids after repair
  core::UpdateAllMedoids(solution, dissimilarity_matrix);
}

}  // namespace brpclust::hgs::utils
