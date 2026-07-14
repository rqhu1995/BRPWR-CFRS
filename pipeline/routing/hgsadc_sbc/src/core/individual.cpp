#include "core/individual.hpp"

#include "core/constants.hpp"
#include "core/reposition_scheme.hpp"
#include "scheme/scheme.hpp"
#include "utils/time_helper.hpp"
#include "utils/utils.hpp"
#include <algorithm>
#include <chrono>
#include <unordered_set>

namespace {

bool hgsTimeExpired(const Params &params) {
    return params.hgs.gaTimeLimit > 0
           && std::chrono::duration<double>(
                  std::chrono::high_resolution_clock::now() - params.startTime)
                    .count()
                  >= params.hgs.gaTimeLimit;
}

void resetRoutesToDepot(std::vector<std::vector<int>> &routes) {
    for (auto &route : routes) {
        route.clear();
        route.push_back(0);
        route.push_back(0);
    }
}

} // namespace

Individual::Individual() = default;

/**
 * Constructor of the Individual class when there is no routes
 * @param params
 */
Individual::Individual(Params &params, Instance &instance) :
    chromRepairer(std::vector<std::vector<int>>(params.nbRepairers)),
    chromTruck(std::vector<std::vector<int>>(params.nbTrucks)) {
    // the initial inventory is assigned first
    std::vector<int> curUsable(params.nbClients + 1);
    std::vector<int> curBroken(params.nbClients + 1);

    for (int i = 1; i <= params.nbClients; i++) {
        curUsable[i] = instance.networkInfo[i].usableBike;
        curBroken[i] = instance.networkInfo[i].brokenBike;
    }
    // initialize the routes for repairers and trucks
    repairerRouteInit(params, chromRepairer, curUsable, curBroken, instance);
    truckRouteInit(params, chromTruck, curUsable, curBroken, instance);
    if (hgsTimeExpired(params)) {
        resetRoutesToDepot(chromRepairer);
        resetRoutesToDepot(chromTruck);
    }
    // initialize the individual
    buildIndividual(params, curUsable, curBroken, instance);
}

/**
 * Constructor of the Individual class when the routes are given
 * @param params
 * @param chromRepairer
 * @param chromTruck
 */
Individual::Individual(Params &params, Instance &instance, const std::vector<std::vector<int>> &repairerRoutes,
    const std::vector<std::vector<int>> &truckRoutes) : chromRepairer(repairerRoutes), chromTruck(truckRoutes) {
    if (hgsTimeExpired(params)) {
        resetRoutesToDepot(chromRepairer);
        resetRoutesToDepot(chromTruck);
    } else {
        // remove the intermediate 0 in chromRepairer (i.e., remove 0 in chromRepairer except
        // for the first and the end)
        for (auto &chrom : chromRepairer) {
            if (chrom.size() > 2)
                chrom.erase(
                    std::remove_if(chrom.begin() + 1, chrom.end() - 1, [](int i) { return i == 0; }), chrom.end() - 1);
        }
    }

    std::vector<int> curUsable(params.nbClients + 1);
    std::vector<int> curBroken(params.nbClients + 1);
    buildIndividual(params, curUsable, curBroken, instance);
}

