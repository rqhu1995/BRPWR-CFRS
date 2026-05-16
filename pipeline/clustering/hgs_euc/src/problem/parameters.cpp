#include "problem/parameters.hpp"

#include <fmt/core.h>

#include <array>
#include <filesystem>
#include <stdexcept>

#include "utils/inicpp.h"

void Parameters::LoadFromFile(const std::string& config_path) {
  // Resolve the config file path so that a relative path like "config.ini"
  // is located at the project root even when running from build/ or tests/
  // dirs.
  std::string resolved_config_path;
  try {
    if (auto cfg = std::filesystem::path(config_path); cfg.is_absolute()) {
      resolved_config_path = cfg.string();
    } else if (std::filesystem::exists(cfg)) {
      // Relative path that exists from the current working directory
      resolved_config_path = std::filesystem::canonical(cfg).string();
    } else {
      // Try resolving relative to the detected project root
      resolved_config_path = ResolveProjectPath(config_path);
    }
  } catch (const std::exception&) {
    // Fallback to the original path if any filesystem error occurs
    resolved_config_path = config_path;
  }

  ini::IniFile ini_file;
  try {
    ini_file.load(resolved_config_path);
  } catch (const std::exception& e) {
    throw std::runtime_error(
        "Cannot load config file: " + resolved_config_path + " - " + e.what());
  }

  // Helper function to get values with defaults
  auto get_double = [&](const std::string& section, const std::string& key,
                        const double default_val) -> double {
    try {
      return ini_file[section][key].as<double>();
    } catch (const std::exception&) {
      return default_val;
    }
  };

  auto get_int = [&](const std::string& section, const std::string& key,
                     const int default_val) -> int {
    try {
      return ini_file[section][key].as<int>();
    } catch (const std::exception&) {
      return default_val;
    }
  };

  auto get_string = [&](const std::string& section, const std::string& key,
                        const std::string& default_val) -> std::string {
    try {
      return ini_file[section][key].as<std::string>();
    } catch (const std::exception&) {
      return default_val;
    }
  };

  auto get_bool = [&](const std::string& section, const std::string& key,
                      const bool default_val) -> bool {
    try {
      return ini_file[section][key].as<bool>();
    } catch (const std::exception&) {
      return default_val;
    }
  };

  // ===========================================================================
  // SECTION 1: Paths
  // ===========================================================================
  // Detect execution mode and resolve paths accordingly
  const bool is_test_mode = DetectTestMode();

  // Load base paths from config
  const std::string station_base_path =
      get_string("Paths", "station_data_path", "data");
  const std::string duration_base_path =
      get_string("Paths", "duration_matrix_path", "data");

  // Resolve paths based on execution mode
  if (is_test_mode) {
    station_data_path_ = ResolveProjectPath("data/canonical");
    duration_matrix_path_ = ResolveProjectPath("data/canonical");
    fmt::print("Test mode detected - using data/canonical folder\n");
  } else {
    station_data_path_ = ResolveProjectPath(station_base_path);
    duration_matrix_path_ = ResolveProjectPath(duration_base_path);
    fmt::print("Normal mode detected - using data folder\n");
  }

  // ===========================================================================
  // SECTION 2: Problem Definition
  // ===========================================================================
  num_of_stations_ = get_int("Problem-Definition", "num_stations", 10);
  num_of_clusters_ = get_int("Problem-Definition", "num_clusters", 10);
  depot_latitude_ =
      get_double("Problem-Definition", "depot_latitude", 40.746589);
  depot_longitude_ =
      get_double("Problem-Definition", "depot_longitude", -73.943400);
  // Tier B-0: all times now in seconds.
  time_budget_ = get_int("Problem-Definition", "time_budget", 7200);
  load_time_ = get_double("Problem-Definition", "load_time", 60.0);
  vehicle_capacity_ = get_int("Problem-Definition", "vehicle_capacity", 20);

  // ===========================================================================
  // SECTION 3: Model Parameters (Tunable)
  // ===========================================================================
  alpha_ = get_double("Model-Parameters", "alpha", 0.5);
  gamma_ = get_double("Model-Parameters", "gamma", 1.0);

  // ===========================================================================
  // SECTION 4: Algorithm Parameters (HGS Framework)
  // ===========================================================================
  // Termination criteria
  max_iteration_without_improvement_ =
      get_int("Algorithm-Parameters", "max_iteration_without_improvement", 500);
  time_limit_ = get_double("Algorithm-Parameters", "time_limit", 14400);
  max_iteration_ = get_int("Algorithm-Parameters", "max_iteration", 5000);

  // Population management
  min_subpopulation_size_ =
      get_int("Algorithm-Parameters", "min_subpopulation_size", 25);
  offspring_number_in_one_generation_ =
      get_int("Algorithm-Parameters", "offspring_number_in_one_generation", 40);
  n_elite_ = get_int("Algorithm-Parameters", "n_elite", 5);
  n_close_ = get_int("Algorithm-Parameters", "n_close", 5);

  // Random seed
  random_seed_ = get_int("Algorithm-Parameters", "random_seed", 0);

  // ===========================================================================
  // SECTION 5: Cluster Size Constraints
  // ===========================================================================
  min_cluster_size_ = get_int("Cluster-Constraints", "min_cluster_size", 10);
  max_cluster_size_ = get_int("Cluster-Constraints", "max_cluster_size", 50);

  // ===========================================================================
  // SECTION 6: Engineering Parameters (Speed Optimizations)
  // ===========================================================================
  // NOTE: -1 consistently means "unlimited/disabled" for all limit parameters

  // Local search strategy (boolean: first-improvement vs exhaustive)
  first_improvement_ = get_bool("Engineering-Speed", "first_improvement", true);

  enable_expensive_operators_ =
      get_bool("Engineering-Speed", "enable_expensive_operators", true);
  max_swap_iterations_ =
      get_int("Engineering-Speed", "max_swap_iterations", -1);

  // ATS optimization (-1 = unlimited)
  max_ats_edges_ = get_int("Engineering-Speed", "max_ats_edges", -1);
  max_ats_evaluations_per_operator_ =
      get_int("Engineering-Speed", "max_ats_evaluations_per_operator", -1);
  ats_single_pass_mode_ =
      get_bool("Engineering-Speed", "ats_single_pass_mode", false);

  // Time caps (-1 = unlimited)
  max_education_time_ =
      get_double("Engineering-Speed", "max_education_time", -1.0);

  // Diversity computation (-1 = exact/no sampling)
  diversity_sample_size_ =
      get_int("Engineering-Speed", "diversity_sample_size", -1);

  // ===========================================================================
  // SECTION 7: Parallelization
  // ===========================================================================
  enable_parallel_initialization_ =
      get_bool("Parallelization", "enable_parallel_initialization", true);
  initialization_threads_ =
      get_int("Parallelization", "initialization_threads", 0);

  // ===========================================================================
  // SECTION 8: Convergence (Advanced)
  // ===========================================================================
  min_improvement_threshold_ =
      get_double("Convergence-Advanced", "min_improvement_threshold", 0.0);
  thorough_initialization_ =
      get_bool("Convergence-Advanced", "thorough_initialization", false);

  // ===========================================================================
  // SECTION 9: Debug
  // ===========================================================================
  enable_operator_debug_ = get_bool("Debug", "enable_operator_debug", false);

  // ===========================================================================
  // Parameter Validation
  // ===========================================================================
  if (num_of_stations_ <= 0) {
    throw std::invalid_argument("Number of stations must be positive");
  }
  if (num_of_clusters_ <= 0) {
    throw std::invalid_argument("Number of clusters must be positive");
  }
  if (alpha_ < 0.0 || alpha_ > 1.0) {
    throw std::invalid_argument("Alpha must be between 0 and 1");
  }
  if (gamma_ <= 0.0 || gamma_ > 1.0) {
    throw std::invalid_argument("Gamma must be in (0, 1]");
  }
  if (min_subpopulation_size_ <= 0) {
    throw std::invalid_argument("Min subpopulation size (mu) must be positive");
  }
  if (offspring_number_in_one_generation_ <= 0) {
    throw std::invalid_argument(
        "Offspring number in one generation (lambda) must be positive");
  }
  if (min_cluster_size_ < 1) {
    throw std::invalid_argument("Min cluster size must be at least 1");
  }
  if (max_cluster_size_ < min_cluster_size_) {
    throw std::invalid_argument("Max cluster size must be >= min cluster size");
  }

  // Warn if max_cluster_size seems too small for the average
  const int avg_cluster_size = num_of_stations_ / num_of_clusters_;
  if (max_cluster_size_ < avg_cluster_size) {
    fmt::print(
        "Warning: max_cluster_size ({}) < average cluster size ({}). "
        "This may make feasible solutions impossible.\n",
        max_cluster_size_, avg_cluster_size);
  }

  // Store config path for PrintConfig
  config_path_ = resolved_config_path;
}

