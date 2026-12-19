#include "core/id.hpp"
#include "core/json.hpp"
#include "sim/player_input.hpp"
#include "world/garden_map.hpp"
#include "world/world_instance.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace core = florr::core;
namespace sim = florr::sim;
namespace w = florr::world;

namespace {
int failures{};
void check(bool condition, const std::string& message) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL " << message << '\n';
  }
}
template <class F>
void rejects(F&& action, const std::string& message) {
  bool rejected{};
  try {
    action();
  } catch (const std::exception&) {
    rejected = true;
  }
  check(rejected, message);
}
std::string compiled_path() {
  return std::string(WORLD_SOURCE_ROOT) + "/data/maps/garden.compiled.json";
}
w::GardenMap garden() { return w::GardenMap::load(compiled_path()); }
std::shared_ptr<const w::WorldCatalog> content_catalog() {
  static const auto catalog = std::make_shared<const w::WorldCatalog>(
      w::WorldCatalog::load(std::string(WORLD_SOURCE_ROOT) + "/data/catalog/catalog.json"));
  return catalog;
}

sim::PlayerInput input(std::uint32_t sequence, double angle, double distance,
                       std::uint8_t buttons = sim::input_baseline_bit) {
  return sim::PlayerInput{sequence, buttons, angle, distance, 255, 1.0};
}

void swept_collision() {
  const auto map = w::GardenMap::load_from_text(R"({
    "schema":"world.compiled-map/1","mapId":"fixture","source":{"sha256":"test"},
    "grid":{"width":10,"height":10,"tileWidth":16},
    "bounds":{"minX":0,"minY":0,"maxX":160,"maxY":160},
    "playableRegion":{"minX":0,"minY":0,"maxX":160,"maxY":160},"spawn":[10,20],
    "collision":[[[80.25,0],[80.3,0],[80.3,90],[80.25,90]],
                 [[10,100],[20,101],[19,110],[10,110]]],
    "spawnAreas":[],"checkpoints":[],"warps":[],"respawnAreas":[],
    "disablePetals":[
      {"bounds":{"minX":112,"minY":96,"maxX":143,"maxY":152},"center":[125,124],
       "shape":{"kind":"polygon","points":[[110,96],[140,96],[143,151],[110,152]]}}
    ]
  })");
  const auto mob = map.resolve_mob_move({80, 122}, {10, 0}, 25);
  check(mob.x > 86.9999 && mob.x <= 87 && mob.y == 122,
        "mob-only authored bounds remain authoritative even when vertices extend past them");
  check(map.resolve_move({80, 122}, {10, 0}, 25) == core::Vec2{90, 122},
        "flower sweeps still ignore the mob-only trigger");

  const auto point = map.resolve_move({10, 20}, {140, 0}, 0);
  check(point.x <= 80.25 && point.x > 80.24, "point sweep stops at a sub-unit wall");
  for (const double radius : {0.01, 4.0, 18.0}) {
    const auto left = map.resolve_move({20, 20}, {120, 0}, radius);
    const auto right = map.resolve_move({140, 20}, {-120, 0}, radius);
    check(left.x <= 80.25 - radius && left.x > 80.24 - radius && !map.blocked(left, radius),
          "circle sweep stops before the left side of a narrow wall");
    check(right.x >= 80.3 + radius && right.x < 80.31 + radius && !map.blocked(right, radius),
          "circle sweep stops before the right side of a narrow wall");
  }
  const auto tangent = map.resolve_move({60, 95}, {45, 0}, 5);
  check(tangent == core::Vec2{105, 95}, "tangent movement passes a narrow wall corner");
  check(!map.blocked({19.9, 108}, 0), "non-rectangular polygons are not replaced by their bounds");
  const auto large = map.resolve_move({20, 20}, {1e20, 0}, 0.01);
  check(large.x < 80.25 && !map.blocked(large, 0.01), "very large displacement cannot overflow or tunnel");
  const auto vertical_slide = map.resolve_move({75.25, 20}, {20, 40}, 5);
  check(std::abs(vertical_slide.x - 75.25) < 1e-5 &&
            std::abs(vertical_slide.y - 60) < 1e-5 && !map.blocked(vertical_slide, 5),
        "pushing into a vertical wall retains the full tangential movement");
  const auto point_slide = map.resolve_move({80.2499, 20}, {20, 40}, 0);
  check(point_slide.x <= 80.25 && std::abs(point_slide.y - 60) < 1e-5 &&
            !map.blocked(point_slide, 0),
        "zero-radius movement keeps sliding without amplifying contact-normal roundoff");
  const auto boundary_slide = map.resolve_move({10, 5}, {40, -20}, 5);
  check(std::abs(boundary_slide.x - 50) < 1e-5 && boundary_slide.y >= 5 &&
            !map.blocked(boundary_slide, 5),
        "pushing into a horizontal map boundary still moves along it");
  const auto corner = map.resolve_move({5, 5}, {-40, -20}, 5);
  check(corner == core::Vec2{5, 5}, "two blocking corner normals stop motion without crossing walls");

  const auto sloped = w::GardenMap::load_from_text(R"({
    "schema":"world.compiled-map/1","mapId":"slope","source":{"sha256":"test"},
    "grid":{"width":10,"height":10,"tileWidth":100},
    "bounds":{"minX":0,"minY":0,"maxX":1000,"maxY":1000},
    "playableRegion":{"minX":0,"minY":0,"maxX":1000,"maxY":1000},"spawn":[50,50],
    "collision":[[[100,100],[800,800],[820,780],[120,80]]],
    "spawnAreas":[],"checkpoints":[],"warps":[],"respawnAreas":[]
  })");
  core::Vec2 along_slope{250, 250 + 25 * std::sqrt(2.0) + 1e-4};
  for (int i = 0; i < 5; ++i) {
    const auto next = sloped.resolve_move(along_slope, {40, 0}, 25);
    check(next.x > along_slope.x + 19 && next.y > along_slope.y + 19 &&
              !sloped.blocked(next, 25),
          "horizontal input into a sloped wall continues along the edge on successive ticks");
    along_slope = next;
  }
  const auto point_slope = sloped.resolve_move({250, 250.0001}, {100, 0}, 0);
  check(point_slope.x > 299 && point_slope.y > 299 && !sloped.blocked(point_slope, 0),
        "zero-radius movement remains on the clear side of a sloped wall");
  const auto other_side = sloped.resolve_move({400, 400 - 40 - 25 * std::sqrt(2.0) - 1e-4},
                                               {0, 100}, 25);
  check(other_side.x > 449 && other_side.y > 374 && !sloped.blocked(other_side, 25),
        "vertical input slides along the opposite face of a sloped wall");
}

