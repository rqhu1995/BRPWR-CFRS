#include "api/hgsadc_sbc.hpp"

#include "hgs/genetic.hpp"
#include "hgs/hgs_params.hpp"
#include "problem/params.hpp"

namespace {

HgsParams makeHgsParams(const AlgorithmConfig &algo) {
    HgsParams hgs;
    hgs.mu = algo.mu;
    hgs.lambda = algo.lambda;
    hgs.nbIterPenaltyManagement = algo.nbIterPenaltyManagement;
    hgs.targetFeasible = algo.targetFeasible;
    hgs.nbIterNoImp = algo.nbIterNoImp;
    hgs.penaltyCapacity = static_cast<double>(algo.penaltyCapacity);
    hgs.itEDU = algo.itEDU;
    hgs.gaTimeLimit = algo.gaTimeLimit;
    hgs.initPopFactor = algo.initPopFactor;
    hgs.skipInitRepair = algo.skipInitRepair;
    return hgs;
}

} // namespace

Individual Solve(Instance &instance, const SolverConfig &cfg) {
    const double routeTimeBudget = cfg.effectiveRouteTimeBudget();

    Params params(cfg.instance.nbStns, cfg.ops.nbTrucks, cfg.ops.nbRepairers,
                  cfg.ops.vehicleCapacity, cfg.ops.repairTime, cfg.ops.loadingTime,
                  routeTimeBudget, makeHgsParams(cfg.algo));

    if (cfg.algo.seed.has_value()) {
        params.ran.seed(*cfg.algo.seed);
    }

    Genetic genetic(params, instance);
    return genetic.run();
}
