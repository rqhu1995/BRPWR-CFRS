#pragma once

#include "hgs/hgs_params.hpp"

#include <chrono>
#include <random>

// Runtime bag passed into the algorithm: BRPWR problem sizing, per-route
// time budget, RNG state, start timestamp, plus an embedded HgsParams for
// the HGS-specific tuning knobs. Fields populated once in api/main from
// SolverConfig; HgsParams::penaltyCapacity is mutated during the run.
class Params {
public:
    std::chrono::time_point<std::chrono::system_clock> startTime;
    std::mt19937 ran;

    int nbClients;
    int nbTrucks;
    int nbRepairers;
    int vehicleCapacity;
    int repairTime;
    int loadingTime;
    double routeTimeBudget;

    HgsParams hgs;

    Params(int nbClients, int nbTrucks, int nbRepairers, int vehicleCapacity,
           int repairTime, int loadingTime, double routeTimeBudget,
           HgsParams hgsParams);
};
