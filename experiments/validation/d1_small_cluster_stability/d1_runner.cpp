// D1: Small-cluster stability experiment driver.
//
// Setup: load Paper 1's 200-station NYC instance (200_1), partition the
// 200 non-depot stations into 8 disjoint 25-station clusters (deterministic,
// seeded shuffle), and for each cluster run HGSADC-SBC library `Solve` with
// 5 different GA seeds. Per-cluster fixed params: 1 truck, 1 repairer,
// vehicle capacity 25, repair time 300s, loading time 60s, route time
// budget 3600s, GA wall-clock cap 60s.
//
// Outputs (CSV):
//   d1_cluster_samples.csv  — (cluster_id, rank, global_station_id) for D2 reuse
//   d1_results.csv          — one row per run (8 × 5 = 40 rows)
//
// Usage:
//   d1_runner <base_instance_dir> <output_dir>
//   defaults: base=../../BRPWR-HGSADC-SBC/Instances, out=.

#include "api/hgsadc_sbc.hpp"
#include "config/solver_config.hpp"
#include "core/individual.hpp"
#include "problem/instance.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace {

struct ClusterSample {
    int id;
    std::vector<int> globalIds;
};

struct RunResult {
    int clusterId;
    int seedIndex;
    unsigned seedValue;
    double wallClockSec;
    double objVal;
    bool feasible;
    std::string termination;
};

// D2 invariant checks on a single (sub-instance, Individual) pair.
struct D2Checks {
    bool distMtxShapeOk = true;      // dist_mtx is (K+1) x (K+1)
    bool depotBookendOk = true;      // every route starts and ends at depot (0)
    bool stationIdRangeOk = true;    // every route node station in [0, K]
    bool depotDissatGuarded = true;  // dissatisfactions populated only for stations 1..K
    std::string firstViolation;      // empty if all pass
    bool allOk() const {
        return distMtxShapeOk && depotBookendOk && stationIdRangeOk && depotDissatGuarded;
    }
};

D2Checks checkD2Invariants(const Instance &sub, const Individual &best, int K) {
    D2Checks c;
    // (1) sub-Instance dist_mtx shape
    if (sub.dist_mtx.size() != static_cast<std::size_t>(K + 1)) {
        c.distMtxShapeOk = false;
        c.firstViolation = "dist_mtx outer dim != K+1";
    } else {
        for (const auto &row : sub.dist_mtx) {
            if (row.size() != static_cast<std::size_t>(K + 1)) {
                c.distMtxShapeOk = false;
                c.firstViolation = "dist_mtx row dim != K+1";
                break;
            }
        }
    }

    // (2) routes depot-bookended
    auto checkBookend = [&](const auto &schemes) -> bool {
        for (const auto &scheme : schemes) {
            if (scheme.empty() || scheme.front()->station != 0 ||
                scheme.back()->station != 0) {
                return false;
            }
        }
        return true;
    };
    if (!checkBookend(best.repositionSchemeVectorTruck)) {
        c.depotBookendOk = false;
        if (c.firstViolation.empty())
            c.firstViolation = "truck route not depot-bookended";
    }
    if (!checkBookend(best.repositionSchemeVectorRepairer)) {
        c.depotBookendOk = false;
        if (c.firstViolation.empty())
            c.firstViolation = "repairer route not depot-bookended";
    }

    // (3) station IDs in [0, K]
    auto checkIds = [&](const auto &schemes) -> bool {
        for (const auto &scheme : schemes) {
            for (const auto &node : scheme) {
                if (node->station < 0 || node->station > K) return false;
            }
        }
        return true;
    };
    if (!checkIds(best.repositionSchemeVectorTruck) ||
        !checkIds(best.repositionSchemeVectorRepairer)) {
        c.stationIdRangeOk = false;
        if (c.firstViolation.empty())
            c.firstViolation = "station ID out of [0, K]";
    }

    // (4) Depot EUDF guard (proxy: feasibility-check loop in Individual.cpp runs
    //     i=1..nbClients and skips station 0, so dissatisfactions has exactly K
    //     entries when feasible. If depot were accidentally queried, size would
    //     be K+1).
    if (best.eval.isFeasible) {
        if (best.eval.dissatisfactions.size() != static_cast<std::size_t>(K)) {
            c.depotDissatGuarded = false;
            if (c.firstViolation.empty())
                c.firstViolation = "dissatisfactions.size() != K";
        }
    }
    // If infeasible, dissatisfactions is not populated (Individual.cpp:459-467
    // only fills it on the feasible branch), so the check is vacuously true.

    return c;
}

