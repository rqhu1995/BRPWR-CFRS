#pragma once

#include <cstdint>
#include <string>

namespace brpclust::core {

struct Coordinate {
  double latitude{0.0};
  double longitude{0.0};

  bool operator==(const Coordinate& other) const noexcept {
    return latitude == other.latitude && longitude == other.longitude;
  }
};

enum class StationStatus : std::uint8_t { kSurplus, kDeficit, kBalanced };

struct StationParams {
  std::string sys_id;
  std::string address;
  Coordinate coord;
  int capacity = 0;   // C_i
  int x_current = 0;  // initial inventory before repositioning (≡ p_i, usable)
  int x_star = 0;     // argmin U_i(k) (precomputed elsewhere)
  int b_current = 0;  // initial broken-bike count (Paper 3)
  int index_id = -1;  // stable internal index [0..n)
};

struct Station {
  std::string sys_id;
  std::string address;
  Coordinate coord;
  int capacity{0};
  int x_current{0};
  int x_star{0};
  int b_current{0};
  int index_id{-1};
  double bcrf{0.0};

  Station() = default;
  explicit Station(const StationParams& station_params)
      : sys_id(station_params.sys_id),
        address(station_params.address),
        coord(station_params.coord),
        capacity(station_params.capacity),
        x_current(station_params.x_current),
        x_star(station_params.x_star),
        b_current(station_params.b_current),
        index_id(station_params.index_id) {}

  int Surplus() const noexcept { return std::max(0, x_current - x_star); }
  int Deficit() const noexcept { return std::max(0, x_star - x_current); }
  int BrokenCount() const noexcept { return b_current; }

  StationStatus Status() const noexcept {
    if (x_current > x_star) {
      return StationStatus::kSurplus;
    }
    if (x_current < x_star) {
      return StationStatus::kDeficit;
    }
    return StationStatus::kBalanced;
  }
};
}  // namespace brpclust::core
