// evaluation/solution_evaluator.cpp
#include "evaluation/solution_evaluator.hpp"

#include <algorithm>
#include <functional>
#include <numeric>

#include "evaluation/cluster_evaluator.hpp"
#include "evaluation/score_models.hpp"

namespace brpclust::evaluation {

using core::Cluster;
using core::Solution;

SolutionEvaluator::SolutionEvaluator(problem::BikeClusteringProblem problem)
    : problem_(std::move(problem)) {}

SolutionEvalResult SolutionEvaluator::Evaluate(const Solution& solution) {
  SolutionEvalResult solution_score;

  const auto& stations = problem_.GetStations();
  const auto& travel = problem_.GetDurationMatrix();
  const auto& dissimilarity_matrix = problem_.GetDissimilarityMatrix();
  const auto& params = problem_.GetParameters();

  const int num_clusters = static_cast<int>(solution.clusters.size());
  std::vector<ClusterEvalResult> cluster_scores(num_clusters);

  // Sequential cluster evaluation
  const auto* edge_cache = &problem_.GetEdgeScoreCache();
  // Wrap the 2-arg UdfAt overload explicitly; bind_front can't disambiguate
  // overloaded member functions.
  const ClusterEvaluator cluster_eval(
      params,
      [this](int sid, int p) { return problem_.UdfAt(sid, p); },
      [this](int sid, int p, int b) { return problem_.UdfAt(sid, p, b); },
      edge_cache);
  for (int i = 0; i < num_clusters; i++) {
    cluster_scores[i] = cluster_eval.EvaluateCluster(
        solution.clusters[i], stations, travel, dissimilarity_matrix);
  }

  // Aggregate results
  for (const auto& cscore : cluster_scores) {
    solution_score.transfer_cost += cscore.load_time;
  }

  // Aggregate time
  solution_score.cluster_cost = CalculateSolutionTimeCost(cluster_scores);

  // Objective: sum UDF improvements
  const double udf_sum = std::accumulate(
      cluster_scores.begin(), cluster_scores.end(), 0.0,
      [](const double acc, const ClusterEvalResult& cluster_score) {
        return acc + cluster_score.udf_drop;
      });

  solution_score.objective_value = udf_sum;
  return solution_score;
}

double SolutionEvaluator::CalculateSolutionTimeCost(
    const std::vector<ClusterEvalResult>& cluster_scores) {
  if (cluster_scores.empty()) {
    return 0.0;
  }
  double max_total = 0.0;
  for (const ClusterEvalResult& cluster_score : cluster_scores) {
    max_total = std::max(max_total, cluster_score.total_time);
  }
  return max_total;
}

}  // namespace brpclust::evaluation
