#pragma once

#include <optional>
#include <string>

struct InstanceConfig {
    int nbStns = 10;
    int nbInst = 1;
    // nullopt -> read brokenBike column from station_info file.
    // value   -> compute brokenBike as proportion * (target - usable).
    std::optional<double> brokenProportion = std::nullopt;
    // Parent directory containing per-instance subfolders like "10_1/", "200_1/".
    // No trailing slash required; ctor appends "/" internally.
    std::string instanceDir = "../Instances";
};

struct OperationsConfig {
    int nbTrucks = 1;
    int nbRepairers = 1;
    int vehicleCapacity = 25;
    int loadingTime = 60;
    int repairTime = 300;
    // nullopt -> size-based default via effectiveRouteTimeBudget().
    // value   -> explicit override (seconds).
    std::optional<double> routeTimeBudget = std::nullopt;
};

struct AlgorithmConfig {
    int mu = 25;
    int lambda = 40;
    int nbIterPenaltyManagement = 100;
    double targetFeasible = 0.2;
    int nbIterNoImp = 5000;
    double gaTimeLimit = 7200.0;
    int penaltyCapacity = 10;
    int itEDU = 40;
    // RNG seed. nullopt -> time-based seed (Paper 1 original behavior,
    // non-reproducible). set -> deterministic seed (required for smoke test
    // and parallel-worker reproducibility).
    std::optional<unsigned> seed = std::nullopt;
    // Init-phase scaling. Default 4 / false preserves Paper 1's HGSADC-SBC
    // behavior. For K = ceil(N/25) baseline runs at large N, set
    // initPopFactor = 1 and skipInitRepair = true to keep init time
    // tractable.
    int initPopFactor = 4;
    bool skipInitRepair = false;
};

inline double defaultRouteTimeBudgetForSize(int nbStns) {
    if (nbStns <= 15) return 7200.0;
    if (nbStns <= 30) return 10800.0;
    if (nbStns <= 120) return 14400.0;
    return 18000.0;
}

struct SolverConfig {
    InstanceConfig instance;
    OperationsConfig ops;
    AlgorithmConfig algo;

    bool isProportion() const { return instance.brokenProportion.has_value(); }

    double effectiveRouteTimeBudget() const {
        return ops.routeTimeBudget.value_or(defaultRouteTimeBudgetForSize(instance.nbStns));
    }
};
