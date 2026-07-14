#pragma once

#include <functional>
#include <span>
#include <utility>
#include <vector>

#include "core/cluster.hpp"
#include "core/station.hpp"
#include "core/transfer.hpp"
#include "evaluation/edge_score_cache.hpp"
#include "evaluation/evaluation_types.hpp"
#include "problem/parameters.hpp"

// E-ATS (Extended Activated Transfer Selection) — Paper 3 Stage A evaluator.
//
// Handles three transfer types in a unified priority-queue search:
//   kUsable        : surplus station → deficit station, truck, 2 q t_load
//   kBrokenPickup  : station i → depot, truck, 2 q t_load
//   kRepair        : at station i, repairer, q t_repair
//
// cluster_time = max(truck_wall, repair_wall):
//   truck_wall  = truck_MSS + 2 truck_depot_bounds
//               + Σ_usable 2 q t_load + Σ_broken 2 q t_load
//   repair_wall = τ_m × (repair_MSS + 2 repair_depot_bounds)
//               + Σ_repair q t_repair     (τ_m = repairer_time_multiplier)
//
// Stage A approximation scope (see paper3/docs/eats_design.md):
//   - single-tour; no multi-trip depot modeling
//   - no truck_capacity enforcement (Stage B's job)
//
// Phase 1: merged PQ, pure score order. Per-station slot machine (p-flag
// kExport / kImport / kNone + independent broken-pickup slot) enforces the
// no-transit and no-over-repair rules.
//
// Phase 2: Paper-2-style lazy re-eval with 10% tolerance, plus accept-repair
// invalidation for that station's broken-pickup PQ entries (folding in the
// U3 risk via a middle-ground lazy policy).

namespace brpclust::evaluation {

namespace eats {

/**
 * Run E-ATS on a cluster.
 *
 * @param cluster Cluster to evaluate
 * @param stations All stations (bivariate state: p, b)
 * @param travel_time_matrix Truck travel times (N×N)
 * @param params Parameters (t_load, t_repair, repairer_time_multiplier, gamma,
 *               time_budget, etc.)
 * @param udf_at UDF lookup at the station's current broken-bike count.
 * @param udf_at_pb Direct bivariate EUDF lookup: udf_at_pb(station_id, p, b).
 * @param edge_cache Pre-computed EdgeScoreCache with all three score layers
 * @return {activated_transfers, cluster_time} — cluster_time is max(truck_wall,
 *         repair_wall), already reduced by params.gamma relaxation upstream.
 */
std::pair<std::vector<core::Transfer>, double> SelectActivatedTransfers(
    const core::Cluster& cluster, std::span<const core::Station> stations,
    const DurationMatrix& travel_time_matrix, const Parameters& params,
    const std::function<double(int, int)>& udf_at,
    const std::function<double(int, int, int)>& udf_at_pb,
    const EdgeScoreCache& edge_cache);

}  // namespace eats

}  // namespace brpclust::evaluation
