#pragma once

#include "core/types.hpp"

namespace brpclust::core {

struct Transfer {
  StationId surplus_station;  // surplus station
  StationId deficit_station;  // deficit station
  int32_t quantity;           // > 0
};

}  // namespace brpclust::core
