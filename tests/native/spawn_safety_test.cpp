#include "world/world_instance.hpp"

#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>

namespace core = florr::core;
namespace w = florr::world;
using Catalog = std::shared_ptr<const w::WorldCatalog>;

namespace {
void check(bool result, const char* why) {
  if (!result) throw std::runtime_error(why);
}

w::GardenMap fixture(std::string_view mobs, std::string_view points, int tier = 0,
                     double delay = 0) {
  std::ostringstream json;
  json << R"({"schema":"world.compiled-map/1","mapId":"garden",
    "source":{"sha256":"test"},"grid":{"width":16,"height":16,"tileWidth":512},
    "bounds":{"minX":0,"minY":0,"maxX":8192,"maxY":8192},
    "playableRegion":{"minX":0,"minY":0,"maxX":8192,"maxY":8192},
    "spawn":[4000,4000],"collision":[],"checkpoints":[],"warps":[],"respawnAreas":[],
    "spawnAreas":[{"id":"wild","points":)" << points << R"(,"mobs":")" << mobs
       << R"(","density":1,"difficulty":70,"team":0,"forceRarity":)" << tier
       << R"(,"extraSpawnDelay":)" << delay << R"(}]})";
  return w::GardenMap::load_from_text(json.str());
}

void blocked_birth(const Catalog& catalog, std::string_view mob, std::string_view points, int tier) {
  w::WorldInstance world(core::WorldInstanceId(1), fixture(mob, points, tier), 42, catalog);
  world.enqueue_join(core::AccountId(1), core::ConnectionId(1));
  world.step(.05);
  const auto blocked = world.spawn_area_status().front();
  check(blocked.population == 0 && blocked.blocked_attempts == 1 && blocked.next_attempt > .05,
        "blocked birth must defer, never place on or just outside a flower");
  const auto* player = world.players().find_account(core::AccountId(1));
  check(player && player->body.valid(), "fixture needs a live player");
  world.bodies().find(player->body)->position = {1000, 1000};
  world.step(.5);
  check(world.spawn_area_status().front().population == 0, "vacating must honor spawn delay");
  for (int i = 0; i < 4; ++i) world.step(1);
  const auto ready = world.spawn_area_status().front();
  check(ready.population == 1 && ready.successful_spawns == 1 && ready.unsupported_spawns == 0,
        "vacated slot must refill once with its own catalog tier");
}

void safety_ring(const Catalog& catalog) {
  // Ladybug: 25 + 30 + 200. Test both sides of the actual body-edge threshold.
  blocked_birth(catalog, "ladybug", "[[4254,4000]]", 0);
  blocked_birth(catalog, "ladybug", "[[4614,4000]]", 7);  // 25 + 390 + 200
  blocked_birth(catalog, "worm", "[[4000,4000]]", 0);  // underground ignores solid flowers
  blocked_birth(catalog, "ladybug", "[[3990,3990],[4010,3990],[4010,4010],[3990,4010]]", 0);

  w::WorldInstance world(core::WorldInstanceId(1), fixture("ladybug", "[[4256,4000]]"), 2, catalog);
  world.enqueue_join(core::AccountId(1), core::ConnectionId(1));
  world.step(.05);
  check(world.spawn_area_status().front().population == 1, "outside ring remains available");
  auto first = world.events().back().entity;
  check(world.profile(first) && world.profile(first)->mob == w::Mob::ladybug, "expected wild ladybug");
  world.bodies().find(first)->position = {4130, 4000};
  world.step(.05);
  check(world.view(first) && (world.view(first)->position - core::Vec2{4000, 4000}).length() < 200,
        "existing mobs must be free to walk into the birth exclusion zone");

  w::WorldInstance two(core::WorldInstanceId(1), fixture("ladybug", "[[4290,4000]]"), 4, catalog);
  for (int id = 1; id <= 2; ++id) two.enqueue_join(core::AccountId(id), core::ConnectionId(id));
  two.step(.05);
  check(two.players().find_account(core::AccountId(2)) && !two.spawn_area_status().front().population,
        "second player must also block a birth");
  two.enqueue_leave(core::ConnectionId(2), florr::sim::LeaveKind::disconnected);
  for (int i = 0; i < 5; ++i) two.step(1);
  check(two.spawn_area_status().front().population == 1,
        "detached players cannot monopolize the extra safety ring");

  w::WorldInstance chain(core::WorldInstanceId(1), fixture("centipede", "[[4300,4000]]"), 2, catalog);
  chain.enqueue_join(core::AccountId(1), core::ConnectionId(1));
  chain.step(.05);
  int segments = 0;
  for (const auto& entity : chain.visible_entities()) {
    if (entity.kind != w::EntityKind::mob) continue;
    const auto& body = *chain.profile(entity.id);
    check((body.birth_position - core::Vec2{4000,4000}).length() >= 225 + body.radius,
          "trailing body segment must not appear in the player's safety ring");
    if (body.segment) ++segments;
  }
  check(segments > 0, "safe alternate placements must keep the chain playable");

  w::WorldInstance manual(core::WorldInstanceId(1), fixture("ladybug", "[[4200,4000]]"), 3, catalog);
  manual.enqueue_join(core::AccountId(1), core::ConnectionId(1));
  manual.step(.05);
  const auto id = manual.admin_spawn_mob(w::Mob::ladybug, w::Rarity::common, {4120,4000});
  check(id.valid() && manual.profile(id)->admin_spawned && manual.view(id)->position.x == 4120,
        "deliberate admin placements retain their existing solid-body rules");
}
}  // namespace

int main() {
  try {
    const auto catalog = std::make_shared<const w::WorldCatalog>(
        w::WorldCatalog::load(std::string(WORLD_SOURCE_ROOT) + "/data/catalog/catalog.json"));
    safety_ring(catalog);
    std::cout << "spawn safety: point, polygon, Super, worm, chain and multiplayer OK\n";
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