void Parameters::PrintConfig() const {
  fmt::print(
      "\n"
      "╔═══════════════════════════════════════════════════════════════════╗\n"
      "║               CONFIGURATION LOADED SUCCESSFULLY                   ║\n"
      "╚═══════════════════════════════════════════════════════════════════╝\n"
      "\n"
      "Config file: {}\n"
      "\n"
      "┌─────────────────────────────────────────────────────────────────┐\n"
      "│ [Problem Definition]                                            │\n"
      "├─────────────────────────────────────────────────────────────────┤\n"
      "│   Stations: {:>6}      Clusters: {:>6}                          │\n"
      "│   Depot: ({:.6f}, {:.6f})                                       │\n"
      "│   Time budget: {:>4} min    Load time: {:.1f} min               │\n"
      "└─────────────────────────────────────────────────────────────────┘\n"
      "\n"
      "┌─────────────────────────────────────────────────────────────────┐\n"
      "│ [Model Parameters - TUNABLE] ⚙️                                  │\n"
      "├─────────────────────────────────────────────────────────────────┤\n"
      "│   Alpha (dissimilarity weight):    {:.2f}                         │\n"
      "│   Gamma (time budget relaxation):  {:.2f}                         │\n"
      "└─────────────────────────────────────────────────────────────────┘\n"
      "\n"
      "┌─────────────────────────────────────────────────────────────────┐\n"
      "│ [Algorithm Parameters - HGS Framework]                         │\n"
      "├─────────────────────────────────────────────────────────────────┤\n"
      "│   Max iterations without improvement: {:>5}                      │\n"
      "│   Diversify iteration number:         {:>5}                      │\n"
      "│   Time limit:                     {:>7.0f}s                       │\n"
      "│   Population: mu={:>3}, lambda={:>3}                              │\n"
      "│   N_elite: {:>2}, N_close: {:>2}                                    "
      "│\n"
      "│   Random seed: {}                                               \n"
      "└─────────────────────────────────────────────────────────────────┘\n"
      "\n"
      "┌─────────────────────────────────────────────────────────────────┐\n"
      "│ [Cluster Size Constraints]                                     │\n"
      "├─────────────────────────────────────────────────────────────────┤\n"
      "│   Min cluster size: {:>3}    Max cluster size: {:>3}               │\n"
      "└─────────────────────────────────────────────────────────────────┘\n"
      "\n"
      "┌─────────────────────────────────────────────────────────────────┐\n"
      "│ [Engineering - Speed Optimizations]                            │\n"
      "├─────────────────────────────────────────────────────────────────┤\n"
      "│   Education strategy: {}                                        \n"
      "│   Expensive operators: {:>8}                                   │\n"
      "│   Max ATS edges: {:>4}   Max ATS evals/operator: {:>3}            │\n"
      "│   ATS mode: {}                                                  \n"
      "│   Max education time: {}                                        \n"
      "│   Diversity sample size: {:>4}                                   │\n"
      "└─────────────────────────────────────────────────────────────────┘\n"
      "\n"
      "┌─────────────────────────────────────────────────────────────────┐\n"
      "│ [Parallelization]                                              │\n"
      "├─────────────────────────────────────────────────────────────────┤\n"
      "│   Parallel initialization: {:>8} (threads: {})                 \n"
      "└─────────────────────────────────────────────────────────────────┘\n"
      "\n"
      "┌─────────────────────────────────────────────────────────────────┐\n"
      "│ [Convergence - Advanced]                                       │\n"
      "├─────────────────────────────────────────────────────────────────┤\n"
      "│   Min improvement threshold: {}                                 \n"
      "│   Thorough initialization: {:>8}                               │\n"
      "└─────────────────────────────────────────────────────────────────┘\n"
      "\n"
      "Data paths:\n"
      "  Station data:     {}\n"
      "  Duration matrix:  {}\n"
      "\n",
      // Config file
      config_path_,
      // Problem Definition
      num_of_stations_, num_of_clusters_, depot_latitude_, depot_longitude_,
      time_budget_, load_time_,
      // Model Parameters
      alpha_, gamma_,
      // Algorithm Parameters
      max_iteration_without_improvement_, GetDiversifyIterationNumber(),
      time_limit_, min_subpopulation_size_, offspring_number_in_one_generation_,
      n_elite_, n_close_,
      random_seed_ == 0 ? "auto (system time)" : std::to_string(random_seed_),
      // Cluster Constraints
      min_cluster_size_, max_cluster_size_,
      // Engineering - Speed
      first_improvement_ ? "First-Improvement [FAST]"
                         : "Exhaustive (run until no improvement)",
      enable_expensive_operators_ ? "enabled" : "disabled",
      max_ats_edges_ < 0 ? "unlimited" : std::to_string(max_ats_edges_),
      max_ats_evaluations_per_operator_ < 0
          ? "unlimited"
          : std::to_string(max_ats_evaluations_per_operator_),
      ats_single_pass_mode_ ? "single-pass (first marginals only)"
                            : "two-phase (with m-th marginals)",
      max_education_time_ < 0 ? "unlimited"
                              : fmt::format("{:.3f}s", max_education_time_),
      diversity_sample_size_ < 0 ? "exact"
                                 : std::to_string(diversity_sample_size_),
      // Parallelization
      enable_parallel_initialization_ ? "enabled" : "disabled",
      initialization_threads_ == 0 ? "auto"
                                   : std::to_string(initialization_threads_),
      // Convergence
      min_improvement_threshold_ <= 0
          ? "any improvement"
          : fmt::format("{:.2f}%", min_improvement_threshold_ * 100),
      thorough_initialization_ ? "enabled" : "disabled",
      // Paths
      station_data_path_, duration_matrix_path_);
}

bool Parameters::DetectTestMode() {
  // Method 2: Check if the current working directory contains "test"
  // (works when running from build/tests/)
  const std::string current_dir = std::filesystem::current_path().string();
  return current_dir.find("test") != std::string::npos;
}

std::string Parameters::ResolveProjectPath(const std::string& relative_path) {
  std::filesystem::path current = std::filesystem::current_path();

  while (current != current.root_path()) {
    if (std::filesystem::exists(current / "config") ||
        std::filesystem::exists(current / "CMakeLists.txt")) {
      return (current / relative_path).string();
    }
    current = current.parent_path();
  }

  // If not found, assume current directory is project root
  return relative_path;
}
