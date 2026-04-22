#pragma once

#include <fmt/core.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

#include "core/solution.hpp"
#include "problem/bike_clustering_problem.hpp"

namespace brpclust::utils {

/**
 * @brief Export clustering solution to CSV files for BRP solver evaluation.
 *
 * Creates:
 *   - metadata.json: Run configuration and cluster info
 *   - cluster_k_stations.csv: Station data for each cluster
 *   - cluster_k_duration.csv: Duration matrix for each cluster
 */
class ClusterExporter {
 public:
  struct ExportConfig {
    std::string output_dir = "output";
    double clustering_time_sec = 0.0;
    double clustering_objective = 0.0;
    double time_budget = 120.0;
    int vehicle_capacity = 20;
    double load_time = 1.0;
    double unload_time = 1.0;
    // Original data paths for BRP solver to load asymmetric duration matrix
    std::string original_station_data_path;
    std::string original_duration_matrix_path;
  };

  /**
   * @brief Export solution clusters to CSV files.
   *
   * @param solution The clustering solution to export
   * @param problem The problem instance with station and duration data
   * @param config Export configuration
   * @return Path to the output directory (same as config.output_dir)
   */
  static std::string Export(const core::Solution& solution,
                            const problem::BikeClusteringProblem& problem,
                            const ExportConfig& config) {
    // Use the specified output directory directly (no timestamped subdirectory)
    std::filesystem::path run_dir = std::filesystem::path(config.output_dir);
    std::filesystem::create_directories(run_dir);

    // Create "clusters" subfolder for cluster files
    std::filesystem::path clusters_dir = run_dir / "clusters";
    std::filesystem::create_directories(clusters_dir);

    // Generate run_id for metadata reference only
    std::string run_id = GenerateRunId();

    // Export each cluster to the "clusters" subfolder
    std::vector<ClusterInfo> cluster_infos;
    for (std::size_t k = 0; k < solution.clusters.size(); ++k) {
      const auto& cluster = solution.clusters[k];

      std::string station_file = fmt::format("cluster_{}_stations.csv", k + 1);
      std::string duration_file = fmt::format("cluster_{}_duration.csv", k + 1);

      ExportClusterStations(cluster, problem, clusters_dir / station_file);
      ExportClusterDuration(cluster, problem, clusters_dir / duration_file);

      // Store paths relative to run_dir (with "clusters/" prefix)
      cluster_infos.push_back({static_cast<int>(k + 1),
                               static_cast<int>(cluster.station_ids.size()),
                               fmt::format("clusters/{}", station_file),
                               fmt::format("clusters/{}", duration_file)});
    }

    // Export metadata directly to run_dir
    ExportMetadata(run_dir / "metadata.json", run_id, config, cluster_infos,
                   static_cast<int>(solution.clusters.size()),
                   problem.GetNumStations());

    fmt::print("Exported {} clusters to: {}\n", solution.clusters.size(),
               run_dir.string());

    return run_dir.string();
  }

 private:
  struct ClusterInfo {
    int id;
    int num_stations;
    std::string station_file;
    std::string duration_file;
  };

  static std::string GenerateRunId() {
    auto now = std::chrono::system_clock::now();
    auto time_t = std::chrono::system_clock::to_time_t(now);
    std::tm tm = *std::localtime(&time_t);

    std::ostringstream oss;
    oss << "run_" << std::put_time(&tm, "%Y%m%d_%H%M%S");
    return oss.str();
  }

  static void ExportClusterStations(
      const core::Cluster& cluster,
      const problem::BikeClusteringProblem& problem,
      const std::filesystem::path& filepath) {
    std::ofstream file(filepath);
    if (!file.is_open()) {
      throw std::runtime_error("Cannot create file: " + filepath.string());
    }

    const auto& stations = problem.GetStations();

    // Find max capacity in this cluster for header
    int max_capacity = 0;
    for (int station_idx : cluster.station_ids) {
      max_capacity = std::max(max_capacity, stations[station_idx].capacity);
    }

    // Write header
    file << "Station ID,Capacity,Current Inventory,Optimal Inventory";
    for (int inv = 0; inv <= max_capacity; ++inv) {
      file << ",UDF(" << inv << ")";
    }
    file << "\n";

    // Write station data
    for (int station_idx : cluster.station_ids) {
      const auto& station = stations[station_idx];

      file << station.sys_id << "," << station.capacity << ","
           << station.x_current << "," << station.x_star;

      // Write UDF values up to max_capacity (pad with 0 if station capacity is
      // less)
      for (int inv = 0; inv <= max_capacity; ++inv) {
        if (inv <= station.capacity) {
          file << "," << std::fixed << std::setprecision(6)
               << problem.UdfAt(station_idx, inv);
        } else {
          file << ",0.0";  // Padding for stations with smaller capacity
        }
      }
      file << "\n";
    }

    file.close();
  }