void Individual::buildIndividual(
    Params &params, std::vector<int> &curUsable, std::vector<int> &curBroken, Instance &instance) {
    if (hgsTimeExpired(params)) {
        resetRoutesToDepot(chromRepairer);
        resetRoutesToDepot(chromTruck);
    } else {
        combineTheConsecutiveDuplicateNode(chromRepairer, true);
        combineTheConsecutiveDuplicateNode(chromTruck, false);
    }
    for (int i = 1; i <= params.nbClients; i++) {
        curUsable[i] = instance.networkInfo[i].usableBike;
        curBroken[i] = instance.networkInfo[i].brokenBike;
    }
    if (hgsTimeExpired(params)) {
        resetRoutesToDepot(chromRepairer);
        resetRoutesToDepot(chromTruck);
    }

    greedyAssignmentForRepairer(params, curUsable, curBroken, chromRepairer, instance);
    greedyAssignmentForTrucks(params, curUsable, curBroken, chromTruck, instance);

    // get the station id set appeared in truckSchemeVector
    std::unordered_set<int> rpmStationSet;
    // get the station id set appeared in truckSchemeVector
    for (auto &repairerScheme : repositionSchemeVectorRepairer) {
        for (auto &stationRepairScheme : repairerScheme) { rpmStationSet.insert(stationRepairScheme->station); }
    }

    for (int i = 0; i < params.nbTrucks; i++) {
        truckSchemeAmendment(params, repositionSchemeVectorTruck[i], curUsable, curBroken, instance);
    }

    for (int i = 0; i < params.nbRepairers; i++) {
        repairerSchemeAmendment(
            params, repositionSchemeVectorRepairer[i], curUsable, curBroken, rpmStationSet, instance);
    }

    // make sure each route in chromRepairer and chromTruck starts from depot and ends at depot
    for (auto &chrom : chromRepairer) {
        if (chrom[0] != 0) { chrom.insert(chrom.begin(), 0); }
        if (chrom[chrom.size() - 1] != 0) { chrom.push_back(0); }
    }

    for (auto &chrom : chromTruck) {
        if (chrom[0] != 0) { chrom.insert(chrom.begin(), 0); }
        if (chrom[chrom.size() - 1] != 0) { chrom.push_back(0); }
    }

    feasibilityCheckOfSolution(params, instance);
    solutionEvaluation(params);
}

void Individual::repairerRouteInit(Params &params, std::vector<std::vector<int>> &repairerVector, std::vector<int> &curUsable,
    std::vector<int> &curBroken, Instance &instance) {
    // the unVisited list is initialized as the set of all the stations from 1 to
    // nbClients
    std::unordered_set<int> unVisited = {};
    for (int i = 1; i <= params.nbClients; i++) { unVisited.insert(i); }
    for (int i = 0; i < params.nbRepairers && !hgsTimeExpired(params); i++) {
        repairerVector[i].push_back(0);
        int curStation = 0;
        double remainingTime = params.routeTimeBudget;
        while (remainingTime > 0 && !unVisited.empty() && !hgsTimeExpired(params)) {
            // randomly pick up one station from the unvisited station
            std::unordered_set<int> stationCandidates = unVisited;
            int nextStation
                = *std::next(stationCandidates.begin(), static_cast<int>(params.ran() % stationCandidates.size()));
            double timeToNextStation = instance.dist_mtx[curStation][nextStation] * REPAIRER_SPEED_FACTOR;
            double timeToDepot = instance.dist_mtx[nextStation][0] * REPAIRER_SPEED_FACTOR;
            double timeLeftForRepair = remainingTime - timeToNextStation - timeToDepot;
            // if the next station is already visited, we need to randomly pick up
            // another station stationCandidates is initialized as the unvisited stations
            while (timeLeftForRepair < params.repairTime && !stationCandidates.empty()
                   && !hgsTimeExpired(params)) {
                // randomly pick up one station from the stationCandidates
                nextStation
                    = *std::next(stationCandidates.begin(), static_cast<int>(params.ran() % stationCandidates.size()));
                stationCandidates.erase(nextStation);
                timeToNextStation = instance.dist_mtx[curStation][nextStation] * REPAIRER_SPEED_FACTOR;
                timeToDepot = instance.dist_mtx[nextStation][0] * REPAIRER_SPEED_FACTOR;
                timeLeftForRepair = remainingTime - timeToNextStation - timeToDepot;
            }
            // if the loop exit with stationCandidates not empty, we find a station to
            // repair
            if (!stationCandidates.empty()) {
                remainingTime -= timeToNextStation;
                remainingTime -= timeToDepot;
                int repairQuantity = std::min(
                    instance.networkInfo[nextStation].brokenBike, TimeHelper::maxRepairQByTime(params, remainingTime));
                remainingTime -= instance.dist_mtx[curStation][nextStation] + params.repairTime * repairQuantity;
                curBroken[nextStation] -= repairQuantity;
                curUsable[nextStation] += repairQuantity;
                // update the current station
                curStation = nextStation;
                repairerVector[i].push_back(nextStation);
                // update the visited list
                unVisited.erase(nextStation);
                remainingTime += timeToDepot;
            } else {
                repairerVector[i].push_back(0);
                break;
            }
        }
    }
}

