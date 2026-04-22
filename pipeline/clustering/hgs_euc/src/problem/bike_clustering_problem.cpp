#include "problem/bike_clustering_problem.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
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
  std::string file_name =
      fmt::format("{}/station_data.csv", station_data_path);

  fmt::print("Loading Station data from: {}\n", file_name);
  std::ifstream file(file_name);
  if (!file.is_open()) {
    throw std::runtime_error("Cannot open station file: " + file_name);
  }

  stations_.clear();
  udf_values_.clear();
  stations_.reserve(static_cast<std::size_t>(params_.GetNumOfStations()) + 1);
  udf_values_.reserve(static_cast<std::size_t>(params_.GetNumOfStations()) + 1);

  // Insert depot as index 0
  {
    StationParams depot;
    depot.sys_id = "depot";
    depot.index_id = 0;
    depot.address = "depot";
    depot.coord.latitude = params_.GetDepotLatitude();
    depot.coord.longitude = params_.GetDepotLongitude();
    depot.capacity = std::numeric_limits<int>::max();
    depot.x_current = std::numeric_limits<int>::max();
    depot.x_star = std::numeric_limits<int>::max();
    stations_.emplace_back(depot);
    udf_values_.push_back(std::vector<double>{0.0});  // fake row for depot
  }

  std::string line;
  int station_count = 1;  // start after depot

  // Skip header
  std::getline(file, line);

  while (std::getline(file, line) &&
         station_count <= params_.GetNumOfStations()) {
    std::stringstream ss(line);
    std::string token;
    std::vector<std::string> tokens;
    tokens.reserve(16);

    while (std::getline(ss, token, ',')) {
      if (token.empty()) {
        break;
      }
      tokens.push_back(token);
    }

    // Expected columns (as in your original):
    // 0: sys_id, 1: address, 2: lat, 3: lon, 4: capacity,
    // 5: current, 6: optimal, 7: optimal_udf_value, 8...C+8: UDF values
    if (tokens.size() >= 8) {
      StationParams sp;
      sp.sys_id = tokens[0];
      sp.index_id = station_count;
      sp.address = tokens[1];
      sp.coord.latitude = std::stod(tokens[2]);
      sp.coord.longitude = std::stod(tokens[3]);
      sp.capacity = std::stoi(tokens[4]);
      sp.x_current = std::stoi(tokens[5]);
      sp.x_star = std::stoi(tokens[6]);

      stations_.emplace_back(sp);

      // Load UDF row for this station: indices [8...8 + capacity]
      std::vector<double> udf_row;
      udf_row.reserve(static_cast<std::size_t>(sp.capacity) + 1);
      constexpr std::size_t start = 8;
      const std::size_t end = start + static_cast<std::size_t>(sp.capacity) + 1;
      if (tokens.size() < end) {
        throw std::runtime_error("Insufficient UDF columns for station row: " +
                                 sp.sys_id);
      }
      for (std::size_t i = start; i < end; ++i) {
        udf_row.push_back(std::stod(tokens[i]));
      }
      udf_values_.push_back(std::move(udf_row));
      stations_.back().bcrf =
          (udf_values_.back()[sp.x_current] - udf_values_.back()[sp.x_star]) /
          (params_.GetLoadTime() * abs(sp.x_current - sp.x_star));
      ++station_count;
    }
  }

  file.close();

  fmt::print("Loaded {} stations (incl. depot).\n", stations_.size());
}

