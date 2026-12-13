#include "world/world_instance.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>

namespace core = florr::core;
namespace w = florr::world;

namespace {
void check(bool condition, const std::string& message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

w::GardenMap fixture(std::string_view biome, std::string_view mobs, double difficulty = 0,
                     std::string_view extra = R"("forceRarity":0,)", double density = 1.4) {
  std::ostringstream text;
  text << R"({"schema":"world.compiled-map/1","mapId":")" << biome << R"(",
    "source":{"sha256":"fixture"},"grid":{"width":16,"height":16,"tileWidth":512},
    "bounds":{"minX":0,"minY":0,"maxX":8192,"maxY":8192},
    "playableRegion":{"minX":0,"minY":0,"maxX":8192,"maxY":8192},
    "spawn":[3500,3500],"collision":[],"checkpoints":[],"warps":[],"respawnAreas":[],
    "spawnAreas":[{"id":"pool","points":[[1000,1000],[6000,1000],[6000,6000],[1000,6000]],
      "mobs":")"
       << mobs << R"(","density":)" << density << R"(,"difficulty":)" << difficulty << ',' << extra << R"(
      "team":0,"extraSpawnDelay":0}]
  })";
  return w::GardenMap::load_from_text(text.str());
}

double weight(const w::MapSpawnArea& area, w::Mob kind) {
  double result{};
  for (const auto& choice : area.mobs) {
    if (choice.kind == kind) {
      result += choice.weight;
    }
  }
  return result;
}

void pool_contract() {
  const auto garden = fixture("garden", "garden:2;spider:3;hornet:4;rock:0");
  const auto& area = garden.spawn_areas().front();
  double total{};
  for (const auto& choice : area.mobs) {
    total += choice.weight;
  }
  check(std::abs(total - 9) < 1e-12, "pool expansion preserves the explicit TMJ pool weight");
  check(std::abs(weight(area, w::Mob::spider) - (3 + 2.0 * 30 / 328)) < 1e-12 &&
            std::abs(weight(area, w::Mob::hornet) - (4 + 2.0 * 43 / 328)) < 1e-12,
        "regional Spider/Hornet additions combine with their ordinary pool entries");

  const auto jungle = fixture("jungle", "jungle");
  const auto& forest = jungle.spawn_areas().front();
  check(weight(forest, w::Mob::centipede) == 0 && weight(forest, w::Mob::centipede_evil) > 0 &&
            weight(forest, w::Mob::ladybug_dark) > 0,
        "Jungle resolves the native evil Centipede and dark Ladybug identities");
  check(weight(forest, w::Mob::termite_baby) == 0 && weight(forest, w::Mob::termite_worker) == 0 &&
            weight(forest, w::Mob::termite_soldier) == 0,
        "termites stay in explicit outdoor zones and mounds instead of the ordinary pool");
  for (const auto pool : {"ocean", "sewers"}) {
    const auto map = fixture("fixture", pool);
    const auto& choices = map.spawn_areas().front().mobs;
    for (const auto& choice : choices) {
      check(std::abs(choice.weight * static_cast<double>(choices.size()) - 1) < 1e-12,
            "other biome pools retain their existing equal weights");
    }
  }
}

void sample_pool(std::string_view biome, std::size_t expected_capacity,
                 const std::shared_ptr<const w::WorldCatalog>& catalog) {
  const auto map = std::make_shared<const w::GardenMap>(fixture(biome, biome));
  std::map<w::Mob, std::size_t> counts;
  std::size_t heads{}, segments{};
  for (std::uint64_t seed = 1; seed <= 128; ++seed) {
    w::WorldInstance world(core::WorldInstanceId(1), map, seed, catalog);
    world.step(0.05);
    const auto zone = world.spawn_area_status().front();
    check(zone.capacity == expected_capacity && zone.population == zone.capacity,
          "recording-calibrated density fills the expected independent-head population");
    std::size_t natural_heads{};
    for (const auto& entity : world.visible_entities()) {
      if (entity.kind != w::EntityKind::mob) {
        continue;
      }
      if (world.profile(entity.id)->segment) {
        ++segments;
        check(entity.mob ==
                  (biome == "garden" ? w::Mob::centipede_body : w::Mob::centipede_evil_body),
              "natural Centipede chains retain the correct native body identity");
      } else {
        ++counts[entity.mob];
        ++heads;
        ++natural_heads;
      }
    }
    check(natural_heads == zone.population, "chain segments never become independent spawn slots");
  }
  const auto& area = map->spawn_areas().front();
  for (const auto& choice : area.mobs) {
    const double observed = static_cast<double>(counts[choice.kind]) / static_cast<double>(heads);
    check(std::abs(observed - choice.weight) < 0.025,
          std::string(biome) + " sampled ratio disagrees with the encounter fit: " +
              std::string(w::mob_sid(choice.kind)));
  }
  const auto centipede = biome == "garden" ? w::Mob::centipede : w::Mob::centipede_evil;
  const double fraction = static_cast<double>(counts[centipede]) / static_cast<double>(heads);
  check(fraction > 0.015 && fraction < 0.04 && segments > 0,
        "Centipedes remain available at roughly 2-2.5 percent of natural head spawns");
  if (biome == "jungle") {
    check(counts[w::Mob::centipede] == 0, "Jungle never spawns Garden Centipedes");
  }
  std::cout << biome << " sampled heads=" << heads << " centipedes=" << counts[centipede]
            << " segments=" << segments << '\n';
}

