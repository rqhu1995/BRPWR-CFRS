#pragma once

// Physics and objective-function constants inherited from Paper 1
// (BRPWR-HGSADC-SBC). Keep symbolic to make the formulas self-documenting.

// Repairer walking speed factor relative to truck driving speed.
// Multiplied into dist_mtx entries when computing repairer route travel time.
inline constexpr double REPAIRER_SPEED_FACTOR = 1.68;

// Objective function weights used in Individual::solutionEvaluation:
//   obj = OBJ_DISSAT_WEIGHT   * dissat
//       + OBJ_EMISSION_WEIGHT * emission
//       + OBJ_TIME_WEIGHT     * (routeTruck + routeRepairer
//                                + operationTimeTruck + operationTimeRepairer)
//       + params.hgs.penaltyCapacity * capacityExcess
//
// Paper 3 (2026-04-24): CO2 term dropped from dissertation objective.
// OBJ_EMISSION_WEIGHT pinned to 0.0 so the `emission` term contributes
// nothing to obj while the field itself is still computed and reported
// for diagnostic purposes.
inline constexpr double OBJ_DISSAT_WEIGHT   = 2.0;
inline constexpr double OBJ_EMISSION_WEIGHT = 0.0;
inline constexpr double OBJ_TIME_WEIGHT     = 1e-8;
