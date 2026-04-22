#pragma once

#include <algorithm>
#include <numeric>
#include <vector>

namespace brpclust::utils {

// Sort indices by values
// Returns a vector of indices that would sort the original vector
// Example: values = [30, 10, 20] -> returns [1, 2, 0] (ascending) or [0, 2, 1]
// (descending)
template <typename T>
std::vector<int> ArgSort(const std::vector<T>& values,
                         const bool descending = false) {
  std::vector<int> indices(values.size());
  std::iota(indices.begin(), indices.end(), 0);

  if (descending) {
    std::ranges::sort(indices, [&values](int lhs, int rhs) {
      return values[lhs] > values[rhs];
    });
  } else {
    std::ranges::sort(indices, [&values](int lhs, int rhs) {
      return values[lhs] < values[rhs];
    });
  }

  return indices;
}

// Sort pairs by the first element
template <typename T1, typename T2>
void SortPairsByFirst(std::vector<std::pair<T1, T2>>& pairs,
                      const bool descending = false) {
  if (descending) {
    std::ranges::sort(pairs, [](const auto& lhs, const auto& rhs) {
      return lhs.first > rhs.first;
    });
  } else {
    std::ranges::sort(pairs, [](const auto& lhs, const auto& rhs) {
      return lhs.first < rhs.first;
    });
  }
}

// Sort pairs by the second element
template <typename T1, typename T2>
void SortPairsBySecond(std::vector<std::pair<T1, T2>>& pairs,
                       const bool descending = false) {
  if (descending) {
    std::ranges::sort(pairs, [](const auto& lhs, const auto& rhs) {
      return lhs.second > rhs.second;
    });
  } else {
    std::ranges::sort(pairs, [](const auto& lhs, const auto& rhs) {
      return lhs.second < rhs.second;
    });
  }
}

// Sort with a custom key function (like Python's sorted(key=...))
// Example: SortByKey(students, [](const Student& s) { return s.grade; }, true);
template <typename T, typename KeyFunc>
void SortByKey(std::vector<T>& vec, KeyFunc key_func,
               const bool descending = false) {
  if (descending) {
    std::ranges::sort(vec, [&key_func](const T& lhs, const T& rhs) {
      return key_func(lhs) > key_func(rhs);
    });
  } else {
    std::ranges::sort(vec, [&key_func](const T& lhs, const T& rhs) {
      return key_func(lhs) < key_func(rhs);
    });
  }
}

// Sort vector in ascending order (convenience wrapper)
template <typename T>
void SortAscending(std::vector<T>& vec) {
  std::ranges::sort(vec);
}

// Sort vector in descending order (convenience wrapper)
template <typename T>
void SortDescending(std::vector<T>& vec) {
  std::ranges::sort(vec, std::ranges::greater{});
}

}  // namespace brpclust::utils
