#include "problem/bike_clustering_problem.hpp"

#include <fmt/format.h>
#include <highfive/H5File.hpp>

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/station.hpp"
#include "evaluation/edge_score_cache.hpp"
#include "problem/parameters.hpp"

namespace brpclust::problem {

using core::Station;
using core::StationParams;

BikeClusteringProblem::BikeClusteringProblem(Parameters params)
    : params_(std::move(params)) {}

void BikeClusteringProblem::LoadStationData(
    const std::string& station_data_path) {
  // Tier B-0: station_data_path is the unified HDF5 instance file (schema v1).
  fmt::print("Loading station data from h5: {}\n", station_data_path);

  HighFive::File file(station_data_path, HighFive::File::ReadOnly);

  const int num_stations = params_.GetNumOfStations();

  std::vector<std::string> station_ids;
  std::vector<std::string> names;
  std::vector<double> latitudes;
  std::vector<double> longitudes;
  std::vector<int> capacities;
  std::vector<int> current_usable;
  std::vector<int> target_usable;
  std::vector<int> current_broken;
  file.getDataSet("/stations/station_id").read(station_ids);
  file.getDataSet("/stations/name").read(names);
  file.getDataSet("/stations/latitude").read(latitudes);
  file.getDataSet("/stations/longitude").read(longitudes);
  file.getDataSet("/stations/capacity").read(capacities);
  file.getDataSet("/stations/current_usable").read(current_usable);
  file.getDataSet("/stations/target_usable").read(target_usable);
  file.getDataSet("/stations/current_broken").read(current_broken);

  // Depot coordinates: prefer h5 values, fall back to Parameters config if NaN.
  double depot_lat;
  double depot_lon;
  file.getDataSet("/depot/latitude").read(depot_lat);
  file.getDataSet("/depot/longitude").read(depot_lon);
  if (std::isnan(depot_lat)) depot_lat = params_.GetDepotLatitude();
  if (std::isnan(depot_lon)) depot_lon = params_.GetDepotLongitude();

  // Bivariate EUDF table: shape [N, C_max+1, C_max+1], NaN sentinel.
  std::vector<std::vector<std::vector<double>>> dissat_stack;
  file.getDataSet("/eudf/dissat_table").read(dissat_stack);

  stations_.clear();
  dissat_table_.clear();
  stations_.reserve(static_cast<std::size_t>(num_stations) + 1);
  dissat_table_.reserve(static_cast<std::size_t>(num_stations) + 1);

  // Index 0: depot — 1×1 stub (UdfAt guards depot lookups regardless).
  {
    StationParams depot;
    depot.sys_id = "depot";
    depot.index_id = 0;
    depot.address = "depot";
    depot.coord.latitude = depot_lat;
    depot.coord.longitude = depot_lon;
    depot.capacity = std::numeric_limits<int>::max();
    depot.x_current = std::numeric_limits<int>::max();
    depot.x_star = std::numeric_limits<int>::max();
    depot.b_current = 0;
    stations_.emplace_back(depot);
    dissat_table_.push_back({{0.0}});
  }

  const int n_in_file = static_cast<int>(capacities.size());
  const int load_count = std::min(num_stations, n_in_file);

  for (int i = 0; i < load_count; ++i) {
    StationParams sp;
    sp.sys_id = station_ids[static_cast<std::size_t>(i)];
    sp.index_id = i + 1;
    sp.address = names[static_cast<std::size_t>(i)];
    sp.coord.latitude = latitudes[static_cast<std::size_t>(i)];
    sp.coord.longitude = longitudes[static_cast<std::size_t>(i)];
    sp.capacity = capacities[static_cast<std::size_t>(i)];
    sp.x_current = current_usable[static_cast<std::size_t>(i)];
    sp.x_star = target_usable[static_cast<std::size_t>(i)];
    sp.b_current = current_broken[static_cast<std::size_t>(i)];
    stations_.emplace_back(sp);

    // Tier B: store full bivariate F_i(p, b). Take a copy of this station's
    // slab from the h5-loaded stack, replace any NaN cells (infeasible
    // p+b > capacity) with 0.0, and move into dissat_table_.
    auto slab_copy = dissat_stack[static_cast<std::size_t>(i)];
    for (auto& row : slab_copy) {
      for (auto& v : row) {
        if (std::isnan(v)) v = 0.0;
      }
    }
    dissat_table_.push_back(std::move(slab_copy));

    // bcrf evaluated at the station's actual b_current (b is state, not a
    // decision variable, during clustering).
    if (sp.x_current != sp.x_star) {
      const auto& my_table = dissat_table_.back();
      const std::size_t b_idx = static_cast<std::size_t>(sp.b_current);
      const double v_cur =
          my_table[static_cast<std::size_t>(sp.x_current)][b_idx];
      const double v_star =
          my_table[static_cast<std::size_t>(sp.x_star)][b_idx];
      stations_.back().bcrf =
          (v_cur - v_star) /
          (params_.GetLoadTime() *
           static_cast<double>(std::abs(sp.x_current - sp.x_star)));
    }
  }

  fmt::print("Loaded {} stations (incl. depot).\n", stations_.size());
}

void BikeClusteringProblem::LoadDurationMatrix(
    const std::string& duration_matrix_path) {
  // Tier B-0: path is the same HDF5 file as station_data_path (schema v1).
  fmt::print("Loading duration matrix from h5: {}\n", duration_matrix_path);

  HighFive::File file(duration_matrix_path, HighFive::File::ReadOnly);

  std::vector<std::vector<double>> raw_matrix;
  file.getDataSet("/time_matrix").read(raw_matrix);

  const int n = static_cast<int>(stations_.size());  // includes depot
  const int mat_n = static_cast<int>(raw_matrix.size());
  if (mat_n < n) {
    throw std::runtime_error(fmt::format(
        "time_matrix shape {} too small for {} stations", mat_n, n));
  }

  duration_matrix_.assign(
      static_cast<std::size_t>(n),
      std::vector<double>(static_cast<std::size_t>(n), 0.0));
  for (int i = 0; i < n; ++i) {
    for (int j = 0; j < n; ++j) {
      duration_matrix_[static_cast<std::size_t>(i)]
                      [static_cast<std::size_t>(j)] =
                          raw_matrix[static_cast<std::size_t>(i)]
                                    [static_cast<std::size_t>(j)];
    }
  }

  // Keep original asymmetric matrix for cluster export.
  original_duration_matrix_ = duration_matrix_;

  // Symmetrize with max(d_ij, d_ji) for HGS internals (dissimilarity/ATS/MSS).
  for (int i = 0; i < n; ++i) {
    for (int j = 0; j < n; ++j) {
      duration_matrix_[static_cast<std::size_t>(i)][static_cast<std::size_t>(
          j)] = std::max(duration_matrix_[static_cast<std::size_t>(i)]
                                         [static_cast<std::size_t>(j)],
                         duration_matrix_[static_cast<std::size_t>(j)]
                                         [static_cast<std::size_t>(i)]);
    }
  }

  fmt::print("Duration matrix loaded: {}x{}\n", n, n);
}

void BikeClusteringProblem::ComputeDissimilarityMatrix() {
  fmt::print("Computing dissimilarity matrix...\n");
  const int n = params_.GetNumOfStations();

  // Initialize dissimilarity matrix with -1.0 for safety (depot entries will
  // remain -1.0) Matrix is (n+1) x (n+1) for index consistency, but only
  // station pairs (1...n) are populated
  dissimilarity_matrix_.assign(
      static_cast<std::size_t>(n) + 1,
      std::vector<double>(static_cast<std::size_t>(n) + 1, -1.0));

  // Helpers
  auto gather_off_diag = [&](const std::vector<std::vector<double>>& m) {
    std::vector<double> vals;
    vals.reserve((static_cast<std::size_t>(n) * static_cast<std::size_t>(n)) -
                 static_cast<std::size_t>(n));
    for (int i = 1; i <= n; ++i) {
      for (int j = 1; j <= n; ++j) {
        if (i == j) {
          continue;
        }
        vals.push_back(
            m[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)]);
      }
    }
    return vals;
  };

