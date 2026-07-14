#include "evaluation/cluster_evaluator.hpp"

#include "evaluation/eats.hpp"
#include "evaluation/transfer_evaluator.hpp"

namespace brpclust::evaluation {

ClusterEvaluator::ClusterEvaluator(Parameters param,
                                   std::function<double(int, int)> udf_at)
    : udf_at_(std::move(udf_at)),
      udf_at_pb_([this](int sid, int p, int /*b*/) { return udf_at_(sid, p); }),
      param_(std::move(param)),
      edge_cache_(nullptr) {}

ClusterEvaluator::ClusterEvaluator(Parameters param,
                                   std::function<double(int, int)> udf_at,
                                   std::function<double(int, int, int)> udf_at_pb,
                                   const EdgeScoreCache* edge_cache)
    : udf_at_(std::move(udf_at)),
      udf_at_pb_(std::move(udf_at_pb)),
      param_(std::move(param)),
      edge_cache_(edge_cache) {}

ClusterEvalResult ClusterEvaluator::EvaluateCluster(
    const core::Cluster& cluster, const std::span<const Station> stations,
    const DurationMatrix& travel_time_matrix,
    const DurationMatrix& /*dissimilarity_matrix*/) const {
  if (edge_cache_ == nullptr || !edge_cache_->IsInitialized()) {
    // Paper 3 E-ATS 依赖预计算的三套 edge score cache;无缓存时直接返回空。
    // bike_clustering_problem.cpp 会在 Start() 里保证 cache 已初始化。
    return ClusterEvalResult{};
  }

  auto [activated_transfers, cluster_time] = eats::SelectActivatedTransfers(
      cluster, stations, travel_time_matrix, param_, udf_at_, udf_at_pb_,
      *edge_cache_);

  if (activated_transfers.empty()) {
    return ClusterEvalResult{};
  }

  const TransferEvaluator evaluator(param_, stations, udf_at_, udf_at_pb_);
  auto [udf_drop, load_time] = evaluator.EvaluateTransfers(activated_transfers);

  ClusterEvalResult result;
  result.udf_drop = udf_drop;
  result.load_time = load_time;
  result.travel_ub = cluster_time - load_time;  // proxy for reporting only
  result.total_time = cluster_time;             // E-ATS returns max(truck, repair) wall
  result.activated_transfers = std::move(activated_transfers);

  return result;
}

}  // namespace brpclust::evaluation
