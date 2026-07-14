#include "hgs/local_search_engine.hpp"

#include <array>
#include <functional>
#include <vector>

#include "hgs/operators.hpp"
#include "utils/random_utils.hpp"
#include "utils/timer_utils.hpp"

namespace brpclust::hgs {

using evaluation::ClusterEvalResult;
using evaluation::ClusterEvaluatorCache;

LocalSearchEngine::LocalSearchEngine(
    std::shared_ptr<const BikeClusteringProblem> problem)
    : problem_(std::move(problem)) {
  // Initialize cluster evaluator cache with edge score cache for optimized ATS
  auto udf_func = [this](const int station_id, const int inventory) {
    return problem_->UdfAt(station_id, inventory);
  };
  auto udf_func_pb = [this](const int station_id, const int inventory,
                            const int broken) {
    return problem_->UdfAt(station_id, inventory, broken);
  };
  const auto* edge_cache = &problem_->GetEdgeScoreCache();
  cluster_eval_cache_ = std::make_unique<ClusterEvaluatorCache>(
      problem_->GetParameters(), udf_func, udf_func_pb, edge_cache);
}

void LocalSearchEngine::Educate(Solution& solution,
                                const EducationStrategy strategy,
                                const double max_time_override,
                                const bool enable_all_operators) const {
  if (solution.clusters.empty()) {
    return;
  }

  // Get problem data for operators
  const auto& dissimilarity_matrix = problem_->GetDissimilarityMatrix();
  const auto& similarity_matrix = problem_->GetSimilarityMatrix();
  const auto& duration_matrix = problem_->GetDurationMatrix();
  const std::vector<core::Station> stations(problem_->GetStations().begin(),
                                            problem_->GetStations().end());

  // Define operator functions as an array
  const auto& params = problem_->GetParameters();
  // Enable expensive operators if: params say so OR enable_all_operators flag
  // is set
  const bool enable_expensive =
      params.GetEnableExpensiveOperators() || enable_all_operators;
  const auto& nearest_neighbors = problem_->GetNearestNeighbors();

  const std::array<std::function<bool()>, kNumOperators>
      local_search_operators = {
          // LS_1: RelocateStation (always enabled - essential)
          // Uses Granular Search for speed
          [&]() {
            return operators::RelocateStation(
                       solution, dissimilarity_matrix, similarity_matrix,
                       duration_matrix, *cluster_eval_cache_, stations, params,
                       nearest_neighbors)
                .first;
          },
          // LS_2: SwapStations (always enabled - essential)
          // Uses Granular Search for speed
          [&]() {
            return operators::SwapStations(solution, dissimilarity_matrix,
                                           similarity_matrix, duration_matrix,
                                           *cluster_eval_cache_, stations,
                                           params, nearest_neighbors)
                .first;
          },
          // LS_3: MergeSplitClusters (EXPENSIVE - O(ClusterSize²))
          // Disabled in speed mode
          [&]() {
            if (!enable_expensive) {
              return false;  // Skip in speed mode
            }
            const int num_clusters = static_cast<int>(solution.clusters.size());
            if (num_clusters < 2) {
              return false;
            }

            // Select two different clusters randomly
            const int cluster1_idx = utils::RandomInt(0, num_clusters - 1);
            int cluster2_idx = utils::RandomInt(0, num_clusters - 1);
            while (cluster2_idx == cluster1_idx) {
              cluster2_idx = utils::RandomInt(0, num_clusters - 1);
            }

            return operators::MergeSplitClusters(
                       solution, cluster1_idx, cluster2_idx,
                       dissimilarity_matrix, similarity_matrix, duration_matrix,
                       *cluster_eval_cache_, stations, params)
                .first;
          },
          // LS_4: RelocatePair (keep enabled - useful for coupled stations)
          [&]() {
            // if (!enable_expensive) {
            //   return false;  // Skip in speed mode
            // }
            return operators::RelocatePair(
                       solution, dissimilarity_matrix, similarity_matrix,
                       duration_matrix, *cluster_eval_cache_, stations, params)
                .first;
          },
          // LS_5: SwapPairForSingle (EXPENSIVE - combinatorial)
          // Disabled in speed mode
          [&]() {
            if (!enable_expensive) {
              return false;  // Skip in speed mode
            }
            return operators::SwapPairForSingle(
                       solution, dissimilarity_matrix, similarity_matrix,
                       duration_matrix, *cluster_eval_cache_, stations, params)
                .first;
          },
          // LS_6: SwapPairForPair (EXPENSIVE - combinatorial explosion)
          // Disabled in speed mode
          [&]() {
            if (!enable_expensive) {
              return false;  // Skip in speed mode
            }
            return operators::SwapPairForPair(
                       solution, dissimilarity_matrix, similarity_matrix,
                       duration_matrix, *cluster_eval_cache_, stations, params)
                .first;
          }};

  const ::brpclust::utils::Timer education_timer;
  // Use override if >= 0, otherwise use params default
  const double max_education_time = max_time_override >= 0.0
                                        ? max_time_override
                                        : params.GetMaxEducationTime();

  // Helper to check if education time limit exceeded
  auto time_limit_exceeded = [&]() -> bool {
    return max_education_time > 0 &&
           education_timer.ElapsedSeconds() > max_education_time;
  };

  // Helper lambda to run an operator and record stats
  // Returns immediately false if time limit already exceeded
  auto run_operator = [&](const int op_idx) -> bool {
    // Skip operator entirely if time budget exhausted
    if (time_limit_exceeded()) {
      return false;
    }
    const ::brpclust::utils::Timer operator_timer;
    const bool improved = local_search_operators.at(op_idx)();
    const double elapsed = operator_timer.ElapsedSeconds();
    stats_.operator_seconds[op_idx] += elapsed;
    stats_.operator_iterations[op_idx] += 1;
    if (improved) {
      stats_.operator_successes[op_idx] += 1;
    }
    return improved;
  };
  std::array<int, kNumOperators> operator_order = {0, 1, 2, 3, 4, 5};

  switch (strategy) {
    case EducationStrategy::kExhaustive: {
      // TRULY EXHAUSTIVE: Run each operator REPEATEDLY until it can't improve,
      // then move to next operator. Continue until NO operator can improve.
      // This is thorough but slow - use for initialization only.
      bool global_improvement = true;

      while (global_improvement && !time_limit_exceeded()) {
        global_improvement = false;

        // Shuffle operator order for diversity
        std::ranges::shuffle(operator_order, utils::GetThreadLocalRNG());

        for (const int op_idx : operator_order) {
          if (time_limit_exceeded()) break;

          // Run this operator REPEATEDLY until it can't improve
          bool operator_improved = true;
          while (operator_improved && !time_limit_exceeded()) {
            operator_improved = run_operator(op_idx);
            if (operator_improved) {
              global_improvement =
                  true;  // Found improvement, will do another round
            }
          }
        }
      }
      break;
    }

    case EducationStrategy::kFirstImprovement: {
      // FAST: Try each operator ONCE, stop on first improvement
      // Use for evolution phase where speed matters
      std::ranges::shuffle(operator_order, utils::GetThreadLocalRNG());

      for (const int op_idx : operator_order) {
        if (time_limit_exceeded()) break;
        if (run_operator(op_idx)) {
          break;  // Stop immediately on first improvement
        }
      }
      break;
    }
  }

  stats_.education_calls += 1;
  stats_.total_seconds += education_timer.ElapsedSeconds();
}

void LocalSearchEngine::ResetStats() const { stats_ = Stats(); }

}  // namespace brpclust::hgs
