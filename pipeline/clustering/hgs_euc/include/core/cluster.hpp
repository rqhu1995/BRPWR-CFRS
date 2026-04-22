// core/cluster.hpp
#pragma once

#include <vector>

#include "core/types.hpp"

namespace brpclust::core {

struct Cluster {
  StationId medoid_id{-1};             // optional; -1 if not used
  std::vector<StationId> station_ids;  // all members (even if not in flows)
};

}  // namespace brpclust::core
