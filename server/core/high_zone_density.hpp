#pragma once

namespace florr::core {

// Integer percent of the server's own pre-boost high-zone head count.
inline constexpr unsigned min_high_zone_density_percent = 50;
inline constexpr unsigned max_high_zone_density_percent = 400;
inline constexpr unsigned default_high_zone_density_percent = 250;

[[nodiscard]] inline constexpr bool valid_high_zone_density_percent(unsigned value) {
  return value >= min_high_zone_density_percent && value <= max_high_zone_density_percent;
}

}  // namespace florr::core
