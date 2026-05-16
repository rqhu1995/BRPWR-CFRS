// Python bindings for paper3 HGS-EUC (Stage A clustering) library (Tier C-0).
//
// Exposes:
//   - Parameters (mutable config, ~40 settable fields)
//   - Cluster / Solution (read-only result structures)
//   - ClusteringResult (Solution + objective + iterations + elapsed_sec)
//   - solve_clustering(params) -> ClusteringResult
//
// Exception mapping: std::exception -> Python RuntimeError (default pybind11).

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <string>

#include "api/hgs_euc.hpp"
#include "core/cluster.hpp"
#include "core/solution.hpp"
#include "problem/parameters.hpp"

namespace py = pybind11;
using brpclust::api::ClusteringResult;
using brpclust::api::SolveClustering;
using brpclust::core::Cluster;
using brpclust::core::Solution;

PYBIND11_MODULE(_hgs_euc, m) {
  m.doc() = "Python bindings for paper3 HGS-EUC clustering library (Stage A)";

  // ---- Parameters ----

  py::class_<Parameters>(m, "Parameters")
      .def(py::init<>())
      .def("load_from_file", &Parameters::LoadFromFile,
           py::arg("config_path"),
           "Load config from INI file (paths / numeric settings).")
      .def("print_config", &Parameters::PrintConfig)

      // Paths & problem shape
      .def_property("station_data_path",
                    &Parameters::GetStationDataPath,
                    &Parameters::SetStationDataPath)
      .def_property("duration_matrix_path",
                    &Parameters::GetDurationMatrixPath,
                    &Parameters::SetDurationMatrixPath)
      .def_property("num_of_stations",
                    &Parameters::GetNumOfStations,
                    &Parameters::SetNumOfStations)
      .def_property("num_of_clusters",
                    &Parameters::GetNumOfClusters,
                    &Parameters::SetNumOfClusters)

      // Model parameters
      .def_property("alpha", &Parameters::GetAlpha, &Parameters::SetAlpha)
      .def_property("gamma", &Parameters::GetGamma, &Parameters::SetGamma)
      .def_property("time_budget",
                    &Parameters::GetTimeBudget,
                    &Parameters::SetTimeBudget)
      .def_property("load_time",
                    &Parameters::GetLoadTime, &Parameters::SetLoadTime)
      .def_property("repair_time",
                    &Parameters::GetRepairTime, &Parameters::SetRepairTime)
      .def_property("repairer_time_multiplier",
                    &Parameters::GetRepairerTimeMultiplier,
                    &Parameters::SetRepairerTimeMultiplier)
      .def_property("vehicle_capacity",
                    &Parameters::GetVehicleCapacity,
                    &Parameters::SetVehicleCapacity)

      // HGS algorithm parameters
      .def_property("random_seed",
                    &Parameters::GetRandomSeed, &Parameters::SetRandomSeed)
      .def_property("max_iteration",
                    &Parameters::GetMaxIteration, &Parameters::SetMaxIteration)
      .def_property("max_iteration_without_improvement",
                    &Parameters::GetMaxIterationWithoutImprovement,
                    &Parameters::SetMaxIterationWithoutImprovement)
      .def_property("time_limit",
                    &Parameters::GetTimeLimit, &Parameters::SetTimeLimit)
      .def_property("min_subpopulation_size",
                    &Parameters::GetMinSubpopulationSize,
                    &Parameters::SetMinSubpopulationSize)
      .def_property("offspring_number_in_one_generation",
                    &Parameters::GetOffspringNumberInOneGeneration,
                    &Parameters::SetOffspringNumberInOneGeneration)
      .def_property("n_elite", &Parameters::GetNElite, &Parameters::SetNElite)
      .def_property("n_close", &Parameters::GetNClose, &Parameters::SetNClose)

      // Cluster constraints
      .def_property("min_cluster_size",
                    &Parameters::GetMinClusterSize,
                    &Parameters::SetMinClusterSize)
      .def_property("max_cluster_size",
                    &Parameters::GetMaxClusterSize,
                    &Parameters::SetMaxClusterSize)

      // Engineering knobs
      .def_property("first_improvement",
                    &Parameters::GetFirstImprovement,
                    &Parameters::SetFirstImprovement)
      .def_property("max_ats_edges",
                    &Parameters::GetMaxAtsEdges, &Parameters::SetMaxAtsEdges)
      .def_property("max_ats_evaluations_per_operator",
                    &Parameters::GetMaxAtsEvaluationsPerOperator,
                    &Parameters::SetMaxAtsEvaluationsPerOperator)
      .def_property("max_swap_iterations",
                    &Parameters::GetMaxSwapIterations,
                    &Parameters::SetMaxSwapIterations)
      .def_property("max_education_time",
                    &Parameters::GetMaxEducationTime,
                    &Parameters::SetMaxEducationTime)
      .def_property("ats_single_pass_mode",
                    &Parameters::GetAtsSinglePassMode,
                    &Parameters::SetAtsSinglePassMode)
      .def_property("diversity_sample_size",
                    &Parameters::GetDiversitySampleSize,
                    &Parameters::SetDiversitySampleSize)

      .def_property("convergence_log_path",
                    &Parameters::GetConvergenceLogPath,
                    &Parameters::SetConvergenceLogPath);

  // ---- Cluster / Solution (read-only result structures) ----

  py::class_<Cluster>(m, "Cluster")
      .def_readonly("medoid_id", &Cluster::medoid_id)
      .def_readonly("station_ids", &Cluster::station_ids);

  py::class_<Solution>(m, "Solution")
      .def_readonly("clusters", &Solution::clusters);

  // ---- ClusteringResult ----

  py::class_<ClusteringResult>(m, "ClusteringResult")
      .def_readonly("solution", &ClusteringResult::solution)
      .def_readonly("objective", &ClusteringResult::objective)
      .def_readonly("iterations", &ClusteringResult::iterations)
      .def_readonly("elapsed_sec", &ClusteringResult::elapsed_sec);

  // ---- Main entry point ----

  m.def("solve_clustering", &SolveClustering, py::arg("params"),
        "Run HGS-EUC on station + duration data referenced in `params` "
        "(GetStationDataPath / GetDurationMatrixPath). Returns the best "
        "ClusteringResult.");
}