void safe_spawn_fallback() {
  auto map = w::GardenMap::load_from_text(R"({
    "schema":"world.compiled-map/1","mapId":"fixture","source":{"sha256":"test"},
    "grid":{"width":10,"height":10,"tileWidth":16},
    "bounds":{"minX":0,"minY":0,"maxX":160,"maxY":160},
    "playableRegion":{"minX":0,"minY":0,"maxX":160,"maxY":160},"spawn":[96,96],
    "collision":[[[70,70],[160,70],[160,160],[70,160]]],
    "spawnAreas":[],"checkpoints":[],"warps":[],
    "respawnAreas":[{"x":5,"y":5,"width":60,"height":60,"center":[35,35]}]
  })");
  w::WorldInstance world(core::WorldInstanceId(1), std::move(map));
  const core::AccountId first(1), second(2);
  const core::ConnectionId first_connection(1), second_connection(2);
  world.enqueue_name(first, "Petal_1");
  world.enqueue_join(first, first_connection);
  world.step(0.05);
  const auto* player = world.players().find_account(first);
  check(player != nullptr, "a blocked primary spawn uses the fallback region");
  if (!player) return;
  const auto life = player->life;
  const auto* body = world.bodies().find(player->body);
  check(body && body->position == core::Vec2{35, 35}, "fallback is inside the designated region");
  const auto* joined_profile = world.profile(player->body);
  check(joined_profile && joined_profile->name == "Petal_1",
        "an enqueued nickname is applied before the join profile is created");

  world.enqueue_join(second, second_connection);
  world.step(0.05);
  check(!world.players().find_account(second) && world.events().back().cause == "no-safe-spawn",
        "a full map rejects admission without changing active players or throwing");

  world.enqueue_kill(life);
  world.step(0.05);
  world.enqueue_join(second, second_connection);
  world.step(0.05);
  world.enqueue_respawn(first_connection, life);
  world.step(0.05);
  player = world.players().find_account(first);
  check(player && player->life == life && player->phase == sim::PlayerPhase::dead &&
            world.events().back().cause == "no-safe-spawn",
        "an unavailable respawn preserves the existing dead life for retry");

  world.enqueue_leave(second_connection, sim::LeaveKind::voluntary);
  world.step(0.05);
  world.enqueue_respawn(first_connection, life);
  world.step(0.05);
  player = world.players().find_account(first);
  check(player && player->life != life && player->phase == sim::PlayerPhase::alive,
        "the next successful respawn allocates a new life");
  const auto* respawned_profile = world.profile(player->body);
  check(respawned_profile && respawned_profile->name == "Petal_1",
        "respawn keeps the permanent nickname");
}

void spawn_area_metrics() {
  auto map = w::GardenMap::load_from_text(R"({
    "schema":"world.compiled-map/1","mapId":"fixture","source":{"sha256":"test"},
    "grid":{"width":32,"height":32,"tileWidth":16},
    "bounds":{"minX":0,"minY":0,"maxX":512,"maxY":512},
    "playableRegion":{"minX":0,"minY":0,"maxX":512,"maxY":512},"spawn":[55,55],
    "collision":[[[330,330],[495,330],[495,495],[330,495]]],
    "spawnAreas":[
      {"points":[[160,160],[288,160],[288,288],[160,288]],"mobs":"rock",
       "density":0.25,"difficulty":0,"team":0,"extraSpawnDelay":0},
      {"points":[[160,160],[288,160],[288,288],[160,288]],"mobs":"rock",
       "density":0.25,"difficulty":1,"team":0,"extraSpawnDelay":0},
      {"points":[[350,350],[478,350],[478,478],[350,478]],"mobs":"rock",
       "density":0.25,"difficulty":0,"team":0,"extraSpawnDelay":0}],
    "checkpoints":[],"warps":[],"respawnAreas":[]
  })");
  w::WorldInstance world(core::WorldInstanceId(1), std::move(map), 43, content_catalog());
  world.enqueue_join(core::AccountId(1), core::ConnectionId(1));
  world.step(0.05);
  const auto zones = world.spawn_area_status();
  check(zones.size() == 3, "overlapping spawn areas retain separate counters");
  if (zones.size() != 3) return;
  check(zones[0].population == 1 && zones[1].population == 1 && zones[0].capacity == 1 &&
            zones[1].successful_spawns == 1,
        "each overlapping area fills its own capacity");
  check(zones[2].population == 0 && zones[2].attempted_positions == 32 &&
            zones[2].successful_spawns == 0 && zones[2].next_attempt > world.elapsed(),
        "an entirely blocked area accounts for every attempt and schedules a retry");
  const auto* owner = world.players().find_account(core::AccountId(1));
  check(owner != nullptr, "the fixture has a projectile owner");
  if (!owner) return;
  const auto shot = world.spawn_entity(w::EntityKind::projectile, "Fixture", {405, 100}, 4, 1,
                                       owner->account, owner->life);
  world.profile(shot)->lifetime = 2;
  const auto outside_circle = world.spawn_entity(w::EntityKind::drop, "Fixture", {415, 110}, 2, 1);
  world.step(0.05);
  const auto near_shot = world.entities_in_interest({405, 100}, 12);
  std::set<core::EntityId> reference;
  for (const auto& entity : world.visible_entities()) {
    if ((entity.position - core::Vec2{405, 100}).length() <= 12) reference.insert(entity.id);
  }
  reference.insert(owner->body);
  std::set<core::EntityId> projected;
  for (const auto& entity : near_shot) projected.insert(entity.id);
  check(projected == reference && projected.contains(shot) && !projected.contains(outside_circle),
        "indexed interest matches distance filtering and includes a distant projectile owner");
  check(world.entities_in_interest({495, 100}, 12).empty() && world.view(shot).has_value(),
        "querying a different viewport leaves authoritative entities intact");
  world.enqueue_leave(core::ConnectionId(1), sim::LeaveKind::voluntary);
  world.step(0.05);
  const auto empty = world.spawn_area_status();
  check(empty[0].population == 1 && empty[1].population == 1,
        "departing players do not remove a zone population");
}

