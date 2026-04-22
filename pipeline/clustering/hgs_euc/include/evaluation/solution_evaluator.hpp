// evaluation/solution_evaluator.hpp
#pragma once

#include <vector>

#include "core/solution.hpp"
#include "evaluation/score_models.hpp"
#include "problem/bike_clustering_problem.hpp"

namespace brpclust::evaluation {

class SolutionEvaluator {
 public:
  explicit SolutionEvaluator(problem::BikeClusteringProblem problem);

  SolutionEvalResult Evaluate(const core::Solution& solution);

 private:
  problem::BikeClusteringProblem problem_;

  // Helpers
  static double CalculateSolutionTimeCost(
      const std::vector<ClusterEvalResult>& cluster_scores);
};

}  // namespace brpclust::evaluation
