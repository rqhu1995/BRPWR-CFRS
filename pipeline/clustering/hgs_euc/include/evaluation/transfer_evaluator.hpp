// evaluation/transfer_evaluator.hpp
#pragma once

#include <functional>
#include <span>

#include "core/station.hpp"
#include "core/transfer.hpp"
#include "evaluation/score_models.hpp"
#include "problem/parameters.hpp"

namespace brpclust::evaluation {

using core::Station;

class TransferEvaluator {
 public:
  TransferEvaluator(Parameters param,
                std::span<const Station> stations,
                std::function<double(int, int)> udf_at);

  // Pure scoring: no mutation of transfers.
  // `udf_at` must return U_i(k) given (station_id, inventory k).
  TransferEvalResult EvaluateTransfers(
      std::span<const core::Transfer> transfers,
      std::span<const Station> stations,
      const std::function<double(int /*station_id*/, int /*inventory*/)>&
          udf_at) const;

  TransferEvalResult EvaluateTransfers(
      std::span<const core::Transfer> transfers) const;

 private:
  static double ComputeServiceLoadTime(
      const std::span<const core::Transfer>& transfers, double t_load);

  static double CalculateUdfDropFromTransfers(
      std::span<const core::Transfer> transfers,
      std::span<const Station> stations,
      const std::function<double(int, int)>& udf_at);

  Parameters param_;
  std::span<const Station> stations_;
  std::function<double(int, int)> udf_at_;
};

}  // namespace brpclust::evaluation