void Individual::truckRouteInit(Params &params, std::vector<std::vector<int>> &truckVector, std::vector<int> &curUsable,
    std::vector<int> &curBroken, Instance &instance) {
    for (int i = 0; i < params.nbTrucks && !hgsTimeExpired(params); i++) {
        int truckUsablePrev = 0;
        int truckBrokenPrev = 0;
        // the reachable list should be able to store the station obj, the gain/cost
        // ratio, and the number of bikes to repair
        std::vector<ReachableListCandidateTruck> reachableList;
        int curStation = 0;
        double remainingTime = params.routeTimeBudget;
        while (remainingTime > 0 && !hgsTimeExpired(params)) {
            double remainingTimeBak = remainingTime;
            int truckUsablePrevBak = truckUsablePrev;
            int truckBrokenPrevBak = truckBrokenPrev;
            for (int j = 1; j <= params.nbClients && !hgsTimeExpired(params); j++) {
                if (j == curStation) { continue; }
                remainingTime -= instance.dist_mtx[curStation][j];
                remainingTime -= instance.dist_mtx[j][0];
                // check the status of the station
                if (curUsable[j] <= instance.networkInfo[j].targetUsable) {
                    int maxDeliveryQuantityU;
                    int maxCollectionQuantityB = 0;
                    if (remainingTime > 0) {
                        maxDeliveryQuantityU
                            = std::min(instance.networkInfo[j].targetUsable - curUsable[j], truckUsablePrev);
                        remainingTime -= maxDeliveryQuantityU * params.loadingTime;
                        truckUsablePrev -= maxDeliveryQuantityU;
                        if (remainingTime >= 2 * params.loadingTime) {
                            maxCollectionQuantityB = std::min(
                                std::min(curBroken[j], params.vehicleCapacity - truckUsablePrev - truckBrokenPrev),
                                static_cast<int>(std::floor(remainingTime / params.loadingTime / 2)));
                        }
                        if (maxDeliveryQuantityU + maxCollectionQuantityB > 0) {
                            ReachableListCandidateTruck candidate;
                            candidate.station = j;
                            candidate.deliveryQuantityU = maxDeliveryQuantityU;
                            candidate.collectionQuantityB = maxCollectionQuantityB;
                            reachableList.push_back(candidate);
                        }
                    }
                } else {
                    // the station is in surplus of bikes and needs to collect bikes
                    int maxCollectionQuantityU;
                    int maxCollectionQuantityB = 0;
                    if (remainingTime > 0) {
                        maxCollectionQuantityU
                            = std::min(std::min(curUsable[j] - instance.networkInfo[j].targetUsable,
                                           params.vehicleCapacity - truckUsablePrev - truckBrokenPrev),
                                static_cast<int>(std::floor(remainingTime / params.loadingTime / 2)));
                        remainingTime -= 2 * maxCollectionQuantityU * params.loadingTime;
                        truckUsablePrev += maxCollectionQuantityU;
                        if (remainingTime >= 2 * params.loadingTime) {
                            maxCollectionQuantityB = std::min(
                                std::min(curBroken[j], params.vehicleCapacity - truckUsablePrev - truckBrokenPrev),
                                static_cast<int>(std::floor(remainingTime / params.loadingTime / 2)));
                        }
                        if (maxCollectionQuantityU + maxCollectionQuantityB > 0) {
                            ReachableListCandidateTruck candidate;
                            candidate.station = j;
                            candidate.collectionQuantityU = maxCollectionQuantityU;
                            candidate.collectionQuantityB = maxCollectionQuantityB;
                            reachableList.push_back(candidate);
                        }
                    }
                }
                remainingTime = remainingTimeBak;
                truckUsablePrev = truckUsablePrevBak;
                truckBrokenPrev = truckBrokenPrevBak;
            }

            if (hgsTimeExpired(params)) {
                break;
            }

            if (reachableList.empty()) {
                if (remainingTime > 0 && curStation != 0) {
                    remainingTime -= instance.dist_mtx[curStation][0];
                    truckBrokenPrev = 0;
                    truckUsablePrev = 0;
                    truckVector[i].push_back(0);
                    curStation = 0;
                } else {
                    break;
                }
            }

            // If the reachableList is empty, and we still have remaining time, we are
            // sure to go back to depot
            else {
                int selectedStationIdx;
                if (reachableList.size() > 2) {
                    selectedStationIdx = static_cast<int>(params.ran() % reachableList.size());
                } else {
                    selectedStationIdx = 0;
                }
                int selectedStation = reachableList[selectedStationIdx].station;
                int deliveryQuantityU = reachableList[selectedStationIdx].deliveryQuantityU;
                int collectionQuantityU = reachableList[selectedStationIdx].collectionQuantityU;
                int collectionQuantityB = reachableList[selectedStationIdx].collectionQuantityB;
                // add the selected station to the route
                truckVector[i].push_back(selectedStation);
                remainingTime -= instance.dist_mtx[curStation][selectedStation]
                                 + params.loadingTime * (collectionQuantityU + collectionQuantityB);
                // update the inventories of usable and broken bikes
                curUsable[selectedStation] += deliveryQuantityU - collectionQuantityU;
                curBroken[selectedStation] -= collectionQuantityB;
                truckBrokenPrev += collectionQuantityB;
                truckUsablePrev += collectionQuantityU - deliveryQuantityU;
                // update the current station
                curStation = selectedStation;
                reachableList.clear();
            }
        }
        // if truckVector is not started with depot, insert depot at the beginning,
        // and if truckVector is not ended with depot, insert depot at the end
        if (truckVector[i].empty()) {
            truckVector[i].push_back(0);
            truckVector[i].push_back(0);
        } else {
            if (truckVector[i][0] != 0) { truckVector[i].insert(truckVector[i].begin(), 0); }
            if (truckVector[i][truckVector[i].size() - 1] != 0) { truckVector[i].push_back(0); }
        }
    }
}

