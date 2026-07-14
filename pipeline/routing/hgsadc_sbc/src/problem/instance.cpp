//
// Created by Runqiu on 09/10/2023.
// Tier B-0: file-based ctor now reads unified HDF5 (schema v1) instead of
// per-station txt. In-memory ctor is unchanged.
//

#include "problem/instance.hpp"

#include <cmath>
#include <climits>
#include <highfive/H5File.hpp>
#include <utility>


namespace {

std::vector<std::vector<double>> SliceAndDepad(
    const std::vector<std::vector<std::vector<double>>> &stack,
    int station_zero_based,
    int capacity_i) {
    const auto &slab = stack[station_zero_based];
    std::vector<std::vector<double>> out(
        capacity_i + 1, std::vector<double>(capacity_i + 1, 0.0));
    for (int p = 0; p <= capacity_i; ++p) {
        for (int b = 0; b <= capacity_i; ++b) {
            double v = slab[p][b];
            out[p][b] = std::isnan(v) ? 0.0 : v;
        }
    }
    return out;
}

}  // namespace


void Instance::initScalarFields(int nbClient, std::optional<double> brokenProportion) {
    nbClients = nbClient;
    isProportion = brokenProportion.has_value();
    proportionRatio = brokenProportion.value_or(0.0);
}

Instance::Instance(int nbClient, const std::string &instNo,
                   std::optional<double> brokenProportion,
                   const std::string &instance_dir) {
    initScalarFields(nbClient, brokenProportion);

    const std::string h5_path =
        instance_dir + "/" + std::to_string(nbClient) + "_" + instNo + ".h5";

    HighFive::File file(h5_path, HighFive::File::ReadOnly);

    // time_matrix: (N+1) x (N+1), seconds.
    file.getDataSet("/time_matrix").read(dist_mtx);

    // /stations per-field arrays.
    std::vector<int> cap_arr;
    std::vector<int> cur_usable;
    std::vector<int> cur_broken;
    std::vector<int> target_usable;
    file.getDataSet("/stations/capacity").read(cap_arr);
    file.getDataSet("/stations/current_usable").read(cur_usable);
    file.getDataSet("/stations/current_broken").read(cur_broken);
    file.getDataSet("/stations/target_usable").read(target_usable);

    networkInfo.reserve(nbClients + 1);
    networkInfo.emplace_back(0, INT_MAX, 0, INT_MAX, INT_MAX);
    for (int i = 0; i < nbClients; ++i) {
        const int id = i + 1;
        const int capacity = cap_arr[i];
        const int usable = cur_usable[i];
        const int target = target_usable[i];
        int broken = cur_broken[i];
        if (isProportion) {
            if (usable > target) {
                broken = 0;
            } else {
                broken = static_cast<int>(
                    std::ceil(proportionRatio * (target - usable)));
                broken = std::min(broken, capacity - usable);
            }
        }
        networkInfo.emplace_back(id, usable, broken, target, capacity);
    }

    // /eudf/* 3D tables.
    std::vector<std::vector<std::vector<double>>> dissat_stack;
    std::vector<std::vector<std::vector<double>>> bcrf_truck_stack;
    std::vector<std::vector<std::vector<double>>> bcrf_repair_stack;
    file.getDataSet("/eudf/dissat_table").read(dissat_stack);
    file.getDataSet("/eudf/bcrf_truck").read(bcrf_truck_stack);
    file.getDataSet("/eudf/bcrf_repair").read(bcrf_repair_stack);

    // Legacy indexing:
    //   dissatTable: 1-based with placeholder at [0]
    //   priorityTable / priorityTableR: 0-based
    dissatTable.emplace_back();
    for (int i = 0; i < nbClients; ++i) {
        const int cap_i = cap_arr[i];
        dissatTable.push_back(SliceAndDepad(dissat_stack, i, cap_i));
        priorityTable.push_back(SliceAndDepad(bcrf_truck_stack, i, cap_i));
        priorityTableR.push_back(SliceAndDepad(bcrf_repair_stack, i, cap_i));
    }
}

Instance::Instance(int nbClient,
                   std::optional<double> brokenProportion,
                   std::vector<std::vector<double>> dist_mtx_in,
                   std::vector<Station> networkInfo_in,
                   std::vector<std::vector<std::vector<double>>> dissatTable_in,
                   std::vector<std::vector<std::vector<double>>> priorityTable_in,
                   std::vector<std::vector<std::vector<double>>> priorityTableR_in) {
    initScalarFields(nbClient, brokenProportion);
    dist_mtx = std::move(dist_mtx_in);
    networkInfo = std::move(networkInfo_in);
    dissatTable = std::move(dissatTable_in);
    priorityTable = std::move(priorityTable_in);
    priorityTableR = std::move(priorityTableR_in);
}

// Legacy stubs retained for header ABI; no longer invoked.
void Instance::readMatrixFromFile(const std::string & /*filepath*/) {}
void Instance::readStationInfoFromFile(const std::string & /*filepath*/,
                                       bool /*proportion*/) {}
void Instance::readDissatisTable(const std::string & /*filepath*/) {}
void Instance::readPriorityTable(const std::string & /*filepath*/) {}
void Instance::readPriorityTableR(const std::string & /*filepath*/) {}
