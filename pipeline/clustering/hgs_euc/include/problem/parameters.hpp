#pragma once

#include <string>

class Parameters {
 public:
  void LoadFromFile(const std::string& config_path);
  void PrintConfig() const;

  const std::string& GetStationDataPath() const { return station_data_path_; }
  const std::string& GetDurationMatrixPath() const {
    return duration_matrix_path_;
  }
  int GetNumOfStations() const { return num_of_stations_; }
  int GetNumOfClusters() const { return num_of_clusters_; }
  double GetDepotLatitude() const { return depot_latitude_; }
  double GetDepotLongitude() const { return depot_longitude_; }
  int GetTimeBudget() const { return time_budget_; }
  double GetLoadTime() const { return load_time_; }
  double GetRepairTime() const { return repair_time_; }
  double GetRepairerTimeMultiplier() const { return repairer_time_multiplier_; }
  int GetVehicleCapacity() const { return vehicle_capacity_; }
  double GetAlpha() const { return alpha_; }
  double GetGamma() const { return gamma_; }
  int GetMaxIterationWithoutImprovement() const {
    return max_iteration_without_improvement_;
  }
  double GetTimeLimit() const { return time_limit_; }
  int GetMaxIteration() const { return max_iteration_; }
  int GetMinSubpopulationSize() const { return min_subpopulation_size_; }
  int GetOffspringNumberInOneGeneration() const {
    return offspring_number_in_one_generation_;
  }
  int GetNElite() const { return n_elite_; }
  int GetNClose() const { return n_close_; }
  int GetDiversifyIterationNumber() const {
    return static_cast<int>(0.4 * max_iteration_without_improvement_);
  }
  int GetRandomSeed() const { return random_seed_; }
  int GetMinClusterSize() const { return min_cluster_size_; }
  int GetMaxClusterSize() const { return max_cluster_size_; }
  bool GetFirstImprovement() const { return first_improvement_; }
  bool GetEnableExpensiveOperators() const { return enable_expensive_operators_; }
  int GetMaxSwapIterations() const { return max_swap_iterations_; }
  int GetMaxAtsEdges() const { return max_ats_edges_; }
  int GetMaxAtsEvaluationsPerOperator() const { return max_ats_evaluations_per_operator_; }
  bool GetAtsSinglePassMode() const { return ats_single_pass_mode_; }
  double GetMaxEducationTime() const { return max_education_time_; }
  int GetDiversitySampleSize() const { return diversity_sample_size_; }
  bool GetEnableParallelInitialization() const { return enable_parallel_initialization_; }
  int GetInitializationThreads() const { return initialization_threads_; }
  double GetMinImprovementThreshold() const { return min_improvement_threshold_; }
  bool GetThoroughInitialization() const { return thorough_initialization_; }
  bool GetEnableOperatorDebug() const { return enable_operator_debug_; }
  const std::string& GetConvergenceLogPath() const { return convergence_log_path_; }

