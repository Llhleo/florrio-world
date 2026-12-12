#pragma once

#include "core/math.hpp"
#include "world/catalog_registry.hpp"

#include <span>

namespace florr::world {

// Endpoints are a center line; identical endpoints represent a circle.
struct HitboxCapsule {
  core::Vec2 a;
  core::Vec2 b;
  double radius;
};

struct MobHitbox {
  std::span<const HitboxCapsule> parts;
  // Bounds every orientation from the diagram origin in normalized units.
  double bound_ratio{};
};

[[nodiscard]] MobHitbox experimental_mob_hitbox(Mob kind);
[[nodiscard]] core::Aabb swept_disc_bounds(core::Vec2 from, core::Vec2 to, double radius);
[[nodiscard]] bool swept_mob_hitbox(core::Vec2 petal_from, core::Vec2 petal_to,
                                    double petal_radius, core::Vec2 mob_from, core::Vec2 mob_to,
                                    core::Vec2 facing_from, core::Vec2 facing_to,
                                    double target_radius, MobHitbox shape);

}  // namespace florr::world
