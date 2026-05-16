#pragma once

#include <span>
#include <string>
#include <vector>

#include "core/station.hpp"
#include "evaluation/edge_score_cache.hpp"
#include "problem/parameters.hpp"

namespace brpclust::problem {

class BikeClusteringProblem {
 public:
  using DissimilarityMatrix = std::vector<std::vector<double>>;
  using SimilarityMatrix = std::vector<std::vector<double>>;
  using DurationMatrix = std::vector<std::vector<double>>;

  explicit BikeClusteringProblem(Parameters params);

  // Data loading (same workflow you had)
  void LoadStationData(const std::string& station_data_path);
  void LoadDurationMatrix(const std::string& duration_matrix_path);
  void ComputeDissimilarityMatrix();
  void ComputeSimilarityMatrix();
  void LoadData(const std::string& station_data_path,
                const std::string& duration_matrix_path);

  // Access
  const Parameters& GetParameters() const noexcept { return params_; }
  Parameters& GetParameters() noexcept { return params_; }

  std::span<const core::Station> GetStations() const noexcept {
    return stations_;
  }
  const DurationMatrix& GetDurationMatrix() const noexcept {
    return duration_matrix_;
  }
  const DurationMatrix& GetOriginalDurationMatrix() const noexcept {
    return original_duration_matrix_;
  }
  const DissimilarityMatrix& GetDissimilarityMatrix() const noexcept {
    return dissimilarity_matrix_;
  }
  const SimilarityMatrix& GetSimilarityMatrix() const noexcept {
    return similarity_matrix_;
  }

  // UDF accessors backed by the bivariate EUDF table F_i(p, b).
  //
  // 2-arg form: returns F_i(p, b_current_i) — i.e., evaluates at the
  // station's actual broken-bike count. Used by all consumers that don't
  // reason about hypothetical broken-bike states (ATS / EATS / transfer
  // marginals etc., where b is held fixed during clustering decisions
  // because no bilateral operation transfers broken bikes between stations).
  //
  // 3-arg form: direct (p, b) lookup. Used by edge-score cache for
  // broken-pickup scoring (which needs F at b vs b−1 for the same station).
  double UdfAt(int station_id, int p) const noexcept;
  double UdfAt(int station_id, int p, int b) const noexcept;

  // Edge score cache accessor for ATS optimization
  const evaluation::EdgeScoreCache& GetEdgeScoreCache() const noexcept {
    return edge_score_cache_;
  }

  // Nearest neighbors for Granular Search optimization
  // Returns top-k nearest neighbors by dissimilarity for each station
  const std::vector<std::vector<int>>& GetNearestNeighbors() const noexcept {
    return nearest_neighbors_;
  }

  // Queries
  double GetDuration(int station_i, int station_j) const;
  double GetDissimilarity(int station_i, int station_j) const;
  double GetSimilarity(int station_i, int station_j) const;

  // Sizes
  int GetNumStations() const noexcept { return params_.GetNumOfStations(); }
  int GetNumClusters() const noexcept { return params_.GetNumOfClusters(); }

  // Info / validation
  void PrintProblemInfo() const;
  void ValidateStationData() const;

 private:
  // Helpers — non-static so it can call this->UdfAt with b-aware lookup.
  // Computes max(0, ΔUDF) from a bilateral usable-bike transfer of
  // q = min(surplus_i, deficit_j) bikes from i to j, evaluating F at each
  // station's actual b_current (broken bikes do not move between stations).
  double BilateralUdfReduction(const core::Station& station_i,
                               const core::Station& station_j) const;

  // Compute nearest neighbors for Granular Search
  void ComputeNearestNeighbors();

  Parameters params_;
  std::vector<core::Station> stations_;  // includes depot at index 0
  DurationMatrix duration_matrix_;
  DurationMatrix original_duration_matrix_;  // pre-symmetrization, for export
  DissimilarityMatrix dissimilarity_matrix_;
  SimilarityMatrix similarity_matrix_;

  // Bivariate EUDF table F_i(p, b): dissat_table_[i][p][b]. Index 0 is the
  // depot stub (1×1 zero, never accessed for non-zero (p, b) thanks to the
  // depot guard in UdfAt). Loaded from /eudf/dissat_table in the instance
  // HDF5; NaN cells (infeasible p+b > capacity) are replaced with 0.0 at
  // load time.
  std::vector<std::vector<std::vector<double>>> dissat_table_;

  // Pre-computed edge scores for ATS optimization
  evaluation::EdgeScoreCache edge_score_cache_;

  // Nearest neighbors for Granular Search (top-k by dissimilarity)
  // Index 0 is depot (empty), indices 1..n are stations
  std::vector<std::vector<int>> nearest_neighbors_;
};

}  // namespace brpclust::problem