  static void ExportClusterDuration(
      const core::Cluster& cluster,
      const problem::BikeClusteringProblem& problem,
      const std::filesystem::path& filepath) {
    std::ofstream file(filepath);
    if (!file.is_open()) {
      throw std::runtime_error("Cannot create file: " + filepath.string());
    }

    const auto& stations = problem.GetStations();
    const auto& duration_matrix = problem.GetOriginalDurationMatrix();

    // Write header: depot + station IDs
    file << "";        // Empty corner cell
    file << ",depot";  // Depot column
    for (int station_idx : cluster.station_ids) {
      file << "," << stations[station_idx].sys_id;
    }
    file << "\n";

    // Write depot row (depot -> all stations)
    // Depot is at index 0 in the duration matrix
    file << "depot";
    file << "," << std::fixed << std::setprecision(2) << 0.0;  // depot -> depot
    for (int to_idx : cluster.station_ids) {
      file << "," << std::fixed << std::setprecision(2)
           << duration_matrix[0][to_idx];  // depot -> station
    }
    file << "\n";

    // Write station rows
    for (int from_idx : cluster.station_ids) {
      file << stations[from_idx].sys_id;
      // Station -> depot
      file << "," << std::fixed << std::setprecision(2)
           << duration_matrix[from_idx][0];
      // Station -> stations
      for (int to_idx : cluster.station_ids) {
        file << "," << std::fixed << std::setprecision(2)
             << duration_matrix[from_idx][to_idx];
      }
      file << "\n";
    }

    file.close();
  }

  static void ExportMetadata(const std::filesystem::path& filepath,
                             const std::string& run_id,
                             const ExportConfig& config,
                             const std::vector<ClusterInfo>& cluster_infos,
                             int num_clusters, int total_stations) {
    std::ofstream file(filepath);
    if (!file.is_open()) {
      throw std::runtime_error("Cannot create file: " + filepath.string());
    }

    // Write JSON manually (avoiding external JSON library dependency)
    file << "{\n";
    file << "  \"run_id\": \"" << run_id << "\",\n";
    file << "  \"num_clusters\": " << num_clusters << ",\n";
    file << "  \"total_stations\": " << total_stations << ",\n";
    file << "  \"clustering_time_sec\": " << std::fixed << std::setprecision(3)
         << config.clustering_time_sec << ",\n";
    file << "  \"clustering_objective\": " << std::fixed << std::setprecision(6)
         << config.clustering_objective << ",\n";
    file << "  \"config\": {\n";
    file << "    \"time_budget\": " << config.time_budget << ",\n";
    file << "    \"vehicle_capacity\": " << config.vehicle_capacity << ",\n";
    file << "    \"load_time\": " << config.load_time << ",\n";
    file << "    \"unload_time\": " << config.unload_time << "\n";
    file << "  },\n";
    // Include original data paths for BRP solver to use asymmetric matrix
    file << "  \"original_data\": {\n";
    file << "    \"station_data_path\": \"" << config.original_station_data_path
         << "\",\n";
    file << "    \"duration_matrix_path\": \""
         << config.original_duration_matrix_path << "\"\n";
    file << "  },\n";
    file << "  \"clusters\": [\n";

    for (std::size_t i = 0; i < cluster_infos.size(); ++i) {
      const auto& info = cluster_infos[i];
      file << "    {\n";
      file << "      \"id\": " << info.id << ",\n";
      file << "      \"num_stations\": " << info.num_stations << ",\n";
      file << "      \"station_file\": \"" << info.station_file << "\",\n";
      file << "      \"duration_file\": \"" << info.duration_file << "\"\n";
      file << "    }";
      if (i < cluster_infos.size() - 1) {
        file << ",";
      }
      file << "\n";
    }

    file << "  ]\n";
    file << "}\n";

    file.close();
  }
};

}  // namespace brpclust::utils
