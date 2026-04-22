//
// Created by chkwon on 3/22/22.
//

#pragma once
#include "core/station.hpp"
#include <climits>
#include <optional>
#include <string>
#include <vector>

class Instance {
public:
    std::vector<std::vector<double>> dist_mtx;
    std::vector<std::vector<std::vector<double>>> dissatTable;
    std::vector<std::vector<std::vector<double>>> priorityTable;
    std::vector<std::vector<std::vector<double>>> priorityTableR;
    std::vector<double> service_time;
    std::vector<double> demands;
    std::vector<Station> networkInfo;
    int nbClients; // Number of clients (excluding the depot)
    double proportionRatio;
    bool isProportion = false;

    // File-based ctor: loads per-instance files from `instance_dir/{nbClient}_{instNo}/`.
    Instance(int nbClient, const std::string &instNo,
             std::optional<double> brokenProportion,
             const std::string &instance_dir);

    // In-memory ctor: skips all file I/O. Caller is responsible for
    // passing correctly shaped vectors that match the file-based convention:
    //   - dist_mtx: (nbClient+1) x (nbClient+1), depot at row/col 0
    //   - networkInfo: size nbClient+1, index 0 = depot (capacity=INT_MAX,
    //                  usableBike=INT_MAX, brokenBike=0, targetUsable=INT_MAX)
    //   - dissatTable: size nbClient+1, dissatTable[0] is an empty placeholder,
    //                  dissatTable[i] for i=1..nbClient = station i's EUDF grid
    //   - priorityTable / priorityTableR: size nbClient, indexed 0..nbClient-1
    //                  (i.e. priorityTable[i-1] corresponds to station i).
    // brokenProportion semantics identical to the file-based ctor.
    Instance(int nbClient,
             std::optional<double> brokenProportion,
             std::vector<std::vector<double>> dist_mtx,
             std::vector<Station> networkInfo,
             std::vector<std::vector<std::vector<double>>> dissatTable,
             std::vector<std::vector<std::vector<double>>> priorityTable,
             std::vector<std::vector<std::vector<double>>> priorityTableR);

    void readMatrixFromFile(const std::string &filepath);
    void readStationInfoFromFile(const std::string &filepath, bool proportion);
    void readDissatisTable(const std::string &filepath);
    void readPriorityTable(const std::string &filepath);
    void readPriorityTableR(const std::string &filepath);

private:
    // Common scalar initialization shared by both ctors.
    void initScalarFields(int nbClient, std::optional<double> brokenProportion);
};