std::vector<ClusterSample> partitionClusters(int nbBase, int nbClusters,
                                             int cSize, unsigned seed) {
    std::vector<int> pool(nbBase);
    std::iota(pool.begin(), pool.end(), 1);
    std::mt19937 rng(seed);
    std::shuffle(pool.begin(), pool.end(), rng);

    std::vector<ClusterSample> out;
    out.reserve(nbClusters);
    for (int c = 0; c < nbClusters; ++c) {
        ClusterSample cs;
        cs.id = c;
        cs.globalIds.assign(pool.begin() + c * cSize,
                            pool.begin() + (c + 1) * cSize);
        std::sort(cs.globalIds.begin(), cs.globalIds.end());
        out.push_back(std::move(cs));
    }
    return out;
}

Instance makeSubInstance(const Instance &base, const ClusterSample &cs) {
    const int K = static_cast<int>(cs.globalIds.size());

    std::vector<std::vector<double>> distMtx(K + 1, std::vector<double>(K + 1, 0.0));
    for (int i = 0; i <= K; ++i) {
        const int gi = (i == 0) ? 0 : cs.globalIds[i - 1];
        for (int j = 0; j <= K; ++j) {
            const int gj = (j == 0) ? 0 : cs.globalIds[j - 1];
            distMtx[i][j] = base.dist_mtx[gi][gj];
        }
    }

    std::vector<Station> networkInfo;
    networkInfo.reserve(K + 1);
    networkInfo.push_back(base.networkInfo[0]);
    for (int i = 1; i <= K; ++i) {
        const Station &src = base.networkInfo[cs.globalIds[i - 1]];
        networkInfo.emplace_back(i, src.usableBike, src.brokenBike,
                                 src.targetUsable, src.capacity);
    }

    std::vector<std::vector<std::vector<double>>> dissatTable(K + 1);
    for (int i = 1; i <= K; ++i) {
        dissatTable[i] = base.dissatTable[cs.globalIds[i - 1]];
    }

    std::vector<std::vector<std::vector<double>>> priorityTable(K);
    std::vector<std::vector<std::vector<double>>> priorityTableR(K);
    for (int i = 1; i <= K; ++i) {
        priorityTable[i - 1] = base.priorityTable[cs.globalIds[i - 1] - 1];
        priorityTableR[i - 1] = base.priorityTableR[cs.globalIds[i - 1] - 1];
    }

    return Instance(K, std::nullopt,
                    std::move(distMtx), std::move(networkInfo),
                    std::move(dissatTable),
                    std::move(priorityTable), std::move(priorityTableR));
}

void writeClusterSamples(const std::string &path,
                         const std::vector<ClusterSample> &clusters) {
    std::ofstream out(path);
    out << "cluster_id,rank,global_station_id\n";
    for (const auto &cs : clusters) {
        for (std::size_t i = 0; i < cs.globalIds.size(); ++i) {
            out << cs.id << "," << i << "," << cs.globalIds[i] << "\n";
        }
    }
}

