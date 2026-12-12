#pragma once

#include "wire/reader.hpp"
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

// Not included by the selected world_host. Matching a greeting only identifies
// a compatible envelope; it does not authenticate, start a session, or authorize
// a profile read. Application packets still need their own build-specific codec.
namespace florr::wire::candidate::cf6185d2 {
inline constexpr std::string_view protocol_version = "1-dbd70a553b6bda0a9a40426b3809296750122561";
inline constexpr std::string_view resource_build = "cf6185d2dc13ee53eb001bc77cf608c2106c6e61";
inline constexpr std::uint8_t guest_opcode = 48;
struct GuestHello {
  std::string player_id;
};

// cf6185d2 module: f3608 writes opcode 48, a NUL-terminated 42-byte
// protocol version, optional cp6_player_id, then a distinct resource hash.
// Bounds on the guest identifier are local policy (unchanged from 367f7f58).
inline GuestHello parse_guest_hello(std::span<const std::uint8_t> frame) {
  Reader reader(frame);
  if (reader.u8() != guest_opcode ||
      reader.cstring(protocol_version.size()) != protocol_version) {
    throw std::runtime_error("Unsupported candidate greeting");
  }
  auto player_id = reader.cstring(128);
  if (reader.cstring(resource_build.size()) != resource_build || !reader.empty()) {
    throw std::runtime_error("Invalid candidate resource identity");
  }
  return {std::move(player_id)};
}
}  // namespace florr::wire::candidate::cf6185d2
