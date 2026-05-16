#pragma once

#include "core/reposition_scheme.hpp"
#include "problem/instance.hpp"
#include "problem/params.hpp"

#include <cmath>
#include <vector>

// Domain evaluation metrics: cost, feasibility, emission, route/operation
// times. Algorithm-agnostic — would be reused verbatim by any metaheuristic.
struct EvalIndiv {
  double capacityExcess = 0.; // Sum of excess load in all routes
  bool isFeasible = true;     // Feasibility status of the individual
  double dissat = 0.;         // Dissatisfaction of the solution
  double emission = 0.;       // Emission of the solution
  double objVal = 0.;         // Objective value of the solution
  double routeTruck = 0.;
  double routeRepairer = 0.;
  double operationTimeTruck = 0.;
  double operationTimeRepairer = 0.;
  std::vector<double> dissatisfactions{0};
};

// HGS-specific per-individual bookkeeping used by Population::updateAllBiasedFitness
// and getBinaryTournament. Lives in core/ (not hgs/) solely for header hygiene:
// putting it here avoids a core/ → hgs/ include. Semantically it belongs to
// the HGS algorithm — non-HGS consumers should ignore it.
struct HgsStats {
  double biasedFitness = 0.;
  int similarity = 0;
  int rankSim = 0;
  int rankFit = 0;
};

class Individual {
public:
  EvalIndiv eval;   // Domain evaluation metrics
  HgsStats stats;   // HGS population-management state (see struct comment)
  std::vector<std::vector<int>>
      chromRepairer; // For each repairer, the associated sequence of repairs
                // (complete solution)
  std::vector<std::vector<int>>
      chromTruck; // For each vehicle, the associated sequence of deliveries
                // (complete solution)
  std::vector<std::vector<TruckSchemePtr>> repositionSchemeVectorTruck;
  std::vector<std::vector<RepairerSchemePtr>> repositionSchemeVectorRepairer;

  // Constructor of a random individual containing only a giant tour with a
  // shuffled visit order
  Individual();
  Individual(Params &params, Instance &instance);
  Individual(Params &params, Instance &instance,
             const std::vector<std::vector<int>> &repairerRoutes,
             const std::vector<std::vector<int>> &truckRoutes);
  void buildIndividual(Params &params, std::vector<int> &curUsable,
                       std::vector<int> &curBroken, Instance &instance);
  static void truckRouteInit(Params &params,
                           std::vector<std::vector<int>> &truckVector,
                           std::vector<int> &curUsable,
                           std::vector<int> &curBroken, Instance &instance);
  static void repairerRouteInit(Params &params,
                           std::vector<std::vector<int>> &repairerVector,
                           std::vector<int> &curUsable,
                           std::vector<int> &curBroken, Instance &instance);
  void greedyAssignmentForTrucks(Params &params, std::vector<int> &curUsable,
                                 std::vector<int> &curBroken,
                                 std::vector<std::vector<int>> &truckVector,
                                 Instance &instance);
  void solutionEvaluation(Params &params);
  void greedyAssignmentForRepairer(Params &params, std::vector<int> &curUsable,
                                    std::vector<int> &curBroken,
                                    std::vector<std::vector<int>> &repairerVector,
                                    Instance &instance);
  void feasibilityCheckOfSolution(Params &params, Instance &instance);
  void displayAnIndividual();
  bool operator==(const Individual &other) const {
    // Two Individuals are considered equal if their 'chromRepairer' and 'chromTruck'
    // members are equal.
    return (chromRepairer == other.chromRepairer && chromTruck == other.chromTruck);
  }
  void fixZeroLoading(std::vector<int> &curUsableBak,
                      std::vector<int> &curBrokenBak, Params &params,
                      std::vector<int> &curUsable, std::vector<int> &curBroken,
                      std::vector<int> &truckVector, Instance &instance,
                      std::vector<TruckSchemePtr> &newScheme);
};
