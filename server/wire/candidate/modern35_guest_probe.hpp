#pragma once
#include "wire/reader.hpp"
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string_view>

// Diagnostic only. Identifies the first **fresh guest** envelope observed from
// the stock public browser. Does not open a session, authenticate a player,
// read a save, return bootstrap packets, or imply post-greeting compatibility.
// Intentionally not included by any game service or router.
namespace florr::wire::candidate::modern35 {
inline constexpr std::string_view protocol_version = "1-d17d3240106b46a2fd738e7aede632c5f74ea624";
inline constexpr std::string_view resource_build = "35adb4f26da97ae97769676c24d3f4136108e638";
inline void check_fresh_guest(std::span<const std::uint8_t> bytes) {
  if (bytes.size() != 1 + protocol_version.size() + 1 + 1 + resource_build.size() + 1)
    throw std::runtime_error("Expected modern fresh guest envelope");
  Reader r(bytes);
  if (r.u8() != 48 || r.cstring(protocol_version.size()) != protocol_version ||
      r.u8() != 0 || r.cstring(resource_build.size()) != resource_build || !r.empty())
    throw std::runtime_error("Unsupported modern guest identity");
}
}  // namespace florr::wire::candidate::modern35
