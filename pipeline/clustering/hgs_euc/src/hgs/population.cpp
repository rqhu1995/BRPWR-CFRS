#include "hgs/population.hpp"

#ifdef HAS_OPENMP
#include <omp.h>
#endif

#include <algorithm>
#include <cmath>
#include <numeric>
#include <ranges>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

#include "utils/random_utils.hpp"
#include "utils/sort_utils.hpp"
#include "utils/timer_utils.hpp"

namespace brpclust::hgs {
using Timer = ::brpclust::utils::Timer;

Population::Population(std::shared_ptr<SolutionEvaluatorCache> eval_cache)
    : eval_cache_(std::move(eval_cache)) {}

int Population::GetSize() const noexcept {
  return static_cast<int>(population_.size());
}

void Population::Add(const Solution& solution,
                     const bool defer_proximity_update) {
  // 1. Create Individual and Precompute Membership Vector
  Individual ind;
  ind.solution = solution;

  // Find max station ID to size the vector
  int max_station_id = 0;
  for (const auto& cluster : solution.clusters) {
    for (int station_id : cluster.station_ids) {
      max_station_id = std::max(max_station_id, station_id);
    }
  }

  // Initialize membership vector (-1 means not assigned/depot)
  ind.station_membership.assign(max_station_id + 1, -1);
  ind.valid_stations.reserve(max_station_id);

  for (int cluster_idx = 0;
       cluster_idx < static_cast<int>(solution.clusters.size()); ++cluster_idx) {
    for (int station_id : solution.clusters[cluster_idx].station_ids) {
      ind.station_membership[station_id] = cluster_idx;
      ind.valid_stations.push_back(station_id);
    }
  }

  // Sort and unique valid_stations for sampling stability
  std::ranges::sort(ind.valid_stations);
  auto [first, last] = std::ranges::unique(ind.valid_stations);
  ind.valid_stations.erase(first, last);

  // 2. Add to storage
  population_.push_back(std::move(ind));
  solutions_view_.clear();  // Invalidate view

  const int64_t new_id = next_solution_id_++;
  solution_ids_.push_back(new_id);

  // 3. Update proximity
  if (!defer_proximity_update) {
    const int new_idx = static_cast<int>(population_.size()) - 1;
    UpdateProximityListsForNewSolution(new_idx);
  }

  // 4. Cache management
  if (cache_valid_) {
    solutions_added_since_last_computation_++;
    if (solutions_added_since_last_computation_ > 3) {
      InvalidateCache();
    }
  } else {
    InvalidateCache();
  }
}

std::optional<Solution> Population::GetBest() const noexcept {
  if (population_.empty()) {
    return std::nullopt;
  }
  const auto best_it = std::ranges::max_element(
      population_, {},
      [this](const Individual& ind) {
        return eval_cache_->GetEvaluation(ind.solution).objective_value;
      });
  return best_it->solution;
}

const std::vector<Solution>& Population::GetSolutions() const noexcept {
  // Lazy reconstruction of view if needed
  if (solutions_view_.size() != population_.size()) {
    solutions_view_.clear();
    solutions_view_.reserve(population_.size());
    for (const auto& ind : population_) {
      solutions_view_.push_back(ind.solution);
    }
  }
  return solutions_view_;
}

const std::vector<int64_t>& Population::GetSolutionIds() const noexcept {
  return solution_ids_;
}

Solution Population::SelectRandom(const int tournamentSize) const {
  if (population_.empty()) {
    return Solution{};
  }
  const Timer timer;
  const auto biased_fitness = ComputeBiasedFitness();
  const int pop_size = static_cast<int>(population_.size());

  int best_idx = utils::RandomInt(0, pop_size - 1);
  for (int i = 1; i < tournamentSize; ++i) {
    const int candidate_idx = utils::RandomInt(0, pop_size - 1);
    // Lower biased fitness is better
    if (biased_fitness[candidate_idx] < biased_fitness[best_idx]) {
      best_idx = candidate_idx;
    }
  }

  profiling_stats_.select_random_calls += 1;
  profiling_stats_.select_random_seconds += timer.ElapsedSeconds();
  return population_[best_idx].solution;
}

std::vector<Solution> Population::SelectRandomBatch(
    const int count, const int tournamentSize) const {
  if (population_.empty()) {
    return std::vector<Solution>(count, Solution{});
  }
  const Timer timer;
  const auto biased_fitness = ComputeBiasedFitness();
  const int pop_size = static_cast<int>(population_.size());

  std::vector<Solution> selected;
  selected.reserve(count);

  for (int p = 0; p < count; ++p) {
    int best_idx = utils::RandomInt(0, pop_size - 1);
    for (int i = 1; i < tournamentSize; ++i) {
      const int candidate_idx = utils::RandomInt(0, pop_size - 1);
      if (biased_fitness[candidate_idx] < biased_fitness[best_idx]) {
        best_idx = candidate_idx;
      }
    }
    selected.push_back(population_[best_idx].solution);
  }

  profiling_stats_.select_random_calls += count;
  profiling_stats_.select_random_seconds += timer.ElapsedSeconds();
  return selected;
}

void Population::SelectSurvivors(const int max_size) {
  if (max_size < 0 || static_cast<int>(population_.size()) <= max_size) {
    return;
  }
  const int lambda = static_cast<int>(population_.size()) - max_size;
  const Timer timer;

  const auto biased_fitness = ComputeBiasedFitness();
  std::vector<int> order(population_.size());
  std::iota(order.begin(), order.end(), 0);

  // Sort descending by biased fitness (higher = worse) to identify removals
  // Using partial sort to find the worst `lambda` candidates
  std::partial_sort(order.begin(), order.begin() + lambda, order.end(),
                    [&](int lhs, int rhs) {
                      return biased_fitness[lhs] > biased_fitness[rhs];
                    });

  // The first `lambda` elements are the indices to remove.
  // Sort them descending by index to remove from back to front
  std::vector<int> indices_to_remove(order.begin(), order.begin() + lambda);
  std::sort(indices_to_remove.rbegin(), indices_to_remove.rend());

  std::vector<int64_t> removed_ids;
  removed_ids.reserve(lambda);

  for (int idx : indices_to_remove) {
    removed_ids.push_back(solution_ids_[idx]);
    RemoveFromProximityLists(solution_ids_[idx]);

    // Remove from vectors (parallel with solution_ids_)
    if (idx != static_cast<int>(population_.size()) - 1) {
      population_.erase(population_.begin() + idx);
      solution_ids_.erase(solution_ids_.begin() + idx);
    } else {
      population_.pop_back();
      solution_ids_.pop_back();
    }
  }

  solutions_view_.clear();  // Invalidate view
  RemoveCachedDistancesForIds(removed_ids);
  InvalidateCache();

  profiling_stats_.select_survivors_calls += 1;
  profiling_stats_.select_survivors_removals += lambda;
  profiling_stats_.select_survivors_seconds += timer.ElapsedSeconds();
}

void Population::ReplaceAll(const std::vector<Solution>& solutions) {
  std::vector<int64_t> ids(solutions.size());
  for (size_t i = 0; i < solutions.size(); ++i) {
    ids[i] = next_solution_id_++;
  }
  ReplaceAll(solutions, ids);
}

void Population::ReplaceAll(const std::vector<Solution>& solutions,
                            const std::vector<int64_t>& ids) {
  if (solutions.size() != ids.size()) {
    throw std::invalid_argument(
        "ReplaceAll requires matching solution and id counts");
  }

  proximity_lists_.clear();
  diversity_distance_cache_.clear();
  population_.clear();
  solution_ids_ = ids;
  solutions_view_.clear();

  // Batch add solutions with precomputed vectors
  for (const auto& sol : solutions) {
    Individual ind;
    ind.solution = sol;

    int max_station_id = 0;
    for (const auto& c : sol.clusters) {
      for (int s : c.station_ids) max_station_id = std::max(max_station_id, s);
    }
    ind.station_membership.assign(max_station_id + 1, -1);
    ind.valid_stations.reserve(max_station_id);
    for (int c_idx = 0; c_idx < static_cast<int>(sol.clusters.size());
         ++c_idx) {
      for (int s : sol.clusters[c_idx].station_ids) {
        ind.station_membership[s] = c_idx;
        ind.valid_stations.push_back(s);
      }
    }
    std::ranges::sort(ind.valid_stations);
    auto [first, last] = std::ranges::unique(ind.valid_stations);
    ind.valid_stations.erase(first, last);

    population_.push_back(std::move(ind));
  }

  // Rebuild proximity lists for new population
  for (int i = 0; i < static_cast<int>(population_.size()); ++i) {
    UpdateProximityListsForNewSolution(i);
  }
  InvalidateCache();
}

const evaluation::SolutionEvalResult& Population::GetEvaluation(
    const Solution& solution) const {
  return eval_cache_->GetEvaluation(solution);
}

// Legacy wrapper (slow - creates temporary Individuals)
double Population::ComputeDiversityDistance(const Solution& sol1,
                                            const Solution& sol2) const {
  // Construct temporary membership vectors for legacy API
  auto setup_ind = [](const Solution& sol) {
    Individual ind;
    ind.solution = sol;
    int max_s = 0;
    for (const auto& c : sol.clusters)
      for (int s : c.station_ids) max_s = std::max(max_s, s);
    ind.station_membership.assign(max_s + 1, -1);
    ind.valid_stations.reserve(max_s);
    for (int i = 0; i < static_cast<int>(sol.clusters.size()); ++i) {
      for (int s : sol.clusters[i].station_ids) {
        ind.station_membership[s] = i;
        ind.valid_stations.push_back(s);
      }
    }
    std::ranges::sort(ind.valid_stations);
    auto [first, last] = std::ranges::unique(ind.valid_stations);
    ind.valid_stations.erase(first, last);
    return ind;
  };

  Individual i1 = setup_ind(sol1);
  Individual i2 = setup_ind(sol2);

  const int sample_size =
      eval_cache_->GetProblem().GetParameters().GetDiversitySampleSize();
  const int n_stations = static_cast<int>(i1.valid_stations.size());

  if (n_stations < 2) return 0.0;

  if (sample_size > 0) {
    int diff = 0;
    auto& rng = utils::GetThreadLocalRNG();
    std::uniform_int_distribution<int> dist(0, n_stations - 1);
    for (int k = 0; k < sample_size; ++k) {
      int a = dist(rng);
      int b = dist(rng);
      while (b == a) b = dist(rng);
      int sa = i1.valid_stations[a];
      int sb = i1.valid_stations[b];

      if (sa >= static_cast<int>(i2.station_membership.size()) ||
          sb >= static_cast<int>(i2.station_membership.size()))
        continue;

      bool s1 = (i1.station_membership[sa] == i1.station_membership[sb]);
      bool s2 = (i2.station_membership[sa] == i2.station_membership[sb]);
      if (s1 != s2) diff++;
    }
    return static_cast<double>(diff) / sample_size;
  }

  // Exact version fallback
  long long different_pairs = 0;
  long long total_pairs = 0;
  for (int i = 0; i < n_stations; ++i) {
    int s_i = i1.valid_stations[i];
    if (s_i >= static_cast<int>(i2.station_membership.size())) continue;

    for (int j = i + 1; j < n_stations; ++j) {
      int s_j = i1.valid_stations[j];
      if (s_j >= static_cast<int>(i2.station_membership.size())) continue;

      bool same1 = (i1.station_membership[s_i] == i1.station_membership[s_j]);
      bool same2 = (i2.station_membership[s_i] == i2.station_membership[s_j]);
      if (same1 != same2) different_pairs++;
      total_pairs++;
    }
  }
  return (total_pairs == 0)
             ? 0.0
             : static_cast<double>(different_pairs) /
                   static_cast<double>(total_pairs);
}

// Optimized internal version using pre-computed vectors
double Population::ComputeDiversityDistance(int idx1, int idx2) const {
  const auto& ind1 = population_[idx1];
  const auto& ind2 = population_[idx2];
  const int sample_size =
      eval_cache_->GetProblem().GetParameters().GetDiversitySampleSize();

  // Use pre-computed valid_stations from ind1
  const int n_stations = static_cast<int>(ind1.valid_stations.size());

  if (n_stations < 2) return 0.0;

  // SAMPLED VERSION (O(sample_size)) - NO ALLOCATIONS!
  if (sample_size > 0) {
    int different_pairs = 0;
    auto& rng = utils::GetThreadLocalRNG();
    std::uniform_int_distribution<int> dist(0, n_stations - 1);

    for (int s = 0; s < sample_size; ++s) {
      const int i = dist(rng);
      int j = dist(rng);
      while (j == i) j = dist(rng);

      const int station_a = ind1.valid_stations[i];
      const int station_b = ind1.valid_stations[j];

      // Bounds checks
      if (station_a >= static_cast<int>(ind2.station_membership.size()) ||
          station_b >= static_cast<int>(ind2.station_membership.size()))
        continue;

      const bool same_in_1 =
          (ind1.station_membership[station_a] ==
           ind1.station_membership[station_b]);
      const bool same_in_2 =
          (ind2.station_membership[station_a] ==
           ind2.station_membership[station_b]);

      if (same_in_1 != same_in_2) {
        ++different_pairs;
      }
    }
    return static_cast<double>(different_pairs) /
           static_cast<double>(sample_size);
  }

  // EXACT VERSION (O(N^2))
  long long different_pairs = 0;
  long long total_pairs = 0;
  for (int i = 0; i < n_stations; ++i) {
    int s_i = ind1.valid_stations[i];
    if (s_i >= static_cast<int>(ind2.station_membership.size())) continue;

    for (int j = i + 1; j < n_stations; ++j) {
      int s_j = ind1.valid_stations[j];
      if (s_j >= static_cast<int>(ind2.station_membership.size())) continue;

      bool same1 =
          (ind1.station_membership[s_i] == ind1.station_membership[s_j]);
      bool same2 =
          (ind2.station_membership[s_i] == ind2.station_membership[s_j]);
      if (same1 != same2) different_pairs++;
      total_pairs++;
    }
  }
  return (total_pairs == 0)
             ? 0.0
             : static_cast<double>(different_pairs) /
                   static_cast<double>(total_pairs);
}

std::vector<int> Population::ComputeFitnessRanks() const {
  const Timer timer;
  const int n_pop = static_cast<int>(population_.size());
  std::vector<int> ranks(n_pop);
  std::vector<std::pair<double, int>> obj_vals(n_pop);

  for (int i = 0; i < n_pop; ++i) {
    obj_vals[i] = {
        eval_cache_->GetEvaluation(population_[i].solution).objective_value, i};
  }

  utils::SortPairsByFirst(obj_vals, /*descending=*/true);
  for (int rank = 0; rank < n_pop; ++rank) {
    const int solution_idx = obj_vals[rank].second;
    ranks[solution_idx] = rank + 1;
  }
  profiling_stats_.compute_fitness_rank_seconds += timer.ElapsedSeconds();
  return ranks;
}

std::vector<double> Population::ComputeDiversityContributions() const {
  const Timer timer;
  const int n_pop = static_cast<int>(population_.size());
  const int n_close = eval_cache_->GetProblem().GetParameters().GetNClose();
  std::vector<double> contributions(n_pop);

  for (int i = 0; i < n_pop; ++i) {
    const int64_t id_i = solution_ids_[i];
    auto it = proximity_lists_.find(id_i);
    if (it == proximity_lists_.end()) {
      contributions[i] = 0.0;
      continue;
    }

    auto& dists = it->second;  // vector<pair<double, int64_t>>
    const int k = std::min(n_close, static_cast<int>(dists.size()));

    if (k > 0) {
      // Partially sort to find closest k neighbors
      // Use nth_element for O(N) instead of O(N log N)
      if (k < static_cast<int>(dists.size())) {
        std::nth_element(dists.begin(), dists.begin() + k, dists.end());
      }

      double sum = 0.0;
      for (int j = 0; j < k; ++j) {
        sum += dists[j].first;
      }
      contributions[i] = sum / static_cast<double>(k);
    } else {
      contributions[i] = 0.0;
    }
  }

  profiling_stats_.compute_diversity_contrib_seconds += timer.ElapsedSeconds();
  return contributions;
}

std::vector<int> Population::ComputeDiversityRanks(
    const std::vector<double>& contributions) const {
  const Timer timer;
  const int n_pop = static_cast<int>(contributions.size());
  std::vector<int> ranks(n_pop);
  std::vector<std::pair<double, int>> contrib_pairs;
  contrib_pairs.reserve(n_pop);

  for (int i = 0; i < n_pop; ++i) {
    contrib_pairs.emplace_back(contributions[i], i);
  }

  utils::SortPairsByFirst(contrib_pairs, /*descending=*/true);
  for (int rank = 0; rank < n_pop; ++rank) {
    const int solution_idx = contrib_pairs[rank].second;
    ranks[solution_idx] = rank + 1;
  }

  profiling_stats_.compute_diversity_rank_seconds += timer.ElapsedSeconds();
  return ranks;
}

std::vector<double> Population::ComputeBiasedFitness() const {
  const int n_pop = static_cast<int>(population_.size());

  if (cache_valid_ &&
      biased_fitness_cache_.size() == static_cast<size_t>(n_pop) &&
      solutions_added_since_last_computation_ == 0) {
    return biased_fitness_cache_;
  }

  const Timer timer;
  fitness_ranks_cache_ = ComputeFitnessRanks();
  const auto diversity_contributions = ComputeDiversityContributions();
  diversity_ranks_cache_ = ComputeDiversityRanks(diversity_contributions);

  const auto& params = eval_cache_->GetProblem().GetParameters();
  const int n_elite = params.GetNElite();
  const double diversity_weight =
      1.0 - static_cast<double>(n_elite) / static_cast<double>(n_pop);

  biased_fitness_cache_.resize(n_pop);
  for (int i = 0; i < n_pop; ++i) {
    biased_fitness_cache_[i] =
        static_cast<double>(fitness_ranks_cache_[i]) +
        diversity_weight * static_cast<double>(diversity_ranks_cache_[i]);
  }

  cache_valid_ = true;
  solutions_added_since_last_computation_ = 0;
  profiling_stats_.compute_biased_calls += 1;
  profiling_stats_.compute_biased_seconds += timer.ElapsedSeconds();
  return biased_fitness_cache_;
}

const std::vector<int>& Population::GetFitnessRanks() const noexcept {
  return fitness_ranks_cache_;
}

const std::vector<int>& Population::GetDiversityRanks() const noexcept {
  return diversity_ranks_cache_;
}

void Population::InvalidateCache() const {
  cache_valid_ = false;
  fitness_ranks_cache_.clear();
  diversity_ranks_cache_.clear();
  biased_fitness_cache_.clear();
  solutions_added_since_last_computation_ = 0;
}

void Population::RemoveCachedDistancesForIds(
    std::span<const int64_t> ids) const {
  for (const int64_t solution_id : ids) {
    RemoveCachedDistancesForId(solution_id);
  }
}

void Population::RemoveCachedDistancesForId(const int64_t solution_id) const {
  for (auto it = diversity_distance_cache_.begin();
       it != diversity_distance_cache_.end();) {
    if (it->first.first == solution_id || it->first.second == solution_id) {
      it = diversity_distance_cache_.erase(it);
    } else {
      ++it;
    }
  }
}

void Population::UpdateProximityListsForNewSolution(const int new_idx) const {
  const int n_pop = static_cast<int>(population_.size());
  const int64_t new_id = solution_ids_[new_idx];

  // Use vector instead of multiset
  std::vector<std::pair<double, int64_t>> new_dists;
  new_dists.reserve(n_pop);

  for (int i = 0; i < n_pop; ++i) {
    if (i == new_idx) continue;

    const int64_t other_id = solution_ids_[i];
    const auto key =
        std::make_pair(std::min(new_id, other_id), std::max(new_id, other_id));
    double distance;

    if (auto it = diversity_distance_cache_.find(key);
        it != diversity_distance_cache_.end()) {
      distance = it->second;
    } else {
      Timer distance_timer;
      // Use optimized index-based compute
      distance = ComputeDiversityDistance(new_idx, i);
      profiling_stats_.diversity_distance_calls += 1;
      profiling_stats_.diversity_distance_seconds +=
          distance_timer.ElapsedSeconds();
      diversity_distance_cache_[key] = distance;
    }

    // Add to lists
    new_dists.emplace_back(distance, other_id);
    proximity_lists_[other_id].emplace_back(distance, new_id);
  }

  proximity_lists_[new_id] = std::move(new_dists);
}

void Population::RebuildAllProximityLists() {
  const int n_pop = static_cast<int>(population_.size());
  proximity_lists_.clear();

  for (int64_t id : solution_ids_) {
    proximity_lists_[id] = std::vector<std::pair<double, int64_t>>();
    proximity_lists_[id].reserve(n_pop);
  }

  if (n_pop <= 1) return;

  const bool use_parallel =
      eval_cache_->GetProblem().GetParameters().GetEnableParallelInitialization();

  if (use_parallel) {
    std::vector<std::pair<int, int>> pairs;
    pairs.reserve(static_cast<size_t>(n_pop) * (n_pop - 1) / 2);
    for (int i = 0; i < n_pop; ++i) {
      for (int j = i + 1; j < n_pop; ++j) {
        pairs.emplace_back(i, j);
      }
    }

    std::vector<double> distances(pairs.size());

    long long total_calls = 0;
    double total_seconds = 0.0;

#ifdef HAS_OPENMP
    const int num_threads =
        eval_cache_->GetProblem().GetParameters().GetInitializationThreads();
    if (num_threads > 0) omp_set_num_threads(num_threads);

#pragma omp parallel reduction(+ : total_calls, total_seconds)
    {
#pragma omp for schedule(static)
      for (size_t k = 0; k < pairs.size(); ++k) {
        // Deterministic per-pair seeding ensures reproducibility when
        // diversity sampling is enabled, regardless of thread count.
        const unsigned int pair_seed = utils::MixSeeds(
            utils::GetGlobalSeed(),
            utils::MixSeeds(static_cast<unsigned int>(pairs[k].first),
                            static_cast<unsigned int>(pairs[k].second)));
        utils::SeedThreadLocalRNG(pair_seed);

        const int i = pairs[k].first;
        const int j = pairs[k].second;

        Timer distance_timer;
        // Use optimized index-based compute
        distances[k] = ComputeDiversityDistance(i, j);
        total_calls += 1;
        total_seconds += distance_timer.ElapsedSeconds();
      }
    }

    // Restore main thread RNG to a deterministic state after parallel section
    utils::SeedThreadLocalRNG(utils::MixSeeds(
        utils::GetGlobalSeed(), static_cast<unsigned int>(pairs.size())));
#else
    // Sequential fallback when OpenMP is not available
    for (size_t k = 0; k < pairs.size(); ++k) {
      const int i = pairs[k].first;
      const int j = pairs[k].second;

      Timer distance_timer;
      distances[k] = ComputeDiversityDistance(i, j);
      total_calls += 1;
      total_seconds += distance_timer.ElapsedSeconds();
    }
#endif

    profiling_stats_.diversity_distance_calls += total_calls;
    profiling_stats_.diversity_distance_seconds += total_seconds;

    for (size_t k = 0; k < pairs.size(); ++k) {
      const int i = pairs[k].first;
      const int j = pairs[k].second;
      const int64_t id_i = solution_ids_[i];
      const int64_t id_j = solution_ids_[j];
      const double distance = distances[k];

      const auto key =
          std::make_pair(std::min(id_i, id_j), std::max(id_i, id_j));
      diversity_distance_cache_[key] = distance;

      proximity_lists_[id_i].emplace_back(distance, id_j);
      proximity_lists_[id_j].emplace_back(distance, id_i);
    }
  } else {
    for (int i = 0; i < n_pop; ++i) {
      const int64_t id_i = solution_ids_[i];

      for (int j = i + 1; j < n_pop; ++j) {
        const int64_t id_j = solution_ids_[j];

        const auto key =
            std::make_pair(std::min(id_i, id_j), std::max(id_i, id_j));
        double distance;

        if (auto it = diversity_distance_cache_.find(key);
            it != diversity_distance_cache_.end()) {
          distance = it->second;
        } else {
          Timer distance_timer;
          // Use optimized index-based compute
          distance = ComputeDiversityDistance(i, j);
          profiling_stats_.diversity_distance_calls += 1;
          profiling_stats_.diversity_distance_seconds +=
              distance_timer.ElapsedSeconds();
          diversity_distance_cache_[key] = distance;
        }

        proximity_lists_[id_i].emplace_back(distance, id_j);
        proximity_lists_[id_j].emplace_back(distance, id_i);
      }
    }
  }
}

void Population::RemoveFromProximityLists(const int64_t removed_id) const {
  proximity_lists_.erase(removed_id);

  for (auto& [id, list] : proximity_lists_) {
    // Fast vector erase using swap-and-pop (O(N) scan but O(1) removal)
    auto it = std::find_if(list.begin(), list.end(),
                           [removed_id](const std::pair<double, int64_t>& p) {
                             return p.second == removed_id;
                           });
    if (it != list.end()) {
      *it = list.back();
      list.pop_back();
    }
  }
}

}  // namespace brpclust::hgs
