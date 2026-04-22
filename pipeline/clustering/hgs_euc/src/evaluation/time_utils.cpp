#include "evaluation/time_utils.hpp"

#include <algorithm>

namespace brpclust::evaluation {

double ComputeMaxSpanningStar(std::span<const int> station_ids,
                              const DurationMatrix& travel_time_matrix) {
  if (station_ids.size() <= 1) {
    return 0.0;
  }

  double max_star = 0.0;
  for (const auto& from_id : station_ids) {
    double sum = 0.0;
    for (const auto& to_id : station_ids) {
      if (from_id == to_id) {
        continue;
      }
      // Use max(t[i][j], t[j][i]) to symmetrize the travel times.
      // This is required because the max spanning star approximation assumes
      // triangle inequality, which only holds for symmetric distances.
      const double symmetric = std::max(travel_time_matrix[from_id][to_id],
                                        travel_time_matrix[to_id][from_id]);
      sum += symmetric;
    }
    max_star = std::max(max_star, sum);
  }
  return max_star;
}

void UpdateMaxSpanningStarIncremental(int station_id,
                                      const DurationMatrix& travel_time_matrix,
                                      std::vector<int>& current_nodes,
                                      std::vector<double>& sum_to_current_nodes,
                                      double& current_max_star) {
  double new_node_sum = 0.0;
  for (std::size_t i = 0; i < current_nodes.size(); ++i) {
    const int other = current_nodes[i];
    // Use max() for conservative overestimation of travel time (time budget
    // constraint)
    const double symmetric = std::max(travel_time_matrix[station_id][other],
                                      travel_time_matrix[other][station_id]);
    sum_to_current_nodes[i] += symmetric;
    new_node_sum += symmetric;
  }

  current_nodes.push_back(station_id);
  sum_to_current_nodes.push_back(new_node_sum);

  if (sum_to_current_nodes.size() <= 1) {
    current_max_star = 0.0;
  } else {
    current_max_star = *std::ranges::max_element(sum_to_current_nodes);
  }
}

void UndoMaxSpanningStarUpdate(int station_id,
                               const DurationMatrix& travel_time_matrix,
                               std::vector<int>& current_nodes,
                               std::vector<double>& sum_to_current_nodes) {
  // Safety check: the station must be the last one added
  if (current_nodes.empty() || current_nodes.back() != station_id) {
    return;  // Nothing to undo or wrong station
  }

  // Pop the last station
  current_nodes.pop_back();
  sum_to_current_nodes.pop_back();

  // Restore the sums for remaining nodes by subtracting the symmetric distances
  for (std::size_t i = 0; i < current_nodes.size(); ++i) {
    const int other = current_nodes[i];
    const double symmetric = std::max(travel_time_matrix[station_id][other],
                                      travel_time_matrix[other][station_id]);
    sum_to_current_nodes[i] -= symmetric;
  }
  // Note: We don't recompute current_max_star here since the caller
  // will either recompute it in the next iteration or use a local test_star
}

double ComputeDepotBounds(std::span<const int> station_ids,
                          const DurationMatrix& travel_time_matrix,
                          int depot_id) {
  double depot_bounds = 0.0;

  for (int station_id : station_ids) {
    // For asymmetric distances, take max of depot→station and station→depot
    // to ensure time budget constraint is not violated on return trip
    const double max_trip = std::max(travel_time_matrix[depot_id][station_id],
                                     travel_time_matrix[station_id][depot_id]);
    depot_bounds = std::max(depot_bounds, max_trip);
  }

  return depot_bounds;
}

void UpdateDepotBoundsIncremental(int station_id,
                                  const DurationMatrix& travel_time_matrix,
                                  int depot_id, double& depot_bounds) {
  // For asymmetric distances, take max of depot→station and station→depot
  const double max_trip = std::max(travel_time_matrix[depot_id][station_id],
                                   travel_time_matrix[station_id][depot_id]);
  depot_bounds = std::max(depot_bounds, max_trip);
}

}  // namespace brpclust::evaluation