void Individual::greedyAssignmentForTrucks(Params &params, std::vector<int> &curUsable, std::vector<int> &curBroken,
    std::vector<std::vector<int>> &truckVector, Instance &instance) {
    std::vector<std::vector<TruckSchemePtr>> repositionSchemeOverallVector;
    // backup the current inventory
    std::vector<int> curUsableBak = curUsable;
    std::vector<int> curBrokenBak = curBroken;
    for (int i = 0; i < params.nbTrucks; i++) {
        std::vector<TruckSchemePtr> newScheme = assignTruckScheme(params, truckVector[i], curUsable, curBroken, instance);
        fixZeroLoading(curUsableBak, curBrokenBak, params, curUsable, curBroken, truckVector[i], instance, newScheme);
        repositionSchemeVectorTruck.push_back(newScheme);
    }
}
void Individual::fixZeroLoading(std::vector<int> &curUsableBak, std::vector<int> &curBrokenBak, Params &params,
    std::vector<int> &curUsable, std::vector<int> &curBroken, std::vector<int> &truckVector, Instance &instance,
    std::vector<TruckSchemePtr> &newScheme) {
    // Guard: the range [begin()+1, end()-1) requires size >= 2. When there are
    // fewer than two entries (e.g. only depot bookends or an empty scheme) there
    // is nothing to filter. Without this guard, find_if walks past end() and
    // triggers a heap-buffer-overflow (caught by AddressSanitizer).
    if (newScheme.size() < 2) { return; }
    // Use find_if to determine if there is any element with all quantities zero
    auto zeroLoadingIt = std::find_if(newScheme.begin() + 1, newScheme.end() - 1, [](const TruckSchemePtr scheme) {
        return scheme->loadingQuantityU == 0 && scheme->loadingQuantityB == 0 &&
               scheme->unloadingQuantityU == 0 && scheme->unloadingQuantityB == 0;
    });

    if (zeroLoadingIt != newScheme.end() - 1) {
        // Use remove_if to filter out elements with all quantities zero and copy the rest to truckVector[i]
        truckVector = {0}; // Initialize with 0
        for (auto it = newScheme.begin() + 1; it != newScheme.end() - 1; ++it) {
            if (!((*it)->loadingQuantityU == 0 && (*it)->loadingQuantityB == 0 &&
                    (*it)->unloadingQuantityU == 0 && (*it)->unloadingQuantityB == 0)) {
                truckVector.push_back((*it)->station);
            }
        }
        truckVector.push_back(0);
            curUsable = curUsableBak;
            curBroken = curBrokenBak;
            newScheme = assignTruckScheme(params, truckVector, curUsable, curBroken, instance);
    }
}