void BikeClusteringProblem::LoadDurationMatrix(
    const std::string& duration_matrix_path) {
  std::string file_name =
      fmt::format("{}/duration_matrix.csv", duration_matrix_path);

  fmt::print("Loading duration matrix from: {}\n", file_name);
  std::ifstream file(file_name);
  if (!file.is_open()) {
    throw std::runtime_error("Cannot open duration matrix file: " + file_name);
  }

  std::string line;
  std::vector<std::string> csv_column_ids;  // Station IDs in CSV column order

  // Header (station IDs) - build mapping from sys_id to CSV column index
  if (std::getline(file, line)) {
    std::stringstream ss(line);
    std::string tok;

    std::getline(ss, tok, ',');  // skip first column (empty or row label)
    while (std::getline(ss, tok, ',')) {
      csv_column_ids.push_back(tok);
    }
  }

  const int csv_size = static_cast<int>(csv_column_ids.size());
  fmt::print("Duration matrix CSV has {} columns.\n", csv_size);

  // Create mapping: sys_id -> CSV column index
  std::unordered_map<std::string, int> sysid_to_csv_idx;
  for (int i = 0; i < csv_size; ++i) {
    sysid_to_csv_idx[csv_column_ids[static_cast<std::size_t>(i)]] = i;
  }

  // Load raw duration matrix from CSV (in CSV order)
  std::vector<std::vector<double>> raw_matrix(
      static_cast<std::size_t>(csv_size),
      std::vector<double>(static_cast<std::size_t>(csv_size), 0.0));

  int row = 0;
  while (std::getline(file, line) && row < csv_size) {
    std::stringstream ss(line);
    std::string tok;

    std::getline(ss, tok, ',');  // skip row id

    int col = 0;
    while (std::getline(ss, tok, ',') && col < csv_size) {
      if (tok == "-1") {
        raw_matrix[static_cast<std::size_t>(row)]
                  [static_cast<std::size_t>(col)] = -1.0;
      } else {
        try {
          raw_matrix[static_cast<std::size_t>(row)]
                    [static_cast<std::size_t>(col)] = std::stod(tok);
        } catch (...) {
          fmt::print("Warning: invalid duration '{}' at [{},{}], set to -1\n",
                     tok, row, col);
          raw_matrix[static_cast<std::size_t>(row)]
                    [static_cast<std::size_t>(col)] = -1.0;
        }
      }
      ++col;
    }
    ++row;
  }
  file.close();

  // Now reorder to match station index order
  // stations_[0] = depot (sys_id = "depot")
  // stations_[i] for i=1..n has sys_id that we need to map
  const int n = static_cast<int>(stations_.size());  // includes depot
  duration_matrix_.assign(
      static_cast<std::size_t>(n),
      std::vector<double>(static_cast<std::size_t>(n), 0.0));

  // Build mapping: internal index -> CSV index
  std::vector<int> internal_to_csv(static_cast<std::size_t>(n), -1);
  int mapped_count = 0;
  for (int i = 0; i < n; ++i) {
    const std::string& sys_id = stations_[static_cast<std::size_t>(i)].sys_id;
    auto it = sysid_to_csv_idx.find(sys_id);
    if (it != sysid_to_csv_idx.end()) {
      internal_to_csv[static_cast<std::size_t>(i)] = it->second;
      ++mapped_count;
    } else {
      fmt::print(
          "Warning: Station {} (index {}) not found in duration matrix\n",
          sys_id, i);
    }
  }
  fmt::print("Mapped {}/{} stations to duration matrix.\n", mapped_count, n);

  // Copy values using the mapping
  for (int i = 0; i < n; ++i) {
    const int csv_i = internal_to_csv[static_cast<std::size_t>(i)];
    if (csv_i < 0) continue;

    for (int j = 0; j < n; ++j) {
      const int csv_j = internal_to_csv[static_cast<std::size_t>(j)];
      if (csv_j < 0) continue;

      duration_matrix_[static_cast<std::size_t>(i)]
                      [static_cast<std::size_t>(j)] =
                          raw_matrix[static_cast<std::size_t>(csv_i)]
                                    [static_cast<std::size_t>(csv_j)];
    }
  }

  fmt::print("Duration matrix reordered to match station indices. Size: {}\n",
             n);

  // Keep the original asymmetric matrix for cluster export (BRP needs it)
  original_duration_matrix_ = duration_matrix_;

  // Symmetrize the duration matrix with the maximum value of the bidirectional
  // travel time (used only for HGS internals: dissimilarity, ATS, MSS)
  for (int i = 0; i < n; ++i) {
    for (int j = 0; j < n; ++j) {
      duration_matrix_[static_cast<std::size_t>(i)][static_cast<std::size_t>(
          j)] = std::max(duration_matrix_[static_cast<std::size_t>(i)]
                                         [static_cast<std::size_t>(j)],
                         duration_matrix_[static_cast<std::size_t>(j)]
                                         [static_cast<std::size_t>(i)]);
    }
  }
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

      // Potential: non-negative UDF reduction from bilateral transfer i->j
      const double udf_red = BilateralUdfReduction(
          stations_[static_cast<std::size_t>(i)],
          stations_[static_cast<std::size_t>(j)], udf_values_);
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
  const std::string cache_file = fmt::format(
      "{}/edges_{}_{:016x}.bin", cache_dir, params_.GetNumOfStations(),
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
  auto udf_at = [this](int station_id, int inventory) {
    return this->UdfAt(station_id, inventory);
  };
  edge_score_cache_.Initialize(stations_, udf_at, params_.GetLoadTime());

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
                                    const int inventory) const noexcept {
  assert(station_id >= 0 && station_id < stations_.size());
  const int cap = stations_[station_id].capacity;
  assert(inventory >= 0 && inventory <= cap);
  return udf_values_[station_id][inventory];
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
    const Station& station_i, const Station& station_j,
    const std::vector<std::vector<double>>& udf_values) {
  // Realistic mutual transfer potential from i -> j.
  // Transfer q = min(surplus_i, deficit_j) bikes and evaluate UDF reduction.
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

  const double cur_sum =
      udf_values[static_cast<std::size_t>(station_i.index_id)]
                [static_cast<std::size_t>(current_i)] +
      udf_values[static_cast<std::size_t>(station_j.index_id)]
                [static_cast<std::size_t>(current_j)];
  const double after_sum =
      udf_values[static_cast<std::size_t>(station_i.index_id)]
                [static_cast<std::size_t>(current_i_after)] +
      udf_values[static_cast<std::size_t>(station_j.index_id)]
                [static_cast<std::size_t>(current_j_after)];
  const double reduction = cur_sum - after_sum;
  return reduction > 0.0 ? reduction : 0.0;
}

}  // namespace brpclust::problem