  auto normalize = [](const double x, const double lo,
                      const double hi) -> double {
    if (hi <= lo) {
      return 0.5;
    }  // all equal edge cases
    return (x - lo) / (hi - lo);
  };

  // Build T (travel) and P (potential) matrices ONLY for station indices 1...n
  // Depot (index 0) is completely excluded: it does not participate in
  // clustering, has no UDF, and thus has no dissimilarity to any station
  std::vector<std::vector<double>> travel_matrix(
      static_cast<std::size_t>(n) + 1,
      std::vector<double>(static_cast<std::size_t>(n) + 1, 0.0));
  std::vector<std::vector<double>> potential_matrix(
      static_cast<std::size_t>(n) + 1,
      std::vector<double>(static_cast<std::size_t>(n) + 1, 0.0));

  for (int i = 1; i <= n; ++i) {
    for (int j = 1; j <= n; ++j) {
      if (i == j) {
        travel_matrix[static_cast<std::size_t>(i)]
                     [static_cast<std::size_t>(j)] = 0.0;
        potential_matrix[static_cast<std::size_t>(i)]
                        [static_cast<std::size_t>(j)] = 0.0;
        continue;
      }
      // Travel: inter-station duration (already symmetrized during load with
      // max(i->j, j->i))
      const double tij = duration_matrix_[static_cast<std::size_t>(i)]
                                         [static_cast<std::size_t>(j)];
      travel_matrix[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] =
          tij;

      // Potential: non-negative UDF reduction from bilateral transfer i->j,
      // evaluated at each station's actual b_current via the bivariate EUDF.
      const double udf_red = BilateralUdfReduction(
          stations_[static_cast<std::size_t>(i)],
          stations_[static_cast<std::size_t>(j)]);
      potential_matrix[static_cast<std::size_t>(i)]
                      [static_cast<std::size_t>(j)] = std::max(udf_red, 0.0);
    }
  }