void map_contract() {
  const auto map = garden();
  check(map.map_id() == "garden", "compiled map identity");
  check(map.width() == 121 && map.height() == 121 && map.tile_size() == 512,
        "Garden grid is 121x121 at 512 units per tile");
  check(map.collision_shapes().size() == 3345,
        "compiled Garden keeps every tile-object collision polygon");
  check(map.spawn_areas().size() == 41, "all Garden spawn_polygons are retained");
  check(map.checkpoints().size() == 20, "Garden checkpoints are retained");
  check(map.warps().size() == 8, "Garden warp points are retained");
  check(map.spawn_point() == core::Vec2{20736, 24320},
        "respawn_area center matches the W1 consumer camera sample");
  check(!map.blocked(map.spawn_point(), 25), "Garden spawn is walkable");
  // The first water edge polygon north of spawn covers (20736, 22200); this is
  // a direct sample from the compiled tileset objectgroup, not a hand box.
  check(map.blocked({20736, 22200}, 25), "compiled water edge blocks its polygon");
  check(!map.blocked({20736, 23500}, 25), "open ground north of spawn is walkable");

  const auto east = map.resolve_move(map.spawn_point(), {500, 0}, 25);
  check(std::abs(east.x - (map.spawn_point().x + 500)) < 1e-9 &&
            std::abs(east.y - map.spawn_point().y) < 1e-9,
        "open-field movement is linear");

  const auto north = map.resolve_move({20736, 24000}, {0, -3000}, 25);
  check(north.y > 21000 && north.y < 22380 && north.x > 20761,
        "movement reaches the sloping water edge and continues along its shore");
  check(!map.blocked(north, 25), "resolved movement never ends inside a wall");
  check(map.blocked({0, 0}, 25), "map boundary is solid");
  rejects([&] { (void)w::GardenMap::load(compiled_path(), std::string(64, '0')); },
          "compiled map digest mismatch is rejected");
  const auto catalog = content_catalog();
  check(catalog->schema() == "world.content-catalog/1", "content catalog schema");
  check(catalog->petal_count() == 118 && catalog->mob_count() == 83,
        "content catalog holds all 118 petals and 83 mob ids");
  check(catalog->exported_mob_count() == 73 && catalog->gap_mob_count() == 10,
        "mob catalog distinguishes 73 export rows from 10 named gaps");
  check(catalog->find_mob(w::Mob::crystal) != nullptr &&
            w::client_mob(catalog->find_mob(w::Mob::crystal)->kind) == 84,
        "crystal is a normal catalog mob, not a separate extra-name list");
  check(!w::mob_from_sid("dummy"), "debug target dummy stays outside the playable catalog");
  const auto& basic = catalog->petal(w::Petal::basic);
  check(basic.kind == w::Petal::basic && basic.name == "Basic", "basic identity/name come from the current export");
  check(basic.rarities[w::Rarity::common] && basic.rarities[w::Rarity::common]->health == 10 &&
            basic.rarities[w::Rarity::common]->damage == 10,
        "basic common tooltip values are derived");
  const auto& rose = catalog->petal(w::Petal::rose);
  check(rose.kind == w::Petal::rose && rose.effect == w::PetalEffect::heal && rose.rarities[w::Rarity::common] &&
            rose.rarities[w::Rarity::common]->heal == 7.5,
        "rose keeps its heal family and tooltip value");
  const auto& rock = catalog->mob(w::Mob::rock);
  check(rock.kind == w::Mob::rock && rock.ai == w::MobAI::stationary && rock.rarities[w::Rarity::common] &&
            rock.rarities[w::Rarity::common]->health == 75,
        "rock keeps its id, local ai and midpoint health");
}

void catalog_spawns_every_entity() {
  w::WorldInstance instance(core::WorldInstanceId(5), garden(), 5, content_catalog());
  instance.enqueue_join(core::AccountId(5), core::ConnectionId(50));
  instance.step(0.05);
  const auto life = instance.players().find_connection(core::ConnectionId(50))->life;
  const auto start = instance.spawn_point();
  std::size_t petals{};
  for (const auto& definition : instance.catalog()->petals()) {
    if (!definition.rarities[w::Rarity::common]) {
      continue;
    }
    const auto entity =
        instance.spawn_petal_from_catalog(life, definition.kind, w::Rarity::common, start, 65, 0);
    const auto* profile = instance.profile(entity);
    const bool waiting = definition.kind == w::Petal::mimic ||
        definition.rarities[w::Rarity::common]->spawn_mana_cost.value_or(0) > 0;
    check(waiting ? !entity.valid() && instance.petal_states().back().kind == definition.kind
                  : profile && profile->petal == definition.kind && profile->name == definition.name,
          "catalog petal spawns with its identity and name: " + std::string(w::petal_sid(definition.kind)));
    ++petals;
  }
  std::size_t mobs{};
  for (const auto& definition : instance.catalog()->mobs()) {
    if (!definition.rarities[w::Rarity::common]) {
      continue;
    }
    const auto entity = instance.spawn_mob_from_catalog(
        definition.kind, w::Rarity::common, start + core::Vec2{static_cast<double>(mobs + 1) * 40.0, 0});
    const auto* profile = instance.profile(entity);
    check(profile && profile->mob == definition.kind && profile->name == definition.name,
          "catalog mob spawns with its identity and name: " + std::string(w::mob_sid(definition.kind)));
    ++mobs;
  }
  check(petals == 118, "every one of the 118 petals can be spawned from the catalog");
  check(mobs == 73, "every exported mob can be spawned from the catalog (got " + std::to_string(mobs) + ")");
  const auto before = instance.bodies().size();
  rejects([&] {
    instance.spawn_petal_from_catalog(life, w::Petal::basic, w::Rarity::unique, start, 65, 0);
  }, "an empty rarity slot cannot spawn a petal");
  rejects([&] {
    instance.spawn_mob_from_catalog(w::Mob::crystal, w::Rarity::common, start);
  }, "a name-only mob cannot fabricate exported rarity values");
  rejects([&] {
    instance.spawn_drop(w::Petal::basic, static_cast<w::Rarity>(10), start);
  }, "an invalid rarity enum cannot spawn a drop");
  check(instance.bodies().size() == before, "rejected enum spawns leave no partial entities");
}