void hel_births(const std::shared_ptr<const w::WorldCatalog>& catalog) {
  const auto map = std::make_shared<const w::GardenMap>(w::GardenMap::load(
      std::string(WORLD_SOURCE_ROOT) + "/data/maps/world/hel.compiled.json"));
  check(map->map_id() == "hel" && map->respawn_areas().size() == 1 &&
            map->warps().empty() && map->checkpoints().empty(),
        "Hel must use its own respawn area and no invented portals or checkpoints");
  int wild{}, gamblers{};
  for (const auto& area : map->spawn_areas()) {
    if (weight(area, w::Mob::gambler) > 0) {
      ++gamblers;
      check(area.mobs.size() == 1, "Hel Gambler zones must stay separate");
    } else {
      ++wild;
      check(area.mobs.size() == 4 && weight(area, w::Mob::beetle_hel) == 3 &&
                weight(area, w::Mob::wasp_hel) == 1 && weight(area, w::Mob::spider_hel) == 1 &&
                std::abs(weight(area, w::Mob::centipede_hel) - .1) < 1e-9,
            "Hel must use the four authored Hel variants, not their Garden counterparts");
    }
  }
  check(wild == 7 && gamblers == 7, "Hel is missing authored spawn zones");
  w::WorldInstance instance(core::WorldInstanceId(1), map, 31, catalog);
  instance.set_ecology_budget(42);
  bool saw_wild{}, saw_gambler{};
  for (int tick = 0; tick < 10 && !(saw_wild && saw_gambler); ++tick) {
    instance.step(.05);
    for (const auto& event : instance.events()) {
      if (event.type != "mob-spawn") continue;
      const auto* mob = instance.profile(event.entity);
      check(mob && mob->spawn_area && !mob->admin_spawned, "Hel must spawn naturally");
      const auto& area = map->spawn_areas().at(*mob->spawn_area);
      check(area.contains(event.position) && weight(area, mob->mob) > 0,
            "Hel monster spawned outside its assigned area");
      saw_wild |= mob->mob != w::Mob::gambler;
      saw_gambler |= mob->mob == w::Mob::gambler;
    }
  }
  check(saw_wild && saw_gambler, "Hel must not be an empty map or lack natural Gamblers");
}

