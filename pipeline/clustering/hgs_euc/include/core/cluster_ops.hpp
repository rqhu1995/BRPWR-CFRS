#pragma once

#include <vector>

#include "core/cluster.hpp"
#include "core/solution.hpp"

namespace brpclust::core {

// Update medoid for a single cluster
// Finds the station that minimizes total dissimilarity to all other stations
// in the cluster using the provided dissimilarity matrix
// Sets cluster.medoid_id to -1 if the cluster is empty
// Sets cluster.medoid_id to the only station if the cluster has size 1
void UpdateClusterMedoid(
    Cluster& cluster,
    const std::vector<std::vector<double>>& dissimilarity_matrix);

// Update medoids for all clusters in a solution
// Applies UpdateClusterMedoid to each cluster
void UpdateAllMedoids(
    Solution& solution,
    const std::vector<std::vector<double>>& dissimilarity_matrix);

// Find the medoid for a set of station IDs (doesn't modify any cluster)
// Returns the station ID that minimizes total dissimilarity to all others
// Returns -1 if station_ids is empty
// Returns the only station if station_ids has size 1
int FindMedoid(const std::vector<int>& station_ids,
               const std::vector<std::vector<double>>& dissimilarity_matrix);

}  // namespace brpclust::core