void printSummary(const std::vector<RunResult> &runs,
                  int nbClusters, int nbSeeds, double timeCapSec) {
    std::cout << "\n[D1 summary]\n";
    std::cout << std::setw(8) << "cluster" << std::setw(12) << "med_time"
              << std::setw(14) << "obj_mean" << std::setw(12) << "obj_std"
              << std::setw(10) << "std%" << std::setw(10) << "feasible"
              << "\n";
    std::cout << std::fixed;

    std::vector<double> clusterMedianTimes;
    std::vector<double> clusterStdPcts;
    int totalFeasible = 0;

    for (int c = 0; c < nbClusters; ++c) {
        std::vector<double> times, objs;
        int feasCount = 0;
        for (const auto &r : runs) {
            if (r.clusterId == c) {
                times.push_back(r.wallClockSec);
                objs.push_back(r.objVal);
                if (r.feasible) ++feasCount;
            }
        }
        if (times.empty()) continue;
        totalFeasible += feasCount;
        std::sort(times.begin(), times.end());
        const double medTime = times[times.size() / 2];
        const double mean = std::accumulate(objs.begin(), objs.end(), 0.0) /
                            static_cast<double>(objs.size());
        double var = 0.0;
        for (double v : objs) var += (v - mean) * (v - mean);
        const double stddev = std::sqrt(var / static_cast<double>(objs.size()));
        const double stdPct = (mean != 0.0) ? 100.0 * stddev / mean : 0.0;

        clusterMedianTimes.push_back(medTime);
        clusterStdPcts.push_back(stdPct);

        std::cout << std::setw(8) << c
                  << std::setw(12) << std::setprecision(3) << medTime
                  << std::setw(14) << std::setprecision(3) << mean
                  << std::setw(12) << std::setprecision(3) << stddev
                  << std::setw(9) << std::setprecision(2) << stdPct << "%"
                  << std::setw(7) << feasCount << "/" << nbSeeds
                  << "\n";
    }

    std::sort(clusterMedianTimes.begin(), clusterMedianTimes.end());
    const double medOfMeds =
        clusterMedianTimes.empty()
            ? 0.0
            : clusterMedianTimes[clusterMedianTimes.size() / 2];
    const double maxStdPct =
        clusterStdPcts.empty()
            ? 0.0
            : *std::max_element(clusterStdPcts.begin(), clusterStdPcts.end());
    const int totalRuns = nbClusters * nbSeeds;

    std::cout << "\n[D1 pass criteria]\n";
    std::cout << "  (1) cluster-median solve time: " << std::setprecision(3)
              << medOfMeds << "s  < 20s  "
              << (medOfMeds < 20.0 ? "PASS" : "FAIL") << "\n";
    std::cout << "  (2) max per-cluster obj std%: " << std::setprecision(2)
              << maxStdPct << "%  < 5%  "
              << (maxStdPct < 5.0 ? "PASS" : "FAIL") << "\n";
    std::cout << "  (3) feasibility: " << totalFeasible << "/" << totalRuns
              << "  must = " << totalRuns << "  "
              << (totalFeasible == totalRuns ? "PASS" : "FAIL") << "\n";
    std::cout << "  (note) wall-clock cap was " << timeCapSec
              << "s; any cluster hitting it counts toward 'timeout' terminations\n";
}

} // namespace

