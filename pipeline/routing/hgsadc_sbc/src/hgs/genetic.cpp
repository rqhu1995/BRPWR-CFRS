#include "hgs/genetic.hpp"
#include <chrono>
#include <fstream>
#include <iomanip>
#include <stdexcept>

namespace {

bool hgsTimeExpired(const Params &params) {
    return params.hgs.gaTimeLimit > 0
           && std::chrono::duration<double>(
                  std::chrono::high_resolution_clock::now() - params.startTime)
                    .count()
              >= params.hgs.gaTimeLimit;
}

} // namespace

bool terminateCondition(const Params &params, int nbIterNonProd) {
    return nbIterNonProd <= params.hgs.nbIterNoImp
           && !hgsTimeExpired(params);
}

Individual Genetic::run() {
    /* INITIAL POPULATION */
    std::cout << "----- BUILDING INITIAL POPULATION -----" << std::endl;
    population.generateInitialPopulation(params);
    while (population.feasibleSolution.size() == 0 && terminateCondition(params, 0)) {
        population.generateInitialPopulation(params);
    }
    std::cout << "----- BUILDING INITIAL POPULATION DONE! -----" << std::endl;
    population.updateAllBiasedFitness();
    if (population.feasibleSolution.empty()) {
        if (population.infeasibleSolution.empty()) {
            throw std::runtime_error("no initial solution generated before the GA time limit");
        }
        auto bestInfeasible = std::min_element(
            population.infeasibleSolution.begin(), population.infeasibleSolution.end(),
            [](const Individual &lhs, const Individual &rhs) { return lhs.eval.objVal < rhs.eval.objVal; });
        cpuTime = std::chrono::duration<double>(
            std::chrono::high_resolution_clock::now() - params.startTime).count();
        std::cout << "----- GA TIME LIMIT REACHED BEFORE A FEASIBLE INITIAL SOLUTION. TIME SPENT: "
                  << std::fixed << std::setprecision(2) << cpuTime << std::endl;
        std::cout << "----- BEST INFEASIBLE SOLUTION FOUND: " << bestInfeasible->eval.objVal << std::endl;
        return *bestInfeasible;
    }
    // sort the fitness value of the feasible solutions in the ascending order
    std::sort(population.feasibleSolution.begin(), population.feasibleSolution.end(),
        [](const Individual &lhs, const Individual &rhs) { return lhs.eval.objVal < rhs.eval.objVal; });
    int nbIter;
    int nbIterNonProd = 0;
    double currentBestFitness = population.feasibleSolution[0].eval.objVal;
    Individual currentBestSolution = population.feasibleSolution[0];
    std::cout << "----- STARTING GENETIC ALGORITHM ----" << std::endl;
    std::cout << std::setw(20) << "ITERATION" << std::setw(20) << "NONIMP-ITER" << std::setw(20) << "BEST SOLUTION"
              << std::setw(20) << "TIME SPENT" << std::endl;
    for (nbIter = 0; terminateCondition(params, nbIterNonProd); nbIter++) {
        if (hgsTimeExpired(params)) { break; }
        /* SELECTION AND CROSSOVER */
        Individual parentA = population.getBinaryTournament(params);
        if (hgsTimeExpired(params)) { break; }
        Individual parentB = population.getBinaryTournament(params);
        if (hgsTimeExpired(params)) { break; }
        Individual offspring = crossoverOX(parentA, parentB);
        bool improved = false;
        // population.addIndividualToSubpopulation(offspring, params);
        /* LOCAL SEARCH */
        if (hgsTimeExpired(params)) { break; }
        localSearch.run(offspring);
        if (hgsTimeExpired(params)) { break; }
        // add the offspring to the corresponding subpopulation if it is not in
        // the subpopulation, if offspring produces a better biased fitness,
        // update the current best fitness
        if (offspring.eval.isFeasible && offspring.eval.objVal < currentBestFitness) {
            currentBestFitness = offspring.eval.objVal;
            currentBestSolution = offspring;
            improved = true;
        }
        if (!offspring.eval.isFeasible && params.ran() % 2 == 0) // Repair half of the solutions in case of
                                                                 // infeasibility
        {
            if (hgsTimeExpired(params)) { break; }
            localSearch.run(offspring);
            if (hgsTimeExpired(params)) { break; }
            population.addIndividualToSubpopulation(offspring, params);
        }

        if (improved) { nbIterNonProd = 0; }

        // if nbIterNonProd is greater than the threshold, diversify the
        // population
        // if (nbIterNonProd % static_cast<int>(params.hgs.nbIterNoImp * 0.4) == 0 && nbIterNonProd > 0) {
        if (nbIterNonProd % 1000 == 0 && nbIterNonProd > 0) {
            if (hgsTimeExpired(params)) { break; }
            population.diversification(params);
            if (hgsTimeExpired(params)) { break; }
            population.updateAllBiasedFitness();
        }

        /* DIVERSIFICATION, PENALTY MANAGEMENT AND TRACES */
        if (nbIter % params.hgs.nbIterPenaltyManagement == 0 && nbIter > 0) {
            if (hgsTimeExpired(params)) { break; }
            population.adjustmentBasedOnProportion(params);
            population.latestLoadOfFeasibleSolution.clear();
            population.latestLoadOfInfeasibleSolution.clear();
        }

        if (nbIter % 100 == 0 && nbIter > 0) {
            std::cout
                << std::setw(20) << nbIter << std::setw(20) << nbIterNonProd << std::setw(20) << currentBestFitness
                << std::setw(20)
                << std::chrono::duration<double>(std::chrono::high_resolution_clock::now() - params.startTime).count()
                << std::endl;
        }

        if (!improved) { nbIterNonProd++; }
    }
    cpuTime = std::chrono::duration<double>(std::chrono::high_resolution_clock::now() - params.startTime).count();
    std::cout << "----- GENETIC ALGORITHM FINISHED AFTER " << nbIter << " ITERATIONS. TIME SPENT: " << std::fixed << std::setprecision(2) << cpuTime << std::endl;
    std::cout << "----- BEST SOLUTION FOUND: " << currentBestSolution.eval.objVal << std::endl;
    return currentBestSolution;
}

