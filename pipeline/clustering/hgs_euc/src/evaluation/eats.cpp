#include "evaluation/eats.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <queue>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "evaluation/edge_score_cache.hpp"
#include "evaluation/time_utils.hpp"

// E-ATS implementation (Paper 3 Stage A).
// Design reference: paper3/docs/eats_design.md §§5-7.
//
// Phase 1: unified max-heap PQ over three transfer types, per-station p-flag
// (kExport / kImport / kNone) + orthogonal broken-pickup slot. Each type
// occupies at most one slot per station in Phase 1.
//
// Phase 2: lazy PQ over (surplus × deficit) usable pairs + single-station
// repair candidates. Uses Paper 2's "10% tolerance + on-pop rescore" pattern.
// Accept-repair triggers a broken_pickup_version bump for the station (entries
// with stale version are dropped on pop). Tier B (2026-05) makes broken
// pickup scores non-zero by sourcing them from the bivariate F(p, b) table,
// so the version-bump invalidation now does real work after a repair changes
// the station's b state.

namespace brpclust::evaluation::eats {

namespace {

constexpr int kDepot = 0;
constexpr double kScoreToleranceRatio = 0.9;  // 10% degradation tolerance

enum class PFlag : std::uint8_t { kNone, kExport, kImport };

struct StationState {
  PFlag p_flag = PFlag::kNone;
  bool usable_used = false;
  bool repair_used = false;
  bool broken_pu_used = false;
  int usable_dst_q = 0;
  int repair_q = 0;
};

struct PqEntry {
  core::TransferType type;
  int station_a;
  int station_b;  // -1 for single-endpoint types
  int capacity;
  double score;
  bool operator<(const PqEntry& o) const { return score < o.score; }
};

// Phase 2 lazy PQ entry. station_b = -1 for repair singles.
struct LazyEntry {
  core::TransferType type;
  int station_a;
  int station_b;
  double score_at_insert;
  int broken_pu_version;  // only used for kBrokenPickup entries
  bool operator<(const LazyEntry& o) const {
    return score_at_insert < o.score_at_insert;
  }
};

// MarginalCache: precomputed m-th marginals for usable flow in Phase 2.
// Indexed by (station_id, units_already_moved). Rebuilt from Phase 1 endpoint
// state so idx lookups start from the actual post-Phase-1 inventory.
struct MarginalCache {
  std::unordered_map<int, std::vector<double>> surplus_;
  std::unordered_map<int, std::vector<double>> deficit_;

  void Precompute(const std::vector<int>& surplus_ids,
                  const std::vector<int>& deficit_ids,
                  std::span<const core::Station> stations,
                  const std::function<double(int, int)>& udf_at) {
    for (int sid : surplus_ids) {
      const int n = stations[sid].Surplus();
      std::vector<double> m;
      m.reserve(n);
      for (int idx = 0; idx < n; ++idx) {
        const int before = stations[sid].x_current - idx;
        const int after = before - 1;
        m.push_back(udf_at(sid, before) - udf_at(sid, after));
      }
      surplus_[sid] = std::move(m);
    }
    for (int did : deficit_ids) {
      const int n = stations[did].Deficit();
      std::vector<double> m;
      m.reserve(n);
      for (int idx = 0; idx < n; ++idx) {
        const int before = stations[did].x_current + idx;
        const int after = before + 1;
        m.push_back(udf_at(did, before) - udf_at(did, after));
      }
      deficit_[did] = std::move(m);
    }
  }

