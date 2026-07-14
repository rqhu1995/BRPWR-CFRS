// language: cpp
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include "core/solution.hpp"
#include "evaluation/evaluation_cache.hpp"

namespace brpclust::hgs {

// Hash for std::pair<int64_t, int64_t> keys used in diversity distance cache
struct PairHash {
  std::size_t operator()(const std::pair<int64_t, int64_t>& p) const {
    auto h = static_cast<std::size_t>(p.first);
    h ^= static_cast<std::size_t>(p.second) + 0x9e3779b97f4a7c15ULL +
         (h << 6) + (h >> 2);
    return h;
  }
};

using core::Solution;
using evaluation::SolutionEvaluatorCache;

class Population {
 public:
  explicit Population(std::shared_ptr<SolutionEvaluatorCache> eval_cache);

  struct ProfilingStats {
    double select_random_seconds = 0.0;
    int select_random_calls = 0;
    double select_survivors_seconds = 0.0;
    int select_survivors_calls = 0;
    long select_survivors_removals = 0;
    double compute_biased_seconds = 0.0;
    int compute_biased_calls = 0;
    double compute_fitness_rank_seconds = 0.0;
    double compute_diversity_contrib_seconds = 0.0;
    double compute_diversity_rank_seconds = 0.0;
    double diversity_distance_seconds = 0.0;
    long diversity_distance_calls = 0;
  };

  [[nodiscard]] int GetSize() const noexcept;

  void Add(const Solution& solution, bool defer_proximity_update = false);

  // Rebuild all proximity lists from scratch (used after batch initialization)
  void RebuildAllProximityLists();

  [[nodiscard]] std::optional<Solution> GetBest() const noexcept;

  [[nodiscard]] const std::vector<Solution>& GetSolutions() const noexcept;
  [[nodiscard]] const std::vector<int64_t>& GetSolutionIds() const noexcept;

  [[nodiscard]] Solution SelectRandom(int tournamentSize = 2) const;

  // Select multiple parents in a batch (more efficient than multiple
  // SelectRandom calls)
  [[nodiscard]] std::vector<Solution> SelectRandomBatch(
      int count, int tournamentSize = 2) const;

  void SelectSurvivors(int max_size);
  void ReplaceAll(const std::vector<Solution>& solutions);
  void ReplaceAll(const std::vector<Solution>& solutions,
                  const std::vector<int64_t>& ids);

  // Get evaluation for a solution in the population
  [[nodiscard]] const evaluation::SolutionEvalResult& GetEvaluation(
      const Solution& solution) const;

  // Compute diversity distance between two solutions using broken-pairs
  // partition distance. Uses sampling if diversity_sample_size > 0 in params.
  // Warning: This overload constructs temporary Individual wrappers (slow).
  [[nodiscard]] double ComputeDiversityDistance(const Solution& sol1,
                                                const Solution& sol2) const;

  // Optimized internal version using indices (fast - uses pre-computed vectors)
  [[nodiscard]] double ComputeDiversityDistance(int idx1, int idx2) const;

  // Compute biased fitness for all solutions in the population
  // Returns a map from solution index to biased fitness value
  [[nodiscard]] std::vector<double> ComputeBiasedFitness() const;

  // Get cached fitness ranks (must call ComputeBiasedFitness first)
  [[nodiscard]] const std::vector<int>& GetFitnessRanks() const noexcept;

  // Get cached diversity ranks (must call ComputeBiasedFitness first)
  [[nodiscard]] const std::vector<int>& GetDiversityRanks() const noexcept;

  // Invalidate cached diversity metrics (call when population changes)
  void InvalidateCache() const;

  const ProfilingStats& GetProfilingStats() const { return profiling_stats_; }
  void ResetProfilingStats() const { profiling_stats_ = ProfilingStats(); }

 private:
  // Wrapper for Solution to cache diversity-related data structures
  // Key optimization: Pre-compute membership vector once when adding solution
  struct Individual {
    Solution solution;
    // Pre-computed membership vector for O(1) cluster lookup per station
    // index i = station_id, value = cluster_idx (-1 if not assigned)
    std::vector<int> station_membership;
    // List of valid station IDs for efficient sampling
    std::vector<int> valid_stations;
  };

  // Helper methods for biased fitness calculation
  [[nodiscard]] std::vector<int> ComputeFitnessRanks() const;
  [[nodiscard]] std::vector<double> ComputeDiversityContributions() const;
  [[nodiscard]] std::vector<int> ComputeDiversityRanks(
      const std::vector<double>& contributions) const;
  void RemoveCachedDistancesForIds(std::span<const int64_t> ids) const;
  void RemoveCachedDistancesForId(int64_t solution_id) const;

  // Proximity list management (HGS-CVRP style optimization)
  void UpdateProximityListsForNewSolution(int new_idx) const;
  void RemoveFromProximityLists(int64_t removed_id) const;

  // Storage using Individual wrapper (pre-computed membership vectors)
  std::vector<Individual> population_;

  // Lazy view for legacy API compatibility (GetSolutions())
  mutable std::vector<Solution> solutions_view_;

  std::vector<int64_t> solution_ids_;
  std::shared_ptr<SolutionEvaluatorCache> eval_cache_;
  int64_t next_solution_id_ = 0;

  // Cache for diversity metrics
  mutable std::unordered_map<std::pair<int64_t, int64_t>, double, PairHash>
      diversity_distance_cache_;
  mutable std::vector<int> fitness_ranks_cache_;
  mutable std::vector<int> diversity_ranks_cache_;
  mutable std::vector<double> biased_fitness_cache_;
  mutable bool cache_valid_ = false;

  // Track solutions added since last biased fitness computation for incremental
  // updates
  mutable int solutions_added_since_last_computation_ = 0;

  // Optimized proximity lists: Vector instead of Multiset
  // Key: solution_id, Value: Unsorted vector of <distance, other_solution_id>
  // We sort on demand using std::nth_element only when needed (O(N) vs O(N log
  // N))
  mutable std::unordered_map<int64_t, std::vector<std::pair<double, int64_t>>>
      proximity_lists_;

  mutable ProfilingStats profiling_stats_;
};

}  // namespace brpclust::hgs