  // Min-max normalization bounds computed over station-to-station pairs only
  const std::vector<double> off_t = gather_off_diag(travel_matrix);
  const std::vector<double> off_p = gather_off_diag(potential_matrix);
  const double t_min =
      off_t.empty() ? 0.0 : *std::min_element(off_t.begin(), off_t.end());
  const double t_max =
      off_t.empty() ? 1.0 : *std::max_element(off_t.begin(), off_t.end());
  const double p_min =
      off_p.empty() ? 0.0 : *std::min_element(off_p.begin(), off_p.end());
  const double p_max =
      off_p.empty() ? 1.0 : *std::max_element(off_p.begin(), off_p.end());

  // Compose normalized dissimilarity matrix for station pairs only (depot
  // excluded)
  const double alpha = params_.GetAlpha();
  for (int i = 1; i <= n; ++i) {
    for (int j = 1; j <= n; ++j) {
      if (i == j) {
        dissimilarity_matrix_[static_cast<std::size_t>(i)]
                             [static_cast<std::size_t>(j)] = 0.0;
      } else {
        const double t = travel_matrix[static_cast<std::size_t>(i)]
                                      [static_cast<std::size_t>(j)];
        const double p = potential_matrix[static_cast<std::size_t>(i)]
                                         [static_cast<std::size_t>(j)];
        const double t_norm = normalize(t, t_min, t_max);
        const double p_norm = normalize(p, p_min, p_max);
        dissimilarity_matrix_[static_cast<std::size_t>(i)]
                             [static_cast<std::size_t>(j)] =
                                 alpha * t_norm +
                                 (1.0 - alpha) * (1.0 - p_norm);
      }
    }
  }
  // Note: Depot row/column (index 0) remain -1.0 and are never accessed during
  // clustering
  fmt::print(
      "Dissimilarity matrix computed (stations 1..{}, depot excluded).\n", n);
}

