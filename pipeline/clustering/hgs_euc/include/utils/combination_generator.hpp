#pragma once
#include <numeric>
#include <vector>

// Helper class to generate combinations without while(true) loops
template <typename T> class CombinationGenerator {
private:
  std::vector<T> elements_;
  std::size_t combination_size_;
  std::vector<std::size_t> indices_;
  bool finished_{};

  void Advance() {
    // Find the rightmost index that can be incremented
    std::size_t size_i = combination_size_ - 1;
    while (size_i < combination_size_ &&
           indices_[size_i] == elements_.size() - combination_size_ + size_i) {
      if (size_i == 0) {
        finished_ = true;
        return;
      }
      --size_i;
    }

    // Increment the found index and reset all indices to its right
    ++indices_[size_i];
    for (std::size_t j = size_i + 1; j < combination_size_; ++j) {
      indices_[j] = indices_[j - 1] + 1;
    }
  }

public:
  CombinationGenerator(const std::vector<T> &elems,
                       std::size_t combination_size)
      : elements_(elems), combination_size_(combination_size) {
    if (combination_size_ > elements_.size() || combination_size_ == 0) {
      finished_ = true;
    } else {
      indices_.resize(combination_size_);
      std::iota(indices_.begin(), indices_.end(), 0);
    }
  }

  bool HasNext() const { return !finished_; }

  std::vector<T> Next() {
    if (finished_) {
      return {};
    }

    // Build current combination
    std::vector<T> result;
    result.reserve(combination_size_);
    for (std::size_t idx : indices_) {
      result.push_back(elements_[idx]);
    }

    // Advance to next combination
    Advance();

    return result;
  }
};