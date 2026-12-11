#pragma once

#include <cstdint>
#include <map>

namespace florr::core {

using PlayerOptions = std::map<std::uint32_t, bool>;
inline constexpr std::uint32_t hide_other_petals_option = 11;

// The frozen client's settings writer emits these tags as single-byte toggles.
// Tag 18 (loadout auto-save) has its own existing persistence path.
constexpr bool player_option_tag(std::uint32_t tag) {
  return tag == 3 || (tag >= 5 && tag <= 25 && tag != 18);
}

}  // namespace florr::core