void mob_radii_follow_rarity() {
  constexpr std::array<double, 8> measured_dummy_radii{25, 30, 37.5, 47.5, 75, 125, 200, 325};
  w::WorldInstance instance(core::WorldInstanceId(6), garden(), 6, content_catalog());
  for (const auto kind : {w::Mob::ant_worker, w::Mob::ant_baby, w::Mob::jellyfish}) {
    const auto& definition = instance.catalog()->mob(kind);
    double previous_radius = 0;
    for (const auto& tier : w::rarity_registry) {
      if (!definition.rarities[tier.kind]) {
        continue;
      }
      const auto id = instance.spawn_mob_from_catalog(kind, tier.kind, instance.spawn_point());
      const auto mob = instance.view(id);
      double multiplier = 1.0 + 0.15 * tier.client_id;
      if (tier.client_id < measured_dummy_radii.size()) {
        multiplier = measured_dummy_radii[tier.client_id] / measured_dummy_radii.front();
      } else if (tier.kind == w::Rarity::eternal) {
        multiplier = 21.0;
      }
      check(mob && (tier.kind == w::Rarity::unique || mob->radius > previous_radius) &&
                std::abs(mob->radius - definition.simulation_radius * multiplier) < 1e-9 &&
                mob->collision_radius == mob->radius,
            "rarity scales both display and collision radius: " +
                std::string(definition.name) + " / " + std::string(tier.sid));
      if (mob) {
        previous_radius = mob->radius;
      }
    }
  }
}

void ant_hell_recorded_radii() {
  w::WorldInstance first(core::WorldInstanceId(60), garden(), 921, content_catalog());
  w::WorldInstance replay(core::WorldInstanceId(60), garden(), 921, content_catalog());
  struct Sample { w::Mob kind; w::Rarity rarity; double radius; };
  for (const auto sample : {
           Sample{w::Mob::bee, w::Rarity::rare, 37.5},
           Sample{w::Mob::ant_baby, w::Rarity::mythic, 87.5},
           Sample{w::Mob::ant_worker, w::Rarity::epic, 38},
           Sample{w::Mob::ant_soldier, w::Rarity::legendary, 60},
           Sample{w::Mob::ant_queen, w::Rarity::common, 40},
           Sample{w::Mob::ant_hole, w::Rarity::common, 40},
           Sample{w::Mob::centipede, w::Rarity::unusual, 42},
           Sample{w::Mob::spider, w::Rarity::rare, 25.5},
           Sample{w::Mob::ant_egg, w::Rarity::legendary, 90}}) {
    const auto id = first.spawn_mob_from_catalog(sample.kind, sample.rarity, first.spawn_point());
    const auto entity = first.view(id);
    check(entity && std::abs(entity->radius - sample.radius) < 1e-9 &&
              entity->collision_radius == entity->radius,
          "Ant-Hell wire radius drives display and collision: " + std::string(w::mob_sid(sample.kind)));
    replay.spawn_mob_from_catalog(sample.kind, sample.rarity, replay.spawn_point());
  }
  std::set<double> rock_radii;
  for (int sample = 0; sample < 24; ++sample) {
    const auto id = first.spawn_mob_from_catalog(w::Mob::rock, w::Rarity::rare, first.spawn_point());
    const auto again = replay.spawn_mob_from_catalog(w::Mob::rock, w::Rarity::rare, replay.spawn_point());
    const auto entity = first.view(id);
    check(entity && entity->radius >= 37.5 && entity->radius <= 75 &&
              entity->collision_radius == entity->radius &&
              replay.view(again)->radius == entity->radius,
          "Rock samples one seeded radius within the fitted range");
    rock_radii.insert(entity->radius);
  }
  check(rock_radii.size() > 1, "same-rarity Rocks retain individual sizes");
  for (const auto kind : {w::Mob::rock, w::Mob::bubble, w::Mob::sponge, w::Mob::bush}) {
    const auto& definition = first.catalog()->mob(kind);
    if (!definition.rarities[w::Rarity::super]) continue;
    const auto id = first.spawn_mob_from_catalog(kind, w::Rarity::super, first.spawn_point());
    const auto entity = first.view(id);
    check(entity && entity->radius >= definition.simulation_radius_min * 9 &&
              entity->radius <= definition.simulation_radius_max * 9 &&
              entity->collision_radius == entity->radius,
          "Large random-size mobs use damped Super radius for both render and collision");
  }
}

void ant_hell_summon_radii() {
  for (const auto kind : {w::Petal::ant_egg, w::Petal::beetle_egg}) {
    for (const auto rarity : {w::Rarity::ultra, w::Rarity::super, w::Rarity::eternal}) {
      w::WorldInstance instance(core::WorldInstanceId(61), garden(), 7, content_catalog());
      instance.enqueue_join(core::AccountId(1), core::ConnectionId(1));
      instance.enqueue_fixture("empty");
      instance.step(0.05);
      const auto* owner = instance.players().find_account(core::AccountId(1));
      const auto egg = instance.spawn_petal_from_catalog(owner->life, kind, rarity,
                                                         instance.spawn_point(), 65, 0);
      // Use the production hatch-on-break path instead of making a wild mob
      // friendly by hand; the latter doesn't run summon size selection.
      instance.profile(egg)->health = 0;
      bool found = false;
      for (int tick = 0; tick < 4 && !found; ++tick) {
        instance.step(0.05);
        for (const auto& entity : instance.visible_entities()) {
          const auto* value = instance.profile(entity.id);
          if (!value || entity.kind != w::EntityKind::mob || !value->owner.valid()) continue;
          const double expected = kind == w::Petal::ant_egg ? 40 : 80;
          check(entity.radius == expected && entity.collision_radius == expected,
                rarity == w::Rarity::ultra ? "Ultra egg summon matches recorded radius"
                                           : "high-rarity egg summon keeps its compact body");
          found = true;
        }
      }
      check(found, "equipped egg materializes a friendly mob");
    }
  }
}

void randomized_desert_mobs_use_calibrated_sizes() {
  w::WorldInstance instance(core::WorldInstanceId(65), garden(), 19, content_catalog());
  for (const auto kind : {w::Mob::cactus, w::Mob::sandstorm}) {
    const auto min = kind == w::Mob::cactus ? 40.0 : 50.0;
    const auto max = kind == w::Mob::cactus ? 60.0 : 75.0;
    std::set<double> radii;
    for (unsigned i = 0; i < 6; ++i) {
      const auto id = instance.spawn_mob_from_catalog(kind, w::Rarity::common, {4000, 4000});
      const auto view = instance.view(id);
      check(view && view->radius >= min && view->radius <= max &&
                view->collision_radius == view->radius,
            "wild desert mobs use the calibrated random collision and visual radius");
      if (view) radii.insert(view->radius);
    }
    check(radii.size() > 1, "the desert spawn path samples different sizes, not the midpoint only");
  }
}

