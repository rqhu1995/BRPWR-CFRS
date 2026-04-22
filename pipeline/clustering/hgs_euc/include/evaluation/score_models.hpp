#pragma once

#include <vector>

#include "core/transfer.hpp"

namespace brpclust::evaluation {

// Result of evaluating a set of transfers
struct TransferEvalResult {
  double udf_drop = 0.0;   // sum of U_before - U_after across affected stations
  double load_time = 0.0;  // bikes_moved * t_load
};

struct ClusterEvalResult {
  double udf_drop = 0.0;    // sum of accepted pairs' udf_drop
  double load_time = 0.0;   // sum of accepted pairs' load_time
  double travel_ub = 0.0;   // routing upper bound (e.g., star + depot bounds)
  double total_time = 0.0;  // travel_ub + load_time
  std::vector<core::Transfer> activated_transfers;  // all flows in accepted pairs
};

struct SolutionEvalResult {
  double objective_value = 0.0;

  // Diagnostics / rollups
  double cluster_cost = 0.0;   // e.g., max(total_time) over clusters
  double transfer_cost = 0.0;  // sum(load_time) over clusters
};
}  // namespace brpclust::evaluation
