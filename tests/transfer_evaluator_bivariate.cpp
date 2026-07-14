#include <cassert>
#include <cmath>
#include <string>
#include <vector>

#include "core/station.hpp"
#include "core/transfer.hpp"
#include "evaluation/transfer_evaluator.hpp"
#include "problem/parameters.hpp"

namespace {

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

bool Close(double a, double b) { return std::abs(a - b) < 1e-12; }

}  // namespace

int main() {
  using brpclust::core::Transfer;
  using brpclust::evaluation::TransferEvaluator;

  std::vector<brpclust::core::Station> stations;
  stations.push_back(MakeStation(0, 0, 0, 0));
  stations.push_back(MakeStation(1, 8, 5, 2));
  stations.push_back(MakeStation(2, 2, 5, 1));

  const std::vector<int> target{0, 5, 5};
  auto udf_at_pb = [&](int station_id, int p, int b) {
    return 10.0 * std::abs(p - target[station_id]) + 5.0 * b;
  };
  auto udf_at = [&](int station_id, int p) {
    return udf_at_pb(station_id, p, stations[station_id].b_current);
  };

  Parameters params;
  TransferEvaluator evaluator(params, stations, udf_at, udf_at_pb);

  const std::vector<Transfer> transfers{
      Transfer::MakeUsable(1, 2, 1),
      Transfer::MakeBrokenPickup(1, 1),
      Transfer::MakeRepair(2, 1),
  };
  const auto result = evaluator.EvaluateTransfers(transfers);

  assert(Close(result.load_time, 240.0));
  assert(Close(result.udf_drop, 40.0));
  return 0;
}