void stick_sandstorms_are_compact_and_drift() {
  auto map = w::GardenMap::load_from_text(R"({
    "schema":"world.compiled-map/1","mapId":"fixture","source":{"sha256":"test"},
    "grid":{"width":500,"height":500,"tileWidth":16},
    "bounds":{"minX":0,"minY":0,"maxX":8000,"maxY":8000},
    "playableRegion":{"minX":0,"minY":0,"maxX":8000,"maxY":8000},"spawn":[4000,4000],
    "collision":[],"spawnAreas":[],"checkpoints":[],"warps":[],"respawnAreas":[]
  })");
  w::WorldInstance instance(core::WorldInstanceId(63), std::move(map), 7, content_catalog());
  const core::ConnectionId connection(1);
  instance.enqueue_fixture("empty");
  instance.enqueue_join(core::AccountId(1), connection);
  instance.step(0.05);
  const auto* owner = instance.players().find_account(core::AccountId(1));
  check(owner != nullptr, "storm fixture has a player");
  if (!owner) return;
  const auto rarity = w::Rarity::eternal;
  const auto stick = instance.spawn_petal_from_catalog(owner->life, w::Petal::stick,
                                                       rarity, instance.spawn_point(), 65, 0);
  check(stick.valid(), "fixture equips the real Stick");
  core::EntityId storm;
  for (int tick = 0; tick < 110 && !storm.valid(); ++tick) {
    instance.step(0.05);
    for (const auto& event : instance.events()) {
      if (event.type == "petal-summon" && event.cause == "sandstorm") {
        storm = event.entity;
        break;
      }
    }
  }
  check(storm.valid(), "Stick spawns a Sandstorm");
  if (!storm.valid()) return;
  // Only the compactness comparison needs a wild storm. Keeping a hostile
  // Eternal alive during the five-second warm-up can kill the fixture player.
  const auto wild = instance.spawn_mob_from_catalog(w::Mob::sandstorm, rarity, {6000, 6000});
  const auto wild_view = instance.view(wild);
  const auto live = instance.view(storm);
  check(live && wild_view && std::abs(live->radius - 60) < 1e-9 &&
            live->collision_radius == live->radius && live->radius <= wild_view->radius / 4,
        "high-tier Stick storm is compact in both rendering and contact geometry");
  instance.erase_entity(wild);
  const auto position = [&] {
    const auto* body = instance.bodies().find(storm);
    if (!body) throw std::runtime_error("Sandstorm disappeared before its 20s lifetime");
    return body->position;
  };
  std::uint32_t sequence{};
  const auto move = [&](int ticks, double angle, double distance) {
    for (int i = 0; i < ticks; ++i) {
      instance.enqueue_input(connection, owner->life,
                             input(++sequence, angle, distance, sim::input_defend_bit));
      instance.step(0.05);
    }
  };
  const auto start = position();
  move(6, 0, 12);
  move(11, 0, 100);
  check((position() - start).length() < 1.0,
        "stick summon ignores minor movement and waits for sustained direction");
  move(20, 0, 100);
  check(position().x > start.x + 150, "sustained eastward movement drives the storm east");
  const auto before_turn = position();
  move(2, std::acos(-1.0), 100);
  check(position().x > before_turn.x + 4, "storm coasts east rather than snapping on a U-turn");
  const auto after_turn = position();
  move(34, std::acos(-1.0), 100);
  check(position().x < after_turn.x - 120, "sustained reversal carries the storm west");
  const auto before_stop = position();
  move(2, 0, 0);
  check(position().x < before_stop.x - 4, "storm still drifts when the owner first stops");
  move(50, 0, 0);
  const auto rest = position();
  move(4, 0, 0);
  check((position() - rest).length() < 1, "an idle owner's storm settles");
  for (int tick = 0; tick < 430; ++tick) instance.step(0.05);
  check(!instance.view(storm), "Stick storms expire rather than accumulating indefinitely");
}

void unequipping_a_summoning_petal() {
  w::WorldInstance instance(core::WorldInstanceId(62), garden(), 7, content_catalog());
  const core::AccountId account(1);
  w::Loadout equipment{};
  equipment[0] = {w::Petal::ant_egg, w::Rarity::ultra};
  equipment[1] = {w::Petal::beetle_egg, w::Rarity::ultra};
  instance.enqueue_fixture("empty");
  instance.step(0.05);
  instance.enqueue_loadout(account, equipment);
  instance.enqueue_join(account, core::ConnectionId(1));
  instance.step(0.05);

  const auto slots = instance.petal_states();
  for (std::size_t index = 0; index < 2; ++index) {
    const auto slot = std::ranges::find(slots, index, &w::PetalStateView::loadout_slot);
    if (slot == slots.end() || !instance.profile(slot->entity)) {
      check(false, "both summoning slots are equipped");
      return;
    }
    instance.profile(slot->entity)->health = 0;
  }
  instance.step(0.05);
  core::EntityId ant;
  core::EntityId beetle;
  for (const auto& event : instance.events()) {
    if (event.type != "petal-summon") continue;
    if (event.cause == "ant_soldier") ant = event.entity;
    if (event.cause == "beetle") beetle = event.entity;
  }
  check(ant.valid() && beetle.valid(), "both equipped eggs produced a summon");
  check(instance.profile(ant) && instance.profile(beetle),
        "summons survive the normal break and reload cycle");

  equipment[0] = {};
  instance.enqueue_loadout(account, equipment);
  instance.step(0.05);
  check(!instance.profile(ant) && instance.profile(beetle),
        "clearing one slot removes only the summon from that slot");
  equipment[1] = {w::Petal::beetle_egg, w::Rarity::legendary};
  instance.enqueue_loadout(account, equipment);
  instance.step(0.05);
  check(!instance.profile(beetle), "changing egg rarity also dismisses its summon");
}