std::vector<int> Genetic::orderedCrossover(
    const std::vector<int> &routeA, const std::vector<int> &routeB, int routeType) {
    int minSize = std::min(routeA.size(), routeB.size());
    if (minSize <= 1) { return routeB; }

    // Guarantee t < y <= min(len(routeA), len(routeB))
    std::uniform_int_distribution<int> dist(0, minSize - 1);
    int t = dist(params.ran);
    int y;
    do { y = dist(params.ran); } while (y == t);
    // make sure t < y
    if (t > y) {
        int temp = t;
        t = y;
        y = temp;
    }
    std::vector<int> offspring(routeB.size());

    // Step 2: Copy the sub-tour from routeA to c1
    std::copy(routeA.begin() + static_cast<int>(t), routeA.begin() + static_cast<int>(y) + 1,
        offspring.begin() + static_cast<int>(t));
    if (routeType == 0) {
        // Step 3: Sweep routeB circularly from y + 1 to fill nodes in c1
        // circularly from y + 1. If the route type is 0, only the stations not
        // in c1 will be filled in.
        int indexB = y + 1;
        int indexC1 = y + 1;

        while (indexC1 != t) {
            if (indexB == routeB.size()) indexB = 0;
            if (indexC1 == offspring.size()) {
                indexC1 = 0;
                if (indexC1 == t) { break; }
            }

            if (std::find(offspring.begin(), offspring.end(), routeB[indexB]) == offspring.end()) {
                offspring[indexC1] = routeB[indexB];
                indexC1++;
            }
            indexB++;
        }
    } else if (routeType == 1) {
        // Step 3: Sweep routeB circularly from y + 1 to fill nodes in c1
        // circularly from y + 1. If the route type is 1, multiple visits are
        // allowed.
        int indexB = y + 1;
        int indexC1 = y + 1;

        while (indexC1 != t) {
            if (indexB == routeB.size()) indexB = 0;
            if (indexC1 == offspring.size()) {
                indexC1 = 0;
                if (indexC1 == t) { break; }
            }
            offspring[indexC1] = routeB[indexB];
            indexC1++;
            indexB++;
        }
    }
    return offspring;
}

/**
 * Do the ordered crossover between two parents
 * Specifically, each parent has a vector of the routes of the trucks and the
 * vector of the routes of the repairer. We first do the crossover between the
 * routes of the trucks, and then do the crossover between the routes of the
 * repairer. The routes taking part in the crossover are chosen share the same
 * index in the vector of the routes of the trucks and the vector of the routes
 * of the repairer. For example, the first route of the truck in parent 1 and
 * the first route of the truck in parent 2 are chosen to do the crossover, and
 * the first route of the repairer in parent 1 and the first route of the
 * repairer in parent 2 are chosen to do the crossover.
 */
