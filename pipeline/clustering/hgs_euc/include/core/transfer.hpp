#pragma once

#include <cstdint>

#include "core/types.hpp"

namespace brpclust::core {

enum class TransferType : std::uint8_t {
  kUsable = 0,
  kBrokenPickup = 1,
  kRepair = 2,
};

constexpr StationId kInvalidStationId = -1;

struct Transfer {
  TransferType type;
  StationId station_a;
  StationId station_b;
  int32_t quantity;

  static constexpr Transfer MakeUsable(StationId src, StationId dst,
                                       int32_t q) noexcept {
    return Transfer{TransferType::kUsable, src, dst, q};
  }
  static constexpr Transfer MakeBrokenPickup(StationId src,
                                             int32_t q) noexcept {
    return Transfer{TransferType::kBrokenPickup, src, kInvalidStationId, q};
  }
  static constexpr Transfer MakeRepair(StationId station,
                                       int32_t q) noexcept {
    return Transfer{TransferType::kRepair, station, kInvalidStationId, q};
  }
};

}  // namespace brpclust::core
