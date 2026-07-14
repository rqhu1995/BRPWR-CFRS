#include "core/cluster_ops.hpp"

#include <limits>

namespace brpclust::core {

void UpdateClusterMedoid(Cluster& cluster,
                         const std::vector<std::vector<double>>& dissimilarity_matrix) {
  if (cluster.station_ids.empty()) {
    cluster.medoid_id = -1;
    return;
  }

  if (cluster.station_ids.size() == 1) {
    cluster.medoid_id = cluster.station_ids[0];
    return;
  }

  // Find the station that minimizes the sum of dissimilarities to all other
  // stations in the cluster
  double min_sum_dissimilarities = std::numeric_limits<double>::max();
  int best_medoid = cluster.station_ids[0];

  for (const int candidate_medoid : cluster.station_ids) {
    double sum_dissimilarities = 0.0;
    for (const int other_station : cluster.station_ids) {
      if (candidate_medoid != other_station) {
        sum_dissimilarities += dissimilarity_matrix[candidate_medoid][other_station];
      }
    }

    if (sum_dissimilarities < min_sum_dissimilarities) {
      min_sum_dissimilarities = sum_dissimilarities;
      best_medoid = candidate_medoid;
    }
  }

  cluster.medoid_id = best_medoid;
}

void UpdateAllMedoids(Solution& solution,
                      const std::vector<std::vector<double>>& dissimilarity_matrix) {
  for (auto& cluster : solution.clusters) {
    UpdateClusterMedoid(cluster, dissimilarity_matrix);
  }
}

int FindMedoid(const std::vector<int>& station_ids,
               const std::vector<std::vector<double>>& dissimilarity_matrix) {
  if (station_ids.empty()) {
    return -1;
  }

  if (station_ids.size() == 1) {
    return station_ids[0];
  }

  // Find the station that minimizes the sum of dissimilarities to all others
  double min_sum_dissimilarities = std::numeric_limits<double>::max();
  int best_medoid = station_ids[0];

  for (const int candidate_medoid : station_ids) {
    double sum_dissimilarities = 0.0;
    for (const int other_station : station_ids) {
      if (candidate_medoid != other_station) {
        sum_dissimilarities += dissimilarity_matrix[candidate_medoid][other_station];
      }
    }

    if (sum_dissimilarities < min_sum_dissimilarities) {
      min_sum_dissimilarities = sum_dissimilarities;
      best_medoid = candidate_medoid;
    }
  }

  return best_medoid;
}

}  // namespace brpclust::core

