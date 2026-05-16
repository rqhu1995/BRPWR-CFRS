#include "api/hgsadc_sbc.hpp"

#include <exception>
#include <iostream>
#include <string>

// Link-level smoke test for the HGSADC-SBC library API.
//
// Usage:  hgsadc_sbc_smoke <instance_dir> [nbStns] [nbInst]
// Purpose:
//   1. Prove that hgsadc_sbc_lib links independently of main.cpp.
//   2. Prove that Solve(Instance&, SolverConfig&) is callable.
//   3. If Paper 1 pre-existing runtime bug in Population::generateInitialPopulation
//      is fixed, also produce a best Individual on a trivial Paper 1 instance.
//
// Known issue: Until the above bug is fixed, this program will core-dump in
// Solve() rather than return cleanly; that is expected and *not* a regression
// of T0/T1 refactoring. Build success alone validates T1.8 + T1.4.

int main(int argc, char *argv[]) {
    const std::string instanceDir = (argc > 1) ? argv[1] : "../../BRPWR-HGSADC-SBC/Instances_h5";
    const int nbStns = (argc > 2) ? std::stoi(argv[2]) : 10;
    const int nbInst = (argc > 3) ? std::stoi(argv[3]) : 1;

    SolverConfig cfg;
    cfg.instance.nbStns = nbStns;
    cfg.instance.nbInst = nbInst;
    cfg.instance.instanceDir = instanceDir;
    cfg.algo.seed = 42u;
    cfg.algo.nbIterNoImp = 100;
    cfg.algo.gaTimeLimit = 10.0;

    std::cout << "[smoke] loading instance " << nbStns << "_" << nbInst
              << " from " << instanceDir << std::endl;

    try {
        Instance instance(cfg.instance.nbStns, std::to_string(cfg.instance.nbInst),
                          cfg.instance.brokenProportion, cfg.instance.instanceDir);
        std::cout << "[smoke] instance loaded (nbClients=" << instance.nbClients
                  << "); calling Solve()" << std::endl;

        Individual best = Solve(instance, cfg);
        std::cout << "[smoke] Solve() returned; Paper 1 runtime bug appears fixed."
                  << std::endl;
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "[smoke] exception: " << e.what() << std::endl;
        return 1;
    }
}
