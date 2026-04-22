#pragma once

#include <vector>

#include "core/solution.hpp"

namespace brpclust::hgs::utils {

using core::Solution;

// Crossover operation: combines two parent solutions to create offspring
//
// Implements cluster-based crossover:
// 1. Randomly inherits half of clusters from parent1
// 2. Assigns remaining stations using parent2's assignments when possible
// 3. Assigns unassigned stations to nearest inherited medoid
// 4. Reseeds any empty clusters
// 5. Updates all medoids
//
// Parameters:
//   parent1: First parent solution
//   parent2: Second parent solution
//   dissimilarity_matrix: Station dissimilarity matrix
//   num_stations: Total number of stations
//
// Returns: A Child solution
Solution Crossover(const Solution& parent1, const Solution& parent2,
                   const std::vector<std::vector<double>>& dissimilarity_matrix,
                   int num_stations, bool debug_logging = false);

// Reseed empty clusters by moving outlying stations from large clusters
//
// For each empty cluster:
// 1. Finds the largest donor cluster (with at least 2 stations)
// 2. Identifies the most outlying station in the donor
// 3. Moves that station to the empty cluster
// 4. Updates medoids
//
// Parameters:
//   solution: Solution to fix (modified in-place)
//   dissimilarity_matrix: Station dissimilarity matrix
void ReseedEmptyClusters(
    Solution& solution,
    const std::vector<std::vector<double>>& dissimilarity_matrix);

// Repair cluster sizes to satisfy min/max constraints
//
// Phase 1: Fix oversized clusters by moving furthest stations to nearest
//          accepting cluster
// Phase 2: Fix undersized clusters by stealing nearest stations from
//          clusters that can afford to donate
//
// Parameters:
//   solution: Solution to repair (modified in-place)
//   dissimilarity_matrix: Station dissimilarity matrix
//   min_size: Minimum allowed cluster size
//   max_size: Maximum allowed cluster size
void RepairClusterSizes(
    Solution& solution,
    const std::vector<std::vector<double>>& dissimilarity_matrix,
    int min_size, int max_size);

}  // namespace brpclust::hgs::utils