  void SetStationDataPath(const std::string& v) { station_data_path_ = v; }
  void SetDurationMatrixPath(const std::string& v) { duration_matrix_path_ = v; }
  void SetNumOfStations(const int v) { num_of_stations_ = v; }
  void SetNumOfClusters(const int v) { num_of_clusters_ = v; }
  void SetTimeBudget(const int v) { time_budget_ = v; }
  void SetLoadTime(const double v) { load_time_ = v; }
  void SetRepairTime(const double v) { repair_time_ = v; }
  void SetRepairerTimeMultiplier(const double v) {
    repairer_time_multiplier_ = v;
  }
  void SetVehicleCapacity(const int v) { vehicle_capacity_ = v; }
  void SetAlpha(const double v) { alpha_ = v; }
  void SetGamma(const double v) { gamma_ = v; }
  void SetMaxIterationWithoutImprovement(const int v) { max_iteration_without_improvement_ = v; }
  void SetTimeLimit(const double v) { time_limit_ = v; }
  void SetMaxIteration(const int v) { max_iteration_ = v; }
  void SetMinSubpopulationSize(const int v) { min_subpopulation_size_ = v; }
  void SetOffspringNumberInOneGeneration(const int v) { offspring_number_in_one_generation_ = v; }
  void SetNElite(const int v) { n_elite_ = v; }
  void SetNClose(const int v) { n_close_ = v; }
  void SetRandomSeed(const int v) { random_seed_ = v; }
  void SetMinClusterSize(const int v) { min_cluster_size_ = v; }
  void SetMaxClusterSize(const int v) { max_cluster_size_ = v; }
  void SetFirstImprovement(const bool v) { first_improvement_ = v; }
  void SetEnableExpensiveOperators(const bool v) { enable_expensive_operators_ = v; }
  void SetMaxSwapIterations(const int v) { max_swap_iterations_ = v; }
  void SetMaxAtsEdges(const int v) { max_ats_edges_ = v; }
  void SetMaxAtsEvaluationsPerOperator(const int v) { max_ats_evaluations_per_operator_ = v; }
  void SetAtsSinglePassMode(const bool v) { ats_single_pass_mode_ = v; }
  void SetMaxEducationTime(const double v) { max_education_time_ = v; }
  void SetDiversitySampleSize(const int v) { diversity_sample_size_ = v; }
  void SetEnableParallelInitialization(const bool v) { enable_parallel_initialization_ = v; }
  void SetInitializationThreads(const int v) { initialization_threads_ = v; }
  void SetMinImprovementThreshold(const double v) { min_improvement_threshold_ = v; }
  void SetThoroughInitialization(const bool v) { thorough_initialization_ = v; }
  void SetEnableOperatorDebug(const bool v) { enable_operator_debug_ = v; }
  void SetConvergenceLogPath(const std::string& v) { convergence_log_path_ = v; }

 private:
  static bool DetectTestMode();
  static std::string ResolveProjectPath(const std::string& relative_path);
  bool is_test_executable_ = false;

  // All time values are in SECONDS after Tier B-0 unification (2026-04-23).
  // Previously Paper 2 used minutes; HDF5 instance files carry seconds in
  // /time_matrix (@units_time="seconds") and config defaults match.

  std::string station_data_path_ = "../data/station.h5";
  std::string duration_matrix_path_ = "../data/duration_matrix.h5";
  int num_of_stations_ = 10;
  int num_of_clusters_ = 10;
  double depot_latitude_ = 40.746589;
  double depot_longitude_ = -73.943400;
  int time_budget_ = 7200;                   // seconds (= 120 minutes)
  double load_time_ = 60.0;                  // seconds (= 1 minute per bike)
  double repair_time_ = 300.0;               // seconds (MILP default)
  double repairer_time_multiplier_ = 1.68;   // repairer travel time = truck × 1.68
  int vehicle_capacity_ = 20;
  double alpha_ = 0.5;
  double gamma_ = 1.0;
  int max_iteration_without_improvement_ = 500;
  double time_limit_ = 14400;
  int max_iteration_ = 5000;
  int min_subpopulation_size_ = 25;
  int offspring_number_in_one_generation_ = 40;
  int n_elite_ = 5;
  int n_close_ = 5;
  int random_seed_ = 0;
  int min_cluster_size_ = 10;
  int max_cluster_size_ = 50;
  bool first_improvement_ = true;
  bool enable_expensive_operators_ = true;
  int max_swap_iterations_ = -1;
  int max_ats_edges_ = -1;
  int max_ats_evaluations_per_operator_ = -1;
  bool ats_single_pass_mode_ = false;
  double max_education_time_ = -1.0;
  int diversity_sample_size_ = -1;
  bool enable_parallel_initialization_ = true;
  int initialization_threads_ = 0;
  double min_improvement_threshold_ = 0.0;
  bool thorough_initialization_ = false;
  bool enable_operator_debug_ = false;
  std::string convergence_log_path_ = "hgs_convergence.csv";
  std::string config_path_;
};