void Individual::greedyAssignmentForRepairer(Params &params, std::vector<int> &curUsable, std::vector<int> &curBroken,
    std::vector<std::vector<int>> &repairerVector, Instance &instance) {
    std::vector<std::vector<RepairerSchemePtr>> repositionSchemeOverallVector;
    // backup the current inventory
    std::vector<int> curUsableBak = curUsable;
    std::vector<int> curBrokenBak = curBroken;
    for (int i = 0; i < params.nbRepairers; i++) {
        std::vector<RepairerSchemePtr> newScheme = assignRepairerScheme(params, repairerVector[i], curUsable, curBroken, instance);
        bool containsZeroRepair = false;
        repairerVector[i] = {0};
        for (int j = 1; j < newScheme.size() - 1; j++) {
            if (newScheme[j]->repairingQuantity == 0) {
                containsZeroRepair = true;
            } else {
                repairerVector[i].push_back(newScheme[j]->station);
            }
        }
        repairerVector[i].push_back(0);

        if (containsZeroRepair) {
            curUsable = curUsableBak;
            curBroken = curBrokenBak;
            newScheme = assignRepairerScheme(params, repairerVector[i], curUsable, curBroken, instance);
        }

        repositionSchemeVectorRepairer.push_back(newScheme);
    }
}