void BikeClusteringProblem::ComputeNearestNeighbors() {
  fmt::print("Computing nearest neighbor lists for Granular Search...\n");
  const int n = params_.GetNumOfStations();
  constexpr int kMaxNeighbors = 40;  // Precompute top 40 neighbors per station
  const int k_neighbors = std::min(n - 1, kMaxNeighbors);

  // Initialize: index 0 is depot (empty), indices 1..n are stations
  nearest_neighbors_.assign(static_cast<size_t>(n) + 1, {});

  for (int i = 1; i <= n; ++i) {
    std::vector<std::pair<double, int>> candidates;
    candidates.reserve(static_cast<size_t>(n));

    for (int j = 1; j <= n; ++j) {
      if (i == j) continue;
      candidates.emplace_back(
          dissimilarity_matrix_[static_cast<size_t>(i)][static_cast<size_t>(j)],
          j);
    }

    // Partial sort to get top-k nearest (smallest dissimilarity)
    if (static_cast<int>(candidates.size()) > k_neighbors) {
      std::partial_sort(candidates.begin(), candidates.begin() + k_neighbors,
                        candidates.end());
      candidates.resize(static_cast<size_t>(k_neighbors));
    } else {
      std::sort(candidates.begin(), candidates.end());
    }

    nearest_neighbors_[static_cast<size_t>(i)].reserve(
        static_cast<size_t>(k_neighbors));
    for (const auto& [dissim, station_id] : candidates) {
      nearest_neighbors_[static_cast<size_t>(i)].push_back(station_id);
    }
  }

  fmt::print("Nearest neighbor lists computed ({} neighbors per station).\n",
             k_neighbors);
}

void BikeClusteringProblem::ComputeSimilarityMatrix() {
  fmt::print("Computing similarity matrix...\n");
  const int n = params_.GetNumOfStations();

  // Initialize similarity matrix with -1.0 for safety (depot entries will
  // remain -1.0) Matrix is (n+1) x (n+1) for index consistency, but only
  // station pairs (1...n) are populated
  similarity_matrix_.assign(
      static_cast<std::size_t>(n) + 1,
      std::vector<double>(static_cast<std::size_t>(n) + 1, -1.0));

  // Compute S_ij = 1 - D_ij for all station pairs
  for (int i = 1; i <= n; ++i) {
    for (int j = 1; j <= n; ++j) {
      if (i == j) {
        similarity_matrix_[static_cast<std::size_t>(i)]
                          [static_cast<std::size_t>(j)] =
                              1.0;  // Perfect similarity to self
      } else {
        const double dissimilarity =
            dissimilarity_matrix_[static_cast<std::size_t>(i)]
                                 [static_cast<std::size_t>(j)];
        similarity_matrix_[static_cast<std::size_t>(i)]
                          [static_cast<std::size_t>(j)] = 1.0 - dissimilarity;
      }
    }
  }
  // Note: Depot row/column (index 0) remain -1.0 and are never accessed during
  // clustering
  fmt::print("Similarity matrix computed (stations 1..{}, depot excluded).\n",
             n);
}