int main(int argc, char *argv[]) {
    const std::string baseDir =
        (argc > 1) ? argv[1] : "../../BRPWR-HGSADC-SBC/Instances";
    const std::string outDir = (argc > 2) ? argv[2] : ".";

    const int nbBase = 200;
    const int baseInstNo = 1;
    const int cSize = 25;
    const int nbClusters = 8;
    const int nbSeeds = 5;
    const unsigned clusterSamplerSeed = 42;
    const std::vector<unsigned> gaSeeds = {100, 101, 102, 103, 104};
    const double gaTimeLimitSec = 60.0;

    std::filesystem::create_directories(outDir);

    std::cout << "[D1] loading base instance " << nbBase << "_" << baseInstNo
              << " from " << baseDir << "\n";
    Instance base(nbBase, std::to_string(baseInstNo), std::nullopt, baseDir);
    std::cout << "[D1] base loaded (nbClients=" << base.nbClients << ")\n";

    const auto clusters =
        partitionClusters(nbBase, nbClusters, cSize, clusterSamplerSeed);
    writeClusterSamples(outDir + "/d1_cluster_samples.csv", clusters);
    std::cout << "[D1] sampled " << nbClusters << " disjoint clusters of size "
              << cSize << " (seed=" << clusterSamplerSeed << ")\n";

    std::ofstream resultsCsv(outDir + "/d1_results.csv");
    resultsCsv << "cluster_id,seed_index,seed_value,wall_clock_sec,obj_val,"
                  "feasible,termination\n";
    resultsCsv << std::fixed << std::setprecision(6);

    std::ofstream diagCsv(outDir + "/d2_diagnostics.csv");
    diagCsv << "cluster_id,seed_index,seed_value,dist_mtx_shape_ok,"
               "depot_bookend_ok,station_id_range_ok,depot_dissat_guarded,"
               "all_ok,first_violation\n";

    std::vector<RunResult> allRuns;
    allRuns.reserve(static_cast<std::size_t>(nbClusters) * nbSeeds);
    int totalD2Violations = 0;

    for (const auto &cs : clusters) {
        std::cout << "[D1] cluster " << cs.id << " (global IDs "
                  << cs.globalIds.front() << ".." << cs.globalIds.back()
                  << ")\n";
        Instance subInstance = makeSubInstance(base, cs);

        for (int si = 0; si < nbSeeds; ++si) {
            SolverConfig cfg;
            cfg.instance.nbStns = cSize;
            cfg.instance.nbInst = baseInstNo;
            cfg.ops.nbTrucks = 1;
            cfg.ops.nbRepairers = 1;
            cfg.ops.vehicleCapacity = 25;
            cfg.ops.repairTime = 300;
            cfg.ops.loadingTime = 60;
            cfg.ops.routeTimeBudget = 3600.0;
            cfg.algo.gaTimeLimit = gaTimeLimitSec;
            cfg.algo.seed = gaSeeds[si];

            const auto t0 = std::chrono::steady_clock::now();
            Individual best = Solve(subInstance, cfg);
            const double elapsed = std::chrono::duration<double>(
                                       std::chrono::steady_clock::now() - t0)
                                       .count();

            RunResult r;
            r.clusterId = cs.id;
            r.seedIndex = si;
            r.seedValue = gaSeeds[si];
            r.wallClockSec = elapsed;
            r.objVal = best.eval.objVal;
            r.feasible = best.eval.isFeasible;
            r.termination =
                (elapsed >= gaTimeLimitSec - 0.5) ? "timeout" : "no_improvement";
            allRuns.push_back(r);

            resultsCsv << r.clusterId << "," << r.seedIndex << ","
                       << r.seedValue << "," << r.wallClockSec << ","
                       << r.objVal << "," << (r.feasible ? 1 : 0) << ","
                       << r.termination << "\n";
            resultsCsv.flush();

            const D2Checks d2 = checkD2Invariants(subInstance, best, cSize);
            if (!d2.allOk()) ++totalD2Violations;
            diagCsv << r.clusterId << "," << r.seedIndex << "," << r.seedValue
                    << "," << (d2.distMtxShapeOk ? 1 : 0) << ","
                    << (d2.depotBookendOk ? 1 : 0) << ","
                    << (d2.stationIdRangeOk ? 1 : 0) << ","
                    << (d2.depotDissatGuarded ? 1 : 0) << ","
                    << (d2.allOk() ? 1 : 0) << ","
                    << "\"" << d2.firstViolation << "\"\n";
            diagCsv.flush();

            std::cout << "  seed " << r.seedValue << " -> "
                      << std::setprecision(2) << r.wallClockSec << "s, obj="
                      << std::setprecision(4) << r.objVal << ", "
                      << (r.feasible ? "feasible" : "INFEASIBLE") << ", "
                      << r.termination
                      << (d2.allOk() ? "" : " [D2: " + d2.firstViolation + "]")
                      << "\n";
        }
    }
    resultsCsv.close();
    diagCsv.close();

    printSummary(allRuns, nbClusters, nbSeeds, gaTimeLimitSec);

    std::cout << "\n[D2 diagnostic summary]\n";
    const int totalRuns = nbClusters * nbSeeds;
    std::cout << "  invariant violations: " << totalD2Violations << " / "
              << totalRuns << "  "
              << (totalD2Violations == 0 ? "PASS" : "FAIL") << "\n";
    return 0;
}
