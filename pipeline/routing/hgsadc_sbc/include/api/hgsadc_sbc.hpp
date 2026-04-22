#pragma once

#include "config/solver_config.hpp"
#include "core/individual.hpp"
#include "problem/instance.hpp"

// Library entry point. Runs HGSADC-SBC on the given instance with the given
// configuration and returns the best individual. No file I/O, no global state.
// `instance` is taken by non-const reference because downstream GA state (e.g.
// Genetic, Params) currently stores a non-const reference internally; this is
// a Paper 1 API constraint, not a semantic mutation of the loaded data.
Individual Solve(Instance &instance, const SolverConfig &cfg);
