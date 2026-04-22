#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <random>
#include <thread>
#include <vector>

namespace brpclust::utils {

// Global seed storage for reproducibility
// When set to non-zero, thread-local RNGs will be seeded deterministically
namespace detail {
// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
inline std::atomic<unsigned int> g_base_seed{0};
inline std::atomic<bool> g_seed_initialized{false};
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)
}  // namespace detail

// Deterministic seed mixer (boost::hash_combine scheme).
// Produces a well-distributed combined hash from two unsigned ints,
// suitable for deriving per-iteration or per-pair RNG seeds.
inline unsigned int MixSeeds(unsigned int seed, unsigned int index) {
  seed ^= index + 0x9e3779b9 + (seed << 6) + (seed >> 2);
  return seed;
}

// Initialize the global random seed for reproducibility
// Call this once at the start of the algorithm
// If seed == 0, uses system time (non-reproducible)
// Returns the actual seed used (for logging)
inline unsigned int InitializeRandomSeed(int seed) {
  unsigned int actual_seed = 0;
  if (seed == 0) {
    // Use high-resolution clock for better randomness
    actual_seed = static_cast<unsigned int>(
        std::chrono::high_resolution_clock::now().time_since_epoch().count());
  } else {
    actual_seed = static_cast<unsigned int>(seed);
  }
  detail::g_base_seed.store(actual_seed, std::memory_order_release);
  detail::g_seed_initialized.store(true, std::memory_order_release);
  return actual_seed;
}

// Get the current global seed (returns 0 if not initialized)
inline unsigned int GetGlobalSeed() {
  return detail::g_base_seed.load(std::memory_order_acquire);
}

// Check if global seed has been initialized
inline bool IsRandomSeedInitialized() {
  return detail::g_seed_initialized.load(std::memory_order_acquire);
}

// Thread-safe random number generator
// Returns a reference to thread-local RNG instance.
//
// NOTE: The automatic initial seeding uses std::hash<std::thread::id> which
// is NOT deterministic across runs or machines.  For reproducibility in
// parallel regions, callers MUST explicitly call SeedThreadLocalRNG() with a
// deterministic seed (e.g., MixSeeds(base_seed, iteration_index)) before
// performing any RNG-dependent work.  The automatic seeding here serves only
// as a reasonable non-reproducible fallback.
inline std::mt19937& GetThreadLocalRNG() {
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
  thread_local std::mt19937 thread_rng = []() {
    if (detail::g_seed_initialized.load(std::memory_order_acquire)) {
      const unsigned int base_seed =
          detail::g_base_seed.load(std::memory_order_acquire);
      const auto thread_hash =
          std::hash<std::thread::id>{}(std::this_thread::get_id());
      return std::mt19937(base_seed +
                          static_cast<unsigned int>(thread_hash & 0xFFFFFFFF));
    }
    // Fallback to random_device if not initialized
    return std::mt19937(std::random_device{}());
  }();
  return thread_rng;
}

// Re-seed the current thread's RNG with a specific seed.
// Use this to establish deterministic RNG state before parallel work items
// or after parallel sections to restore the main thread to a known state.
inline void SeedThreadLocalRNG(unsigned int seed) {
  GetThreadLocalRNG().seed(seed);
}

// Generate random integer in [min, max] (inclusive)
inline int RandomInt(const int min, const int max) {
  std::uniform_int_distribution<int> dist(min, max);
  return dist(GetThreadLocalRNG());
}

// Generate random real number in [min, max)
inline double RandomReal(const double min, const double max) {
  std::uniform_real_distribution<double> dist(min, max);
  return dist(GetThreadLocalRNG());
}

// Shuffle a vector in-place using thread-local RNG
template <typename T>
void Shuffle(std::vector<T>& vec) {
  std::ranges::shuffle(vec, GetThreadLocalRNG());
}

// Sample from discrete distribution with given weights
// Returns the index of the sampled element
inline int SampleDiscrete(const std::vector<double>& weights) {
  std::discrete_distribution<> dist(weights.begin(), weights.end());
  return dist(GetThreadLocalRNG());
}

// Select a random element from a vector
template <typename T>
const T& SelectRandomElement(const std::vector<T>& vec) {
  return vec[RandomInt(0, static_cast<int>(vec.size()) - 1)];
}

// Select a random element from a vector (non-const version)
template <typename T>
T& SelectRandomElement(std::vector<T>& vec) {
  return vec[RandomInt(0, static_cast<int>(vec.size()) - 1)];
}

}  // namespace brpclust::utils
