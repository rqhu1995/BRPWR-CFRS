// evaluation/cluster_evaluator.hpp
#pragma once

#include <functional>
#include <span>

#include "core/cluster.hpp"
#include "core/station.hpp"
#include "evaluation/edge_score_cache.hpp"
#include "evaluation/evaluation_types.hpp"
#include "evaluation/score_models.hpp"
#include "problem/parameters.hpp"

namespace brpclust::evaluation {

class ClusterEvaluator {
 public:
  explicit ClusterEvaluator(Parameters param,
                            std::function<double(int, int)> udf_at);

  // Constructor with edge score cache for optimized evaluation
  ClusterEvaluator(Parameters param, std::function<double(int, int)> udf_at,
                   std::function<double(int, int, int)> udf_at_pb,
                   const EdgeScoreCache* edge_cache);

  ClusterEvalResult EvaluateCluster(
      const core::Cluster& cluster, std::span<const core::Station> stations,
      const DurationMatrix& travel_time_matrix,
      const DurationMatrix& dissimilarity_matrix) const;

 private:
  std::function<double(int, int)> udf_at_;
  std::function<double(int, int, int)> udf_at_pb_;
  Parameters param_;
  const EdgeScoreCache* edge_cache_ =
      nullptr;  // Optional cache for optimization
};

}  // namespace brpclust::evaluation
