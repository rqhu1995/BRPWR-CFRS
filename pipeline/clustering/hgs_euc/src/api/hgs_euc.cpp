#include "api/hgs_euc.hpp"

#include <memory>

#include "hgs/hgs_algorithm.hpp"
#include "problem/bike_clustering_problem.hpp"
#include "utils/timer_utils.hpp"

namespace brpclust::api {

ClusteringResult SolveClustering(Parameters params) {
  utils::Timer timer;
  timer.Start();

  auto problem = std::make_shared<problem::BikeClusteringProblem>(params);
  problem->LoadData(params.GetStationDataPath(),
                    params.GetDurationMatrixPath());

  hgs::HGSAlgorithm hgs(problem, params);
  core::Solution best = hgs.Run();

  ClusteringResult result;
  result.solution = std::move(best);
  result.objective = hgs.GetBestObjective();
  result.iterations = hgs.GetCurrentIteration();
  result.elapsed_sec = timer.ElapsedSeconds();
  return result;
}

}  // namespace brpclust::api
