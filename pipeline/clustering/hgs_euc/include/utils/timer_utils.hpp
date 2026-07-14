#pragma once

#include <fmt/format.h>

#include <chrono>
#include <string>

namespace brpclust::utils {

using Clock = std::chrono::steady_clock;
using TimePoint = std::chrono::steady_clock::time_point;

// Simple timer class for measuring elapsed time
class Timer {
 public:
  Timer() : start_time_(Clock::now()) {}

  // Start/restart the timer
  void Start() { start_time_ = Clock::now(); }

  // Reset is an alias for Start()
  void Reset() { Start(); }

  // Get elapsed time in seconds
  double ElapsedSeconds() const {
    const auto now = Clock::now();
    return std::chrono::duration<double>(now - start_time_).count();
  }

  // Get elapsed time in milliseconds
  int64_t ElapsedMilliseconds() const {
    const auto now = Clock::now();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now -
                                                                 start_time_)
        .count();
  }

  // Get elapsed time in minutes
  double ElapsedMinutes() const { return ElapsedSeconds() / 60.0; }

  // Get elapsed time (in hours)
  double ElapsedHours() const { return ElapsedSeconds() / 3600.0; }

  // Check if timeout has been reached (in seconds)
  bool HasTimedOut(const double timeout_seconds) const {
    return ElapsedSeconds() >= timeout_seconds;
  }

  // Get the start time point
  TimePoint GetStartTime() const { return start_time_; }

  // Print elapsed time with a custom message
  void PrintElapsed(const std::string& message = "Elapsed time") const {
    fmt::print("{}: {:.2f} seconds\n", message, ElapsedSeconds());
  }

 private:
  TimePoint start_time_;
};

// RAII-style scoped timer that prints on destruction
// Useful for automatically timing function execution
class ScopedTimer {
 public:
  explicit ScopedTimer(std::string name) : name_(std::move(name)) {}

  ~ScopedTimer() {
    fmt::print("[{}] took {:.3f} seconds\n", name_, timer_.ElapsedSeconds());
  }

  // Delete copy operations (RAII resource should not be copied)
  ScopedTimer(const ScopedTimer&) = delete;
  ScopedTimer& operator=(const ScopedTimer&) = delete;

  // Allow move operations (transferring ownership is fine)
  ScopedTimer(ScopedTimer&&) noexcept = default;
  ScopedTimer& operator=(ScopedTimer&&) noexcept = default;

  // Allow checking elapsed time during scope
  double ElapsedSeconds() const { return timer_.ElapsedSeconds(); }

 private:
  std::string name_;
  Timer timer_;
};

}  // namespace brpclust::utils