void join_move_and_duplicate() {
  w::WorldInstance instance(core::WorldInstanceId(1), garden(), 7, content_catalog());
  check(instance.spawn_area_count() == 41, "world retains all Garden spawn containers");
  instance.ensure_dev_fixture(instance.spawn_point());
  instance.enqueue_join(core::AccountId(1), core::ConnectionId(1));
  instance.step(0.05);
  const auto* record = instance.players().find_connection(core::ConnectionId(1));
  check(record != nullptr && record->phase == sim::PlayerPhase::alive,
        "join creates a live player");
  const auto life = record->life;
  const auto body = record->body;
  const auto initial_petals = instance.petal_states();
  check(initial_petals.size() == 5 &&
            std::ranges::all_of(initial_petals, [](const auto& slot) {
              return slot.kind == w::Petal::basic;
            }),
        "initial active loadout contains the five owned Common Basic petals");
  check(instance.view(body).has_value(), "player body is in the world");
  const auto before = instance.bodies().find(body)->position;

  check(instance.enqueue_input(core::ConnectionId(1), life, input(1, 0, 100)), "input queued");
  instance.step(0.05);
  const auto east = instance.bodies().find(body)->position;
  check(east.x > before.x + 5 && std::abs(east.y - before.y) < 1e-9,
        "east input moves the authoritative body");
  check(instance.players().find_connection(core::ConnectionId(1))->attack == false,
        "baseline input does not set attack");

  // A retransmission cannot change direction or add a second step on top of
  // the single movement tick bridged from the previous accepted vector.
  instance.enqueue_input(core::ConnectionId(1), life, input(1, 3.14, 100));
  instance.step(0.05);
  const auto held = instance.bodies().find(body)->position;
  check(std::abs(held.x - east.x - 312.5 * 0.05) < 1e-6 && held.y == east.y,
        "duplicate input does not steer or cause a double movement step");

  // Joining the same account from a second socket rebinds control; it must not
  // create a second body or a replacement life.
  auto adjusted_dial = input(2, 0, 0);
  adjusted_dial.field3 = 68;
  instance.enqueue_input(core::ConnectionId(1), life, adjusted_dial);
  instance.step(.05);
  const auto chosen_dial = instance.view(body)->orbit_speed;
  instance.enqueue_join(core::AccountId(1), core::ConnectionId(2));
  instance.step(0.05);
  check(chosen_dial > .75 && chosen_dial < 2.5 &&
            std::abs(instance.view(body)->orbit_speed - chosen_dial) < 1e-10,
        "the same life retains the Q/E dial when another transport in the native socket pool joins");
  check(instance.players().records().size() == 1, "duplicate identity keeps one player");
  check(instance.players().find_life(life) != nullptr, "duplicate identity keeps the LifeId");
  check(instance.players().find_connection(core::ConnectionId(2))->body == body,
        "new connection controls the same body");
  const auto before_superseded = instance.bodies().find(body)->position;
  check(instance.enqueue_input(core::ConnectionId(1), life, input(2, 0, 100)),
        "old connection input is queued then rejected at the tick boundary");
  instance.step(0.05);
  check(instance.bodies().find(body)->position == before_superseded,
        "superseded connection cannot move the shared body");
  check(instance.enqueue_input(core::ConnectionId(2), life, input(3, 0, 100)),
        "new connection accepts a fresh input sequence");
}

void voluntary_garden_respawn() {
  auto map = w::GardenMap::load_from_text(R"({
    "schema":"world.compiled-map/1","mapId":"garden","source":{"sha256":"test"},
    "grid":{"width":10,"height":10,"tileWidth":200},
    "bounds":{"minX":0,"minY":0,"maxX":2000,"maxY":2000},
    "playableRegion":{"minX":0,"minY":0,"maxX":2000,"maxY":2000},"spawn":[100,100],
    "collision":[[[1100,800],[1300,800],[1300,1400],[1100,1400]]],
    "spawnAreas":[],"checkpoints":[],"warps":[],
    "respawnAreas":[{"x":800,"y":800,"width":600,"height":600,"center":[1100,1100]}]
  })");
  w::WorldInstance world(core::WorldInstanceId(1), std::move(map), 21, content_catalog());
  const core::AccountId account(1);
  const core::ConnectionId connection(1), reconnect(2);
  world.enqueue_join(account, connection);
  world.step(0.05);
  const auto original_life = world.players().find_account(account)->life;
  core::Vec2 previous;
  for (int i = 0; i < 3; ++i) {
    world.enqueue_leave(connection, sim::LeaveKind::voluntary);
    // Real Ready can arrive before the next simulation tick.
    world.enqueue_join(account, connection, w::JoinSpawn::garden_respawn);
    world.step(0.05);
    const auto* player = world.players().find_account(account);
    const auto* view = world.bodies().find(player->body);
    check(player->life != original_life && view, "explicit Ready after leave starts a new life");
    if (!view) return;
    const auto pos = view->position;
    const double radius = world.profile(player->body)->radius;
    check(pos != previous && !world.map().blocked(pos, radius) &&
              world.map().respawn_areas().front().bounds.contains(core::aabb_around(pos, radius)),
          "voluntary respawn varies within the authored Garden area without spawning in walls");
    previous = pos;
  }
  const auto* player = world.players().find_account(account);
  const auto revived_life = player->life;
  const auto body = player->body;
  const auto until = world.profile(body)->status.spawn_protected_until;
  const auto health = world.profile(body)->health;
  check(std::abs(until - world.elapsed() - 5.0) < 1e-9,
        "fresh re-entry has five seconds of protection");

  world.enqueue_leave(connection, sim::LeaveKind::disconnected);
  world.enqueue_join(account, reconnect);
  world.step(0.05);
  check(world.players().find_account(account)->life == revived_life &&
            world.profile(body)->status.spawn_protected_until == until,
        "a physical reconnect preserves the same life and never refreshes protection");

  const auto contact = world.spawn_mob(w::Mob::rock, previous, 45, 10000);
  world.profile(contact)->damage = 50;
  world.step(0.05);
  check(world.profile(body)->health == health &&
            std::any_of(world.events().begin(), world.events().end(), [body](const auto& event) {
              return event.type == "damage-blocked" && event.entity == body &&
                     event.cause == "respawn-protection";
            }), "overlapping mob damage is blocked during re-entry protection");
  world.erase_entity(contact);
  // Allow the protection to nearly expire before spawning a nearby aggressive mob.
  while (world.elapsed() + 0.15 < until) world.step(0.05);
  const auto center = world.bodies().find(body)->position;
  const auto offset = center.x >= 1100 ? core::Vec2{0, 160} : core::Vec2{-160, 0};
  const auto hornet = world.spawn_mob_from_catalog(w::Mob::hornet, w::Rarity::epic, center + offset);
  world.step(0.05);
  check(world.view(hornet) && !(world.view(hornet)->mob_state & 1),
        "an aggressive mob ignores a nearby spawn-protected player");
  while (world.elapsed() + 1e-9 < until) world.step(0.05);
  check(world.view(hornet) && (world.view(hornet)->mob_state & 1),
        "an aggressive mob acquires the player when five seconds elapse");
  const auto later_contact = world.spawn_mob(w::Mob::rock, world.bodies().find(body)->position, 45, 10000);
  world.profile(later_contact)->damage = 50;
  world.step(0.05);
  check(world.profile(body)->health < health, "normal damage resumes after protection expires");
}