void BikeClusteringProblem::LoadData(const std::string& station_data_path,
                                     const std::string& duration_matrix_path) {
  LoadStationData(station_data_path);
  LoadDurationMatrix(duration_matrix_path);
  ComputeDissimilarityMatrix();
  ComputeSimilarityMatrix();
  ComputeNearestNeighbors();  // For Granular Search optimization
  ValidateStationData();

  // Initialize edge score cache for ATS optimization
  // Try to load from cache file first, compute if not available
  // Cache is keyed by (num_stations, station_data_path) to prevent
  // cross-instance contamination when multiple instances run in parallel.
  const std::string cache_dir = "cache";
  const auto path_hash = std::hash<std::string>{}(station_data_path);
  // edges_v2: scores now use bivariate F(p, b) at the actual b_current
  // (Tier B, 2026-05). Bumping the filename invalidates pre-Tier-B caches.
  const std::string cache_file = fmt::format(
      "{}/edges_v2_{}_{:016x}.bin", cache_dir, params_.GetNumOfStations(),
      path_hash);

  auto start = std::chrono::high_resolution_clock::now();

  if (std::filesystem::exists(cache_file)) {
    // Load from cache file (fast)
    fmt::print("Loading edge score cache from {}...\n", cache_file);
    if (edge_score_cache_.LoadFromFile(cache_file)) {
      auto end = std::chrono::high_resolution_clock::now();
      double elapsed = std::chrono::duration<double>(end - start).count();
      fmt::print(
          "Edge score cache loaded: {} surplus, {} deficit, {} edges "
          "in {:.3f}s\n",
          edge_score_cache_.GetNumSurplusStations(),
          edge_score_cache_.GetNumDeficitStations(),
          edge_score_cache_.GetTotalEdges(), elapsed);
      return;
    } else {
      fmt::print("Warning: Failed to load cache, recomputing...\n");
    }
  }

  // Compute edge scores
  fmt::print("Computing edge score cache...\n");
  auto udf_at = [this](int station_id, int p) {
    return this->UdfAt(station_id, p);
  };
  auto udf_at_pb = [this](int station_id, int p, int b) {
    return this->UdfAt(station_id, p, b);
  };
  edge_score_cache_.Initialize(stations_, udf_at, udf_at_pb,
                               params_.GetLoadTime(), params_.GetRepairTime());

  auto end = std::chrono::high_resolution_clock::now();
  double elapsed = std::chrono::duration<double>(end - start).count();
  fmt::print(
      "Edge score cache computed: {} surplus, {} deficit, {} edges "
      "in {:.3f}s\n",
      edge_score_cache_.GetNumSurplusStations(),
      edge_score_cache_.GetNumDeficitStations(),
      edge_score_cache_.GetTotalEdges(), elapsed);

  // Save to cache file for next time
  if (!std::filesystem::exists(cache_dir)) {
    std::filesystem::create_directories(cache_dir);
  }
  if (edge_score_cache_.SaveToFile(cache_file)) {
    fmt::print("Edge score cache saved to {}\n", cache_file);
  }
}

double BikeClusteringProblem::UdfAt(const int station_id,
                                    const int p) const noexcept {
  // 2-arg form: evaluate F at this station's actual b_current.
  if (station_id == 0) return 0.0;  // depot has no UDF
  return UdfAt(station_id, p,
               stations_[static_cast<std::size_t>(station_id)].b_current);
}

double BikeClusteringProblem::UdfAt(const int station_id, const int p,
                                    const int b) const noexcept {
  // 3-arg form: direct (p, b) lookup into the bivariate EUDF table.
  if (station_id == 0) return 0.0;  // depot stub
  assert(station_id >= 1 &&
         station_id < static_cast<int>(dissat_table_.size()));
  const auto& tbl = dissat_table_[static_cast<std::size_t>(station_id)];
  assert(p >= 0 && static_cast<std::size_t>(p) < tbl.size());
  assert(b >= 0 &&
         static_cast<std::size_t>(b) < tbl[static_cast<std::size_t>(p)].size());
  return tbl[static_cast<std::size_t>(p)][static_cast<std::size_t>(b)];
}

double BikeClusteringProblem::GetDissimilarity(const int station_i,
                                               const int station_j) const {
  if (station_i < 0 ||
      station_i >= static_cast<int>(dissimilarity_matrix_.size()) ||
      station_j < 0 ||
      station_j >=
          static_cast<int>(
              dissimilarity_matrix_[static_cast<std::size_t>(station_i)]
                  .size())) {
    throw std::out_of_range("Invalid station indices");
  }
  return dissimilarity_matrix_[static_cast<std::size_t>(station_i)]
                              [static_cast<std::size_t>(station_j)];
}