void regional_births(const std::shared_ptr<const w::WorldCatalog>& catalog) {
  const auto desert = std::make_shared<const w::GardenMap>(w::GardenMap::load(
      std::string(WORLD_SOURCE_ROOT) + "/data/maps/world/desert.compiled.json"));
  bool soldier_zone{}, normal_zone{};
  for (const auto& area : desert->spawn_areas()) {
    check(weight(area, w::Mob::fire_ant_baby) == 0 && weight(area, w::Mob::fire_ant_worker) == 0,
          "ordinary Desert pools must not leak Ant Hell baby/worker fire ants");
    const bool dedicated = area.id == "desert/5/412";
    check((weight(area, w::Mob::fire_ant_soldier) > 0) == dedicated,
          "only the authored Desert soldier polygon spawns wild fire soldiers");
    soldier_zone |= dedicated;
    normal_zone |= weight(area, w::Mob::centipede_desert) > 0;
  }
  check(soldier_zone && normal_zone, "dedicated fire soldiers and ordinary desert centipedes remain");
  w::WorldInstance real(core::WorldInstanceId(1), desert, 31, catalog);
  real.set_ecology_budget(desert->spawn_areas().size() * 3);
  real.step(0.05);
  bool spawned{};
  for (const auto& event : real.events()) {
    if (event.type != "mob-spawn") continue;
    const auto* value = real.profile(event.entity);
    check(value && value->spawn_area.has_value(), "natural birth retains originating spawner");
    const auto& area = desert->spawn_areas().at(*value->spawn_area);
    check(area.contains(event.position) && area.id == event.cause && weight(area, value->mob) > 0,
          "natural birth is inside its own polygon with its own species pool");
    check(!value->admin_spawned && (event.position - value->birth_position).squared_length() == 0,
          "birth diagnostics use the creation coordinate, not a later view of the mob");
    spawned = true;
  }
  check(spawned, "seeded real-map ecology actually spawned heads");

  const auto point = [](std::string_view extra) {
    std::string raw = R"({"schema":"world.compiled-map/1","mapId":"desert",
      "source":{"sha256":"test"},"grid":{"width":16,"height":16,"tileWidth":512},
      "bounds":{"minX":0,"minY":0,"maxX":8192,"maxY":8192},
      "playableRegion":{"minX":0,"minY":0,"maxX":8192,"maxY":8192},
      "spawn":[500,500],"collision":[],"checkpoints":[],"warps":[],"respawnAreas":[],
      "spawnAreas":[{"id":"one","points":[[4000,4000]],"mobs":"rock","density":0,
      "difficulty":75,"team":0,"extraSpawnDelay":0)";
    return w::GardenMap::load_from_text(raw + std::string(extra) + "}]}");
  };
  // This seed draws an eligible Ultra (0.813...), then a promotion (0.000082...).
  const auto at_point = [&](std::string_view extra) {
    w::WorldInstance world(core::WorldInstanceId(1), point(extra), 3391, catalog);
    world.step(0.05);
    const auto mobs = world.visible_entities();
    check(mobs.size() == 1, "the authored point produces one head");
    return mobs.front().rarity;
  };
  check(at_point("") == w::Rarity::super, "natural Super can replace an eligible Ultra");
  check(at_point(R"(,"maxRarity":6)") == w::Rarity::ultra, "Ultra cap excludes promotion");
  check(at_point(R"(,"forceRarity":6)") == w::Rarity::ultra, "forced Ultra is not promoted");
  check(at_point(R"(,"forceRarity":7)") == w::Rarity::super, "forced Super is preserved");

  w::WorldInstance manual(core::WorldInstanceId(1), point(R"(,"maxRarity":1)"), 3391, catalog);
  manual.step(0.05);
  const auto id = manual.admin_spawn_mob(w::Mob::fire_ant_worker, w::Rarity::super, {6500,6500});
  check(id.valid() && !manual.profile(id)->spawn_area && manual.profile(id)->admin_spawned &&
            manual.profile(id)->rarity == w::Rarity::super,
        "manual Super remains possible outside the natural pool and area");
}

// Exercise the ordinary spawner, placement, catalog and final projected mob
// rarities, not just a standalone implementation of the fitted curve.
struct Sample { std::size_t heads{}, mythic{}, ultra_plus{}, common{}, above_legendary{}; };

Sample sample_rarity(const std::shared_ptr<const w::WorldCatalog>& catalog, double difficulty,
                     std::string_view extra = "", double density = 1.4, bool nearby_party = false) {
  const auto map = std::make_shared<const w::GardenMap>(
      fixture("garden", "rock", difficulty, extra, density));
  Sample count;
  for (std::uint64_t seed = 1; seed <= 128; ++seed) {
    w::WorldInstance world(core::WorldInstanceId(1), map, seed, catalog);
    world.set_ecology_budget(1536);
    world.set_high_zone_density_handler([] { return 100u; });  // Isolate the rarity curve.
    if (nearby_party)
      for (unsigned id = 1; id <= 3; ++id)
        world.enqueue_join(core::AccountId(id), core::ConnectionId(id));
    world.step(0.05);
    const auto status = world.spawn_area_status().front();
    check(status.capacity == (density ? 32u : 1u), "rarity tuning changed area capacity");
    const auto entities = world.visible_entities();
    std::vector<core::Vec2> party;
    for (const auto& e : entities) if (e.kind == w::EntityKind::player) party.push_back(e.position);
    if (nearby_party) check(party.size() == 3, "three base-luck players must be present");
    for (const auto& e : entities) {
      if (!world.profile(e.id)->spawn_area) continue;
      if (!std::ranges::all_of(party, [&](auto p) { return (e.position - p).length() < 3000; }))
        continue;
      ++count.heads;
      count.mythic += e.rarity == w::Rarity::mythic;
      count.ultra_plus += e.rarity >= w::Rarity::ultra; // includes a promoted Ultra
      count.common += e.rarity == w::Rarity::common;
      count.above_legendary += e.rarity > w::Rarity::legendary;
    }
  }
  check(count.heads > 0, "rarity sampling produced no natural heads");
  return count;
}

void high_band_contract(const std::shared_ptr<const w::WorldCatalog>& catalog) {
  const auto share = [](const Sample& s, std::size_t Sample::*field) {
    return static_cast<double>(s.*field) / static_cast<double>(s.heads);
  };
  const auto low = sample_rarity(catalog, 10);
  const auto m45 = sample_rarity(catalog, 45), m55 = sample_rarity(catalog, 55);
  const auto last_m = sample_rarity(catalog, 62.5), first_u = sample_rarity(catalog, 65);
  const auto mid_u = sample_rarity(catalog, 70), upper_u = sample_rarity(catalog, 75);
  // Three nearby flowers supply enough default Luck to move a real D75
  // polygon above D80 (+log_1.3(1+3)); no authored D80 polygon is required.
  const auto luck_u = sample_rarity(catalog, 75, "", 1.4, true);
  check(!low.above_legendary, "low-difficulty fixture must not inherit the high-band boost");
  check(share(m45, &Sample::mythic) > 0.22 && share(m55, &Sample::mythic) > 0.77,
        "Mythic zones should contain more Mythics without increasing capacity");
  check(share(last_m, &Sample::ultra_plus) > 0.025 && share(last_m, &Sample::ultra_plus) < 0.075 &&
            share(first_u, &Sample::ultra_plus) > 0.15 && share(first_u, &Sample::ultra_plus) < 0.25,
        "Ultra share must not jump early in the final Mythic zone");
  check(share(mid_u, &Sample::ultra_plus) > 0.46 && share(mid_u, &Sample::ultra_plus) < 0.54 &&
            share(upper_u, &Sample::ultra_plus) > 0.70 && share(upper_u, &Sample::ultra_plus) < 0.80 &&
            luck_u.ultra_plus == luck_u.heads, "Ultra band must progress through D70 and D80");
  const auto forced = sample_rarity(catalog, 80, R"("forceRarity":0,)");
  const auto capped = sample_rarity(catalog, 80, R"("maxRarity":4,)");
  const auto singleton = sample_rarity(catalog, 80, "", 0);
  check(forced.common == forced.heads && !capped.above_legendary &&
            singleton.ultra_plus < singleton.heads,
        "forced, capped and zero-density spawns keep their own policies");
}

// Counts read authoritative birth provenance: not the broad wire entity kind,
// the UI filter, the natural spawn capacity, or the number of centipede bodies.
void admin_super_counts(const std::shared_ptr<const w::WorldCatalog>& catalog) {
  w::WorldInstance world(core::WorldInstanceId(1), fixture("garden", "rock", 80,
      R"("forceRarity":7,)", 0), 1, catalog);
  check(world.admin_super_population() == 0, "unstarted ecology contributes no bodies");
  world.step(0.05);
  check(world.admin_super_population() == 1, "a natural Super in area index zero counts");
  const auto test_head = world.admin_spawn_mob(w::Mob::worm, w::Rarity::super, {6500, 5500});
  check(test_head.valid() && world.admin_super_population() == 2, "a manual segmented Super counts once");
  auto* p = world.profile(test_head);
  p->owner = core::AccountId(123);
  check(world.admin_super_population() == 1, "even a marked body with a summon owner is excluded");
  p->owner = {};
  p->admin_spawned = false;
  check(world.admin_super_population() == 1, "unmarked scripted children do not count");
  p->admin_spawned = true;
  p->rarity = w::Rarity::eternal;
  check(world.admin_super_population() == 1, "higher rarities are not Super");
  p->rarity = w::Rarity::super;
  world.bodies().find(test_head)->alive = false;
  check(world.admin_super_population() == 1, "dead Super is excluded before its slot is erased");
}


void density_contract(const std::shared_ptr<const w::WorldCatalog>& catalog) {
  using World = w::WorldInstance;
  const auto test_map = std::make_shared<const w::GardenMap>(fixture("garden", "rock", 42.5, ""));
  World tuned(core::WorldInstanceId(12), test_map, 31, catalog);
  World other(core::WorldInstanceId(13), test_map, 31, catalog);
  unsigned rate = 100;
  tuned.set_high_zone_density_handler([&] { return rate; });
  tuned.step(.05);
  other.step(.05);
  check(tuned.spawn_area_status().front().capacity == 32 &&
            other.spawn_area_status().front().capacity == 80,
        "100% preserves historical density; an unconfigured server defaults to 250%");
  check(other.spawn_area_status().front().population == 32,
        "an ordinary cold fill does not burst-spawn the additional heads");
  other.step(.5);
  check(other.spawn_area_status().front().population == 32,
        "idle instances do not fill their bonus reserve");
  other.enqueue_join(core::AccountId(1), core::ConnectionId(1), w::JoinSpawn::respawn);
  for (int tick = 0; tick < 5; ++tick) {
    const auto before = other.spawn_area_status().front().population;
    other.step(.05);
    const auto after = other.spawn_area_status().front().population;
    check(after >= before && after - before <= 12, "bonus natural births must be staggered");
  }
  check(other.spawn_area_status().front().population == 80,
        "the high-density target is reached through real, staggered births");

  const auto advance = [&] {
    for (int t = 0; t < 12; ++t) tuned.step(.05);
    return tuned.spawn_area_status().front();
  };
  rate = 400;
  check(advance().capacity == 128, "a running instance can raise its high-density target");
  rate = 50;
  const auto lower = advance();
  check(lower.capacity == 16 && lower.population == 32,
        "reductions stop replenishment instead of deleting live mobs");
  rate = 100;
  check(advance().capacity == 32 && other.spawn_area_status().front().capacity == 80,
        "updates are non-compounding, isolated per instance and restore the baseline");
  rate = 401;
  check(advance().capacity == 32, "invalid settings cannot override the last known good value");

  for (auto& shape : std::array{fixture("garden","rock",42.49,""),
                            fixture("garden","rock",70,R"("forceRarity":6,)"),
                            fixture("garden","rock",70,R"("maxRarity":4,)"),
                            fixture("garden","gambler",70,"")}) {
    World fixed(core::WorldInstanceId(14), std::move(shape), 1, catalog);
    check(fixed.spawn_area_status().front().capacity == 32,
          "lower, fixed, low-capped and special spawners keep authored density");
  }

  // Explicit headroom does not silently change the base, nor does it allocate
  // additional low-zone slots when the legacy population limit is saturated.
  const auto jungle = std::make_shared<const w::GardenMap>(w::GardenMap::load(
      std::string(WORLD_SOURCE_ROOT) + "/data/maps/world/jungle.compiled.json"));
  World base(core::WorldInstanceId(15), jungle, 1, catalog);
  World expanded(core::WorldInstanceId(16), jungle, 1, catalog);
  base.set_ecology_budget(1536);
  expanded.set_ecology_budget(1536, 768);
  const auto original = base.spawn_area_status(), target = expanded.spawn_area_status();
  std::size_t normal{}, extra{}, total{};
  for (std::size_t i = 0; i < target.size(); ++i) {
    const auto& area = jungle->spawn_areas().at(i);
    if (area.difficulty < 42.5 || area.force_rarity || area.point_spawn || area.density == 0) {
      check(original[i].capacity == target[i].capacity, "Jungle low zones and dummies are unchanged");
    } else {
      normal += original[i].capacity;
      extra += target[i].capacity - original[i].capacity;
    }
    total += target[i].capacity;
  }
  check(normal > 0 && extra > normal && total == 1536 + extra && extra <= 768,
        "the real Jungle receives a bounded high-only reserve on a 1536-head host");
  expanded.set_ecology_budget(1536, 768);
  check(std::ranges::equal(target, expanded.spawn_area_status(), {},
                           &w::SpawnAreaStatus::capacity, &w::SpawnAreaStatus::capacity),
        "reapplying the host budget before startup does not compound the boost");
  World bounded(core::WorldInstanceId(17), jungle, 1, catalog);
  bounded.set_ecology_budget(4096, 768);
  const auto defaults = bounded.spawn_area_status();
  bounded.set_high_zone_density_handler([] { return 400u; });
  bounded.step(.05);
  total = 0;
  const auto maximum = bounded.spawn_area_status();
  for (std::size_t i = 0; i < maximum.size(); ++i) {
    const auto& area = jungle->spawn_areas()[i];
    if (area.difficulty >= 42.5 && !area.force_rarity && area.density > 0 && !area.point_spawn) {
      check(maximum[i].capacity > defaults[i].capacity,
            "all six Jungle high polygons share the reserve, even under clipping");
    } else {
      check(maximum[i].capacity == defaults[i].capacity,
            "even a saturated 400% setting leaves every other polygon alone");
    }
    total += maximum[i].capacity;
  }
  check(total <= 4096 && total <= 3017 + 768,
        "even 400% cannot exceed map safety limits on a large map");
}

void low_zone_refill(const std::shared_ptr<const w::WorldCatalog>& catalog) {
  auto map = w::GardenMap::load_from_text(R"({"schema":"world.compiled-map/1","mapId":"garden",
    "source":{"sha256":"test"},"grid":{"width":16,"height":16,"tileWidth":512},
    "bounds":{"minX":0,"minY":0,"maxX":8192,"maxY":8192},
    "playableRegion":{"minX":0,"minY":0,"maxX":8192,"maxY":8192},
    "spawn":[4096,7300],"collision":[],"checkpoints":[],"warps":[],"respawnAreas":[],
    "spawnAreas":[
      {"id":"high","points":[[500,500],[3800,500],[3800,5000],[500,5000]],
       "mobs":"rock","density":1,"difficulty":55,"team":0,"extraSpawnDelay":0},
      {"id":"low","points":[[4200,500],[7500,500],[7500,5000],[4200,5000]],
       "mobs":"rock","density":1,"difficulty":5,"team":0,"extraSpawnDelay":0}]})");
  w::WorldInstance world(core::WorldInstanceId(18), std::move(map), 7, catalog);
  world.set_ecology_budget(8, 8);
  unsigned rate = 250;
  world.set_high_zone_density_handler([&] { return rate; });
  world.enqueue_join(core::AccountId(1), core::ConnectionId(1), w::JoinSpawn::respawn);
  world.step(.05);
  world.step(.05);
  const auto initial = world.spawn_area_status();
  check(initial[0].population == 10 && initial[1].population == 4,
        "high-zone heads occupy only extra slots above the eight-head baseline");
  core::EntityId victim;
  for (const auto& entity : world.visible_entities()) {
    if (world.profile(entity.id)->spawn_area == 1) {
      victim = entity.id;
      break;
    }
  }
  check(victim.valid() && world.erase_entity(victim), "test removes a low-zone head");
  rate = 50;
  for (int i = 0; i < 3; ++i) world.step(1);
  check(world.spawn_area_status()[1].population == 3, "low zone still respects respawn delay");
  for (int i = 0; i < 2; ++i) world.step(1);
  const auto current = world.spawn_area_status();
  check(current[0].population == 10 && current[0].capacity == 2 && current[1].population == 4,
        "live high-zone surplus never starves low-zone refills, even after a setting decrease");
}

