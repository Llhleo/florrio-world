#pragma once

#include "world/world_catalog.hpp"

#include <filesystem>
#include <stdexcept>

namespace florr::app::candidate::cf6185d2 {

// The launcher generates this exact package in its private disposable stage
// from the two pinned inputs in tools/candidate/runtime-catalog.mjs. Check
// the digest of the bytes WorldCatalog actually parsed, not a second read.
inline world::WorldCatalog load_staged_catalog(const std::filesystem::path& root,
                                               const std::filesystem::path& stage) {
  auto result = world::WorldCatalog::load(stage / "candidate-catalog.json",
                                         root / "data/behaviors/behaviors.json");
  if (result.sha256() != "0dd5faa96fc49cf055947fa582e944b260753aa96b55dfdf567f0f23f7475f84" ||
      !result.has_behaviors())
    throw std::runtime_error("Unexpected candidate catalog identity or missing behavior package");
  return result;
}

}  // namespace florr::app::candidate::cf6185d2
