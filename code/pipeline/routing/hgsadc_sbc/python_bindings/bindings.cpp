// Python bindings for paper3 HGSADC-SBC library (Tier B-1).
//
// Exposes:
//   - Config structs (InstanceConfig, OperationsConfig, AlgorithmConfig, SolverConfig)
//   - Instance (file-based ctor reads HDF5; in-memory ctor takes numpy arrays)
//   - Individual (result of Solve)
//   - solve(instance, cfg) -> Individual
//
// Exception mapping: std::exception -> Python RuntimeError (default pybind11
// behavior is already this, so no custom translator is needed).

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <optional>
#include <string>
#include <vector>

#include "api/hgsadc_sbc.hpp"
#include "config/solver_config.hpp"
#include "core/individual.hpp"
#include "core/station.hpp"
#include "problem/instance.hpp"

namespace py = pybind11;


PYBIND11_MODULE(_hgsadc_sbc, m) {
    m.doc() = "Python bindings for paper3 HGSADC-SBC library";

    // ---- Config structs ----

    py::class_<InstanceConfig>(m, "InstanceConfig")
        .def(py::init<>())
        .def_readwrite("nb_stns", &InstanceConfig::nbStns)
        .def_readwrite("nb_inst", &InstanceConfig::nbInst)
        .def_readwrite("broken_proportion", &InstanceConfig::brokenProportion)
        .def_readwrite("instance_dir", &InstanceConfig::instanceDir);

    py::class_<OperationsConfig>(m, "OperationsConfig")
        .def(py::init<>())
        .def_readwrite("nb_trucks", &OperationsConfig::nbTrucks)
        .def_readwrite("nb_repairers", &OperationsConfig::nbRepairers)
        .def_readwrite("vehicle_capacity", &OperationsConfig::vehicleCapacity)
        .def_readwrite("loading_time", &OperationsConfig::loadingTime)
        .def_readwrite("repair_time", &OperationsConfig::repairTime)
        .def_readwrite("route_time_budget", &OperationsConfig::routeTimeBudget);

    py::class_<AlgorithmConfig>(m, "AlgorithmConfig")
        .def(py::init<>())
        .def_readwrite("mu", &AlgorithmConfig::mu)
        .def_readwrite("lambda_", &AlgorithmConfig::lambda)
        .def_readwrite("nb_iter_penalty_management",
                       &AlgorithmConfig::nbIterPenaltyManagement)
        .def_readwrite("target_feasible", &AlgorithmConfig::targetFeasible)
        .def_readwrite("nb_iter_no_imp", &AlgorithmConfig::nbIterNoImp)
        .def_readwrite("ga_time_limit", &AlgorithmConfig::gaTimeLimit)
        .def_readwrite("penalty_capacity", &AlgorithmConfig::penaltyCapacity)
        .def_readwrite("it_edu", &AlgorithmConfig::itEDU)
        .def_readwrite("seed", &AlgorithmConfig::seed)
        .def_readwrite("init_pop_factor", &AlgorithmConfig::initPopFactor)
        .def_readwrite("skip_init_repair", &AlgorithmConfig::skipInitRepair);

    py::class_<SolverConfig>(m, "SolverConfig")
        .def(py::init<>())
        .def_readwrite("instance", &SolverConfig::instance)
        .def_readwrite("ops", &SolverConfig::ops)
        .def_readwrite("algo", &SolverConfig::algo)
        .def("is_proportion", &SolverConfig::isProportion)
        .def("effective_route_time_budget",
             &SolverConfig::effectiveRouteTimeBudget);

    // ---- Station ----

    py::class_<Station>(m, "Station")
        .def(py::init<int, int, int, int, int>(),
             py::arg("id"), py::arg("usable_bike"), py::arg("broken_bike"),
             py::arg("target_usable"), py::arg("capacity"))
        .def_readwrite("id", &Station::id)
        .def_readwrite("usable_bike", &Station::usableBike)
        .def_readwrite("broken_bike", &Station::brokenBike)
        .def_readwrite("target_usable", &Station::targetUsable)
        .def_readwrite("capacity", &Station::capacity);

    // ---- Instance ----

    py::class_<Instance>(m, "Instance")
        .def(py::init<int, const std::string &,
                      std::optional<double>, const std::string &>(),
             py::arg("nb_client"), py::arg("inst_no"),
             py::arg("broken_proportion"), py::arg("instance_dir"),
             "File-based ctor: reads <instance_dir>/<nb_client>_<inst_no>.h5")
        .def(py::init<int, std::optional<double>,
                      std::vector<std::vector<double>>,
                      std::vector<Station>,
                      std::vector<std::vector<std::vector<double>>>,
                      std::vector<std::vector<std::vector<double>>>,
                      std::vector<std::vector<std::vector<double>>>>(),
             py::arg("nb_client"), py::arg("broken_proportion"),
             py::arg("dist_mtx"), py::arg("network_info"),
             py::arg("dissat_table"), py::arg("priority_table"),
             py::arg("priority_table_r"),
             "In-memory ctor: all data passed directly as nested vectors")
        .def_readonly("nb_clients", &Instance::nbClients)
        .def_readonly("proportion_ratio", &Instance::proportionRatio)
        .def_readonly("is_proportion", &Instance::isProportion)
        .def_readonly("dist_mtx", &Instance::dist_mtx)
        .def_readonly("network_info", &Instance::networkInfo);

    // ---- Individual eval output ----

    py::class_<EvalIndiv>(m, "EvalIndiv")
        .def_readonly("capacity_excess", &EvalIndiv::capacityExcess)
        .def_readonly("is_feasible", &EvalIndiv::isFeasible)
        .def_readonly("dissat", &EvalIndiv::dissat)
        .def_readonly("emission", &EvalIndiv::emission)
        .def_readonly("obj_val", &EvalIndiv::objVal)
        .def_readonly("route_truck", &EvalIndiv::routeTruck)
        .def_readonly("route_repairer", &EvalIndiv::routeRepairer)
        .def_readonly("operation_time_truck", &EvalIndiv::operationTimeTruck)
        .def_readonly("operation_time_repairer",
                      &EvalIndiv::operationTimeRepairer)
        .def_readonly("dissatisfactions", &EvalIndiv::dissatisfactions);

    py::class_<Individual>(m, "Individual")
        .def_readonly("eval", &Individual::eval)
        .def_readonly("chrom_truck", &Individual::chromTruck)
        .def_readonly("chrom_repairer", &Individual::chromRepairer);

    // ---- Main entry point ----

    m.def("solve", &Solve, py::arg("instance"), py::arg("cfg"),
          "Run HGSADC-SBC on the given Instance with the given SolverConfig. "
          "Returns the best Individual.");
}