  double GetSurplus(int station_id, int idx) const {
    auto it = surplus_.find(station_id);
    if (it == surplus_.end() || idx < 0 ||
        idx >= static_cast<int>(it->second.size())) {
      return 0.0;
    }
    return it->second[idx];
  }
  double GetDeficit(int station_id, int idx) const {
    auto it = deficit_.find(station_id);
    if (it == deficit_.end() || idx < 0 ||
        idx >= static_cast<int>(it->second.size())) {
      return 0.0;
    }
    return it->second[idx];
  }
};

bool IsMember(const std::vector<int>& v, int x) {
  return std::find(v.begin(), v.end(), x) != v.end();
}

}  // namespace

std::pair<std::vector<core::Transfer>, double> SelectActivatedTransfers(
    const core::Cluster& cluster, std::span<const core::Station> stations,
    const DurationMatrix& travel_time_matrix, const Parameters& params,
    const std::function<double(int, int)>& udf_at,
    const std::function<double(int, int, int)>& udf_at_pb,
    const EdgeScoreCache& edge_cache) {
  std::vector<core::Transfer> accepted;

  const std::unordered_set<int> cluster_set(cluster.station_ids.begin(),
                                            cluster.station_ids.end());

  auto usable_edges = edge_cache.GetEdgesForCluster(cluster_set);
  auto broken_pu = edge_cache.GetBrokenPickupCandidates(cluster_set);
  auto repair_cand = edge_cache.GetRepairCandidates(cluster_set);

  if (usable_edges.empty() && broken_pu.empty() && repair_cand.empty()) {
    return {accepted, 0.0};
  }

  const double t_load = params.GetLoadTime();
  const double t_repair = params.GetRepairTime();
  const double tau_m = params.GetRepairerTimeMultiplier();
  const double effective_budget =
      static_cast<double>(params.GetTimeBudget()) / params.GetGamma();

  // ===== Shared state between Phase 1 and Phase 2 =====
  std::unordered_map<int, StationState> st;

  std::vector<int> truck_nodes;
  std::vector<double> truck_sums;
  double truck_star = 0.0;
  double truck_depot = 0.0;
  double truck_load = 0.0;

  std::vector<int> repair_nodes;
  std::vector<double> repair_sums;
  double repair_star = 0.0;
  double repair_depot = 0.0;
  double repair_action = 0.0;

  // Tracks how many usable units moved per station (for m-th marginal idx).
  // units_sent[i]: how many usable bikes left station i (as usable src).
  // units_received[i]: how many usable bikes arrived at station i (usable dst +
  // repair,both raise p identically under 2-arg udf).
  // broken_picked[i]: how many broken bikes picked up from station i.
  std::unordered_map<int, int> units_sent;
  std::unordered_map<int, int> units_received;
  std::unordered_map<int, int> broken_picked;

  auto remaining_broken_at = [&](int sid, const StationState& state) -> int {
    auto it = broken_picked.find(sid);
    const int picked = (it != broken_picked.end()) ? it->second : 0;
    const int remaining = stations[sid].BrokenCount() - picked - state.repair_q;
    return std::max(0, remaining);
  };

  // Broken-pickup PQ version per station (Phase 2 lazy invalidate hook).
  std::unordered_map<int, int> broken_pu_version;

  auto truck_wall_of = [&](double s, double d, double l) {
    return s + 2.0 * d + l;
  };
  auto repair_wall_of = [&](double s, double d, double a) {
    return tau_m * (s + 2.0 * d) + a;
  };

  // ===== PHASE 1: unified max-heap, first marginals only =====
  {
    std::priority_queue<PqEntry> pq;
    for (const auto& e : usable_edges) {
      pq.push({core::TransferType::kUsable, e.surplus_id_, e.deficit_id_,
               e.capacity_, e.score_});
    }
    for (const auto& c : broken_pu) {
      pq.push({core::TransferType::kBrokenPickup, c.station_id, -1, c.capacity,
               c.score});
    }
    for (const auto& c : repair_cand) {
      pq.push({core::TransferType::kRepair, c.station_id, -1, c.capacity,
               c.score});
    }

    while (!pq.empty()) {
      const PqEntry e = pq.top();
      pq.pop();

      const int a = e.station_a;
      const int b = e.station_b;
      auto& sa = st[a];

      switch (e.type) {
        case core::TransferType::kUsable: {
          if (sa.p_flag == PFlag::kImport) continue;
          if (sa.usable_used) continue;
          auto& sb = st[b];
          if (sb.p_flag == PFlag::kExport) continue;
          if (sb.usable_used) continue;

          const int surplus_left = stations[a].Surplus();
          const int deficit_left =
              stations[b].Deficit() - sb.usable_dst_q - sb.repair_q;
          const int q_cap = std::min({surplus_left, deficit_left, e.capacity});
          if (q_cap <= 0) continue;

          std::vector<int> tn = truck_nodes;
          std::vector<double> ts = truck_sums;
          double tstar = truck_star;
          double tdep = truck_depot;
          if (!IsMember(truck_nodes, a)) {
            UpdateMaxSpanningStarIncremental(a, travel_time_matrix, tn, ts,
                                             tstar);
            UpdateDepotBoundsIncremental(a, travel_time_matrix, kDepot, tdep);
          }
          if (!IsMember(truck_nodes, b) && b != a) {
            UpdateMaxSpanningStarIncremental(b, travel_time_matrix, tn, ts,
                                             tstar);
            UpdateDepotBoundsIncremental(b, travel_time_matrix, kDepot, tdep);
          }

          const double truck_slack =
              effective_budget - (tstar + 2.0 * tdep + truck_load);
          if (truck_slack <= 0.0) continue;
          const int feas_q =
              static_cast<int>(truck_slack / (2.0 * t_load));
          const int q = std::min(q_cap, feas_q);
          if (q <= 0) continue;

          if (repair_wall_of(repair_star, repair_depot, repair_action) >
              effective_budget) {
            continue;
          }

          truck_nodes = std::move(tn);
          truck_sums = std::move(ts);
          truck_star = tstar;
          truck_depot = tdep;
          truck_load += 2.0 * q * t_load;

          sa.p_flag = PFlag::kExport;
          sa.usable_used = true;
          sb.p_flag = PFlag::kImport;
          sb.usable_used = true;
          sb.usable_dst_q += q;
          units_sent[a] += q;
          units_received[b] += q;
          accepted.push_back(core::Transfer::MakeUsable(a, b, q));
          break;
        }

        case core::TransferType::kBrokenPickup: {
          if (sa.broken_pu_used) continue;
          const int remaining_broken = remaining_broken_at(a, sa);
          const int b_cap = std::min(remaining_broken, e.capacity);
          if (b_cap <= 0) continue;

          std::vector<int> tn = truck_nodes;
          std::vector<double> ts = truck_sums;
          double tstar = truck_star;
          double tdep = truck_depot;
          if (!IsMember(truck_nodes, a)) {
            UpdateMaxSpanningStarIncremental(a, travel_time_matrix, tn, ts,
                                             tstar);
            UpdateDepotBoundsIncremental(a, travel_time_matrix, kDepot, tdep);
          }

          const double truck_slack =
              effective_budget - (tstar + 2.0 * tdep + truck_load);
          if (truck_slack <= 0.0) continue;
          const int feas_q = static_cast<int>(truck_slack / (2.0 * t_load));
          const int q = std::min(b_cap, feas_q);
          if (q <= 0) continue;

          if (repair_wall_of(repair_star, repair_depot, repair_action) >
              effective_budget) {
            continue;
          }

          truck_nodes = std::move(tn);
          truck_sums = std::move(ts);
          truck_star = tstar;
          truck_depot = tdep;
          truck_load += 2.0 * q * t_load;

          sa.broken_pu_used = true;
          broken_picked[a] += q;
          accepted.push_back(core::Transfer::MakeBrokenPickup(a, q));
          break;
        }

        case core::TransferType::kRepair: {
          if (sa.p_flag == PFlag::kExport) continue;  // 禁多修
          if (sa.repair_used) continue;

          const int cap_deficit =
              stations[a].Deficit() - sa.usable_dst_q - sa.repair_q;
          const int remaining_broken = remaining_broken_at(a, sa);
          const int r_cap = std::min({remaining_broken, cap_deficit, e.capacity});
          if (r_cap <= 0) continue;

          std::vector<int> rn = repair_nodes;
          std::vector<double> rs = repair_sums;
          double rstar = repair_star;
          double rdep = repair_depot;
          if (!IsMember(repair_nodes, a)) {
            UpdateMaxSpanningStarIncremental(a, travel_time_matrix, rn, rs,
                                             rstar);
            UpdateDepotBoundsIncremental(a, travel_time_matrix, kDepot, rdep);
          }

          const double repair_slack =
              effective_budget -
              (tau_m * (rstar + 2.0 * rdep) + repair_action);
          if (repair_slack <= 0.0) continue;
          const int feas_q = static_cast<int>(repair_slack / t_repair);
          const int q = std::min(r_cap, feas_q);
          if (q <= 0) continue;

          if (truck_wall_of(truck_star, truck_depot, truck_load) >
              effective_budget) {
            continue;
          }

          repair_nodes = std::move(rn);
          repair_sums = std::move(rs);
          repair_star = rstar;
          repair_depot = rdep;
          repair_action += static_cast<double>(q) * t_repair;

          sa.p_flag = PFlag::kImport;
          sa.repair_used = true;
          sa.repair_q += q;
          units_received[a] += q;  // repair raises p, same idx dimension
          broken_pu_version[a]++;  // framework hook for Tier B
          accepted.push_back(core::Transfer::MakeRepair(a, q));
          break;
        }
      }
    }
  }

  // ===== PHASE 2: residual flow with lazy PQ, m-th marginals =====
  // Gather stations with remaining capacity.
  std::vector<int> surplus_remaining;
  std::vector<int> deficit_remaining;
  std::vector<int> repair_remaining;

  for (int sid : cluster_set) {
    if (sid == kDepot) continue;
    if (sid < 0 || sid >= static_cast<int>(stations.size())) continue;
    const auto& station = stations[sid];
    auto it = st.find(sid);
    const StationState state_copy =
        (it != st.end()) ? it->second : StationState{};

    const int remaining_surplus = station.Surplus() - units_sent[sid];
    if (remaining_surplus > 0 && state_copy.p_flag != PFlag::kImport) {
      surplus_remaining.push_back(sid);
    }

    const int remaining_deficit = station.Deficit() - units_received[sid];
    if (remaining_deficit > 0 && state_copy.p_flag != PFlag::kExport) {
      deficit_remaining.push_back(sid);
    }

    const int remaining_broken = station.BrokenCount() - broken_picked[sid] -
                                 state_copy.repair_q;
    if (remaining_broken > 0 && remaining_deficit > 0 &&
        state_copy.p_flag != PFlag::kExport) {
      repair_remaining.push_back(sid);
    }
  }

  // Precompute m-th marginals for surplus/deficit stations.
  MarginalCache mc;
  {
    std::vector<int> all_surplus = surplus_remaining;
    std::vector<int> all_deficit = deficit_remaining;
    // Also include Phase-1-active stations (their marginals may be needed even
    // if no residual; safety: just include all cluster stations with surplus
    // or deficit so repair_remaining entries can also look up).
    for (int sid : cluster_set) {
      if (sid == kDepot) continue;
      if (sid < 0 || sid >= static_cast<int>(stations.size())) continue;
      const auto& s = stations[sid];
      if (s.Surplus() > 0 && !IsMember(all_surplus, sid)) {
        all_surplus.push_back(sid);
      }
      if (s.Deficit() > 0 && !IsMember(all_deficit, sid)) {
        all_deficit.push_back(sid);
      }
    }
    mc.Precompute(all_surplus, all_deficit, stations, udf_at);
  }

  auto usable_score = [&](int s_id, int d_id) -> double {
    const double ds = mc.GetSurplus(s_id, units_sent[s_id]);
    const double dd = mc.GetDeficit(d_id, units_received[d_id]);
    return (ds + dd) / (2.0 * t_load);
  };
  auto repair_score = [&](int a) -> double {
    const auto state_it = st.find(a);
    const StationState state =
        (state_it != st.end()) ? state_it->second : StationState{};
    const int p = stations[a].x_current + units_received[a];
    const int b = stations[a].BrokenCount() - broken_picked[a] - state.repair_q;
    if (b <= 0 || p >= stations[a].capacity) {
      return 0.0;
    }
    const double before = udf_at_pb(a, p, b);
    const double after = udf_at_pb(a, p + 1, b - 1);
    const double marginal = before - after;
    return marginal > 0.0 && t_repair > 0.0 ? marginal / t_repair : 0.0;
  };

  // Populate Phase 2 lazy PQ.
  std::priority_queue<LazyEntry> lazy;
  for (int s_id : surplus_remaining) {
    for (int d_id : deficit_remaining) {
      if (s_id == d_id) continue;
      const double sc = usable_score(s_id, d_id);
      if (sc > 0.0) {
        lazy.push({core::TransferType::kUsable, s_id, d_id, sc, 0});
      }
    }
  }
  for (int a : repair_remaining) {
    const double sc = repair_score(a);
    if (sc > 0.0) {
      lazy.push({core::TransferType::kRepair, a, -1, sc, 0});
    }
  }
  // Broken pickup residuals are not added in Phase 2; Phase 1 can already take
  // the station-level pickup candidate up to its feasible quantity.

  while (!lazy.empty()) {
    const LazyEntry entry = lazy.top();
    lazy.pop();

    const int a = entry.station_a;
    const int b = entry.station_b;

    if (entry.type == core::TransferType::kUsable) {
      // Exhaustion / p-flag check
      auto& sa = st[a];
      auto& sb = st[b];
      if (sa.p_flag == PFlag::kImport) continue;
      if (sb.p_flag == PFlag::kExport) continue;

      const int surplus_left = stations[a].Surplus() - units_sent[a];
      const int deficit_left = stations[b].Deficit() - units_received[b];
      if (surplus_left <= 0 || deficit_left <= 0) continue;

      const double current = usable_score(a, b);
      if (current <= 0.0) continue;
      if (current < entry.score_at_insert * kScoreToleranceRatio) {
        lazy.push({core::TransferType::kUsable, a, b, current, 0});
        continue;
      }

      // Time feasibility (truck track).
      std::vector<int> tn = truck_nodes;
      std::vector<double> ts = truck_sums;
      double tstar = truck_star;
      double tdep = truck_depot;
      if (!IsMember(truck_nodes, a)) {
        UpdateMaxSpanningStarIncremental(a, travel_time_matrix, tn, ts, tstar);
        UpdateDepotBoundsIncremental(a, travel_time_matrix, kDepot, tdep);
      }
      if (!IsMember(truck_nodes, b) && b != a) {
        UpdateMaxSpanningStarIncremental(b, travel_time_matrix, tn, ts, tstar);
        UpdateDepotBoundsIncremental(b, travel_time_matrix, kDepot, tdep);
      }
      const double truck_slack =
          effective_budget - (tstar + 2.0 * tdep + truck_load);
      if (truck_slack <= 0.0) continue;
      const int feas_q = static_cast<int>(truck_slack / (2.0 * t_load));
      const int q = std::min({surplus_left, deficit_left, feas_q});
      if (q <= 0) continue;

      if (repair_wall_of(repair_star, repair_depot, repair_action) >
          effective_budget) {
        continue;
      }

      truck_nodes = std::move(tn);
      truck_sums = std::move(ts);
      truck_star = tstar;
      truck_depot = tdep;
      truck_load += 2.0 * q * t_load;

      if (sa.p_flag == PFlag::kNone) sa.p_flag = PFlag::kExport;
      if (sb.p_flag == PFlag::kNone) sb.p_flag = PFlag::kImport;
      sb.usable_dst_q += q;
      units_sent[a] += q;
      units_received[b] += q;
      accepted.push_back(core::Transfer::MakeUsable(a, b, q));
    } else if (entry.type == core::TransferType::kRepair) {
      auto& sa = st[a];
      if (sa.p_flag == PFlag::kExport) continue;

      const int remaining_broken = remaining_broken_at(a, sa);
      const int remaining_deficit = stations[a].Deficit() - units_received[a];
      if (remaining_broken <= 0 || remaining_deficit <= 0) continue;

      const double current = repair_score(a);
      if (current <= 0.0) continue;
      if (current < entry.score_at_insert * kScoreToleranceRatio) {
        lazy.push({core::TransferType::kRepair, a, -1, current, 0});
        continue;
      }

      std::vector<int> rn = repair_nodes;
      std::vector<double> rs = repair_sums;
      double rstar = repair_star;
      double rdep = repair_depot;
      if (!IsMember(repair_nodes, a)) {
        UpdateMaxSpanningStarIncremental(a, travel_time_matrix, rn, rs, rstar);
        UpdateDepotBoundsIncremental(a, travel_time_matrix, kDepot, rdep);
      }
      const double repair_slack =
          effective_budget - (tau_m * (rstar + 2.0 * rdep) + repair_action);
      if (repair_slack <= 0.0) continue;
      const int feas_q = static_cast<int>(repair_slack / t_repair);
      const int q = std::min({remaining_broken, remaining_deficit, feas_q});
      if (q <= 0) continue;

      if (truck_wall_of(truck_star, truck_depot, truck_load) >
          effective_budget) {
        continue;
      }

      repair_nodes = std::move(rn);
      repair_sums = std::move(rs);
      repair_star = rstar;
      repair_depot = rdep;
      repair_action += static_cast<double>(q) * t_repair;

      if (sa.p_flag == PFlag::kNone) sa.p_flag = PFlag::kImport;
      sa.repair_q += q;
      units_received[a] += q;
      broken_pu_version[a]++;  // framework hook for Tier B
      accepted.push_back(core::Transfer::MakeRepair(a, q));
    }
    // kBrokenPickup: not added to the Phase 2 lazy PQ.
  }

  const double cluster_time =
      std::max(truck_wall_of(truck_star, truck_depot, truck_load),
               repair_wall_of(repair_star, repair_depot, repair_action));
  return {accepted, cluster_time};
}

}  // namespace brpclust::evaluation::eats
