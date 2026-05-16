#include "hgs/initialization.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <random>

#include "core/cluster.hpp"
#include "core/cluster_ops.hpp"
#include "core/station.hpp"
#include "exceptions/clustering_exceptions.hpp"
#include "problem/parameters.hpp"
#include "utils/random_utils.hpp"
#include "utils/sort_utils.hpp"

namespace brpclust::hgs {

using ::Parameters;
using core::Cluster;
using core::Station;

KMedoids::KMedoids(const std::span<const Station> stations,
                   std::vector<std::vector<double>> dissimilarity_matrix,
                   Parameters& param)
    : stations_(stations),
      param_(param),
      dissimilarity_matrix_(std::move(dissimilarity_matrix)) {}

// k-medoids++ seeding (custom dissimilarity): first medoid uniform; each
// subsequent medoid sampled with probability proportional to its current
// nearest-medoid dissimilarity (linear). Parameter-free, stochastic.
std::vector<int> KMedoids::InitMedoidsPlusPlus(std::mt19937* rng) const {
  const int num_stations =
      static_cast<int>(stations_.size()) - 1;  // exclude depot 0

  if (param_.GetNumOfClusters() > num_stations) {
    throw exceptions::InitializationFailureException(fmt::format(
        "Number of clusters ({}) exceeds number of available stations ({})",
        param_.GetNumOfClusters(), num_stations));
  }

  const int num_clusters = param_.GetNumOfClusters();
  if (num_clusters <= 0) {
    return {};
  }

  // Validate dissimilarity matrix is square and matches stations_.size()
  if (static_cast<int>(dissimilarity_matrix_.size()) !=
      static_cast<int>(stations_.size())) {
    fmt::print(
        "[ERROR] : dissimilarity_matrix_.size() != stations_.size() ({} vs "
        "{})\n",
        dissimilarity_matrix_.size(), stations_.size());
    return {};
  }
  for (int row = 0; row < static_cast<int>(stations_.size()); ++row) {
    if (static_cast<int>(dissimilarity_matrix_[row].size()) !=
        static_cast<int>(stations_.size())) {
      fmt::print(
          "[ERROR] : dissimilarity_matrix_[{}].size() != stations_.size() ({} "
          "vs {})\n",
          row, dissimilarity_matrix_[row].size(), stations_.size());
      return {};
    }
  }

  // Ensure RNG is available (Run guarantees this, but be defensive).
  // Use thread-local RNG for deterministic fallback instead of random_device.
  if (!rng) {
    rng = &utils::GetThreadLocalRNG();
  }

  std::vector<int> medoids;
  medoids.reserve(num_clusters);

  // Track selected indices to avoid duplicates
  std::vector<char> selected(stations_.size(), 0);

  // Candidates are 1..num_stations (skip depot 0)
  std::uniform_int_distribution<int> first_dist(1, num_stations);
  const int first_medoid = first_dist(*rng);
  medoids.push_back(first_medoid);
  selected[first_medoid] = 1;

  // delta[i] = distance to nearest chosen medoid among M
  std::vector delta(stations_.size(), 0.0);
  for (int i = 1; i <= num_stations; ++i) {
    if (i == first_medoid) {
      delta[i] = 0.0;
    } else {
      delta[i] = dissimilarity_matrix_[i][first_medoid];
    }
  }

  // Select remaining K-1 medoids
  for (int iter = 2; iter <= num_clusters; ++iter) {
    // Update delta if needed: for iter=2, delta was just initialized from
    // first_medoid, so no update needed. For iter>=3, update \delta against the
    // last chosen medoid to maintain nearest-medoid dissimilarity
    if (iter > 2) {
      const int last_m = medoids.back();
      for (int i = 1; i <= num_stations; ++i) {
        if (!selected[i]) {
          delta[i] = std::min(delta[i], dissimilarity_matrix_[i][last_m]);
        }
      }
    }

    // Compute weights and total weight W
    std::vector<int> remaining;
    remaining.reserve(num_stations - static_cast<int>(medoids.size()));
    std::vector<double> weights;
    weights.reserve(num_stations - static_cast<int>(medoids.size()));
    double total_weights = 0.0;
    for (int i = 1; i <= num_stations; ++i) {
      if (!selected[i]) {
        remaining.push_back(i);
        const double weight = delta[i];  // linear dissimilarity (no squaring)
        weights.push_back(weight);
        total_weights += weight;
      }
    }

    if (remaining.empty()) {
      break;
    }  // defensive

    int chosen = 0;
    if (total_weights > 0.0) {
      std::discrete_distribution<> dist(weights.begin(), weights.end());
      const int idx = static_cast<int>(dist(*rng));
      chosen = remaining[idx];
    } else {
      // All deltas zero: fallback to uniform among remaining
      // very unlikely to happen, as durations are always positive for different
      // stations
      std::uniform_int_distribution<int> uniform_dist(
          0, static_cast<int>(remaining.size()) - 1);
      chosen = remaining[uniform_dist(*rng)];
    }

    medoids.push_back(chosen);
    selected[chosen] = 1;
  }

  return medoids;
}

void KMedoids::AssignToClusters(std::vector<Cluster>& clusters,
                                std::vector<int>& medoids) const {
  // Initialize clusters and cluster size counters
  std::vector<int> cluster_sizes(medoids.size(), 0);
  clusters = std::vector<Cluster>(medoids.size());

  // Assign each station to the nearest cluster by dissimilarity to the
  // cluster's medoid Note: In real problem data, station 0 is depot and should
  // be skipped In test data, all stations including 0 are regular stations We
  // detect this by checking if station 0 has infinite capacity (depot marker)
  const bool has_depot =
      (!stations_.empty() &&
       stations_[0].capacity >= std::numeric_limits<int>::max() - 1);
  const size_t start_idx = has_depot ? 1 : 0;

  for (size_t i = start_idx; i < stations_.size(); ++i) {
    // OPTIMIZATION: Direct min-finding instead of sort
    // Find cluster with minimum distance using simple linear scan O(K) instead
    // of sort O(K log K) This is 8-10× faster for large K (e.g., K=50) with
    // identical results
    double min_dissimilarity = std::numeric_limits<double>::infinity();
    int best_cluster_idx = 0;

    for (size_t j = 0; j < clusters.size(); ++j) {
      const int medoid_idx = medoids[j];
      const double dissimilarity = dissimilarity_matrix_[i][medoid_idx];

      // Use strict < to match stable sort behavior on ties (first cluster wins)
      if (dissimilarity < min_dissimilarity) {
        min_dissimilarity = dissimilarity;
        best_cluster_idx = static_cast<int>(j);
      }
    }

    clusters[best_cluster_idx].station_ids.push_back(static_cast<int>(i));
    cluster_sizes[best_cluster_idx]++;
    clusters[best_cluster_idx].medoid_id = medoids[best_cluster_idx];
  }

  // Keep all clusters including empty ones to maintain fixed cluster count
  // Empty clusters are allowed and represent clusters with no assigned stations
  // The number of clusters must remain constant once set as a parameter
}

std::vector<int> KMedoids::UpdateMedoids(
    const std::vector<Cluster>& clusters,
    const std::vector<int>& medoids) const {
  std::vector<int> updated_medoids(clusters.size(), -1);

  for (size_t j = 0; j < clusters.size(); ++j) {
    if (clusters[j].station_ids.empty()) {
      // Preserve previous medoid if cluster has no stations
      if (j < medoids.size() && medoids[j] >= 0) {
        updated_medoids[j] = medoids[j];
      } else {
        updated_medoids[j] = 0;  // fallback to first station (safe default)
      }
      continue;
    }

    // Use core::FindMedoid to find the medoid for this cluster
    updated_medoids[j] =
        core::FindMedoid(clusters[j].station_ids, dissimilarity_matrix_);
  }
  return updated_medoids;
}

core::Solution KMedoids::Run(const int max_iterations,
                             std::mt19937* rng) const {
  // Use thread-local RNG for deterministic fallback instead of random_device.
  if (!rng) {
    rng = &utils::GetThreadLocalRNG();
  }

  // Single initializer: k-medoids++ seeding
  std::vector<int> current_medoids = InitMedoidsPlusPlus(rng);

  std::vector<Cluster> clusters(param_.GetNumOfClusters());
  int iteration = 0;
  bool converged = false;

  while (!converged && iteration < max_iterations) {
    AssignToClusters(clusters, current_medoids);
    std::vector<int> updated_medoids = UpdateMedoids(clusters, current_medoids);

    // Check for exact convergence: medoids haven't changed
    converged = (updated_medoids == current_medoids);
    current_medoids = updated_medoids;
    iteration++;
  }

  // Warning if max_iterations reached without convergence (indicates potential
  // issue)
  if (!converged) {
    fmt::print(
        "Warning: K-medoids reached max_iterations={} without converging\n",
        max_iterations);
  }

  // Wrap clusters in a Solution object
  core::Solution solution;
  solution.clusters = std::move(clusters);
  return solution;
}

void KMedoids::PrintClusterResults(const std::vector<Cluster>& clusters) const {
  fmt::print("Clustering Results:\n");
  for (size_t i = 0; i < clusters.size(); ++i) {
    int cluster_surplus = 0;
    int cluster_deficit = 0;
    int net_inventory_diff = 0;

    fmt::print("Cluster {}: {} stations\n", i + 1,
               clusters[i].station_ids.size());
    for (const int station_idx : clusters[i].station_ids) {
      const auto& station = stations_[station_idx];
      const int inventory_diff = station.x_current - station.x_star;
      net_inventory_diff += inventory_diff;

      if (inventory_diff > 0) {
        cluster_surplus++;
      } else if (inventory_diff < 0) {
        cluster_deficit++;
      }
    }
    fmt::print(
        "  Cluster Summary:\n"
        "    Surplus stations: {}\n"
        "    Deficit stations: {}\n"
        "    Net inventory difference: {}",
        cluster_surplus, cluster_deficit, net_inventory_diff);
    fmt::print("\n");
  }
}

}  // namespace brpclust::hgs