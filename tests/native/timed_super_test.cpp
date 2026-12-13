#include "app/candidate/timed_super.hpp"
#include "candidate_garden_authority.hpp"

#include <algorithm>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>

namespace core = florr::core;
namespace w = florr::world;
using Timer = florr::app::candidate::TimedSuper;
using Catalog = std::shared_ptr<const w::WorldCatalog>;
using namespace std::chrono_literals;

namespace {
void check(bool result, const char* why) {
  if (!result) throw std::runtime_error(why);
}

constexpr std::string_view distant = "[[2200,2200],[7200,2200],[7200,7200],[2200,7200]]";
constexpr std::string_view tight = "[[997,997],[1003,997],[1003,1003],[997,1003]]";
w::GardenMap fixture(std::string_view mobs = "ladybug", std::string_view points = distant,
                     std::string_view extra = "", double density = .01, double difficulty = 70) {
  std::ostringstream json;
  json << R"({"schema":"world.compiled-map/1","mapId":"garden",
    "source":{"sha256":"test"},"grid":{"width":16,"height":16,"tileWidth":512},
    "bounds":{"minX":0,"minY":0,"maxX":8192,"maxY":8192},
    "playableRegion":{"minX":0,"minY":0,"maxX":8192,"maxY":8192},
    "spawn":[1000,1000],"collision":[],"checkpoints":[],"warps":[],"respawnAreas":[],
    "spawnAreas":[{"id":"wild","points":)" << points << R"(,"mobs":")" << mobs
       << R"(","density":)" << density << R"(,"difficulty":)" << difficulty
       << R"(,"team":0,"extraSpawnDelay":0)" << extra << R"(}]})";
  return w::GardenMap::load_from_text(json.str());
}

void start(w::WorldInstance& world) {
  world.enqueue_join(core::AccountId(1), core::ConnectionId(1));
  world.step(.05);
  check(world.players().find_account(core::AccountId(1)) != nullptr, "player failed to join");
}

void shared_clock(const Catalog& catalog) {
  w::WorldInstance a(core::WorldInstanceId(1), fixture(), 3, catalog);
  w::WorldInstance b(core::WorldInstanceId(2), fixture(), 5, catalog);
  a.set_ecology_budget(1);
  b.set_ecology_budget(1);
  start(a);
  start(b);
  const Timer::Worlds maps{{"a", &a}, {"b", &b}};
  check(!a.admin_super_population() && !b.admin_super_population() &&
        a.spawn_area_status()[0].population == 1 && b.spawn_area_status()[0].population == 1,
        "test expects fully occupied ordinary slots and no existing Super");
  const Timer::Clock::time_point boot{};
  Timer timer(boot);
  check(!timer.poll(boot + 30min - 1ms, maps).valid(), "early timer fire");
  const auto first = timer.poll(boot + 30min, maps);
  check(first.valid() && a.has_timed_super() && !b.has_timed_super() &&
        a.admin_super_population() == 1 && !b.admin_super_population(),
        "one global Super only, even with both maps active");
  const auto* mob = a.profile(first);
  check(mob && mob->spawn_area == 0 && !mob->admin_spawned && mob->mob == w::Mob::ladybug &&
        mob->rarity == w::Rarity::super && a.map().spawn_areas()[0].contains(mob->birth_position),
        "scheduled birth must respect its eligible area, species and rarity");
  check(a.spawn_area_status()[0].population == 2 && a.spawn_area_status()[0].capacity == 2 &&
        a.spawn_area_status()[0].rare_spawns >= 1 && a.events().back().type == "timed-super",
        "bonus slot and diagnostics must be visible");
  check(!timer.poll(boot + 30min, maps).valid() && !timer.poll(boot + 60min, maps).valid(),
        "same tick and previous scheduled Super still alive must not stack");
  check(a.admin_remove_mob(first) && !a.has_timed_super() &&
        a.spawn_area_status()[0].population == 1 && a.spawn_area_status()[0].capacity == 1,
        "cleanup must neither consume ordinary capacity nor leave a stale ID");
  check(!timer.poll(boot + 60min + 1ms, maps).valid(),
        "a skipped interval must not be banked");
  const auto second = timer.poll(boot + 12h, maps);
  check(second.valid() && b.has_timed_super() && b.admin_remove_mob(second) &&
        !timer.poll(boot + 12h + 1s, maps).valid(), "rotate maps; no catch-up burst after a pause");

  Timer disabled(boot, Timer::interval_from("0"));
  check(!disabled.poll(boot + 24h, maps).valid(), "zero must disable the scheduled bonus");
  check(Timer::interval_from(nullptr) == 30min && Timer::interval_from("12") == 12min,
        "production timer configuration");
  for (const auto* bad : {"-1", "1.5", "999999999999", "10x", "1441", ""}) {
    bool rejected = false;
    try { (void)Timer::interval_from(bad); } catch (const std::invalid_argument&) { rejected = true; }
    check(rejected, "unsafe interval must be rejected");
  }
}

void eligibility(const Catalog& catalog) {
  const auto reject = [&](w::GardenMap map) {
    w::WorldInstance world(core::WorldInstanceId(1), std::move(map), 3, catalog);
    start(world);
    check(!world.try_spawn_timed_super().valid(), "scheduled birth bypassed area or body rules");
  };
  reject(fixture("ladybug", tight));
  reject(fixture("ladybug", "[[6000,6000]]"));
  reject(fixture("ladybug", distant, R"(,"forceRarity":6)"));
  reject(fixture("ladybug", distant, R"(,"maxRarity":6)"));
  reject(fixture("ladybug", distant, "", 0));
  reject(fixture("ladybug", distant, "", 1, 10));
  reject(fixture("dummy"));
  reject(fixture("trader"));
  reject(fixture("gambler"));  // dedicated Hel flower encounters keep native pacing

  w::WorldInstance idle(core::WorldInstanceId(1), fixture(), 3, catalog);
  idle.step(.05);
  check(!idle.try_spawn_timed_super().valid(), "vacant maps cannot receive a scheduled Super");
  start(idle);
  idle.enqueue_leave(core::ConnectionId(1), florr::sim::LeaveKind::disconnected);
  idle.step(.05);
  check(!idle.try_spawn_timed_super().valid(), "offline guest bodies do not activate the timer");

  w::WorldInstance occupied(core::WorldInstanceId(1), fixture(), 3, catalog);
  start(occupied);
  check(occupied.admin_spawn_mob(w::Mob::ladybug, w::Rarity::super, {5000, 5000}).valid() &&
        !occupied.try_spawn_timed_super().valid(), "avoid piling a timer onto a Super in this area");

  w::WorldInstance blocked(core::WorldInstanceId(1), fixture("ladybug", tight), 3, catalog);
  start(blocked);
  const Timer::Clock::time_point boot{};
  Timer clock(boot);
  const Timer::Worlds only{{"blocked", &blocked}};
  check(!clock.poll(boot + 30min, only).valid(), "blocked timer must defer");
  const auto* player = blocked.players().find_account(core::AccountId(1));
  blocked.bodies().find(player->body)->position = {7000,7000};
  check(!clock.poll(boot + 30min + 59s, only).valid() &&
        clock.poll(boot + 31min, only).valid(), "bounded retry once protection ring is vacated");
}

void shared_gateway_tick() {
  florr::candidate_test::GardenAuthority guest(WORLD_SOURCE_ROOT, true, true, std::nullopt, true);
  auto& world = guest.world();
  world.set_ecology_budget(world.spawn_area_count());
  world.enqueue_join(core::AccountId(1), core::ConnectionId(1));
  guest.shared_world()->timed_super.emplace(Timer::Clock::now() - 31min);
  guest.tick();
  check(world.has_timed_super(), "production shared authority tick did not run the clock");
  const auto timed = world.events().back().entity;
  check(world.events().back().type == "timed-super" && world.admin_remove_mob(timed),
        "candidate must publish a real, manageable wild Super");
  guest.tick();
  check(!world.has_timed_super(), "authority tick must not refresh the global deadline");
}

void authored_maps(const Catalog& catalog) {
  for (const auto* name : {"garden", "desert", "ocean", "jungle", "sewers",
                           "ant_hell", "factory", "hel"}) {
    const auto path = std::string(WORLD_SOURCE_ROOT) + "/data/maps/world/" + name + ".compiled.json";
    w::WorldInstance world(core::WorldInstanceId(1), w::GardenMap::load(path), 7, catalog);
    world.set_ecology_budget(world.spawn_area_count());
    start(world);
    const auto id = world.try_spawn_timed_super();
    const auto* mob = world.profile(id);
    check(mob && mob->spawn_area && mob->rarity == w::Rarity::super,
          "authored map has no eligible Super spawn");
    const auto& area = world.map().spawn_areas().at(*mob->spawn_area);
    check(area.contains(mob->birth_position) && area.difficulty >= 42.5 &&
          std::ranges::any_of(area.mobs, [&](const auto& entry) {
            return entry.kind == mob->mob && entry.weight > 0;
          }), "invalid real-map Super birth provenance");
    const auto actor = world.view(world.players().find_account(core::AccountId(1))->body);
    check(actor && (actor->position - mob->birth_position).length() >= actor->radius + mob->radius + 200,
          "scheduled birth too close to player");
    std::cout << name << ": " << area.id << " / " << w::mob_sid(mob->mob) << '\n';
  }
}
}  // namespace

int main() {
  try {
    const auto catalog = std::make_shared<const w::WorldCatalog>(
        w::WorldCatalog::load(std::string(WORLD_SOURCE_ROOT) + "/data/catalog/catalog.json"));
    shared_clock(catalog);
    eligibility(catalog);
    authored_maps(catalog);
    shared_gateway_tick();
    std::cout << "timed Super: fake clock, cross-map exclusion and eligibility OK\n";
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
