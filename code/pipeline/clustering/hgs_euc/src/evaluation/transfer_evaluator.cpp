#include "evaluation/transfer_evaluator.hpp"

#include <unordered_map>

namespace brpclust::evaluation {

using core::Transfer;

TransferEvaluator::TransferEvaluator(Parameters param,
                                     std::span<const Station> stations,
                                     std::function<double(int, int)> udf_at)
    : param_(std::move(param)),
      stations_(stations),
      udf_at_(std::move(udf_at)) {}

// Primary implementation - takes explicit parameters
TransferEvalResult TransferEvaluator::EvaluateTransfers(
    const std::span<const Transfer> transfers,
    const std::span<const Station> stations,
    const std::function<double(int, int)>& udf_at) const {
  TransferEvalResult score;
  score.load_time = ComputeServiceLoadTime(transfers, param_.GetLoadTime());
  score.udf_drop = CalculateUdfDropFromTransfers(transfers, stations, udf_at);
  return score;
}

// Convenience overload - uses stored member variables
TransferEvalResult TransferEvaluator::EvaluateTransfers(
    const std::span<const Transfer> transfers) const {
  // Delegate to the version with explicit parameters using stored members
  return EvaluateTransfers(transfers, stations_, udf_at_);
}

double TransferEvaluator::ComputeServiceLoadTime(
    const std::span<const Transfer>& transfers, const double t_load) {
  // Paper 3: kUsable and kBrokenPickup both contribute 2 q t_load (load + unload).
  // kRepair uses t_repair on the repairer track; not part of truck load time.
  int64_t total_bikes = 0;
  for (const auto& transfer : transfers) {
    if (transfer.type == core::TransferType::kUsable ||
        transfer.type == core::TransferType::kBrokenPickup) {
      total_bikes += transfer.quantity;
    }
  }
  return 2 * static_cast<double>(total_bikes) * t_load;  // Load + unload time
}

double TransferEvaluator::CalculateUdfDropFromTransfers(
    const std::span<const Transfer> transfers,
    const std::span<const Station> stations,
    const std::function<double(int, int)>& udf_at) {
  // Accumulate inventory deltas per station. Tier A: only kUsable updates
  // (bivariate state change for broken-pickup / repair requires bivariate
  // udf_at, scheduled for Tier B).
  std::unordered_map<int, int> delta;
  delta.reserve(transfers.size() * 2);

  for (const auto& transfer : transfers) {
    if (transfer.type != core::TransferType::kUsable) continue;
    delta[transfer.station_a] -= transfer.quantity;
    delta[transfer.station_b] += transfer.quantity;
  }

  double total = 0.0;
  for (const auto& [station_id, quantity_change] : delta) {
    const int current_inv = stations[station_id].x_current;
    const int new_inv = current_inv + quantity_change;
    const double before = udf_at(station_id, current_inv);
    const double after = udf_at(station_id, new_inv);
    total += (before - after);
  }
  return total;
}

}  // namespace brpclust::evaluation
