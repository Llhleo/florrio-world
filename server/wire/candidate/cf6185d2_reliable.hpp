#pragma once

#include "cf6185d2_codec.hpp"
#include "cf6185d2_settings.hpp"
#include "wire/writer.hpp"

#include <array>
#include <optional>
#include <string_view>

namespace florr::wire::candidate::cf6185d2 {

inline constexpr std::uint8_t reliable_opcode = 5;
inline constexpr std::uint32_t identity_command = 55;
inline constexpr std::uint32_t profile_command = 27;
// This build's f2010 command 26 reads a UTF-8 C string and three RGB bytes.
// Command 46 is an account-status dialog in cf6185d2, not a chat field.
inline constexpr std::uint32_t native_notice_command = 26;
inline constexpr std::size_t inventory_entry_count = 1200;
inline constexpr std::size_t progress_byte_count = 142;
inline constexpr std::size_t gallery_species = 85;
inline constexpr std::size_t gallery_rarities = 8;

// Build-specific packet framing, not credentials or an authentication key.
// f3706 uses 256 initialized bytes at WASM linear address 4393872.
inline constexpr std::array<std::uint8_t, 256> reliable_payload_xor = {
    0x7b, 0x6c, 0x04, 0x18, 0xf4, 0xe0, 0x5b, 0xf2, 0x7c, 0x30, 0x00, 0xa8, 0xad, 0x5d, 0xf4, 0xcc,
    0x51, 0x9c, 0xad, 0x2f, 0x1a, 0x0c, 0x81, 0x61, 0x8c, 0xb6, 0xdf, 0x96, 0x3e, 0x24, 0x77, 0x62,
    0x3c, 0x74, 0x32, 0x6f, 0x57, 0xd0, 0x38, 0xc1, 0x96, 0xf0, 0x7a, 0x4d, 0x36, 0x71, 0x8d, 0x9f,
    0xc2, 0xb3, 0x6c, 0x19, 0xc7, 0x7d, 0x0e, 0x0a, 0xcf, 0xb8, 0x83, 0x6a, 0x89, 0xd4, 0x2f, 0x06,
    0xa9, 0xf3, 0x72, 0x72, 0x58, 0x60, 0x9c, 0x29, 0x16, 0xda, 0x3b, 0xff, 0x86, 0xc7, 0x5a, 0xb7,
    0x72, 0x2f, 0x0e, 0x10, 0x3a, 0x01, 0x2f, 0x1a, 0xcf, 0xad, 0x82, 0x2c, 0xcc, 0xe7, 0x08, 0xf0,
    0x58, 0x7a, 0x7a, 0x10, 0x99, 0x65, 0x4c, 0x20, 0x8a, 0xa6, 0x8f, 0x9e, 0x9b, 0x32, 0xdc, 0x32,
    0xa5, 0x44, 0x44, 0xb1, 0x25, 0x6f, 0x13, 0x91, 0x8d, 0xce, 0xd2, 0xcc, 0x6f, 0x4f, 0xda, 0x18,
    0xb2, 0x1d, 0x2a, 0x8f, 0x17, 0x2f, 0xf0, 0x01, 0xc5, 0x8e, 0x08, 0xbe, 0x03, 0xca, 0xa8, 0x7e,
    0x9d, 0x4c, 0xda, 0x39, 0x5f, 0x59, 0xf3, 0x18, 0xa5, 0x92, 0xf5, 0xe1, 0xc5, 0xed, 0x13, 0x01,
    0x26, 0x9a, 0xb4, 0xdb, 0xee, 0xd6, 0x2e, 0xa4, 0xc1, 0x5d, 0x53, 0x8b, 0x23, 0xfe, 0xbb, 0x21,
    0x4d, 0x36, 0xdd, 0xa3, 0xf0, 0x9f, 0x6d, 0x97, 0xf4, 0x16, 0xbd, 0x9c, 0x7c, 0x32, 0x3d, 0xb4,
    0x12, 0x4f, 0x19, 0xe9, 0x7c, 0x86, 0x33, 0x82, 0x76, 0x16, 0x70, 0xc2, 0x28, 0x8e, 0xa6, 0x32,
    0x38, 0x4d, 0xe9, 0xf6, 0x60, 0x22, 0xe2, 0x93, 0x45, 0xa3, 0xf1, 0x6e, 0x8a, 0xfb, 0x49, 0x68,
    0xe6, 0xe1, 0xed, 0x2f, 0x7f, 0x6d, 0x8f, 0x26, 0x99, 0x07, 0x8e, 0x4b, 0x6f, 0xe4, 0x82, 0xd7,
    0x10, 0xec, 0xe9, 0x50, 0xd4, 0xde, 0xc7, 0xdf, 0x5e, 0x82, 0x0b, 0x94, 0xf4, 0x9b, 0x09, 0x13,
};

inline void transform_reliable_payload(std::span<std::uint8_t> body) {
  for (std::size_t i = 0; i < body.size(); ++i) body[i] ^= reliable_payload_xor[i & 255];
}

inline Codec::Bytes reliable_packet(std::uint32_t epoch, std::uint32_t sequence,
                                    std::uint32_t command, std::span<const std::uint8_t> data) {
  if (!epoch || !sequence || (command != identity_command && command != profile_command &&
      command != full_settings_command && command != settings_delta_command && command != native_notice_command) ||
      data.empty() || data.size() > 8192)
    throw std::invalid_argument("Invalid cf6185d2 guest bootstrap packet");
  Writer body;
  body.varuint(sequence).varuint(command).append(data);
  transform_reliable_payload(body.bytes);
  // Unlike 367f7f58, f3706 consumes a second aligned varuint before
  // applying XOR. Zero is the only value used by the fresh bootstrap fixture.
  return Writer{}.u8(reliable_opcode).varuint(epoch).varuint(0).append(body.bytes).bytes;
}

inline void require_profile_string(std::string_view value, std::size_t max_bytes) {
  if (value.size() > max_bytes || value.find('\0') != value.npos)
    throw std::invalid_argument("Invalid cf6185d2 guest bootstrap string");
}

inline Codec::Bytes guest_identity_packet(std::uint32_t epoch, std::uint32_t sequence,
                                          std::string_view identity) {
  require_profile_string(identity, 128);
  if (identity.empty()) throw std::invalid_argument("Empty cf6185d2 guest identity");
  return reliable_packet(epoch, sequence, identity_command, Writer{}.cstring(identity).bytes);
}

struct FreshProfile {
  std::string_view public_id;
  std::string_view nickname;
  std::array<std::uint32_t, inventory_entry_count> inventory{};
  std::array<std::uint8_t, progress_byte_count> progress{};
  std::array<std::uint32_t, gallery_species * gallery_rarities> mob_defeats{};
  std::uint16_t visited_main_maps{};
  std::int64_t experience{};
  std::optional<CandidateTalentBits> talents{};
  std::uint16_t owner_bonus_tp{};
  std::array<std::uint8_t,gallery_species> gallery_unlock_masks{};
};

// Minimal v12 guest profile. Extended/linked accounts, progression mapping
// and persistent data migration intentionally remain outside this candidate.
inline Codec::Bytes fresh_guest_profile_packet(std::uint32_t epoch, std::uint32_t sequence,
                                               const FreshProfile& profile) {
  require_profile_string(profile.public_id, 128);
  require_profile_string(profile.nickname, 96);
  if (profile.public_id.empty()) throw std::invalid_argument("Empty cf6185d2 public profile ID");
  Writer body;
  body.varuint(12).cstring(profile.public_id).cstring("").cstring(profile.nickname);
  body.u8(0).varint64(0).varint64(profile.experience);
  for (const auto count : profile.inventory) body.varuint(count);
  body.append(profile.progress);
  body.u8(0).varint64(0).varuint(0);
  // f2636: extension 1 replaces all 112 account bits; an explicit
  // all-zero mask clears selected talents. Remaining tags are deltas.
  unsigned previous{};
  if (profile.talents || profile.owner_bonus_tp) {
    if (profile.owner_bonus_tp>993)
      throw std::invalid_argument("Invalid cf6185d2 preview talent allowance");
    body.varuint(1u^1u).varuint(profile.owner_bonus_tp ? 16 : 14)
        .append(profile.talents.value_or(CandidateTalentBits{}));
    if (profile.owner_bonus_tp) body.u16(profile.owner_bonus_tp);
    previous=1;
  }
  // Native v12 extension 2: one rarity mask per mob type, then one
  // counter per visible cell, in (type, rarity) order. A Dev discovery
  // need not claim a defeat; its counter can genuinely still be zero.
  auto masks=profile.gallery_unlock_masks;
  Writer counts;
  for (std::size_t i=0;i<profile.mob_defeats.size();++i) {
    auto& mask=masks[i/gallery_rarities];
    const auto bit=static_cast<std::uint8_t>(1u << (i%gallery_rarities));
    const auto count=profile.mob_defeats[i];
    if (count || (mask & bit)) {
      mask|=bit;
      counts.varuint(count);
    }
  }
  if (counts.size()) {
    Writer gallery;
    gallery.varuint(gallery_species).append(masks).append(counts.bytes);
    body.varuint((2u-previous)^1u).varuint(static_cast<std::uint32_t>(gallery.size())).append(gallery.bytes);
    previous=2;
  }
  // Native v12 extension 6 is the home-map bitset (f2636, +5580).
  // As with Gallery, tags are positive deltas from the last emitted tag.
  if (profile.visited_main_maps) {
    body.varuint((6u-previous)^1u).varuint(2).u16(profile.visited_main_maps);
  }
  body.varuint(1);
  return reliable_packet(epoch, sequence, profile_command,
                         Writer{}.varuint(static_cast<std::uint32_t>(body.bytes.size()))
                             .append(body.bytes).bytes);
}

}  // namespace florr::wire::candidate::cf6185d2