double BikeClusteringProblem::GetSimilarity(const int station_i,
                                            const int station_j) const {
  if (station_i < 0 ||
      station_i >= static_cast<int>(similarity_matrix_.size()) ||
      station_j < 0 ||
      station_j >=
          static_cast<int>(
              similarity_matrix_[static_cast<std::size_t>(station_i)].size())) {
    throw std::out_of_range("Invalid station indices");
  }
  return similarity_matrix_[static_cast<std::size_t>(station_i)]
                           [static_cast<std::size_t>(station_j)];
}

double BikeClusteringProblem::GetDuration(const int station_i,
                                          const int station_j) const {
  if (station_i < 0 || station_i >= static_cast<int>(duration_matrix_.size()) ||
      station_j < 0 ||
      station_j >=
          static_cast<int>(
              duration_matrix_[static_cast<std::size_t>(station_i)].size())) {
    throw std::out_of_range("Invalid station indices");
  }
  return duration_matrix_[static_cast<std::size_t>(station_i)]
                         [static_cast<std::size_t>(station_j)];
}

void BikeClusteringProblem::ValidateStationData() const {
  if (stations_.empty()) {
    throw std::runtime_error("No stations loaded");
  }
  // Check for duplicate index_id (skip depot 0)
  std::set<int> ids;
  for (const auto& s : stations_) {
    const int id = s.index_id;
    if (ids.contains(id)) {
      throw std::runtime_error("Duplicate station index_id: " +
                               std::to_string(id));
    }
    ids.insert(id);
  }
  fmt::print("Station data validation passed.\n");
}

void BikeClusteringProblem::PrintProblemInfo() const {
  fmt::print("=== Problem Information ===\n");
  fmt::print("Stations (incl. depot): {}\n", stations_.size());
  fmt::print("Clusters: {}\n", params_.GetNumOfClusters());
  fmt::print("Alpha: {}\n", params_.GetAlpha());
  fmt::print("Time Budget: {}\n", params_.GetTimeBudget());
  fmt::print("===========================\n");
}

double BikeClusteringProblem::BilateralUdfReduction(
    const Station& station_i, const Station& station_j) const {
  // Realistic mutual transfer potential from i -> j.
  // Transfer q = min(surplus_i, deficit_j) usable bikes; broken bikes do
  // not move (they go to the depot for repair, not station-to-station), so
  // b_i and b_j stay fixed at their physical values during evaluation.
  const int current_i = station_i.x_current;
  const int current_j = station_j.x_current;
  const int optimal_i = station_i.x_star;
  const int optimal_j = station_j.x_star;

  const int cap_i = station_i.capacity;
  const int cap_j = station_j.capacity;
  assert(current_i >= 0 && current_i <= cap_i);
  assert(current_j >= 0 && current_j <= cap_j);
  assert(optimal_i >= 0 && optimal_i <= cap_i);
  assert(optimal_j >= 0 && optimal_j <= cap_j);

  // Compute directional feasible transfer quantity
  const int surplus_i = std::max(0, current_i - optimal_i);
  const int deficit_j = std::max(0, optimal_j - current_j);
  const int transfer_qty = std::min(surplus_i, deficit_j);
  if (transfer_qty <= 0) {
    return 0.0;
  }

  const int current_i_after = current_i - transfer_qty;
  const int current_j_after = current_j + transfer_qty;
  assert(current_i_after >= 0 && current_i_after <= cap_i);
  assert(current_j_after >= 0 && current_j_after <= cap_j);

  // Evaluate F at each station's actual broken-bike count.
  const double cur_sum =
      UdfAt(station_i.index_id, current_i, station_i.b_current) +
      UdfAt(station_j.index_id, current_j, station_j.b_current);
  const double after_sum =
      UdfAt(station_i.index_id, current_i_after, station_i.b_current) +
      UdfAt(station_j.index_id, current_j_after, station_j.b_current);
  const double reduction = cur_sum - after_sum;
  return reduction > 0.0 ? reduction : 0.0;
}

}  // namespace brpclust::problem
