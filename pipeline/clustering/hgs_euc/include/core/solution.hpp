// core/solution.hpp
#pragma once
#include <vector>
#include <unordered_set>

#include "core/cluster.hpp"

namespace brpclust::core {

struct Solution {
  std::vector<Cluster> clusters;

  // Pure structural valid check (no scoring).
  // Empty clusters are allowed (represent clusters with no assigned stations).
  bool IsValid() const noexcept {
    if (clusters.empty()) {
      return false;
    }

    // Exclusivity: no station ID may appear in more than one cluster.
    std::unordered_set<int> assigned;
    for (const auto& cluster : clusters) {
      for (const int station_id : cluster.station_ids) {
        if (!assigned.insert(station_id).second) {
          // Duplicate assignment detected.
          return false;
        }
      }
    }

    return true;
  }
};

}  // namespace brpclust::core