void Individual::feasibilityCheckOfSolution(Params &params, Instance &instance) {
    this->eval.emission = 0;
    this->eval.routeTruck = 0;
    this->eval.operationTimeTruck = 0;
    this->eval.dissat = 0;
    this->eval.capacityExcess = 0;
    this->eval.routeRepairer = 0;
    this->eval.operationTimeRepairer = 0;
    this->eval.isFeasible = true;
    this->eval.dissatisfactions = {};
    std::vector<int> initialUsable = {};
    std::vector<int> initialBroken = {};
    for (int i = 0; i <= params.nbClients; i++) {
        initialUsable.push_back(instance.networkInfo[i].usableBike);
        initialBroken.push_back(instance.networkInfo[i].brokenBike);
    }
    // traverse each reposition scheme and calculate the arriving time at each
    // station, mark the arriving time at the corresponding field of the
    // reposition scheme
    std::vector<SchemePtr> combinedFlattenedScheme = {};
    // for truck
    for (auto &truckScheme : repositionSchemeVectorTruck) {
        double arrivingTime = 0;
        int prevStation = 0;
        truckScheme[0]->arrivingTime = 0;
        double emission = 0;
        double routeTimeTruck = 0;
        double operationTimeTruck
            = params.loadingTime * (truckScheme[0]->loadingQuantityU + truckScheme[0]->loadingQuantityB);

        arrivingTime += params.loadingTime * (truckScheme[0]->loadingQuantityU + truckScheme[0]->loadingQuantityB);
        std::vector<TruckSchemePtr> updatedSchemeTruck;
        updatedSchemeTruck.push_back(truckScheme[0]);
        for (int j = 1; j < truckScheme.size(); j++) {
            int curStation = truckScheme[j]->station;
            int loadingU = truckScheme[j]->loadingQuantityU;
            int loadingB = truckScheme[j]->loadingQuantityB;
            int unloadingU = truckScheme[j]->unloadingQuantityU;
            int unloadingB = truckScheme[j]->unloadingQuantityB;
            arrivingTime += instance.dist_mtx[prevStation][curStation];
            truckScheme[j]->arrivingTime = arrivingTime;
            arrivingTime += params.loadingTime * (loadingU + loadingB + unloadingU + unloadingB);
            combinedFlattenedScheme.push_back(truckScheme[j]);
            emission += 2.61 * (0.252 + 0.0003 * (truckScheme[j - 1]->truckBrokenOnboard + truckScheme[j - 1]->truckUsableOnboard))
                        * instance.dist_mtx[prevStation][curStation] / 60.0 * 0.42;
            routeTimeTruck += instance.dist_mtx[prevStation][curStation];
            operationTimeTruck += params.loadingTime * (loadingU + loadingB + unloadingU + unloadingB);
            prevStation = curStation;
            updatedSchemeTruck.push_back(truckScheme[j]);
        }
        this->eval.emission += emission;
        this->eval.routeTruck += routeTimeTruck;
        this->eval.operationTimeTruck += operationTimeTruck;
        truckScheme = updatedSchemeTruck;
    }
    // for repairer
    for (auto &repairerScheme : repositionSchemeVectorRepairer) {
        double arrivingTime = 0;
        int prevStation = 0;
        repairerScheme[0]->arrivingTime = 0;
        double routeTimeRepairer = 0;
        double operationTimeRepairer = 0.;
        std::vector<RepairerSchemePtr> updatedSchemeRepairer;
        updatedSchemeRepairer.push_back(repairerScheme[0]);
        for (int j = 1; j < repairerScheme.size(); j++) {
            arrivingTime += instance.dist_mtx[prevStation][repairerScheme[j]->station] * REPAIRER_SPEED_FACTOR;
            repairerScheme[j]->arrivingTime = arrivingTime;
            double repairTime = params.repairTime * repairerScheme[j]->repairingQuantity;
            arrivingTime += repairTime;
            routeTimeRepairer += instance.dist_mtx[prevStation][repairerScheme[j]->station] * REPAIRER_SPEED_FACTOR;
            operationTimeRepairer += repairTime;
            prevStation = repairerScheme[j]->station;
            combinedFlattenedScheme.push_back(repairerScheme[j]);
            updatedSchemeRepairer.push_back(repairerScheme[j]);
        }
        this->eval.routeRepairer += routeTimeRepairer;
        this->eval.operationTimeRepairer += operationTimeRepairer;
        repairerScheme = updatedSchemeRepairer;
    }
    // print the combinedFlattenedScheme

    // sort the combinedFlattenedScheme by the arriving time
    std::sort(combinedFlattenedScheme.begin(), combinedFlattenedScheme.end(),
        [](const SchemePtr &a, const SchemePtr &b) { return a->arrivingTime < b->arrivingTime; });
    // traverse the combinedFlattenedScheme and perform the
    // loading/unloading/repairing operation to check whether a station's:
    // 1. usable inv + broken inv > capacity
    // 2. usable inv < 0
    // 3. broken inv < 0
    // notice for scheme with usableLoad is -1, it is a repairer scheme, and we
    // only need to perform repair using the repairingQuantity; for other scheme,
    // we need to perform loading and unloading of usable and broken bikes
    for (auto &comScheme : combinedFlattenedScheme) {
        int curStation = comScheme->station;
        if (curStation != 0) {
            if (auto repairerPtr = dynamic_cast<RepositionSchemeRepairer *>(comScheme.get())) {
                initialUsable[curStation] += repairerPtr->repairingQuantity;
                initialBroken[curStation] -= repairerPtr->repairingQuantity;
            } else {
                if (auto truckPtr = dynamic_cast<RepositionSchemeTruck *>(comScheme.get())) {
                    initialUsable[curStation] -= truckPtr->loadingQuantityU;
                    initialBroken[curStation] -= truckPtr->loadingQuantityB;
                    initialUsable[curStation] += truckPtr->unloadingQuantityU;
                    initialBroken[curStation] += truckPtr->unloadingQuantityB;
                }
            }
            if (initialUsable[curStation] < 0 || initialBroken[curStation] < 0
                || initialUsable[curStation] + initialBroken[curStation] > instance.networkInfo[curStation].capacity) {
                eval.isFeasible = false;
                eval.capacityExcess -= std::min(initialUsable[curStation], 0) + std::min(initialBroken[curStation], 0)
                                       + std::min(instance.networkInfo[curStation].capacity - initialUsable[curStation]
                                                      - initialBroken[curStation],
                                           0);
            }
        }
    }
    if (eval.isFeasible) {
        for (int i = 1; i <= params.nbClients; i++) {
            if (initialUsable[i] >= 0 && initialBroken[i] >= 0
                && initialUsable[i] + initialBroken[i] <= instance.networkInfo[i].capacity) {
                this->eval.dissat += instance.dissatTable[i][initialUsable[i]][initialBroken[i]];
                this->eval.dissatisfactions.push_back(instance.dissatTable[i][initialUsable[i]][initialBroken[i]]);
            }
        }
    }
}

