#include "config/cli_args.hpp"
#include "utils/cmdparser.hpp"

#include <iostream>

SolverConfig parseCliArgs(int argc, char *argv[]) {
    cli::Parser parser(argc, argv);

    // ==== params related to the problem ====
    parser.set_optional<int>("ns", "num_stations", 10, "number of stations");
    parser.set_optional<int>("ntrk", "num_trucks", 1, "number of trucks");
    parser.set_optional<int>("nrpm", "num_repairer", 1, "number of repairers");
    parser.set_optional<int>("i", "inst_no", 1, "the instance id");
    parser.set_optional<int>("ldT", "loading_time", 60, "loading time");
    parser.set_optional<int>("rpT", "repair_time", 300, "repair time");
    parser.set_optional<int>("vcap", "vehicle_capacity", 25, "vehicle capacity");
    parser.set_optional<double>("tb", "route_time_budget", -1,
                                "time budget for the repositioning");
    parser.set_optional<std::string>("idir", "instance_dir", "../Instances",
                                     "parent directory containing per-instance subfolders");

    // ==== params related to the algorithm ====
    parser.set_optional<int>("pnt", "penalty", 10,
                             "initial penalty for each violation of the constraints");
    parser.set_optional<int>("noimp", "num_non_improve", 5000,
                             "number of iterations without improvement");
    parser.set_optional<double>("bprop", "broken_proportion", -0.5,
                                "broken bike proportion");
    parser.set_optional<int>("num_pnt_manage", "num_penalty_management", 100,
                             "number of iterations for penalty management");
    parser.set_optional<double>("fesP", "target_feasible", 0.2,
                                "target feasible solution percentage in the population");
    parser.set_optional<double>("tl", "ga_time_limit", 7200,
                                "GA wall-clock time limit (seconds), one of the terminating criteria");
    parser.set_optional<int>("mu", "mu", 25, "mu");
    parser.set_optional<int>("lambda", "lambda", 40, "lambda");
    parser.set_optional<int>("edu", "itedu", 40,
                             "number of iterations repeated when an operator improved a solution");
    parser.set_optional<int>("seed", "random_seed", -1,
                             "RNG seed; negative means time-based (non-reproducible)");
    parser.set_optional<bool>("help", "help", false, "show help message");
    parser.run_and_exit_if_error();

    SolverConfig cfg;

    cfg.instance.nbStns = parser.get<int>("ns");
    cfg.instance.nbInst = parser.get<int>("i");
    cfg.instance.instanceDir = parser.get<std::string>("idir");
    const double bprop = parser.get<double>("bprop");
    if (bprop >= 0.0) {
        cfg.instance.brokenProportion = bprop;
    }

    cfg.ops.nbTrucks = parser.get<int>("ntrk");
    cfg.ops.nbRepairers = parser.get<int>("nrpm");
    cfg.ops.vehicleCapacity = parser.get<int>("vcap");
    cfg.ops.loadingTime = parser.get<int>("ldT");
    cfg.ops.repairTime = parser.get<int>("rpT");
    const double tb = parser.get<double>("tb");
    if (tb >= 0.0) {
        cfg.ops.routeTimeBudget = tb;
        std::cout << "Time budget is set to " << tb << std::endl;
    }

    cfg.algo.mu = parser.get<int>("mu");
    cfg.algo.lambda = parser.get<int>("lambda");
    cfg.algo.nbIterPenaltyManagement = parser.get<int>("num_pnt_manage");
    cfg.algo.targetFeasible = parser.get<double>("fesP");
    cfg.algo.nbIterNoImp = parser.get<int>("noimp");
    cfg.algo.gaTimeLimit = parser.get<double>("tl");
    cfg.algo.penaltyCapacity = parser.get<int>("pnt");
    cfg.algo.itEDU = parser.get<int>("edu");
    const int seedArg = parser.get<int>("seed");
    if (seedArg >= 0) {
        cfg.algo.seed = static_cast<unsigned>(seedArg);
    }

    return cfg;
}
