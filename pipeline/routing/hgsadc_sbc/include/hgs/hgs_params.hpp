#pragma once

// Tuning parameters for the HGS-ADC-SBC metaheuristic.
//
// Field names match the symbols used in the HGS paper (Vidal et al.):
//   mu, lambda        — subpopulation sizing
//   itEDU             — iteration count for the EDU (education) operator
//   targetFeasible    — pi_tgt, the target fraction of feasible solutions
//
// `penaltyCapacity` starts at the value supplied and is adapted during the run
// by Population::adjustmentBasedOnProportion — it is a piece of algorithm
// state that happens to live in the "params" bag.
struct HgsParams {
    // Population sizing
    int mu = 25;     // minimum subpopulation size
    int lambda = 40; // offspring generated per generation

    // Penalty management
    int nbIterPenaltyManagement = 100; // iters between penalty updates
    double targetFeasible = 0.2;       // target proportion of feasible solutions
    double penaltyCapacity = 100.;     // adaptive capacity-excess penalty

    // Iteration / time termination
    int nbIterNoImp = 5000;       // consecutive no-improvement cap
    int itEDU = 40;               // EDU operator repeat-on-improvement count
    double gaTimeLimit = 7200.0;  // GA wall-clock cap, seconds
};
