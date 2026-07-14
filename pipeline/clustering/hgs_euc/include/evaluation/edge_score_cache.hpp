#pragma once

#include <functional>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

#include "core/station.hpp"
#include "evaluation/ats_utils.hpp"

namespace brpclust::evaluation {

/**
 * Pre-computed cache for edge scores between surplus and deficit stations.
 *
 * This cache computes all possible edge scores ONCE at initialization,
 * avoiding redundant computation during the millions of ATS calls.
 *
 * Key insight: Edge score = (Δ¹_surplus + Δ¹_deficit) / (2 * t_load)
 * where Δ¹ depends only on station properties (inventory, UDF curve),
 * NOT on cluster membership. So we can pre-compute everything.
 *
 * Supports external pre-computation via SaveToFile() / LoadFromFile():
 * - Run preprocessing separately to generate the cache file
 * - Algorithm runtime just loads from file (fast I/O)
 */
class EdgeScoreCache {
 public:
  // Pre-computed edge with score
  struct CachedEdge {
    int surplus_id;
    int deficit_id;
    int capacity;  // min(surplus, deficit)
    double score;
  };

  // Paper 3: single-station candidate for broken pickup or repair
  struct SingleStationCandidate {
    int station_id;
    int capacity;   // for broken pickup: b_i; for repair: min(b_i, deficit_i)
    double score;   // ΔEUDF / Δtime (units: EUDF-drop per second)
  };

  EdgeScoreCache() = default;

  /**
   * Initialize the cache by pre-computing all edge scores.
   *
   * Usable scores: Δ¹(usable) / (2 t_load), 2D matrix indexed by surplus/deficit.
   * Broken pickup scores (Paper 3): Δ¹(broken) / (2 t_load), 1D per station.
   * Repair scores (Paper 3): Δ¹(repair) / t_repair, 1D per station.
   *
   * @param stations All stations in the network
   * @param udf_at 2-arg UDF lookup: udf_at(station_id, p), evaluating
   *        F at the station's actual b_current. Used for surplus/deficit
   *        marginals in p-direction (b held fixed during these moves).
   * @param udf_at_pb 3-arg UDF lookup: udf_at_pb(station_id, p, b). Used
   *        for broken-pickup scoring, which needs F at b vs b−1 for the
   *        same station.
   * @param t_load Time to load/unload one bike
   * @param t_repair Time to repair one bike (Paper 3; see Parameters)
   */
  void Initialize(std::span<const core::Station> stations,
                  const std::function<double(int, int)>& udf_at,
                  const std::function<double(int, int, int)>& udf_at_pb,
                  double t_load, double t_repair);

  /**
   * Save pre-computed cache to a binary file.
   * File format: header (metadata) + edges (binary array)
   *
   * @param filepath Path to save the cache file
   * @return true if successful, false otherwise
   */
  bool SaveToFile(const std::string& filepath) const;

  /**
   * Load pre-computed cache from a binary file.
   *
   * @param filepath Path to the cache file
   * @return true if successful, false otherwise
   */
  bool LoadFromFile(const std::string& filepath);

  /**
   * Get edges for a specific cluster using 2D matrix direct access.
   * O(S×D) lookups + O(S×D log S×D) sort, instead of O(total_edges) filter.
   *
   * @param cluster_station_ids Station IDs in the cluster
   * @param max_edges Maximum edges to return (-1 for all)
   * @return Sorted edges (by score descending) for this cluster
   */
  std::vector<ats_utils::EdgeData> GetEdgesForCluster(
      const std::vector<int>& cluster_station_ids, int max_edges = -1) const;

  /**
   * Get edges for a specific cluster using a set for O(1) membership check.
   * Uses 2D matrix for O(1) edge score lookup.
   */
  std::vector<ats_utils::EdgeData> GetEdgesForCluster(
      const std::unordered_set<int>& cluster_station_set,
      int max_edges = -1) const;

  // Paper 3: Get broken pickup candidates in cluster, sorted by score desc.
  std::vector<SingleStationCandidate> GetBrokenPickupCandidates(
      const std::unordered_set<int>& cluster_station_set) const;

  // Paper 3: Get repair candidates in cluster, sorted by score desc.
  std::vector<SingleStationCandidate> GetRepairCandidates(
      const std::unordered_set<int>& cluster_station_set) const;

  // Check if cache is initialized
  bool IsInitialized() const noexcept { return initialized_; }

  // Get statistics
  int GetNumSurplusStations() const noexcept { return num_surplus_; }
  int GetNumDeficitStations() const noexcept { return num_deficit_; }
  int GetTotalEdges() const noexcept {
    return static_cast<int>(all_edges_sorted_.size());
  }

  // Get all edges (for profiling/analysis)
  const std::vector<CachedEdge>& GetAllEdgesSorted() const noexcept {
    return all_edges_sorted_;
  }

 private:
  bool initialized_ = false;

  // Pre-computed first marginals for all stations
  std::vector<double> first_marginals_;  // Indexed by station_id

  // All edges sorted by score (descending) - kept for compatibility
  std::vector<CachedEdge> all_edges_sorted_;

  // For each surplus station, its edges sorted by score
  // edges_by_surplus_[surplus_id] = vector of edges from this surplus station
  std::vector<std::vector<CachedEdge>> edges_by_surplus_;

  // Station classification
  std::vector<int> surplus_station_ids_;
  std::vector<int> deficit_station_ids_;
  int num_surplus_ = 0;
  int num_deficit_ = 0;

  // === 2D Matrix for O(1) lookup (NEW) ===
  // Direct access: edge_matrix_[surplus_idx][deficit_idx]
  // where surplus_idx = surplus_id_to_idx_[station_id]
  // Memory: O(num_surplus × num_deficit) ≈ 10MB for 2000 stations
  std::vector<std::vector<CachedEdge>> edge_matrix_;

  // Maps station_id -> matrix index (-1 if not surplus/deficit)
  std::vector<int> surplus_id_to_idx_;  // station_id -> row index in matrix
  std::vector<int> deficit_id_to_idx_;  // station_id -> col index in matrix

  // === Paper 3: broken-pickup and repair 1D score arrays ===
  // Indexed by station_id (same layout as first_marginals_).
  std::vector<SingleStationCandidate> broken_pickup_by_station_;
  std::vector<SingleStationCandidate> repair_by_station_;
  // Sentinel for "not a candidate": SingleStationCandidate{-1, 0, 0.0}

  // Build the 2D matrix from edge list
  void BuildEdgeMatrix();
};

}  // namespace brpclust::evaluation
