#pragma once

#include <fmt/core.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <stdexcept>
#include <string>

#include "core/solution.hpp"
#include "problem/parameters.hpp"

namespace brpclust::utils {

// Tier C-1 clusters.json exporter.
//
// Replaces the Tier B-era ClusterExporter (3 files per cluster + metadata).
// After Tier B-0 unified the instance data to a single HDF5 per instance, the
// downstream Stage B driver can slice all station/duration/dissat data from
// the source .h5 — so Stage A only needs to persist the cluster decision
// (which station goes to which cluster) plus enough config to re-run Stage B
// deterministically.
//
// Output: <output_dir>/clusters.json (single file).
class ClustersJsonExporter {
 public:
  struct Config {
    std::string output_path;           // full path including .json filename
    std::string instance_h5;           // source instance HDF5 (for provenance)
    int seed = 0;
    double objective = 0.0;
    int iterations = 0;
    double clustering_time_sec = 0.0;
  };

  static void Export(const core::Solution& solution,
                     const Parameters& params, const Config& cfg) {
    std::filesystem::path out_path(cfg.output_path);
    std::filesystem::create_directories(out_path.parent_path());

    std::ofstream file(out_path);
    if (!file.is_open()) {
      throw std::runtime_error("Cannot create file: " + out_path.string());
    }

    file << "{\n";
    file << "  \"instance\": \"" << cfg.instance_h5 << "\",\n";
    file << "  \"seed\": " << cfg.seed << ",\n";
    file << "  \"objective\": " << std::fixed << std::setprecision(6)
         << cfg.objective << ",\n";
    file << "  \"iterations\": " << cfg.iterations << ",\n";
    file << "  \"clustering_time_sec\": " << std::fixed
         << std::setprecision(3) << cfg.clustering_time_sec << ",\n";

    // Clusters: list of lists of station IDs
    file << "  \"clusters\": [\n";
    for (std::size_t k = 0; k < solution.clusters.size(); ++k) {
      const auto& c = solution.clusters[k];
      file << "    [";
      for (std::size_t i = 0; i < c.station_ids.size(); ++i) {
        file << c.station_ids[i];
        if (i + 1 < c.station_ids.size()) file << ", ";
      }
      file << "]";
      if (k + 1 < solution.clusters.size()) file << ",";
      file << "\n";
    }
    file << "  ],\n";

    // Config: enough to re-run Stage B deterministically
    file << "  \"config\": {\n";
    file << "    \"num_stations\": " << params.GetNumOfStations() << ",\n";
    file << "    \"num_clusters\": " << params.GetNumOfClusters() << ",\n";
    file << "    \"alpha\": " << params.GetAlpha() << ",\n";
    file << "    \"gamma\": " << params.GetGamma() << ",\n";
    file << "    \"time_budget\": " << params.GetTimeBudget() << ",\n";
    file << "    \"load_time\": " << params.GetLoadTime() << ",\n";
    file << "    \"repair_time\": " << params.GetRepairTime() << ",\n";
    file << "    \"repairer_time_multiplier\": "
         << params.GetRepairerTimeMultiplier() << ",\n";
    file << "    \"vehicle_capacity\": " << params.GetVehicleCapacity()
         << ",\n";
    file << "    \"min_cluster_size\": " << params.GetMinClusterSize()
         << ",\n";
    file << "    \"max_cluster_size\": " << params.GetMaxClusterSize() << "\n";
    file << "  }\n";
    file << "}\n";
  }
};

}  // namespace brpclust::utils
