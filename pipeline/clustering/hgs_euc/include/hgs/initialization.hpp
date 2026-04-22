#pragma once

#include <random>
#include <span>
#include <vector>

#include "core/cluster.hpp"
#include "core/station.hpp"
#include "core/solution.hpp"
#include "problem/parameters.hpp"

namespace brpclust::hgs {

using ::Parameters;
using core::Cluster;
using core::Station;

class KMedoids {
 public:
  KMedoids(std::span<const Station> stations, std::vector<std::vector<double>> dissimilarity_matrix,
           Parameters& param);

  // Single k-medoids++ seeding (parameter-free apart from RNG)
  std::vector<int> InitMedoidsPlusPlus(std::mt19937* rng) const;

  void AssignToClusters(std::vector<Cluster>& clusters, std::vector<int>& medoids) const;
  std::vector<int> UpdateMedoids(const std::vector<Cluster>& clusters, const std::vector<int>& medoids) const;

  // Run k-medoids clustering and return a Solution
  core::Solution Run(int max_iterations = 100, std::mt19937* rng = nullptr) const;

  void PrintClusterResults(const std::vector<Cluster>& clusters) const;

 private:
  std::span<const Station> stations_;
  Parameters& param_;
  std::vector<std::vector<double>> dissimilarity_matrix_;
};

}  // namespace brpclust::hgs