void death_respawn_and_leave() {
  w::WorldInstance instance(core::WorldInstanceId(2), garden(), 11, content_catalog());
  instance.enqueue_join(core::AccountId(2), core::ConnectionId(10));
  instance.step(0.05);
  const auto* initial = instance.players().find_connection(core::ConnectionId(10));
  const auto old_life = initial->life;
  const auto old_body = initial->body;

  instance.enqueue_kill(old_life);
  instance.step(0.05);
  const auto* dead = instance.players().find_life(old_life);
  check(dead != nullptr && dead->phase == sim::PlayerPhase::dead,
        "kill transitions the player to dead");
  check(!instance.bodies().find(old_body)->alive, "dead body is non-alive");
  check(instance.enqueue_input(core::ConnectionId(10), old_life, input(1, 0, 100)),
        "dead input is queued for the boundary check");
  const auto dead_position = instance.bodies().find(old_body)->position;
  instance.step(0.05);
  check(instance.bodies().find(old_body)->position == dead_position,
        "dead life cannot move its corpse");

  instance.enqueue_respawn(core::ConnectionId(10), old_life);
  instance.step(0.05);
  const auto* respawned = instance.players().find_connection(core::ConnectionId(10));
  check(respawned != nullptr && respawned->phase == sim::PlayerPhase::alive,
        "respawn returns to alive");
  check(respawned->life != old_life, "respawn allocates a new LifeId");
  check(respawned->body != old_body, "respawn allocates a new body generation");
  check(instance.bodies().find(old_body) == nullptr, "old corpse is removed");
  const auto restored_petals = instance.petal_states();
  check(restored_petals.size() == 5 &&
            std::ranges::all_of(restored_petals, [&](const auto& slot) {
              return slot.kind == w::Petal::basic && slot.owner_life == respawned->life;
            }),
        "new life restores five Basic slots without Rose or Missile placeholders");
  check(instance.enqueue_input(core::ConnectionId(10), old_life, input(2, 0, 100)),
        "old-life input is queued");
  const auto respawn_position = instance.bodies().find(respawned->body)->position;
  instance.step(0.05);
  check(instance.bodies().find(respawned->body)->position == respawn_position,
        "old-life input cannot move the new body");
  check(instance.enqueue_input(core::ConnectionId(10), respawned->life, input(3, 0, 100)),
        "new-life input is queued");
  instance.step(0.05);
  check(instance.bodies().find(respawned->body)->position.x > respawn_position.x,
        "new life accepts movement");

  const auto live_body = respawned->body;
  instance.enqueue_leave(core::ConnectionId(10), sim::LeaveKind::voluntary);
  instance.step(0.05);
  check(instance.bodies().find(live_body) == nullptr, "voluntary leave removes the body");
  instance.enqueue_leave(core::ConnectionId(10), sim::LeaveKind::voluntary);
  instance.step(0.05);  // repeated leave is a no-op, not a crash.
  check(instance.players().find_account(core::AccountId(2))->phase == sim::PlayerPhase::departed,
        "repeated leave keeps the departed state");

  instance.enqueue_join(core::AccountId(2), core::ConnectionId(11));
  instance.step(0.05);
  const auto* rejoined = instance.players().find_connection(core::ConnectionId(11));
  check(rejoined != nullptr && rejoined->phase == sim::PlayerPhase::alive &&
            rejoined->life != old_life,
        "joining a departed account creates a fresh life");
}

void limited_ecology() {
  constexpr std::size_t limit = 1536;
  w::WorldInstance world(core::WorldInstanceId(14), garden(), 99, content_catalog());
  world.set_ecology_budget(limit);
  std::size_t capacity{};
  for (const auto& slot : world.spawn_area_status()) {
    check(slot.capacity > 0, "A constrained world retains all map spawn areas");
    capacity += slot.capacity;
  }
  check(capacity == limit, "A constrained map distributes its full ecology budget");
  world.enqueue_join(core::AccountId(1), core::ConnectionId(1));
  world.step(0.05);
  std::size_t population{};
  for (const auto& slot : world.spawn_area_status()) population += slot.population;
  check(population > 0 && population <= limit, "Natural population follows the configured budget");
}

void garden_ecology() {
  w::WorldInstance world(core::WorldInstanceId(4), garden(), 99, content_catalog());
  const auto& areas = world.map().spawn_areas();
  const auto population = [&](std::size_t area) {
    return std::ranges::count_if(world.visible_entities(), [&](const auto& entity) {
      return world.profile(entity.id)->spawn_area == area;
    });
  };
  const auto delayed = static_cast<std::size_t>(std::ranges::find_if(areas, [](const auto& area) {
    return area.extra_spawn_delay > 0;
  }) - areas.begin());
  check(delayed < areas.size(), "Garden retains a delayed spawn area");

  world.enqueue_join(core::AccountId(1), core::ConnectionId(1));
  world.step(0.05);
  const auto initial_zones = world.spawn_area_status();
  for (std::size_t index = 0; index < areas.size(); ++index) {
    const auto& area = areas[index];
    if (area.area < 1000000 || area.density < 1 || area.density > 2) continue;
    const double density = initial_zones[index].population / (area.area / 1000000);
    check(density >= 1 && density <= 2,
          "Garden area " + std::to_string(index) + " spawns 1 to 2 mobs per million square units");
  }
  std::set<w::Mob> species;
  std::set<w::Rarity> rarities;
  core::EntityId victim;
  core::EntityId segment;
  std::size_t victim_area{};
  for (const auto& entity : world.visible_entities()) {
    if (entity.kind != w::EntityKind::mob) continue;
    const auto* profile = world.profile(entity.id);
    if (profile->segment) {
      segment = entity.id;
      continue;
    }
    if (!profile->spawn_area) {
      check(false, "every production mob belongs to a map area");
      continue;
    }
    const auto& area = areas.at(*profile->spawn_area);
    check(area.contains(entity.position) && !world.map().blocked(entity.position, entity.collision_radius),
          "a production mob is inside its polygon and outside collision");
    check(std::ranges::any_of(area.mobs, [&](const auto& entry) {
            return entry.kind == entity.mob && entry.weight > 0;
          }),
          "a production mob belongs to the local pool");
    species.insert(entity.mob);
    rarities.insert(entity.rarity);
    if (area.difficulty == 0 && !victim.valid()) {
      victim = entity.id;
      victim_area = *profile->spawn_area;
    }
  }
  check(species.size() > 3 && rarities.size() > 3 && victim.valid() && population(delayed) == 0,
        "production population follows diverse map pools, rarity bands and the initial delay");
  check(segment.valid() && world.erase_entity(segment) &&
            std::ranges::equal(initial_zones, world.spawn_area_status(), {},
                               &w::SpawnAreaStatus::population, &w::SpawnAreaStatus::population),
        "removing a mob segment does not free a spawn slot");

  const auto initial = population(victim_area);
  world.erase_entity(victim);
  world.step(1);
  check(population(victim_area) == initial - 1 && !world.bodies().find(victim),
        "a depleted area respects its refill delay");
  for (int step = 0; step < 4; ++step) world.step(1);
  check(population(victim_area) == initial, "the area replaces a removed mob after its delay");
  for (int step = 0; step < 60; ++step) world.step(1);
  check(population(delayed) == 1, "the delayed Garden spawner eventually fills");
}

