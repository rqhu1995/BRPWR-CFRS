#include "evaluation/evaluation_cache.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <utility>

namespace {

inline void HashCombine(std::size_t& seed, const std::size_t value) {
  seed ^= value + 0x9e3779b97f4a7c15ULL + (seed << 6) + (seed >> 2);
}

// splitmix64 finalizer — produces well-distributed bits from a small integer
inline std::size_t MixInt(int v) {
  auto x = static_cast<std::size_t>(static_cast<unsigned int>(v));
  x = (x ^ (x >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
  x = (x ^ (x >> 27)) * UINT64_C(0x94d049bb133111eb);
  x ^= x >> 31;
  return x;
}

// Upper bound on station IDs for stack-allocated set operations.
// Must exceed the maximum station ID in any problem instance.
constexpr int kMaxStationId = 4096;

}  // namespace

namespace brpclust::evaluation {

std::size_t SolutionHash::operator()(const core::Solution& solution) const {
  std::size_t seed = 0;
  for (const auto& cluster : solution.clusters) {
    constexpr ClusterHash cluster_hash;
    HashCombine(seed, cluster_hash(cluster));
  }
  return seed;
}

// Order-independent hash: XOR of individually-mixed element hashes.
// Commutative, so identical station sets always produce the same hash
// regardless of iteration order.  Zero heap allocation.
std::size_t ClusterHash::operator()(const core::Cluster& cluster) const {
  std::size_t h = 0;
  for (int id : cluster.station_ids) {
    h ^= MixInt(id);
  }
  HashCombine(h, cluster.station_ids.size());
  return h;
}

bool SolutionEqual::operator()(const core::Solution& lhs,
                               const core::Solution& rhs) const {
  if (lhs.clusters.size() != rhs.clusters.size()) {
    return false;
  }
  constexpr ClusterEqual cluster_equal;
  return std::ranges::equal(lhs.clusters, rhs.clusters, cluster_equal);
}

// O(n) set equality using a stack-allocated presence array.
// Station IDs are bounded small non-negative integers, so a fixed-size
// array replaces the previous heap-allocated sort-and-compare approach.
bool ClusterEqual::operator()(const core::Cluster& lhs,
                              const core::Cluster& rhs) const {
  if (lhs.station_ids.size() != rhs.station_ids.size()) {
    return false;
  }
  std::array<bool, kMaxStationId> in_lhs{};
  for (int id : lhs.station_ids) {
    in_lhs[static_cast<unsigned>(id)] = true;
  }
  for (int id : rhs.station_ids) {
    if (!in_lhs[static_cast<unsigned>(id)]) {
      return false;
    }
  }
  return true;
}

// SolutionEvaluatorCache implementation
SolutionEvaluatorCache::SolutionEvaluatorCache(
    std::shared_ptr<const problem::BikeClusteringProblem> problem)
    : problem_(std::move(problem)),
      evaluator_(std::make_unique<SolutionEvaluator>(*problem_)) {}

const SolutionEvalResult& SolutionEvaluatorCache::GetEvaluation(
    const core::Solution& solution) {
  // Look up based on the solution structure
  if (const auto iter = cache_.find(solution); iter != cache_.end()) {
    return iter->second;
  }

  // Not in cache - evaluate and store
  // The evaluation will internally evaluate each cluster and get transfers
  auto result = evaluator_->Evaluate(solution);
  auto [inserted_it, success] = cache_.emplace(solution, result);
  return inserted_it->second;
}

bool SolutionEvaluatorCache::HasEvaluation(
    const core::Solution& solution) const {
  return cache_.contains(solution);
}

void SolutionEvaluatorCache::Clear() { cache_.clear(); }

// ClusterEvaluatorCache implementation
ClusterEvaluatorCache::ClusterEvaluatorCache(
    const Parameters& params, std::function<double(int, int)> udf_function)
    : params_(params),
      evaluator_(std::make_unique<ClusterEvaluator>(params,
                                                    std::move(udf_function))) {}

ClusterEvaluatorCache::ClusterEvaluatorCache(
    const Parameters& params, std::function<double(int, int)> udf_function,
    std::function<double(int, int, int)> udf_function_pb,
    const EdgeScoreCache* edge_cache)
    : params_(params),
      evaluator_(std::make_unique<ClusterEvaluator>(
          params, std::move(udf_function), std::move(udf_function_pb),
          edge_cache)) {}

const ClusterEvalResult& ClusterEvaluatorCache::GetEvaluation(
    const core::Cluster& cluster, const std::vector<core::Station>& stations,
    const std::vector<std::vector<double>>& travel_matrix,
    const std::vector<std::vector<double>>& dissimilarity_matrix) {
  profiling_stats_.evaluation_calls++;
  const int cluster_size = static_cast<int>(cluster.station_ids.size());

  // Look up based on cluster structure (station_ids, medoid_id)
  if (const auto iter = cache_.find(cluster); iter != cache_.end()) {
    // Found in cache - return the cached evaluation result (includes transfers)
    profiling_stats_.cache_hits++;
    return iter->second;
  }

  profiling_stats_.cache_misses++;

  // Not in cache - evaluate this cluster (this calls ATS)
  auto start = std::chrono::high_resolution_clock::now();
  auto result = evaluator_->EvaluateCluster(cluster, stations, travel_matrix,
                                            dissimilarity_matrix);
  auto end = std::chrono::high_resolution_clock::now();

  // Track timing
  double elapsed = std::chrono::duration<double>(end - start).count();
  profiling_stats_.total_evaluation_seconds += elapsed;
  profiling_stats_.max_evaluation_seconds =
      std::max(profiling_stats_.max_evaluation_seconds, elapsed);
  profiling_stats_.time_by_cluster_size[cluster_size] += elapsed;
  profiling_stats_.calls_by_cluster_size[cluster_size]++;

  // Store in cache: key is cluster structure, value is an evaluation result
  // with transfers
  auto [inserted_it, success] = cache_.emplace(cluster, std::move(result));
  return inserted_it->second;
}

bool ClusterEvaluatorCache::HasEvaluation(const core::Cluster& cluster) const {
  return cache_.contains(cluster);
}

void ClusterEvaluatorCache::Clear() { cache_.clear(); }

void ClusterEvaluatorCache::InvalidateCluster(const core::Cluster& cluster) {
  cache_.erase(cluster);
}

}  // namespace brpclust::evaluation
