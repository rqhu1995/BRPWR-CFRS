#pragma once

#include "core/solution.hpp"
#include "problem/parameters.hpp"

namespace brpclust::api {

struct ClusteringResult {
  core::Solution solution;
  double objective = 0.0;
  int iterations = 0;
  double elapsed_sec = 0.0;
};

// Library entry point for Stage A (HGS-EUC clustering).
// Loads station + duration data from the paths inside `params`
// (GetStationDataPath / GetDurationMatrixPath), runs HGS, returns best solution.
// No file I/O beyond those two HDF5 reads; no global state.
ClusteringResult SolveClustering(Parameters params);

}  // namespace brpclust::api
