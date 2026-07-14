#include "evaluation/edge_score_cache.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <functional>
#include <filesystem>
#include <string>

#include <unistd.h>

namespace brpclust::evaluation {

namespace {

// File format magic number for validation
constexpr uint32_t kCacheMagic = 0x45444745;  // "EDGE" in little-endian
constexpr uint32_t kCacheVersion = 2;

// Binary file header
struct CacheHeader {
  uint32_t magic;
  uint32_t version;
  int32_t num_surplus;
  int32_t num_deficit;
  int32_t num_edges;
  int32_t num_broken_pickup;
  int32_t num_repair;
};

void WriteCandidate(std::ofstream& file,
                    const EdgeScoreCache::SingleStationCandidate& candidate) {
  file.write(reinterpret_cast<const char*>(&candidate.station_id), sizeof(int));
  file.write(reinterpret_cast<const char*>(&candidate.capacity), sizeof(int));
  file.write(reinterpret_cast<const char*>(&candidate.score), sizeof(double));
}

EdgeScoreCache::SingleStationCandidate ReadCandidate(std::ifstream& file) {
  EdgeScoreCache::SingleStationCandidate candidate{};
  file.read(reinterpret_cast<char*>(&candidate.station_id), sizeof(int));
  file.read(reinterpret_cast<char*>(&candidate.capacity), sizeof(int));
  file.read(reinterpret_cast<char*>(&candidate.score), sizeof(double));
  return candidate;
}

}  // namespace

namespace {

// Compute first marginal UDF reduction for a surplus station
double ComputeFirstMarginalSurplus(
    int station_id, const core::Station& station,
    const std::function<double(int, int)>& udf_at) {
  if (station.Surplus() == 0) {
    return 0.0;
  }
  int inv_before = station.x_current;
  int inv_after = station.x_current - 1;
  return udf_at(station_id, inv_before) - udf_at(station_id, inv_after);
}

// Compute first marginal UDF reduction for a deficit station
double ComputeFirstMarginalDeficit(
    int station_id, const core::Station& station,
    const std::function<double(int, int)>& udf_at) {
  if (station.Deficit() == 0) {
    return 0.0;
  }
  int inv_before = station.x_current;
  int inv_after = station.x_current + 1;
  return udf_at(station_id, inv_before) - udf_at(station_id, inv_after);
}

}  // namespace

void EdgeScoreCache::Initialize(
    std::span<const core::Station> stations,
    const std::function<double(int, int)>& udf_at,
    const std::function<double(int, int, int)>& udf_at_pb, double t_load,
    double t_repair) {
  const int num_stations = static_cast<int>(stations.size());

  // Step 1: Classify stations and compute first marginals
  first_marginals_.resize(num_stations, 0.0);
  surplus_station_ids_.clear();
  deficit_station_ids_.clear();

  for (int i = 1; i < num_stations; ++i) {  // Skip depot at index 0
    const auto& station = stations[i];
    if (station.Surplus() > 0) {
      surplus_station_ids_.push_back(i);
      first_marginals_[i] = ComputeFirstMarginalSurplus(i, station, udf_at);
    } else if (station.Deficit() > 0) {
      deficit_station_ids_.push_back(i);
      first_marginals_[i] = ComputeFirstMarginalDeficit(i, station, udf_at);
    }
    // Balanced stations (surplus=0, deficit=0) are ignored
  }

  // Paper 3: broken pickup and repair 1D score arrays.
  // Sentinel station_id = -1 means "not a candidate".
  broken_pickup_by_station_.assign(
      num_stations, SingleStationCandidate{-1, 0, 0.0});
  repair_by_station_.assign(num_stations, SingleStationCandidate{-1, 0, 0.0});
  for (int i = 1; i < num_stations; ++i) {
    const auto& station = stations[i];
    const int b_i = station.BrokenCount();
    if (b_i <= 0) {
      continue;
    }
    // Broken pickup: removing one broken bike from station i changes its
    // state from (p, b) to (p, b-1), with marginal F(p, b) - F(p, b-1).
    // Score = marginal / (2 t_load) — the load+unload time cost.
    const int p_i = station.x_current;
    const double broken_marginal =
        udf_at_pb(i, p_i, b_i) - udf_at_pb(i, p_i, b_i - 1);
    const double pickup_score =
        (t_load > 0.0) ? broken_marginal / (2.0 * t_load) : 0.0;
    broken_pickup_by_station_[i] =
        SingleStationCandidate{i, b_i, pickup_score};

    // Repair: (p, b) -> (p+1, b-1). Score uses the bivariate marginal.
    // Only meaningful when Deficit() > 0 (禁多修 enforced by quantity cap).
    if (station.Deficit() > 0) {
      const double delta_deficit =
          udf_at_pb(i, station.x_current, b_i) -
          udf_at_pb(i, station.x_current + 1, b_i - 1);
      const int cap = std::min(b_i, station.Deficit());
      const double score = (t_repair > 0.0) ? delta_deficit / t_repair : 0.0;
      repair_by_station_[i] = SingleStationCandidate{i, cap, score};
    }
  }

  num_surplus_ = static_cast<int>(surplus_station_ids_.size());
  num_deficit_ = static_cast<int>(deficit_station_ids_.size());

  // Step 2: Generate all edges
  all_edges_sorted_.clear();
  all_edges_sorted_.reserve(num_surplus_ * num_deficit_);

  edges_by_surplus_.clear();
  edges_by_surplus_.resize(num_stations);

  for (int surplus_id : surplus_station_ids_) {
    const int q_surplus = stations[surplus_id].Surplus();
    const double delta_surplus = first_marginals_[surplus_id];

    std::vector<CachedEdge> edges_from_this_surplus;
    edges_from_this_surplus.reserve(num_deficit_);

    for (int deficit_id : deficit_station_ids_) {
      const int q_deficit = stations[deficit_id].Deficit();
      const double delta_deficit = first_marginals_[deficit_id];

      const int capacity = std::min(q_surplus, q_deficit);
      if (capacity == 0) {
        continue;
      }

      // Compute edge score: σ_ij = (Δ_i^1 + Δ_j^1) / (2 * t_load)
      const double score = (delta_surplus + delta_deficit) / (2.0 * t_load);

      CachedEdge edge{surplus_id, deficit_id, capacity, score};
      all_edges_sorted_.push_back(edge);
      edges_from_this_surplus.push_back(edge);
    }

    // Sort edges from this surplus station by score (descending)
    std::ranges::sort(edges_from_this_surplus,
                      [](const CachedEdge& a, const CachedEdge& b) {
                        return a.score > b.score;
                      });
    edges_by_surplus_[surplus_id] = std::move(edges_from_this_surplus);
  }

  // Step 3: Sort all edges by score (descending)
  std::ranges::sort(all_edges_sorted_,
                    [](const CachedEdge& a, const CachedEdge& b) {
                      return a.score > b.score;
                    });

  // Step 4: Build 2D matrix for O(1) lookup
  BuildEdgeMatrix();

  initialized_ = true;
}

void EdgeScoreCache::BuildEdgeMatrix() {
  // Find max station ID to size the mapping vectors
  int max_station_id = 0;
  for (int id : surplus_station_ids_) {
    max_station_id = std::max(max_station_id, id);
  }
  for (int id : deficit_station_ids_) {
    max_station_id = std::max(max_station_id, id);
  }

  // Initialize mapping vectors: station_id -> matrix index
  // -1 means not a surplus/deficit station
  surplus_id_to_idx_.assign(max_station_id + 1, -1);
  deficit_id_to_idx_.assign(max_station_id + 1, -1);

  for (int idx = 0; idx < num_surplus_; ++idx) {
    surplus_id_to_idx_[surplus_station_ids_[idx]] = idx;
  }
  for (int idx = 0; idx < num_deficit_; ++idx) {
    deficit_id_to_idx_[deficit_station_ids_[idx]] = idx;
  }

  // Build 2D matrix: edge_matrix_[surplus_idx][deficit_idx]
  // Initialize with empty edges (score=0, capacity=0)
  edge_matrix_.assign(num_surplus_,
                      std::vector<CachedEdge>(num_deficit_, CachedEdge{0, 0, 0, 0.0}));

  // Populate matrix from edge list
  for (const auto& edge : all_edges_sorted_) {
    int s_idx = surplus_id_to_idx_[edge.surplus_id];
    int d_idx = deficit_id_to_idx_[edge.deficit_id];
    if (s_idx >= 0 && d_idx >= 0) {
      edge_matrix_[s_idx][d_idx] = edge;
    }
  }
}

std::vector<ats_utils::EdgeData> EdgeScoreCache::GetEdgesForCluster(
    const std::vector<int>& cluster_station_ids, int max_edges) const {
  // Convert to set for O(1) lookup
  std::unordered_set<int> station_set(cluster_station_ids.begin(),
                                      cluster_station_ids.end());
  return GetEdgesForCluster(station_set, max_edges);
}

std::vector<ats_utils::EdgeData> EdgeScoreCache::GetEdgesForCluster(
    const std::unordered_set<int>& cluster_station_set, int max_edges) const {
  std::vector<ats_utils::EdgeData> result;

  if (!initialized_) {
    return result;
  }

  // NEW: Use 2D matrix for O(S×D) direct lookups instead of O(total_edges) filter
  // Step 1: Collect surplus and deficit stations in this cluster
  std::vector<int> cluster_surplus;
  std::vector<int> cluster_deficit;

  for (int station_id : cluster_station_set) {
    if (station_id < static_cast<int>(surplus_id_to_idx_.size()) &&
        surplus_id_to_idx_[station_id] >= 0) {
      cluster_surplus.push_back(station_id);
    } else if (station_id < static_cast<int>(deficit_id_to_idx_.size()) &&
               deficit_id_to_idx_[station_id] >= 0) {
      cluster_deficit.push_back(station_id);
    }
  }

  // Early exit if cluster is homogeneous (no transfers possible)
  if (cluster_surplus.empty() || cluster_deficit.empty()) {
    return result;
  }

  // Step 2: Direct lookup in 2D matrix - O(S×D) operations
  result.reserve(cluster_surplus.size() * cluster_deficit.size());

  for (int surplus_id : cluster_surplus) {
    int s_idx = surplus_id_to_idx_[surplus_id];
    for (int deficit_id : cluster_deficit) {
      int d_idx = deficit_id_to_idx_[deficit_id];
      const auto& edge = edge_matrix_[s_idx][d_idx];

      // Only include valid edges (capacity > 0)
      if (edge.capacity > 0) {
        result.push_back(ats_utils::EdgeData{.surplus_id_ = edge.surplus_id,
                                             .deficit_id_ = edge.deficit_id,
                                             .capacity_ = edge.capacity,
                                             .score_ = edge.score});
      }
    }
  }

  // Step 3: Sort by score descending
  // Optimization: Use partial_sort if we only need top max_edges
  // This is O(n log k) instead of O(n log n) where k = max_edges
  if (max_edges > 0 && static_cast<int>(result.size()) > max_edges) {
    std::partial_sort(result.begin(), result.begin() + max_edges, result.end(),
                      [](const ats_utils::EdgeData& a,
                         const ats_utils::EdgeData& b) {
                        return a.score_ > b.score_;
                      });
    result.resize(max_edges);
  } else {
    // Full sort if we need all edges
    std::ranges::sort(result, [](const ats_utils::EdgeData& a,
                                 const ats_utils::EdgeData& b) {
      return a.score_ > b.score_;
    });
  }

  return result;
}

std::vector<EdgeScoreCache::SingleStationCandidate>
EdgeScoreCache::GetBrokenPickupCandidates(
    const std::unordered_set<int>& cluster_station_set) const {
  std::vector<SingleStationCandidate> result;
  if (!initialized_) {
    return result;
  }
  result.reserve(cluster_station_set.size());
  for (int station_id : cluster_station_set) {
    if (station_id < 0 ||
        station_id >= static_cast<int>(broken_pickup_by_station_.size())) {
      continue;
    }
    const auto& c = broken_pickup_by_station_[station_id];
    if (c.station_id >= 0 && c.capacity > 0) {
      result.push_back(c);
    }
  }
  std::ranges::sort(result,
                    [](const SingleStationCandidate& a,
                       const SingleStationCandidate& b) { return a.score > b.score; });
  return result;
}

std::vector<EdgeScoreCache::SingleStationCandidate>
EdgeScoreCache::GetRepairCandidates(
    const std::unordered_set<int>& cluster_station_set) const {
  std::vector<SingleStationCandidate> result;
  if (!initialized_) {
    return result;
  }
  result.reserve(cluster_station_set.size());
  for (int station_id : cluster_station_set) {
    if (station_id < 0 ||
        station_id >= static_cast<int>(repair_by_station_.size())) {
      continue;
    }
    const auto& c = repair_by_station_[station_id];
    if (c.station_id >= 0 && c.capacity > 0 && c.score > 0.0) {
      result.push_back(c);
    }
  }
  std::ranges::sort(result,
                    [](const SingleStationCandidate& a,
                       const SingleStationCandidate& b) { return a.score > b.score; });
  return result;
}

bool EdgeScoreCache::SaveToFile(const std::string& filepath) const {
  if (!initialized_) {
    return false;
  }

  const std::string tmp_filepath =
      filepath + ".tmp." + std::to_string(static_cast<long long>(::getpid())) +
      "." + std::to_string(std::chrono::steady_clock::now()
                               .time_since_epoch()
                               .count());

  std::ofstream file(tmp_filepath, std::ios::binary);
  if (!file.is_open()) {
    return false;
  }

  // Write header
  CacheHeader header{};
  header.magic = kCacheMagic;
  header.version = kCacheVersion;
  header.num_surplus = num_surplus_;
  header.num_deficit = num_deficit_;
  header.num_edges = static_cast<int32_t>(all_edges_sorted_.size());
  header.num_broken_pickup =
      static_cast<int32_t>(broken_pickup_by_station_.size());
  header.num_repair = static_cast<int32_t>(repair_by_station_.size());

  file.write(reinterpret_cast<const char*>(&header), sizeof(header));

  // Write surplus station IDs
  file.write(reinterpret_cast<const char*>(surplus_station_ids_.data()),
             surplus_station_ids_.size() * sizeof(int));

  // Write deficit station IDs
  file.write(reinterpret_cast<const char*>(deficit_station_ids_.data()),
             deficit_station_ids_.size() * sizeof(int));

  // Write edges (already sorted)
  for (const auto& edge : all_edges_sorted_) {
    file.write(reinterpret_cast<const char*>(&edge.surplus_id), sizeof(int));
    file.write(reinterpret_cast<const char*>(&edge.deficit_id), sizeof(int));
    file.write(reinterpret_cast<const char*>(&edge.capacity), sizeof(int));
    file.write(reinterpret_cast<const char*>(&edge.score), sizeof(double));
  }

  for (const auto& candidate : broken_pickup_by_station_) {
    WriteCandidate(file, candidate);
  }
  for (const auto& candidate : repair_by_station_) {
    WriteCandidate(file, candidate);
  }

  file.close();
  if (!file.good()) {
    std::error_code remove_ec;
    std::filesystem::remove(tmp_filepath, remove_ec);
    return false;
  }

  std::error_code rename_ec;
  std::filesystem::rename(tmp_filepath, filepath, rename_ec);
  if (rename_ec) {
    std::error_code remove_ec;
    std::filesystem::remove(tmp_filepath, remove_ec);
    return false;
  }
  return true;
}

bool EdgeScoreCache::LoadFromFile(const std::string& filepath) {
  initialized_ = false;
  first_marginals_.clear();
  all_edges_sorted_.clear();
  edges_by_surplus_.clear();
  surplus_station_ids_.clear();
  deficit_station_ids_.clear();
  edge_matrix_.clear();
  surplus_id_to_idx_.clear();
  deficit_id_to_idx_.clear();
  broken_pickup_by_station_.clear();
  repair_by_station_.clear();
  num_surplus_ = 0;
  num_deficit_ = 0;

  std::ifstream file(filepath, std::ios::binary);
  if (!file.is_open()) {
    return false;
  }

  // Read header
  CacheHeader header{};
  file.read(reinterpret_cast<char*>(&header), sizeof(header));

  // Validate magic and version
  if (header.magic != kCacheMagic || header.version != kCacheVersion) {
    return false;
  }

  num_surplus_ = header.num_surplus;
  num_deficit_ = header.num_deficit;
  const int num_edges = header.num_edges;
  const int num_broken_pickup = header.num_broken_pickup;
  const int num_repair = header.num_repair;

  if (num_surplus_ < 0 || num_deficit_ < 0 || num_edges < 0 ||
      num_broken_pickup < 0 || num_repair < 0) {
    num_surplus_ = 0;
    num_deficit_ = 0;
    return false;
  }

  // Read surplus station IDs
  surplus_station_ids_.resize(num_surplus_);
  file.read(reinterpret_cast<char*>(surplus_station_ids_.data()),
            num_surplus_ * sizeof(int));

  // Read deficit station IDs
  deficit_station_ids_.resize(num_deficit_);
  file.read(reinterpret_cast<char*>(deficit_station_ids_.data()),
            num_deficit_ * sizeof(int));

  // Read edges
  all_edges_sorted_.clear();
  all_edges_sorted_.reserve(num_edges);

  for (int i = 0; i < num_edges; ++i) {
    CachedEdge edge{};
    file.read(reinterpret_cast<char*>(&edge.surplus_id), sizeof(int));
    file.read(reinterpret_cast<char*>(&edge.deficit_id), sizeof(int));
    file.read(reinterpret_cast<char*>(&edge.capacity), sizeof(int));
    file.read(reinterpret_cast<char*>(&edge.score), sizeof(double));
    all_edges_sorted_.push_back(edge);
  }

  broken_pickup_by_station_.clear();
  broken_pickup_by_station_.reserve(num_broken_pickup);
  for (int i = 0; i < num_broken_pickup; ++i) {
    broken_pickup_by_station_.push_back(ReadCandidate(file));
  }

  repair_by_station_.clear();
  repair_by_station_.reserve(num_repair);
  for (int i = 0; i < num_repair; ++i) {
    repair_by_station_.push_back(ReadCandidate(file));
  }

  // Edges are already sorted (saved in sorted order)
  if (file.good()) {
    // Build 2D matrix for O(1) lookup
    BuildEdgeMatrix();
    initialized_ = true;
  }
  return initialized_;
}

}  // namespace brpclust::evaluation
