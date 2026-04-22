#pragma once

#include "problem/instance.hpp"

#include <vector>

// Station priority lookups (table-based, precomputed per station).
double getPriority(Instance &instance, const int &station, const int &curUsable, const int &curBroken);
double getPriorityR(Instance &instance, const int &station, const int &curUsable, const int &curBroken);

// Clean up a 2D route container: combine consecutive duplicate nodes, ensure
// each route starts and ends with the depot (0), and for repairer routes also
// remove any intermediate depot entries.
void combineTheConsecutiveDuplicateNode(std::vector<std::vector<int>> &routes, bool isRepairer);
