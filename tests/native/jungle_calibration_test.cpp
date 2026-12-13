#include "world/world_instance.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace core = florr::core;
namespace sim = florr::sim;
namespace w = florr::world;

namespace {
int failures{};
void check(bool condition, const std::string& message) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << message << '\n';
  }
}
std::shared_ptr<const w::WorldCatalog> catalog() {
  static const auto value = std::make_shared<const w::WorldCatalog>(
      w::WorldCatalog::load(std::string(WORLD_SOURCE_ROOT) + "/data/catalog/catalog.json"));
  return value;
}
std::unique_ptr<w::WorldInstance> make_world(unsigned players = 1, bool relics = false,
                                           const std::string& map_id = "fixture") {
  std::string map_text = R"({
    "schema":"world.compiled-map/1","mapId":"fixture","source":{"sha256":"test"},
    "grid":{"width":100,"height":100,"tileWidth":64},
    "bounds":{"minX":0,"minY":0,"maxX":6400,"maxY":6400},
    "playableRegion":{"minX":0,"minY":0,"maxX":6400,"maxY":6400},
    "spawn":[5000,5000],"collision":[],"spawnAreas":[],"checkpoints":[],"warps":[],
    "respawnAreas":[{"x":4900,"y":4900,"width":200,"height":200,"center":[5000,5000]}]
  })";
  map_text.replace(map_text.find("fixture"), 7, map_id);
  auto map = w::GardenMap::load_from_text(map_text);
  auto world = std::make_unique<w::WorldInstance>(core::WorldInstanceId(93), std::move(map),
                                                 43, catalog());
  world->enqueue_fixture("empty");
  for (unsigned index = 1; index <= players; ++index) {
    w::Loadout loadout{};
    if (relics && index != 3) loadout[0] = {w::Petal::relic, w::Rarity::common};
    world->enqueue_loadout(core::AccountId(index), loadout);
    world->enqueue_join(core::AccountId(index), core::ConnectionId(index));
  }
  world->step(.03);
  // This fixture exercises post-spawn target acquisition, not the HK five-second grace.
  world->profile(world->players().find_account(core::AccountId(1))->body)->status.spawn_protected_until = 0;
  return world;
}
const sim::PlayerRecord& player(const w::WorldInstance& world, unsigned index = 1) {
  return *world.players().find_account(core::AccountId(index));
}
void ant_detection_boundaries() {
  struct Sample { w::Mob kind; w::Rarity rarity; double distance; };
  for (const auto& sample : {
      Sample{w::Mob::fire_ant_soldier, w::Rarity::epic, 1750},
      Sample{w::Mob::fire_ant_soldier, w::Rarity::legendary, 2300},
      Sample{w::Mob::fire_ant_soldier, w::Rarity::mythic, 3300},
      Sample{w::Mob::termite_soldier, w::Rarity::legendary, 800},
      Sample{w::Mob::termite_soldier, w::Rarity::mythic, 1150}}) {
    auto world = make_world();
    const auto flower = player(*world).body;
    const core::Vec2 start{1000, 1000};
    const auto ant = world->spawn_mob_from_catalog(sample.kind, sample.rarity, start);
    world->bodies().find(flower)->position = start + core::Vec2{sample.distance + 20, 0};
    world->step(.03);
    check(world->view(ant)->mob_state == 0, "an unprovoked ant outside calibrated sight stays idle");
    world->bodies().find(ant)->position = start;
    world->bodies().find(flower)->position = start + core::Vec2{sample.distance - 20, 0};
    world->step(.03);
    check(world->view(ant)->mob_state == 1, "an unprovoked ant acquires a flower inside its sight");
  }
}
void worm_emerges_at_wall_endpoints() {
  for (const double radius : {30.0, 85.0, 200.0, 400.0}) {
    for (const core::Vec2 corner : {core::Vec2{25, 25}, core::Vec2{6375, 25},
                                  core::Vec2{25, 6375}, core::Vec2{6375, 6375},
                                  core::Vec2{25, 3000}}) {
      auto world = make_world();
      const auto flower = player(*world).body;
      world->bodies().find(flower)->position = corner;
      const auto inward = core::normalized_or(core::Vec2{3200, 3200} - corner, {1, 0}, 1e-9);
      const auto worm = world->spawn_mob(w::Mob::worm,
          corner + inward * std::min(900.0, 400 + radius * 3), radius, 1e9);
      world->profile(worm)->damage = 0;
      world->profile(worm)->aggro_radius = 5000;
      bool surfaced{};
      for (unsigned tick = 0; tick < 300 && !surfaced; ++tick) {
        world->step(.03);
        for (const auto& event : world->events())
          surfaced |= event.entity == worm && event.type == "mob-surface";
      }
      check(surfaced, "Worm commits its emergence at a wall/corner for radius " +
                         std::to_string(radius));
      check(!world->map().mob_blocked(world->bodies().find(worm)->position, radius),
            "corner emergence retains the Worm's wall clearance");
    }
  }
}
}  // namespace

int main() {
  ant_detection_boundaries();
  worm_emerges_at_wall_endpoints();
  if (failures) return 1;
  std::cout << "Jungle ant & worm calibration tests passed\n";
}
