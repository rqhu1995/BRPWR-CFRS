#include "evaluation/cluster_evaluator.hpp"

#include "evaluation/ats.hpp"
#include "evaluation/transfer_evaluator.hpp"

namespace brpclust::evaluation {

ClusterEvaluator::ClusterEvaluator(Parameters param,
                                   std::function<double(int, int)> udf_at)
    : udf_at_(std::move(udf_at)),
      param_(std::move(param)),
      edge_cache_(nullptr) {}

ClusterEvaluator::ClusterEvaluator(Parameters param,
                                   std::function<double(int, int)> udf_at,
                                   const EdgeScoreCache* edge_cache)
    : udf_at_(std::move(udf_at)),
      param_(std::move(param)),
      edge_cache_(edge_cache) {}

ClusterEvalResult ClusterEvaluator::EvaluateCluster(
    const core::Cluster& cluster, const std::span<const Station> stations,
    const DurationMatrix& travel_time_matrix,
    const DurationMatrix& dissimilarity_matrix) const {
  // Use cache if available, otherwise fall back to original implementation
  std::pair<std::vector<core::Transfer>, double> ats_result;

  if (edge_cache_ != nullptr && edge_cache_->IsInitialized()) {
    // Optimized path: use pre-computed edge scores
    ats_result = ats::SelectActivatedTransfersWithCache(
        cluster, stations, travel_time_matrix, dissimilarity_matrix, param_,
        udf_at_, *edge_cache_);
  } else {
    // Original path: compute edges from scratch
    ats_result =
        ats::SelectActivatedTransfers(cluster, stations, travel_time_matrix,
                                      dissimilarity_matrix, param_, udf_at_);
  }

  auto& [activated_transfers, travel_time] = ats_result;

  if (activated_transfers.empty()) {
    return ClusterEvalResult{};
  }

  // Evaluate the transfers for UDF and load time
  const TransferEvaluator evaluator(param_, stations, udf_at_);
  auto [udf_drop, load_time] = evaluator.EvaluateTransfers(activated_transfers);

  ClusterEvalResult result;
  result.udf_drop = udf_drop;
  result.load_time = load_time;
  result.travel_ub = travel_time;
  result.total_time = travel_time + load_time;
  result.activated_transfers = std::move(activated_transfers);

  return result;
}

}  // namespace brpclust::evaluation
