#pragma once

#include <functional>
#include <memory>

#include "core/solution.hpp"
#include "hgs/local_search_engine.hpp"
#include "hgs/population.hpp"
#include "problem/bike_clustering_problem.hpp"
#include "problem/parameters.hpp"
#include "utils/timer_utils.hpp"
namespace brpclust::evaluation {
class SolutionEvaluatorCache;
}

namespace brpclust::hgs {

using ::Parameters;
using core::Solution;
using problem::BikeClusteringProblem;
using Population = Population;
using evaluation::SolutionEvaluatorCache;

class HGSAlgorithm {
 public:
  HGSAlgorithm(std::shared_ptr<const BikeClusteringProblem> problem,
               Parameters params);

  const BikeClusteringProblem& Problem() const { return *problem_; }
  Parameters& Params() { return params_; }
  const Parameters& Params() const { return params_; }

  // Access to the evaluation cache for external use
  const SolutionEvaluatorCache& GetEvaluationCache() const {
    return *eval_cache_;
  }

  Solution Run();

  void OnIteration(std::function<void(int, const Population&)> callback);
  void OnBestSolutionUpdate(std::function<void(const Solution&)> callback);

  int GetCurrentIteration() const { return current_iteration_; }
  double GetBestObjective() const { return best_objective_; }

  const Population& GetPopulation() const { return *population_; }

  void TestInitialize() { Initialize(); }
  void TestDiversify() { Diversify(); }
  void TestUpdateBestSolution(const Solution& solution) {
    UpdateBestSolution(solution);
  }

 private:
  struct ProfilingStats {
    double initialization_seconds = 0.0;
    double iteration_total_seconds = 0.0;
    double evolution_seconds = 0.0;
    double diversify_seconds = 0.0;
    double iteration_max_seconds = 0.0;
    int iterations_recorded = 0;
    double selection_seconds = 0.0;
    double crossover_seconds = 0.0;
    double education_seconds = 0.0;
    double survivor_seconds = 0.0;
    int education_calls = 0;
    double diversify_clear_seconds = 0.0;
    double diversify_regen_seconds = 0.0;
    double generation_seconds = 0.0;
    int generated_solutions = 0;
  };

  std::shared_ptr<const BikeClusteringProblem> problem_;
  Parameters params_;

  std::shared_ptr<SolutionEvaluatorCache> eval_cache_;
  std::unique_ptr<Population> population_;
  std::unique_ptr<LocalSearchEngine> local_search_;

  int current_iteration_;
  int iterations_without_improvement_;
  int iterations_since_last_diversify_;
  double best_objective_;
  double improvement_anchor_;  // Best value when counter was last reset (for
                               // accumulated improvement check)
  Solution current_best_solution_;
  utils::Timer algorithm_timer_;  // Timer for the entire algorithm run

  std::function<void(int, const Population&)> iteration_callback_;
  std::function<void(const Solution&)> best_solution_callback_;

  void Initialize();
  void GenerateAndEducate(int count, bool track_profile = true);
  void Evolve() const;
  void Diversify();
  bool ShouldTerminate() const;
  void UpdateBestSolution(const Solution& solution);
  void PrintProfilingSummary() const;
  bool DebugLoggingEnabled() const;

  // Counter for deterministic seed derivation across GenerateAndEducate calls.
  // Incremented each time GenerateAndEducate is invoked (initial population +
  // diversification rounds) so that each batch uses a unique seed namespace.
  int generation_batch_counter_ = 0;

  mutable ProfilingStats profiling_stats_;
};

}  // namespace brpclust::hgs