void deterministic_world() {
  auto make = [] {
    auto instance = std::make_unique<w::WorldInstance>(core::WorldInstanceId(3), garden(), 99,
                                                             content_catalog());
    instance->enqueue_join(core::AccountId(3), core::ConnectionId(20));
    instance->step(0.05);
    const auto* record = instance->players().find_connection(core::ConnectionId(20));
    instance->enqueue_input(core::ConnectionId(20), record->life, input(1, 0.25, 80));
    instance->step(0.05);
    return instance;
  };
  const auto first = make();
  const auto second = make();
  check(first->digest() == second->digest(), "same world inputs replay to the same digest");
  check(first->events().size() == second->events().size(), "same world emits the same events");
}

void touch_input_gaps_keep_constant_speed() {
  w::WorldInstance instance(core::WorldInstanceId(64), garden(), 7, content_catalog());
  const core::ConnectionId connection(1);
  const core::AccountId account(1);
  instance.enqueue_fixture("empty");
  instance.enqueue_join(account, connection);
  instance.step(0.05);
  const auto* player = instance.players().find_connection(connection);
  const auto life = player->life;
  const auto body = player->body;
  const auto position = [&] { return instance.bodies().find(body)->position; };
  constexpr double tick = 0.05;
  constexpr double half_step = 312.5 * tick * 0.5;
  std::uint32_t sequence{};

  // Two packets bunch up, followed by two missing ticks, as can happen when
  // the browser or the connection delivers a continuous drag unevenly.
  auto last = position();
  for (int i = 0; i < 12; ++i) {
    if (i % 4 < 2) instance.enqueue_input(connection, life, input(++sequence, 0, 50));
    instance.step(tick);
    const auto now = position();
    check(std::abs(now.x - last.x - half_step) < 1e-6 && now.y == last.y,
          "every tick of a held half-strength drag travels the same distance");
    last = now;
  }
  for (int i = 0; i < 4; ++i) {
    instance.enqueue_input(connection, life, input(sequence, 3.14, 100));
    instance.step(tick);
    check(position() == last, "outdated packets do not extend the hold after input stops");
  }

  instance.enqueue_input(connection, life, input(++sequence, 3.141592653589793, 50));
  instance.step(tick);
  check(std::abs(position().x - last.x + half_step) < 1e-6,
        "a fresh reversal changes direction immediately");
  last = position();
  instance.enqueue_input(connection, life, input(++sequence, 0, 0));
  instance.step(tick);
  instance.step(tick);
  check(position() == last, "releasing the joystick immediately cancels held movement");

  instance.enqueue_input(connection, life, input(++sequence, 0, 50));
  instance.step(tick);
  last = position();
  instance.enqueue_leave(connection, sim::LeaveKind::disconnected);
  instance.step(tick);
  instance.enqueue_join(account, connection);
  instance.step(tick);
  check(position() == last, "disconnect and reconnect cannot replay the old joystick vector");
}

void attack_defend_and_stop() {
  w::WorldInstance instance(core::WorldInstanceId(4), garden(), 3, content_catalog());
  instance.enqueue_join(core::AccountId(4), core::ConnectionId(30));
  instance.step(0.05);
  const auto* record = instance.players().find_connection(core::ConnectionId(30));
  const auto life = record->life;
  const auto body = record->body;
  const auto start = instance.bodies().find(body)->position;

  instance.enqueue_input(core::ConnectionId(30), life,
                         input(1, 0, 100, sim::input_baseline_bit | sim::input_attack_bit));
  instance.step(0.05);
  check(instance.players().find_connection(core::ConnectionId(30))->attack,
        "attack bit is retained by the life state");
  check(instance.players().find_connection(core::ConnectionId(30))->defend == false,
        "attack does not imply defend");
  check(instance.bodies().find(body)->position.x > start.x, "attack input still moves");

  instance.enqueue_input(core::ConnectionId(30), life,
                         input(2, 0, 0, sim::input_baseline_bit | sim::input_defend_bit));
  instance.step(0.05);
  check(instance.players().find_connection(core::ConnectionId(30))->defend,
        "defend bit is retained");
  check(!instance.players().find_connection(core::ConnectionId(30))->attack,
        "defend clears attack");
  const auto stopped = instance.bodies().find(body)->position;
  instance.enqueue_input(core::ConnectionId(30), life, input(3, 0, 0, sim::input_baseline_bit));
  instance.step(0.05);
  check(instance.bodies().find(body)->position == stopped, "zero distance is an explicit stop");
}
}  // namespace

int main() {
  try {
    swept_collision();
    safe_spawn_fallback();
    spawn_area_metrics();
    map_contract();
    catalog_spawns_every_entity();
    mob_radii_follow_rarity();
    ant_hell_recorded_radii();
    ant_hell_summon_radii();
    randomized_desert_mobs_use_calibrated_sizes();
    stick_sandstorms_are_compact_and_drift();
    unequipping_a_summoning_petal();
    join_move_and_duplicate();
    death_respawn_and_leave();
    voluntary_garden_respawn();
    garden_ecology();
    limited_ecology();
    deterministic_world();
    touch_input_gaps_keep_constant_speed();
    attack_defend_and_stop();
  } catch (const std::exception& error) {
    std::cerr << "world test threw: " << error.what() << '\n';
    return 1;
  }
  if (failures != 0) {
    std::cerr << failures << " world failure(s)\n";
    return 1;
  }
  std::cout << "world G2/G3 contracts passed\n";
  return 0;
}