void Individual::solutionEvaluation(Params &params) {
    this->eval.objVal = OBJ_DISSAT_WEIGHT * this->eval.dissat
                        + OBJ_EMISSION_WEIGHT * this->eval.emission
                        + OBJ_TIME_WEIGHT
                              * (this->eval.routeTruck + this->eval.routeRepairer + this->eval.operationTimeTruck
                                  + this->eval.operationTimeRepairer)
                        + params.hgs.penaltyCapacity * this->eval.capacityExcess;
}

void Individual::displayAnIndividual() {
    std::cout << "repositioning scheme for truck" << std::endl;
    for (auto &scheme : repositionSchemeVectorTruck) {
        std::cout << "=======" << std::endl;
        for (auto &subscheme : scheme) {
            std::cout << subscheme->station << "\t";
            std::cout << "load " << subscheme->loadingQuantityU << " usable bikes;";
            std::cout << "load " << subscheme->loadingQuantityB << " broken bikes;";
            std::cout << "unload " << subscheme->unloadingQuantityU << " usable bikes;";
            std::cout << "unload " << subscheme->unloadingQuantityB << " broken bikes" << std::endl;
        }
    }
    std::cout << "repositioning scheme for repairer" << std::endl;
    for (auto &scheme : repositionSchemeVectorRepairer) {
        std::cout << "=======" << std::endl;
        for (auto &subscheme : scheme) {
            std::cout << subscheme->station << "\t";
            std::cout << "repair " << subscheme->repairingQuantity << " bikes" << std::endl;
        }
    }
    std::cout << std::endl;

    std::cout << "individual's fitness value: " << eval.objVal << std::endl;
    std::cout << "individual's dissat value: " << eval.dissat << std::endl;
    std::cout << "individual's emission value: " << eval.emission << std::endl;
    std::cout << "individual's trkRoute: " << eval.routeTruck << std::endl;
    std::cout << "individual's rpmRoute: " << eval.routeRepairer << std::endl;
    std::cout << "individual's trkOperationTime: " << eval.operationTimeTruck << std::endl;
    std::cout << "individual's rpmOperationTime: " << eval.operationTimeRepairer << std::endl;

    std::cout << "dissat at each station" << std::endl;
    for (int i = 1; i <= eval.dissatisfactions.size(); i++) {
        std::cout << "dissat[" << i << "] = " << eval.dissatisfactions[i - 1] << std::endl;
    }
}
