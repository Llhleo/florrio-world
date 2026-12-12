#pragma once

#include <string_view>

namespace florr::catalog {

// Values generated when the binary is built (cmake/build_info.cpp.in). The
// revision is the repository commit visible to the build step plus a dirty
// marker; it is identity evidence, not proof that the running binary matches
// the working tree. Package identities are hashed at runtime from data/.
struct BuildInfo {
  std::string_view revision;
  bool revision_dirty{};
  std::string_view revision_source;
  std::string_view build_type;
  std::string_view compiler;
  std::string_view source_sha256;
  std::string_view built_at_utc;
};

[[nodiscard]] const BuildInfo& build_info();

}  // namespace florr::catalog
