#pragma once

#include "cf6185d2_snapshot.hpp"

#include <array>

namespace florr::wire::candidate::cf6185d2 {

inline constexpr std::uint32_t fixture_player = 32769;
inline constexpr std::uint32_t fixture_view = 32770;
inline constexpr std::uint32_t fixture_region = 32771;
inline constexpr float fixture_x = 720.0f;
inline constexpr float fixture_y = 1000.0f;

// f1460 sparse layout; emit only the fixed locally authored Garden fixture.
inline Writer scene_entity(std::uint32_t handle) {
  return Writer{}.u32(handle).u8(156).varuint(1);
}

inline Codec::Bytes scene_view(bool ready) {
  auto view = scene_entity(fixture_view);
  view.varuint(72 ^ 1).u8(ready ? 4 : 0)
      .varuint((73 - 72) ^ 1).f32(fixture_y)
      .varuint((80 - 73) ^ 1).u32(ready ? 0 : fixture_player)
      .varuint((81 - 80) ^ 1).f32(fixture_x)
      .varuint((82 - 81) ^ 1).f32(1.0f).varuint(1);
  return view.bytes;
}

inline Codec::Bytes scene_region() {
  auto region = scene_entity(fixture_region);
  // Field 50 f1044/f1989: kind (u16 encoded varuint) then seed (u32 varuint).
  region.varuint(50 ^ 1).varuint(1).varuint(1).varuint(1);
  return region.bytes;
}

inline Codec::Bytes scene_player() {
  auto player = scene_entity(fixture_player);
  player.varuint(4 ^ 1).u32(fixture_region)  // f959 transform parent
        .varuint((5 - 4) ^ 1).f32(fixture_y)
        .varuint((6 - 5) ^ 1).f32(fixture_x)
        .varuint((11 - 6) ^ 1).varuint(0)  // flower component flags
        .varuint((22 - 11) ^ 1).f32(25.0f)
        .varuint((24 - 22) ^ 1).u8(255)
        .varuint((71 - 24) ^ 1).cstring("CfScene").varuint(1);
  return player.bytes;
}

inline Codec::Bytes scene_snapshot(bool lobby, std::uint32_t acknowledged) {
  if ((lobby && acknowledged != 2) || (!lobby && acknowledged != 5)) throw std::invalid_argument("Invalid fixture-only world ACK");
  Writer projection;
  projection.varuint(0).u16(0).u8(0);
  if (lobby) projection.append(scene_region());
  if (!lobby) projection.append(scene_player());
  projection.append(scene_view(lobby)).u32(0);
  return Writer{}.u8(1).varuint(1).varuint(lobby ? 2 : 3).varuint(acknowledged)
      .varuint(static_cast<std::uint32_t>(projection.bytes.size()))
      .append(projection.bytes).u16(0).varuint(0).u16(0).varuint(0).bytes;
}

}  // namespace florr::wire::candidate::cf6185d2