Individual Genetic::crossoverOX(Individual &parent1, Individual &parent2) {
    std::vector<std::vector<int>> offspringChromTruck;
    std::vector<std::vector<int>> offspringChromRepairer;
    // do the crossover between the routes of the trucks first
    for (int i = 0; i < params.nbTrucks; i++) {
        // pick up the routes of the trucks in parent 1 and parent 2
        std::vector<int> route1 = parent1.chromTruck[i];
        std::vector<int> route2 = parent2.chromTruck[i];
        std::vector<int> newRouteA;
        if (route1.size() >= 3 && route2.size() >= 3) {
            route1.erase(route1.begin());
            route1.erase(route1.end() - 1);
            route2.erase(route2.begin());
            route2.erase(route2.end() - 1);
            newRouteA = orderedCrossover(route1, route2, 1);
            newRouteA.insert(newRouteA.begin(), 0);
            newRouteA.insert(newRouteA.end(), 0);
        } else {
            newRouteA = route1;
        }
        offspringChromTruck.push_back(newRouteA);
    }
    // do the crossover between the routes of the repairer
    for (int i = 0; i < params.nbRepairers; i++) {
        // pick up the routes of the repairer in parent 1 and parent 2
        std::vector<int> route1 = parent1.chromRepairer[i];
        std::vector<int> route2 = parent2.chromRepairer[i];
        // we exclude the initial and final depot in the crossover
        route1.erase(route1.begin());
        route1.erase(route1.end() - 1);
        route2.erase(route2.begin());
        route2.erase(route2.end() - 1);
        std::vector<int> newRouteA = orderedCrossover(route1, route2, 0);
        // we add the initial and final depot back to the new route
        newRouteA.insert(newRouteA.begin(), 0);
        newRouteA.insert(newRouteA.end(), 0);
        offspringChromRepairer.push_back(newRouteA);
    }
    Individual offspring(params, instance, offspringChromRepairer, offspringChromTruck);
    return offspring;
}

void Genetic::saveResults(Individual &bestSol, std::string fileName) {
    std::ofstream resultFile;
    resultFile.open(fileName, std::ios::app);
    resultFile << "the best solution is: " << std::endl;
    resultFile << "individual's fitness value: " << bestSol.eval.objVal << std::endl;
    resultFile << "individual's dissat value: " << bestSol.eval.dissat << std::endl;
    resultFile << "individual's emission value: " << bestSol.eval.emission << std::endl;
    resultFile << "individual's trkRoute: " << bestSol.eval.routeTruck << std::endl;
    resultFile << "individual's rpmRoute: " << bestSol.eval.routeRepairer << std::endl;
    resultFile << "individual's trkOperationTime: " << bestSol.eval.operationTimeTruck << std::endl;
    resultFile << "individual's rpmOperationTime: " << bestSol.eval.operationTimeRepairer << std::endl;
    resultFile << "the repositioning scheme for truck is: " << std::endl;
    for (auto &scheme : bestSol.repositionSchemeVectorTruck) {
        resultFile << "=======" << std::endl;
        for (auto &subscheme : scheme) {
            resultFile << subscheme->station << "\t";
            resultFile << "load " << subscheme->loadingQuantityU << " usable bikes;";
            resultFile << "load " << subscheme->loadingQuantityB << " broken bikes;";
            resultFile << "unload " << subscheme->unloadingQuantityU << " usable bikes;";
            resultFile << "unload " << subscheme->unloadingQuantityB << " broken bikes" << std::endl;
        }
    }
    resultFile << "the repositioning scheme for repairer is: " << std::endl;
    for (auto &scheme : bestSol.repositionSchemeVectorRepairer) {
        resultFile << "=======" << std::endl;
        for (auto &subscheme : scheme) {
            resultFile << subscheme->station << "\t";
            resultFile << "repair " << subscheme->repairingQuantity << " bikes" << std::endl;
        }
    }
    resultFile << std::endl;
    resultFile << "CPU time: " << cpuTime << std::endl;

    // print the user dissatisfaction of each station
    resultFile << "dissat at each station" << std::endl;
    for (int i = 0; i <= bestSol.eval.dissatisfactions.size() - 1; i++) {
        resultFile << "dissat[" << i+1 << "] = " << bestSol.eval.dissatisfactions[i] << std::endl;
    }
    resultFile.close();
}

Genetic::Genetic(Params &params, Instance &instance) :
    instance(instance), params(params), localSearch(params, instance), population(instance) {
}
