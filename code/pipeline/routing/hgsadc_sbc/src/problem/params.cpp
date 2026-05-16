#include "problem/params.hpp"

#include <chrono>

Params::Params(int nbClients, int nbTrucks, int nbRepairers, int vehicleCapacity,
               int repairTime, int loadingTime, double routeTimeBudget,
               HgsParams hgsParams)
    : nbClients(nbClients), nbTrucks(nbTrucks), nbRepairers(nbRepairers),
      vehicleCapacity(vehicleCapacity), repairTime(repairTime),
      loadingTime(loadingTime), routeTimeBudget(routeTimeBudget),
      hgs(hgsParams) {
    startTime = std::chrono::high_resolution_clock::now();
    unsigned seed = std::chrono::system_clock::now().time_since_epoch().count();
    ran.seed(seed);
}
