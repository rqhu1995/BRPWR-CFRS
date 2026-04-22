#include "config/cli_args.hpp"
#include "config/solver_config.hpp"
#include "core/individual.hpp"
#include "hgs/genetic.hpp"
#include "hgs/hgs_params.hpp"
#include "problem/instance.hpp"
#include "problem/params.hpp"
#include "utils/file_helper.hpp"

#include <string>

// NOTE: The library entry point is `Solve(instance, cfg)` in include/api/hgsadc_sbc.hpp.
// The CLI below inlines the same logic because Paper 1's FileHelper::saveResult
// needs a live `Genetic&` (for saveResults) and a `Params&` (for metadata). Until
// T1.5 decouples saveResult from those, running `Solve()` and then re-running
// Params+Genetic only to serialize would double the GA work. Library callers
// (tests, glue layer) should use Solve; the CLI path runs the GA directly.
int main(int argc, char *argv[]) {
  SolverConfig cfg = parseCliArgs(argc, argv);

  Instance instance(cfg.instance.nbStns, std::to_string(cfg.instance.nbInst),
                    cfg.instance.brokenProportion, cfg.instance.instanceDir);

  const double routeTimeBudget = cfg.effectiveRouteTimeBudget();

  HgsParams hgs;
  hgs.mu = cfg.algo.mu;
  hgs.lambda = cfg.algo.lambda;
  hgs.nbIterPenaltyManagement = cfg.algo.nbIterPenaltyManagement;
  hgs.targetFeasible = cfg.algo.targetFeasible;
  hgs.nbIterNoImp = cfg.algo.nbIterNoImp;
  hgs.penaltyCapacity = static_cast<double>(cfg.algo.penaltyCapacity);
  hgs.itEDU = cfg.algo.itEDU;
  hgs.gaTimeLimit = cfg.algo.gaTimeLimit;

  Params params(cfg.instance.nbStns, cfg.ops.nbTrucks, cfg.ops.nbRepairers,
                cfg.ops.vehicleCapacity, cfg.ops.repairTime, cfg.ops.loadingTime,
                routeTimeBudget, hgs);
  if (cfg.algo.seed.has_value()) {
    params.ran.seed(*cfg.algo.seed);
  }
  Genetic genetic(params, instance);
  Individual bestSol = genetic.run();

  FileHelper::saveResult(bestSol, params, cfg.instance.nbStns,
                         cfg.instance.nbInst,
                         cfg.instance.brokenProportion.value_or(-0.5),
                         cfg.ops.nbTrucks, cfg.ops.nbRepairers, routeTimeBudget, genetic);
  return 0;
}
