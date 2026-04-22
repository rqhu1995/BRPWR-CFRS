#pragma once

#include <array>
#include <memory>

#include "core/solution.hpp"
#include "evaluation/evaluation_cache.hpp"
#include "problem/bike_clustering_problem.hpp"

namespace brpclust::hgs {

using core::Solution;
using problem::BikeClusteringProblem;

// Education strategy variants for local search (simplified to binary choice)
enum class EducationStrategy {
  kExhaustive,       // Run each operator REPEATEDLY until no improvement,
                     // then move to next. Continue until no operator improves.
  kFirstImprovement  // Try each operator ONCE, stop on first improvement (fast)
};

// Number of local search operators
inline constexpr int kNumOperators = 6;

class LocalSearchEngine {
 public:
  struct Stats {
    double total_seconds = 0.0;
    std::array<double, kNumOperators> operator_seconds{};
    std::array<int, kNumOperators> operator_iterations{};
    std::array<int, kNumOperators> operator_successes{};
    int education_calls = 0;
  };

  explicit LocalSearchEngine(
      std::shared_ptr<const BikeClusteringProblem> problem);

  // Education procedure: applies local search operators
  // Two strategies (simplified):
  //   - kExhaustive: Run each operator REPEATEDLY until no improvement
  //   (thorough)
  //   - kFirstImprovement: Try each operator once, stop on first (fast,
  //   default)
  // max_time_override: -1 = use params, 0 = unlimited, >0 = specific limit
  // enable_all_operators: if true, enables expensive operators during this call
  void Educate(
      Solution& solution,
      EducationStrategy strategy = EducationStrategy::kFirstImprovement,
      double max_time_override = -1.0, bool enable_all_operators = false) const;

  const Stats& GetStats() const { return stats_; }
  void ResetStats() const;

  // Access to ATS profiling stats
  const evaluation::ClusterEvaluatorCache::ProfilingStats& GetATSStats() const {
    return cluster_eval_cache_->GetProfilingStats();
  }
  void ResetATSStats() const { cluster_eval_cache_->ResetProfilingStats(); }

 private:
  std::shared_ptr<const BikeClusteringProblem> problem_;
  std::unique_ptr<evaluation::ClusterEvaluatorCache> cluster_eval_cache_;
  mutable Stats stats_;
};

}  // namespace brpclust::hgs