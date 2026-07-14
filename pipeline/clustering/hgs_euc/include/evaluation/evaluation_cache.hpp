#pragma once

#include <functional>
#include <map>
#include <memory>
#include <unordered_map>

#include "core/cluster.hpp"
#include "core/solution.hpp"
#include "evaluation/cluster_evaluator.hpp"
#include "evaluation/score_models.hpp"
#include "evaluation/solution_evaluator.hpp"
#include "problem/bike_clustering_problem.hpp"

namespace brpclust::evaluation {

// Hash function for Solution objects - based on structural composition only
struct SolutionHash {
  std::size_t operator()(const core::Solution& solution) const;
};

// Hash function for Cluster objects - based on membership only, NOT evaluation
// results
struct ClusterHash {
  std::size_t operator()(const core::Cluster& cluster) const;
};

// Equality comparison for Solution objects - structural equality only
struct SolutionEqual {
  bool operator()(const core::Solution& lhs, const core::Solution& rhs) const;
};

// Equality comparison for Cluster objects - membership equality only
struct ClusterEqual {
  bool operator()(const core::Cluster& lhs, const core::Cluster& rhs) const;
};

/**
 * Cache for solution evaluation results.
 * Maps from Solution structure to its SolutionEvalResult.
 * The solution structure (cluster assignments) serves as the key.
 */
class SolutionEvaluatorCache {
 public:
  explicit SolutionEvaluatorCache(
      std::shared_ptr<const problem::BikeClusteringProblem> problem);

  // Get evaluation result for a solution (evaluates if not cached)
  const SolutionEvalResult& GetEvaluation(const core::Solution& solution);

  // Check if solution has been evaluated
  bool HasEvaluation(const core::Solution& solution) const;

  // Clear the cache
  void Clear();

  // Get cache size for debugging
  std::size_t Size() const { return cache_.size(); }

  // Access to the problem for parameters
  const problem::BikeClusteringProblem& GetProblem() const { return *problem_; }

 private:
  std::shared_ptr<const problem::BikeClusteringProblem> problem_;
  std::unique_ptr<SolutionEvaluator> evaluator_;
  std::unordered_map<core::Solution, SolutionEvalResult, SolutionHash,
                     SolutionEqual>
      cache_;
};

/**
 * Cache for cluster evaluation results.
 * Maps from Cluster structure to its ClusterEvalResult (which includes
 * transfers). The cluster structure (station membership) serves as the key.
 */
class ClusterEvaluatorCache {
 public:
  ClusterEvaluatorCache(const Parameters& params,
                        std::function<double(int, int)> udf_function);

  // Constructor with edge score cache for optimized ATS
  ClusterEvaluatorCache(const Parameters& params,
                        std::function<double(int, int)> udf_function,
                        std::function<double(int, int, int)> udf_function_pb,
                        const EdgeScoreCache* edge_cache);

  // Profiling statistics for ATS evaluation
  struct ProfilingStats {
    double total_evaluation_seconds = 0.0;
    long evaluation_calls = 0;
    long cache_hits = 0;
    long cache_misses = 0;
    double max_evaluation_seconds = 0.0;
    // Track by cluster size for analysis
    std::map<int, double> time_by_cluster_size;
    std::map<int, long> calls_by_cluster_size;
  };

  // Get evaluation result for a cluster (evaluates if not cached)
  // Note: The cluster parameter contains only structural info (station_ids,
  // medoid_id) The returned result contains the evaluation outcomes including
  // transfers
  const ClusterEvalResult& GetEvaluation(
      const core::Cluster& cluster, const std::vector<core::Station>& stations,
      const std::vector<std::vector<double>>& travel_matrix,
      const std::vector<std::vector<double>>& dissimilarity_matrix);

  // Check if cluster has been evaluated
  bool HasEvaluation(const core::Cluster& cluster) const;

  // Clear the cache
  void Clear();

  // Invalidate a specific cluster from the cache
  void InvalidateCluster(const core::Cluster& cluster);

  // Get cache size for debugging
  std::size_t Size() const { return cache_.size(); }

  // Access to parameters
  const Parameters& GetParameters() const { return params_; }

  // Profiling access
  const ProfilingStats& GetProfilingStats() const { return profiling_stats_; }
  void ResetProfilingStats() { profiling_stats_ = ProfilingStats(); }

 private:
  Parameters params_;
  std::unique_ptr<ClusterEvaluator> evaluator_;
  std::unordered_map<core::Cluster, ClusterEvalResult, ClusterHash,
                     ClusterEqual>
      cache_;
  mutable ProfilingStats profiling_stats_;
};

}  // namespace brpclust::evaluation
