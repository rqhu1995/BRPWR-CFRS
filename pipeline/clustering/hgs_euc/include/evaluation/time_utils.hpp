#pragma once

#include <span>
#include <vector>

#include "evaluation/evaluation_types.hpp"

namespace brpclust::evaluation {

// Computes the maximum spanning star value over the provided station ids using
// the symmetric travel-time weight max(t(i,j), t(j,i)) for conservative
// overestimation. Returns 0 when fewer than two stations are provided.
double ComputeMaxSpanningStar(std::span<const int> station_ids,
                              const DurationMatrix& travel_time_matrix);

// Incrementally updates the cached star value when a new station is added to
// the current set. `current_nodes` and `sum_to_current_nodes` store the nodes
// that have been accepted so far and the symmetric-weight sums (using max for
// conservative overestimation) from each node to the others.
void UpdateMaxSpanningStarIncremental(int station_id,
                                      const DurationMatrix& travel_time_matrix,
                                      std::vector<int>& current_nodes,
                                      std::vector<double>& sum_to_current_nodes,
                                      double& current_max_star);

// Undoes the last call to UpdateMaxSpanningStarIncremental.
// The station_id must be the last station that was added (LIFO order).
// This avoids expensive vector copies by modifying in-place and reverting.
void UndoMaxSpanningStarUpdate(int station_id,
                               const DurationMatrix& travel_time_matrix,
                               std::vector<int>& current_nodes,
                               std::vector<double>& sum_to_current_nodes);

// Computes the maximum travel time from depot to any station (round-trip).
// Uses max(depot→station, station→depot) for asymmetric distance support.
// Returns 0.0 when the span is empty.
double ComputeDepotBounds(std::span<const int> station_ids,
                          const DurationMatrix& travel_time_matrix,
                          int depot_id);

// Incrementally updates the depot bounds when a new station is added.
// Uses max(depot→station, station→depot) for asymmetric distance support.
void UpdateDepotBoundsIncremental(int station_id,
                                  const DurationMatrix& travel_time_matrix,
                                  int depot_id, double& depot_bounds);

}  // namespace brpclust::evaluation
