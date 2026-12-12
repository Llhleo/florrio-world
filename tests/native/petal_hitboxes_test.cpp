#include "world/petal_hitboxes.hpp"
#include "world/world_instance.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <iostream>
#include <memory>
#include <string>

namespace core = florr::core;
namespace w = florr::world;

namespace {
struct Result {
  int contacts{};
  double health{};
};

Result scenario(w::Mob kind, double radius, core::Vec2 petal_offset, bool geometry,
                bool owned = false, bool ground = false) {
  const auto root = std::string(WORLD_SOURCE_ROOT);
  static const auto catalog = std::make_shared<const w::WorldCatalog>(
      w::WorldCatalog::load(root + "/data/catalog/catalog.json"));
  w::WorldInstance world(core::WorldInstanceId(1),
      w::GardenMap::load(root + "/data/maps/garden.compiled.json"), 42, catalog);
  auto rules = world.combat_rules();
  rules.mob_speed = 1;
  rules.experimental_petal_hitboxes = geometry;
  world.set_combat_rules(rules);
  world.enqueue_fixture("empty");
  world.step(.03);
  const auto center = world.spawn_point();
  const auto target = world.spawn_mob(kind, center, radius, 1000);
  world.profile(target)->damage = 0;
  world.profile(target)->armor = 0;
  if (owned) world.profile(target)->owner = core::AccountId(2);
  const auto petal = world.spawn_entity(w::EntityKind::petal,
      "hitbox test petal", center + petal_offset, 1, 1000, core::AccountId(1));
  auto* attack = world.profile(petal);
  attack->orbit = !ground;
  attack->petal = ground ? w::Petal::pollen : w::Petal::basic;
  attack->lifetime = 100;
  attack->damage = 10;
  world.step(.03);
  return {static_cast<int>(std::count_if(world.events().begin(), world.events().end(),
      [&](const auto& event) {
        return event.type == "collision" && event.cause == "petal-contact" &&
               event.entity == target && event.attacker == petal;
      })), world.profile(target)->health};
}

int failures{};
void check(bool pass, const char* message) {
  if (pass) return;
  ++failures;
  std::cerr << "FAIL " << message << '\n';
}
void geometry_sweeps() {
  constexpr core::Vec2 east{1, 0}, north{0, 1};
  const auto beetle = w::experimental_mob_hitbox(w::Mob::beetle);
  const auto leafbug = w::experimental_mob_hitbox(w::Mob::leafbug);
  check(w::swept_mob_hitbox({0, -200}, {0, 200}, 1, {}, {}, east, east, 40, beetle),
        "fast petal cannot tunnel through the centerline of a capsule");
  check(w::swept_mob_hitbox({0, 0}, {0, 0}, 1, {-100, 0}, {100, 0}, east, east, 40, beetle),
        "fast mob sweeps a stationary petal");
  check(!w::swept_mob_hitbox({-200, 37}, {200, 37}, 1, {}, {}, east, east, 40, beetle),
        "fast parallel pass outside a capsule still misses");
  check(w::swept_mob_hitbox({0, 49}, {0, 49}, 1, {}, {}, north, north, 40, leafbug),
        "attached capsule and circles rotate with the mob");
  check(!w::swept_mob_hitbox({0, 49}, {0, 49}, 1, {}, {}, east, east, 40, leafbug),
        "the same pose misses a horizontal Leafbug");
  constexpr std::array<w::HitboxCapsule, 1> part{{{{0, 0}, {0.8, 0}, .05}}};
  const w::MobHitbox rotating{part, .85};
  const double diag = std::sqrt(0.5);
  check(w::swept_mob_hitbox({.79, 0}, {.79, 0}, .01, {}, {},
                            {diag, -diag}, {diag, diag}, 1, rotating),
        "detects a rotation-only hit between two nonintersecting endpoints");
  check(!w::swept_mob_hitbox({-.79, 0}, {-.79, 0}, .01, {}, {},
                             {-diag, diag}, {diag, diag}, 1, rotating),
        "shortest rotation arc does not sweep its opposite side");
  const double y = std::sin(std::numbers::pi / 180);
  const double x = std::cos(std::numbers::pi / 180);
  check(!w::swept_mob_hitbox({.79, 0}, {.79, 0}, .01, {}, {},
                             {-x, y}, {-x, -y}, 1, rotating),
        "angle wrap uses the short turn rather than circling through zero");
  check(w::swept_mob_hitbox({0, 39}, {0, 39}, 1, {}, {}, {}, {}, 40, beetle),
        "missing facing direction falls back to the legacy circle");
  int shaped = 0;
  for (const auto& entry : w::mob_registry) {
    const auto shape = w::experimental_mob_hitbox(entry.kind);
    if (shape.parts.empty()) continue;
    ++shaped;
    for (const auto& p : shape.parts) {
      check(shape.bound_ratio >= std::max(p.a.length(), p.b.length()) + p.radius,
            "generated bound can enclose the primitive under arbitrary rotation");
    }
  }
  check(shaped == 35, "all current noncircular diagram IDs are registered");
}
}  // namespace

int main() {
  geometry_sweeps();
  // 410 > 320 + 31 of the old query box: the new test exercises broad
  // phase as well as Leafbug's front lobe (~1.36 radii).
  check(scenario(w::Mob::leafbug, 320, {410, 0}, true).contacts == 1,
        "large Leafbug front lobe is hit even beyond the old index envelope");
  check(scenario(w::Mob::leafbug, 320, {410, 0}, false).contacts == 0,
        "disabled mode remains an unmodified legacy circle");
  check(scenario(w::Mob::beetle, 40, {0, 39}, true).contacts == 0,
        "Beetle lateral opening is not filled by the legacy circle");
  check(scenario(w::Mob::beetle, 40, {0, 39}, false).contacts == 1,
        "legacy Beetle still uses the legacy circle");
  const auto compound = scenario(w::Mob::leafbug, 40, {20, 0}, true);
  const auto legacy = scenario(w::Mob::leafbug, 40, {20, 0}, false);
  check(compound.contacts == 1 && compound.health == legacy.health && compound.health < 1000,
        "overlapping compound pieces do not queue extra contact or damage");
  check(scenario(w::Mob::scorpion, 40, {-51, 3.5}, true).contacts == 1,
        "Scorpion back capsule resolves outside the legacy radius");
  for (const auto mob : {w::Mob::square, w::Mob::assembler}) {
    check(scenario(mob, 40, {30, 30}, true).contacts == 1,
          "current Square/Assembler corner is hit");
    check(scenario(mob, 40, {0, 38.5}, true).contacts == 0,
          "current Square/Assembler side is narrower than the legacy circle");
  }
  check(scenario(w::Mob::ladybug, 40, {0, 39}, true).contacts == 1,
        "unlisted round mob uses the unchanged circle");
  check(scenario(w::Mob::leafbug, 40, {20, 0}, true, true).contacts == 0,
        "owned/ally mobs remain untouched");
  check(scenario(w::Mob::beetle, 40, {0, 39}, true, false, true).contacts == 1,
        "ground pollen remains on legacy contacts");
  return failures ? 1 : 0;
}
