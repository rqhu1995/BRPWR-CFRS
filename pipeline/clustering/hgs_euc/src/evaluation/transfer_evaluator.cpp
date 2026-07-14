#include "evaluation/transfer_evaluator.hpp"

#include <unordered_map>
#include <utility>

namespace brpclust::evaluation {

using core::Transfer;

TransferEvaluator::TransferEvaluator(Parameters param,
                                     std::span<const Station> stations,
                                     std::function<double(int, int)> udf_at,
                                     std::function<double(int, int, int)> udf_at_pb)
    : param_(std::move(param)),
      stations_(stations),
      udf_at_(std::move(udf_at)),
      udf_at_pb_(std::move(udf_at_pb)) {}

// Primary implementation - takes explicit parameters
TransferEvalResult TransferEvaluator::EvaluateTransfers(
    const std::span<const Transfer> transfers,
    const std::span<const Station> stations,
    const std::function<double(int, int)>& /*udf_at*/,
    const std::function<double(int, int, int)>& udf_at_pb) const {
  TransferEvalResult score;
  score.load_time = ComputeServiceLoadTime(transfers, param_.GetLoadTime());
  score.udf_drop = CalculateUdfDropFromTransfers(transfers, stations, udf_at_pb);
  return score;
}

// Convenience overload - uses stored member variables
TransferEvalResult TransferEvaluator::EvaluateTransfers(
    const std::span<const Transfer> transfers) const {
  // Delegate to the version with explicit parameters using stored members
  return EvaluateTransfers(transfers, stations_, udf_at_, udf_at_pb_);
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
    const std::function<double(int, int, int)>& udf_at_pb) {
  struct Delta {
    int p = 0;
    int b = 0;
  };

  std::unordered_map<int, Delta> delta;
  delta.reserve(transfers.size() * 2);

  for (const auto& transfer : transfers) {
    switch (transfer.type) {
      case core::TransferType::kUsable:
        delta[transfer.station_a].p -= transfer.quantity;
        delta[transfer.station_b].p += transfer.quantity;
        break;
      case core::TransferType::kBrokenPickup:
        delta[transfer.station_a].b -= transfer.quantity;
        break;
      case core::TransferType::kRepair:
        delta[transfer.station_a].p += transfer.quantity;
        delta[transfer.station_a].b -= transfer.quantity;
        break;
    }
  }

  double total = 0.0;
  for (const auto& [station_id, change] : delta) {
    const int current_p = stations[station_id].x_current;
    const int current_b = stations[station_id].b_current;
    const int new_p = current_p + change.p;
    const int new_b = current_b + change.b;
    const double before = udf_at_pb(station_id, current_p, current_b);
    const double after = udf_at_pb(station_id, new_p, new_b);
    total += (before - after);
  }
  return total;
}

}  // namespace brpclust::evaluation
