#include <fmt/core.h>

#include <cstdlib>
#include <string>
#include <vector>

#include "hgs/hgs_algorithm.hpp"
#include "problem/bike_clustering_problem.hpp"
#include "problem/parameters.hpp"
#include "utils/cluster_exporter.hpp"
#include "utils/timer_utils.hpp"
#include <cxxopts.hpp>

using brpclust::core::Solution;
using brpclust::hgs::HGSAlgorithm;
using brpclust::problem::BikeClusteringProblem;
using brpclust::utils::ClusterExporter;
using brpclust::utils::Timer;

int main(int argc, char** argv) {
  // Force line-buffered stdout for real-time output
  std::setvbuf(stdout, nullptr, _IOLBF, 0);

  try {
    Timer program_timer;
    program_timer.Start();
    Timer stage_timer;
    stage_timer.Start();

    // =========================================================================
    // Command-line argument parsing with cxxopts
    // =========================================================================
    cxxopts::Options options(
        "BRP-cluster",
        "Bike Repositioning Problem - Station Clustering using HGS");

    // clang-format off
    options.add_options()
      ("c,config", "Config file path", cxxopts::value<std::string>()->default_value("config.ini"))
      ("h,help", "Print help")
      
      // Problem definition overrides
      ("n,stations", "Number of stations", cxxopts::value<int>())
      ("k,clusters", "Number of clusters", cxxopts::value<int>())
      
      // Model parameters (tunable)
      ("alpha", "Dissimilarity weight [0-1]", cxxopts::value<double>())
      ("gamma", "Time budget relaxation [0-1]", cxxopts::value<double>())
      
      // HGS algorithm parameters
      ("seed", "Random seed (0=auto)", cxxopts::value<int>())
      ("max-iter", "Maximum iterations", cxxopts::value<int>())
      ("max-iter-ni", "Max iterations without improvement", cxxopts::value<int>())
      ("time-limit", "Time limit in seconds", cxxopts::value<double>())
      ("mu", "Min population size", cxxopts::value<int>())
      ("lambda", "Offspring per generation", cxxopts::value<int>())
      ("n-elite", "Number of elite individuals", cxxopts::value<int>())
      ("n-close", "Number of close individuals for diversity", cxxopts::value<int>())
      
      // Cluster constraints
      ("min-cluster-size", "Minimum cluster size", cxxopts::value<int>())
      ("max-cluster-size", "Maximum cluster size", cxxopts::value<int>())
      
      // Engineering parameters (for testing) - Use -1 for "unlimited"
      ("max-education-time", "Max education time in seconds (-1=unlimited)", cxxopts::value<double>())
      ("max-swap-iter", "Max swap iterations (-1=unlimited)", cxxopts::value<int>())
      ("max-ats-edges", "Max ATS edges (-1=unlimited)", cxxopts::value<int>())
      ("max-ats-evals", "Max ATS evaluations per operator (-1=unlimited)", cxxopts::value<int>())
      ("diversity-sample", "Diversity sample size (-1=exact)", cxxopts::value<int>())
      ("single-pass", "Use single-pass ATS mode", cxxopts::value<bool>()->default_value("false"))
      ("exhaustive", "Use exhaustive local search (default: first-improvement)")
      
      // Export options
      ("export", "Export clusters for BRP solver")
      ("export-dir", "Export directory", cxxopts::value<std::string>()->default_value("output"))
    ;
    // clang-format on

    options.parse_positional({"config"});
    options.positional_help("[config.ini]");

    auto result = options.parse(argc, argv);

    if (result.count("help")) {
      fmt::print("{}\n", options.help());
      fmt::print("\nExamples:\n");
      fmt::print("  BRP-cluster config.ini\n");
      fmt::print("  BRP-cluster --config config.ini --alpha 0.5 --gamma 0.8\n");
      fmt::print("  BRP-cluster -c config.ini --seed 42 --max-iter-ni 1000\n");
      fmt::print(
          "  BRP-cluster config.ini --max-ats-edges -1  # unlimited edges\n");
      fmt::print(
          "  BRP-cluster config.ini --exhaustive       # use exhaustive "
          "search\n");
      fmt::print(
          "  BRP-cluster config.ini --export --export-dir results/run1\n");
      return 0;
    }

    const std::string config_path = result["config"].as<std::string>();

    // Load parameters from config file
    Parameters params;
    params.LoadFromFile(config_path);

    // =========================================================================
    // Apply command-line overrides (CLI takes priority over config file)
    // =========================================================================

    // Problem definition
    if (result.count("stations")) {
      params.SetNumOfStations(result["stations"].as<int>());
    }
    if (result.count("clusters")) {
      params.SetNumOfClusters(result["clusters"].as<int>());
    }

    // Model parameters
    if (result.count("alpha")) {
      params.SetAlpha(result["alpha"].as<double>());
    }
    if (result.count("gamma")) {
      params.SetGamma(result["gamma"].as<double>());
    }

    // HGS algorithm parameters
    if (result.count("seed")) {
      params.SetRandomSeed(result["seed"].as<int>());
    }
    if (result.count("max-iter")) {
      params.SetMaxIteration(result["max-iter"].as<int>());
    }
    if (result.count("max-iter-ni")) {
      params.SetMaxIterationWithoutImprovement(result["max-iter-ni"].as<int>());
    }
    if (result.count("time-limit")) {
      params.SetTimeLimit(result["time-limit"].as<double>());
    }
    if (result.count("mu")) {
      params.SetMinSubpopulationSize(result["mu"].as<int>());
    }
    if (result.count("lambda")) {
      params.SetOffspringNumberInOneGeneration(result["lambda"].as<int>());
    }
    if (result.count("n-elite")) {
      params.SetNElite(result["n-elite"].as<int>());
    }
    if (result.count("n-close")) {
      params.SetNClose(result["n-close"].as<int>());
    }

    // Cluster constraints
    if (result.count("min-cluster-size")) {
      params.SetMinClusterSize(result["min-cluster-size"].as<int>());
    }
    if (result.count("max-cluster-size")) {
      params.SetMaxClusterSize(result["max-cluster-size"].as<int>());
    }

    // Engineering parameters
    if (result.count("max-education-time")) {
      params.SetMaxEducationTime(result["max-education-time"].as<double>());
    }
    if (result.count("max-swap-iter")) {
      params.SetMaxSwapIterations(result["max-swap-iter"].as<int>());
    }
    if (result.count("max-ats-edges")) {
      params.SetMaxAtsEdges(result["max-ats-edges"].as<int>());
    }
    if (result.count("max-ats-evals")) {
      params.SetMaxAtsEvaluationsPerOperator(result["max-ats-evals"].as<int>());
    }
    if (result.count("diversity-sample")) {
      params.SetDiversitySampleSize(result["diversity-sample"].as<int>());
    }
    if (result.count("single-pass")) {
      params.SetAtsSinglePassMode(result["single-pass"].as<bool>());
    }
    if (result.count("exhaustive")) {
      params.SetFirstImprovement(
          false);  // --exhaustive means NOT first-improvement
    }

    // Legacy environment variable support (lowest priority)
    if (const char* max_iter = std::getenv("HGS_MAX_ITER")) {
      if (!result.count("max-iter"))
        params.SetMaxIteration(std::stoi(max_iter));
    }
    if (const char* max_iter_ni = std::getenv("HGS_MAX_ITER_NI")) {
      if (!result.count("max-iter-ni"))
        params.SetMaxIterationWithoutImprovement(std::stoi(max_iter_ni));
    }
    if (const char* time_limit = std::getenv("HGS_TIME_LIMIT")) {
      if (!result.count("time-limit"))
        params.SetTimeLimit(std::stod(time_limit));
    }
    if (const char* alpha = std::getenv("HGS_ALPHA")) {
      if (!result.count("alpha")) params.SetAlpha(std::stod(alpha));
    }
    if (const char* gamma = std::getenv("HGS_GAMMA")) {
      if (!result.count("gamma")) params.SetGamma(std::stod(gamma));
    }
    if (const char* seed = std::getenv("HGS_SEED")) {
      if (!result.count("seed")) params.SetRandomSeed(std::stoi(seed));
    }

    // Set convergence log path based on export directory (if exporting)
    const bool will_export =
        result.count("export") || std::getenv("EXPORT_CLUSTERS");
    if (will_export) {
      std::string export_dir = result["export-dir"].as<std::string>();
      if (const char* env_dir = std::getenv("EXPORT_DIR")) {
        export_dir = env_dir;
      }
      params.SetConvergenceLogPath(export_dir + "/hgs_convergence.csv");
    }

    fmt::print("[PROFILE][main] Parameter load & overrides: {:.3f}s\n",
               stage_timer.ElapsedSeconds());

    // Print configuration after all overrides are applied
    params.PrintConfig();

    // Build problem from data (includes edge score cache initialization)
    stage_timer.Reset();
    auto problem = std::make_shared<BikeClusteringProblem>(params);
    problem->LoadData(params.GetStationDataPath(),
                      params.GetDurationMatrixPath());
    fmt::print("[PROFILE][main] Data/model preparation: {:.3f}s\n",
               stage_timer.ElapsedSeconds());

    // Run HGS
    stage_timer.Reset();
    HGSAlgorithm hgs(problem, params);
    Solution best = hgs.Run();
    fmt::print("[PROFILE][main] HGS execution: {:.3f}s\n",
               stage_timer.ElapsedSeconds());

    if (!best.IsValid()) {
      fmt::print("HGS produced an invalid solution.\n");
      return 1;
    }

    double hgs_time = stage_timer.ElapsedSeconds();
    double best_objective = hgs.GetBestObjective();

    fmt::print("\n=== HGS Result ===\n");
    fmt::print("Best objective (UDF drop): {:.6f}\n", best_objective);
    fmt::print("Iterations executed: {}\n", hgs.GetCurrentIteration());
    fmt::print("Clusters: {}\n", best.clusters.size());
    for (std::size_t i = 0; i < best.clusters.size(); ++i) {
      fmt::print("  Cluster {:2d}: {:2d} stations\n", static_cast<int>(i),
                 static_cast<int>(best.clusters[i].station_ids.size()));
    }

    // Export clusters for BRP solver if requested
    const bool should_export =
        result.count("export") || std::getenv("EXPORT_CLUSTERS");
    if (should_export) {
      stage_timer.Reset();
      ClusterExporter::ExportConfig export_config;
      export_config.output_dir = result["export-dir"].as<std::string>();
      if (const char* env_dir = std::getenv("EXPORT_DIR")) {
        export_config.output_dir =
            env_dir;  // Environment variable takes priority
      }
      export_config.clustering_time_sec = hgs_time;
      export_config.clustering_objective = best_objective;
      export_config.time_budget = params.GetTimeBudget();
      export_config.vehicle_capacity = params.GetVehicleCapacity();
      export_config.load_time = params.GetLoadTime();
      export_config.unload_time = params.GetLoadTime();
      // Include original data paths for BRP solver to use asymmetric matrix
      export_config.original_station_data_path = params.GetStationDataPath();
      export_config.original_duration_matrix_path =
          params.GetDurationMatrixPath();

      std::string run_dir =
          ClusterExporter::Export(best, *problem, export_config);
      fmt::print("[PROFILE][main] Cluster export: {:.3f}s\n",
                 stage_timer.ElapsedSeconds());
      fmt::print("Cluster data exported to: {}\n", run_dir);
    }

    fmt::print("[PROFILE][main] End-to-end runtime: {:.3f}s\n",
               program_timer.ElapsedSeconds());

  } catch (const std::exception& e) {
    fmt::print("Error: {}\n", e.what());
    return 1;
  }

  return 0;
}
