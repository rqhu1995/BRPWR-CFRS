#pragma once

#include <vector>

namespace brpclust::evaluation {

// Type alias for duration/distance matrices (NxN symmetric or asymmetric)
using DurationMatrix = std::vector<std::vector<double>>;

}  // namespace brpclust::evaluation

