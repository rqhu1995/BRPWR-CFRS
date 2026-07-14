#include "utils/utils.hpp"

#include <algorithm>

double getPriority(Instance &instance, const int &station, const int &curUsable, const int &curBroken) {
    return instance.priorityTable[station - 1][curUsable][curBroken];
}

double getPriorityR(Instance &instance, const int &station, const int &curUsable, const int &curBroken) {
    return instance.priorityTableR[station - 1][curUsable][curBroken];
}

void combineTheConsecutiveDuplicateNode(std::vector<std::vector<int>> &routes, bool isRepairer) {
    for (auto &route : routes) {
        // Short-circuit order matters: size check must come first. Otherwise
        // route[0]/route[1] trips _GLIBCXX_ASSERTIONS when route.size() < 2
        // (e.g. a trivially empty route handed in during GA perturbation).
        if (route.size() == 2 && route[0] == 0 && route[1] == 0) { continue; }
        auto it = std::unique(route.begin(), route.end());
        route.resize(std::distance(route.begin(), it));
        if (route.empty() || route[0] != 0) { route.insert(route.begin(), 0); }
        if (route.empty() || route.back() != 0) { route.push_back(0); }
        if (isRepairer && route.size() > 2) {
            auto first = route.begin() + 1;
            auto last = route.end() - 1;
            route.erase(std::remove(first, last, 0), last);
        }
    }
}
