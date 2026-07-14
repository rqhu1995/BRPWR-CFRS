#include <cassert>
#include <cmath>
#include <filesystem>
#include <string>
#include <unordered_set>
#include <vector>

#include "core/station.hpp"
#include "evaluation/edge_score_cache.hpp"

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
  using brpclust::evaluation::EdgeScoreCache;

  std::vector<brpclust::core::Station> stations;
  stations.push_back(MakeStation(0, 0, 0, 0));   // depot
  stations.push_back(MakeStation(1, 8, 5, 2));   // surplus + broken pickup
  stations.push_back(MakeStation(2, 2, 5, 1));   // deficit + repair
  stations.push_back(MakeStation(3, 4, 4, 3));   // balanced + broken pickup

  const std::vector<int> target{0, 5, 5, 4};
  const std::vector<int> broken{0, 2, 1, 3};
  auto udf_at = [&](int station_id, int p) {
    return 10.0 * std::abs(p - target[station_id]) +
           5.0 * broken[station_id];
  };
  auto udf_at_pb = [&](int station_id, int p, int b) {
    return 10.0 * std::abs(p - target[station_id]) + 5.0 * b;
  };

  EdgeScoreCache fresh;
  fresh.Initialize(stations, udf_at, udf_at_pb, 60.0, 300.0);

  const std::unordered_set<int> cluster{1, 2, 3};
  const auto fresh_edges = fresh.GetEdgesForCluster(cluster);
  const auto fresh_broken = fresh.GetBrokenPickupCandidates(cluster);
  const auto fresh_repair = fresh.GetRepairCandidates(cluster);
  assert(fresh_edges.size() == 1);
  assert(fresh_broken.size() == 3);
  assert(fresh_repair.size() == 1);

  const auto path =
      std::filesystem::current_path() / "edge_score_cache_roundtrip_test.bin";
  std::filesystem::remove(path);
  assert(fresh.SaveToFile(path.string()));

  EdgeScoreCache loaded;
  assert(loaded.LoadFromFile(path.string()));
  const auto loaded_edges = loaded.GetEdgesForCluster(cluster);
  const auto loaded_broken = loaded.GetBrokenPickupCandidates(cluster);
  const auto loaded_repair = loaded.GetRepairCandidates(cluster);
  std::filesystem::remove(path);

  assert(loaded_edges.size() == fresh_edges.size());
  assert(loaded_broken.size() == fresh_broken.size());
  assert(loaded_repair.size() == fresh_repair.size());

  assert(loaded_edges[0].surplus_id_ == fresh_edges[0].surplus_id_);
  assert(loaded_edges[0].deficit_id_ == fresh_edges[0].deficit_id_);
  assert(loaded_edges[0].capacity_ == fresh_edges[0].capacity_);
  assert(Close(loaded_edges[0].score_, fresh_edges[0].score_));

  for (std::size_t i = 0; i < fresh_broken.size(); ++i) {
    assert(loaded_broken[i].station_id == fresh_broken[i].station_id);
    assert(loaded_broken[i].capacity == fresh_broken[i].capacity);
    assert(Close(loaded_broken[i].score, fresh_broken[i].score));
  }
  for (std::size_t i = 0; i < fresh_repair.size(); ++i) {
    assert(loaded_repair[i].station_id == fresh_repair[i].station_id);
    assert(loaded_repair[i].capacity == fresh_repair[i].capacity);
    assert(Close(loaded_repair[i].score, fresh_repair[i].score));
  }

  return 0;
}
