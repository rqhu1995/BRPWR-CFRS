#include <cassert>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

#include "core/cluster.hpp"
#include "core/station.hpp"
#include "core/transfer.hpp"
#include "evaluation/edge_score_cache.hpp"
#include "evaluation/eats.hpp"
#include "problem/parameters.hpp"

namespace {

void Require(bool condition) {
  if (!condition) {
    std::abort();
  }
}

brpclust::core::Station MakeStation(int id, int current, int target,
                                    int broken) {
  brpclust::core::StationParams params;
  params.sys_id = "s" + std::to_string(id);
  params.index_id = id;
  params.capacity = 10;
  params.x_current = current;
  params.x_star = target;
  params.b_current = broken;
  return brpclust::core::Station(params);
}

void RunOneCase(double p_weight, double b_weight) {
  using brpclust::core::TransferType;

  std::vector<brpclust::core::Station> stations;
  stations.push_back(MakeStation(0, 0, 0, 0));
  stations.push_back(MakeStation(1, 0, 1, 1));

  auto udf_at_pb = [&](int station_id, int p, int b) {
    if (station_id == 0) return 0.0;
    return p_weight * std::abs(p - 1) + b_weight * b;
  };
  auto udf_at = [&](int station_id, int p) {
    return udf_at_pb(station_id, p, stations[station_id].b_current);
  };

  Parameters params;

  brpclust::evaluation::EdgeScoreCache edge_cache;
  edge_cache.Initialize(stations, udf_at, udf_at_pb, params.GetLoadTime(),
                        params.GetRepairTime());

  brpclust::evaluation::DurationMatrix travel(2, std::vector<double>(2, 0.0));
  travel[0][1] = 10.0;
  travel[1][0] = 10.0;

  brpclust::core::Cluster cluster;
  cluster.medoid_id = 1;
  cluster.station_ids = {1};

  auto [accepted, cluster_time] =
      brpclust::evaluation::eats::SelectActivatedTransfers(
          cluster, stations, travel, params, udf_at, udf_at_pb, edge_cache);
  (void)cluster_time;

  Require(!accepted.empty());

  int broken_consumed = 0;
  for (const auto& t : accepted) {
    if (t.station_a == 1 &&
        (t.type == TransferType::kBrokenPickup ||
         t.type == TransferType::kRepair)) {
      broken_consumed += t.quantity;
    }
  }

  Require(broken_consumed <= stations[1].BrokenCount());
}

}  // namespace

int main() {
  RunOneCase(/*p_weight=*/100.0, /*b_weight=*/100.0);
  RunOneCase(/*p_weight=*/1000.0, /*b_weight=*/1.0);
  return 0;
}
