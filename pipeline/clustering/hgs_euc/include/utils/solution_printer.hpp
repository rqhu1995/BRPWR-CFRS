#pragma once

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/cluster.hpp"
#include "core/solution.hpp"
#include "core/transfer.hpp"
#include "evaluation/evaluation_cache.hpp"
#include "evaluation/score_models.hpp"

namespace brpclust::utils {

// Print detailed information about a solution
inline void PrintSolution(const core::Solution& solution,
                          evaluation::SolutionEvaluatorCache& eval_cache,
                          const std::string& solution_name = "Solution") {
  std::cout << "\n" << std::string(80, '=') << "\n";
  std::cout << solution_name << "\n";
  std::cout << std::string(80, '=') << "\n";

  // Get evaluation result
  const auto& eval_result = eval_cache.GetEvaluation(solution);

  // Print overall metrics
  std::cout << "\n[Overall Metrics]\n";
  std::cout << "  Objective Value: " << std::fixed << std::setprecision(4)
            << eval_result.objective_value << "\n";
  std::cout << "  Cluster Cost:    " << std::fixed << std::setprecision(4)
            << eval_result.cluster_cost << "\n";
  std::cout << "  Transfer Cost:   " << std::fixed << std::setprecision(4)
            << eval_result.transfer_cost << "\n";

  // Print each cluster
  std::cout << "\n[Clusters: " << solution.clusters.size() << " total]\n";

  for (size_t cluster_idx = 0; cluster_idx < solution.clusters.size();
       ++cluster_idx) {
    const auto& cluster = solution.clusters[cluster_idx];

    std::cout << "\n  Cluster " << (cluster_idx + 1) << ":\n";
    std::cout << "  " << std::string(70, '-') << "\n";

    // Print medoid if set
    if (cluster.medoid_id >= 0) {
      std::cout << "    Medoid: Station " << cluster.medoid_id << "\n";
    }

    // Print station members
    std::cout << "    Stations (" << cluster.station_ids.size() << "): [";
    for (size_t i = 0; i < cluster.station_ids.size(); ++i) {
      if (i > 0) {
        std::cout << ", ";
      }
      std::cout << cluster.station_ids[i];
    }
    std::cout << "]\n";

    // Get cluster evaluation from the problem
    // We need to evaluate this cluster to get its metrics
    // For now, we'll note that detailed cluster metrics require individual
    // cluster evaluation
    std::cout
        << "    (Cluster-level metrics available through cluster evaluator)\n";
  }

  std::cout << "\n" << std::string(80, '=') << "\n";
}

// Print compact solution summary (one-line per cluster)
inline void PrintSolutionCompact(
    const core::Solution& solution,
    evaluation::SolutionEvaluatorCache& eval_cache,
    const std::string& solution_name = "Solution") {
  const auto& eval_result = eval_cache.GetEvaluation(solution);

  std::cout << solution_name << " (Obj: " << std::fixed << std::setprecision(2)
            << eval_result.objective_value << "): ";

  for (size_t i = 0; i < solution.clusters.size(); ++i) {
    if (i > 0) {
      std::cout << " | ";
    }
    std::cout << "C" << (i + 1) << "={";
    const auto& cluster = solution.clusters[i];
    for (size_t j = 0; j < cluster.station_ids.size(); ++j) {
      if (j > 0) {
        std::cout << ",";
      }
      std::cout << cluster.station_ids[j];
    }
    std::cout << "}";
  }
  std::cout << "\n";
}

// Print comparison of two solutions (showing differences)
inline void CompareSolutions(const core::Solution& sol1,
                             const core::Solution& sol2,
                             evaluation::SolutionEvaluatorCache& eval_cache,
                             const std::string& name1 = "Solution 1",
                             const std::string& name2 = "Solution 2") {
  std::cout << "\n" << std::string(80, '=') << "\n";
  std::cout << "Solution Comparison\n";
  std::cout << std::string(80, '=') << "\n";

  const auto& eval1 = eval_cache.GetEvaluation(sol1);
  const auto& eval2 = eval_cache.GetEvaluation(sol2);

  std::cout << "\n[Objective Values]\n";
  std::cout << "  " << name1 << ": " << std::fixed << std::setprecision(4)
            << eval1.objective_value << "\n";
  std::cout << "  " << name2 << ": " << std::fixed << std::setprecision(4)
            << eval2.objective_value << "\n";
  std::cout << "  Difference: " << std::fixed << std::setprecision(4)
            << std::abs(eval1.objective_value - eval2.objective_value) << "\n";

  std::cout << "\n[Cluster Structures]\n";
  std::cout << "  " << name1 << " has " << sol1.clusters.size()
            << " clusters\n";
  std::cout << "  " << name2 << " has " << sol2.clusters.size()
            << " clusters\n";

  // Build station->cluster mappings for both solutions
  std::map<int, int> sol1_mapping;
  std::map<int, int> sol2_mapping;

  for (size_t i = 0; i < sol1.clusters.size(); ++i) {
    for (int station_id : sol1.clusters[i].station_ids) {
      sol1_mapping[station_id] = static_cast<int>(i);
    }
  }

  for (size_t i = 0; i < sol2.clusters.size(); ++i) {
    for (int station_id : sol2.clusters[i].station_ids) {
      sol2_mapping[station_id] = static_cast<int>(i);
    }
  }

  // Find all unique stations
  std::set<int> all_stations;
  for (const auto& [station, _] : sol1_mapping) {
    all_stations.insert(station);
  }
  for (const auto& [station, _] : sol2_mapping) {
    all_stations.insert(station);
  }

  std::cout << "\n[Station Assignments]\n";
  std::cout << "  Station | " << name1 << " | " << name2 << " | Same?\n";
  std::cout << "  " << std::string(50, '-') << "\n";

  int same_count = 0;
  int diff_count = 0;

  for (int station : all_stations) {
    int cluster1 = sol1_mapping.count(station) ? sol1_mapping[station] : -1;
    int cluster2 = sol2_mapping.count(station) ? sol2_mapping[station] : -1;
    bool same = (cluster1 == cluster2);

    std::cout << "  " << std::setw(7) << station << " | " << std::setw(8)
              << (cluster1 >= 0 ? std::to_string(cluster1 + 1) : "none")
              << " | " << std::setw(8)
              << (cluster2 >= 0 ? std::to_string(cluster2 + 1) : "none")
              << " | " << (same ? "✓" : "✗") << "\n";

    if (same)
      same_count++;
    else
      diff_count++;
  }

  std::cout << "\n  Summary: " << same_count << " stations same, " << diff_count
            << " stations different\n";

  std::cout << "\n" << std::string(80, '=') << "\n";
}

}  // namespace brpclust::utils