void original_map_pools() {
  for (const std::string biome : {"garden", "jungle"}) {
    const auto path =
        std::string(WORLD_SOURCE_ROOT) + "/data/maps/world/" + biome + ".compiled.json";
    const auto map = w::GardenMap::load(path);
    for (const auto& area : map.spawn_areas()) {
      if (biome == "jungle") {
        check(weight(area, w::Mob::centipede) == 0,
              "original Jungle zones use no Garden Centipedes");
      } else {
        const bool has_centipede = weight(area, w::Mob::centipede) > 0;
        check(!has_centipede ||
                  (weight(area, w::Mob::spider) > 0 && weight(area, w::Mob::hornet) > 0),
              "all original Garden pool zones include Spider and Hornet");
      }
    }
  }
}
}  // namespace

int main() {
  try {
    pool_contract();
    original_map_pools();
    const auto catalog = std::make_shared<const w::WorldCatalog>(
        w::WorldCatalog::load(std::string(WORLD_SOURCE_ROOT) + "/data/catalog/catalog.json"));
    admin_super_counts(catalog);
    hel_births(catalog);
    regional_births(catalog);
    high_band_contract(catalog);
    density_contract(catalog);
    low_zone_refill(catalog);
    sample_pool("garden", 32, catalog);
    sample_pool("jungle", 34, catalog);
    w::WorldInstance unchanged(core::WorldInstanceId(1), fixture("fixture", "rock"), 1, catalog);
    check(unchanged.spawn_area_status().front().capacity == 35,
          "other maps keep the previous area-to-population scale");
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
