#pragma once

#include "wire/candidate/cf6185d2_reliable.hpp"

#include <array>
#include <cstdint>

namespace florr::app::candidate::cf6185d2 {

// Pinned cf6185d2's Gallery iterates eight grades and checks f482's
// descriptor fields +154 (minimum grade), +155 (Gallery-visible), and
// +169 (hidden or subordinate), in addition to skipping type zero.
// Native toggle tests read these fields for every type from the client.
// No phantom rows for NPCs, the Assembler, Worm Guts or body segments.
inline constexpr auto owner_gallery_masks=[] {
  using namespace wire::candidate::cf6185d2;
  std::array<std::uint8_t,gallery_species> masks;
  masks.fill(0xff);
  for (auto id: {0,13,15,17,35,57,60,62,64,66,69,75,84}) masks[id]=0;
  masks[78]=0x80; // Native Pharaoh Beetle begins at Super.
  return masks;
}();

}  // namespace florr::app::candidate::cf6185d2
