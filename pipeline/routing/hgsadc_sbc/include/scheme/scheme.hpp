#pragma once

#include "core/alias.hpp"
#include "core/reposition_scheme.hpp"
#include "problem/instance.hpp"
#include "problem/params.hpp"

#include <unordered_set>
#include <utility>
#include <vector>

// ============================================================================
// Scheme construction for the BRPWR-HGSADC-SBC algorithm.
//
// Given a route (sequence of station IDs), these functions decide how much
// to load/unload/repair at each station, producing a vector of
// RepositionSchemeTruck / RepositionSchemeRepairer nodes ready for evaluation.
// ============================================================================

// --- Top-level scheme builders -----------------------------------------------

std::vector<TruckSchemePtr> assignTruckScheme(Params &param, std::vector<int> &route,
    std::vector<int> &curUsable, std::vector<int> &curBroken, Instance &instance);

std::vector<RepairerSchemePtr> assignRepairerScheme(Params &params, std::vector<int> &route,
    std::vector<int> &curUsable, std::vector<int> &curBroken, Instance &instance);

std::vector<TruckSchemePtr> greedyAssignment(Params &param, std::vector<int> &route,
    std::vector<int> &curUsable, std::vector<int> &curBroken, std::vector<double> &maxOpTime,
    int &prevDepot, int &truckUsable, int &truckBroken,
    UnsatList &unsatLdStationU, UnsatList &unsatLdStationB, UnsatList &unSatUldStationU,
    std::vector<std::pair<int, double>> &idxExtraTime, Instance &instance);

// --- Time-budget allocation --------------------------------------------------

std::pair<std::vector<double>, std::vector<double>> getMaxOpTime(Params &param,
    const std::vector<int> &curUsable, const std::vector<int> &curBroken,
    std::vector<int> &route, bool isRepairer, Instance &instance);

double routeAdjustment(Params &param, std::vector<int> &route,
    std::vector<double> &priorityVector, bool isRepairer, Instance &instance);

// --- Truck loading/unloading decision helpers --------------------------------

int adjustDepotLoading(Params &params, const int &demandDeviation, int curStation,
    std::vector<TruckSchemePtr> &rSchemeVec, int prevDepot, double curStationPriority,
    double &maxOpTime, UnsatList &unSatLdStation);

std::pair<int, int> assignLoadingQuantities(std::vector<int> &curUsable,
    std::vector<int> &curBroken, std::vector<double> &maxOpTime,
    int &curStation, int &schemeIdx, int &truckUsable, int &truckBroken, Params &params,
    UnsatList &unSatLdStationU, UnsatList &unSatLdStationB, Instance &instance);

std::pair<int, int> assignUnloadingQuantities(std::vector<int> &curUsable,
    std::vector<int> &curBroken, std::vector<double> &maxOpTime,
    int &curStation, int &truckUsable, int &truckBroken, Params &params,
    std::vector<TruckSchemePtr> &rSchemeVec, int &prevDepot,
    UnsatList &unSatLdStationU, UnsatList &unSatLdStationB, UnsatList &unSatUldStationU,
    std::vector<std::pair<int, double>> &uldExtraTime, Instance &instance);

int loadBroken(const int &curStation, const int &truckUsable, const int &idx,
    std::vector<int> &curUsable, std::vector<int> &curBroken, std::vector<double> &maxOpTime,
    int &truckBroken, Params &params, UnsatList &unSatLdStationB, Instance &instance);

int loadUsable(const int &curStation, const int &schemeIdx, const int &truckBroken,
    UnsatList &unSatLdStationU, std::vector<int> &curUsable, std::vector<int> &curBroken,
    std::vector<double> &maxOpTime, int &truckUsable, Params &params, Instance &instance);

int unloadUsable(const int &curStation, const int &prevDepot,
    UnsatList &unSatLdStationU, UnsatList &unSatUldStationU,
    std::vector<std::pair<int, double>> &uldExtraTime, int stationResidualCapacity,
    std::vector<int> &curUsable, std::vector<int> &curBroken, std::vector<double> &maxOpTime,
    int &truckUsable, Params &params, std::vector<TruckSchemePtr> &rSchemeVec, Instance &instance);

void suppLoadBroken(const std::vector<int> &curUsable, std::vector<int> &curBroken,
    std::vector<double> &maxOpTime, const int &curStation, const int &truckUsable,
    int &truckBroken, Params &params, const std::vector<TruckSchemePtr> &rSchemeVec,
    UnsatList &unSatLdStationB, int &brokenLoad, Instance &instance);

// --- Post-assignment amendments ----------------------------------------------

void truckSchemeAmendment(Params &params, std::vector<TruckSchemePtr> &rSchemeVec,
    std::vector<int> &curUsable, std::vector<int> &curBroken, Instance &instance);

void repairerSchemeAmendment(Params &params, std::vector<RepairerSchemePtr> &rSchemeVec,
    std::vector<int> &curUsable, std::vector<int> &curBroken,
    std::unordered_set<int> &truckStationSet, Instance &instance);

// --- Unsatisfied-station list maintenance ------------------------------------

// Merge mode for an unsatisfied-station record when the station already exists
// in the list: Accumulate adds to the existing surplus, Overwrite replaces it.
enum class UnsatMergeMode { Accumulate, Overwrite };

void unSatUpdate(UnsatList &unSatStation, const int &curStation, const int &idx,
    const int &surplus, const double &priority,
    UnsatMergeMode mode = UnsatMergeMode::Accumulate);

void extraUpdate(std::vector<std::pair<int, double>> &idxExtraTime,
    const int &curStation, const double &extraTime);
