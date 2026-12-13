#include "app/candidate/cf6185d2_mechanics.hpp"
#include "world/rarity_radius.hpp"
#include "world/world_instance.hpp"
#include "candidate_garden_session.hpp"
#include "core/json.hpp"

#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace w = florr::world;
namespace core = florr::core;
namespace candidate = florr::app::candidate::cf6185d2;

namespace {
void require(bool pass, const char* message) {
  if (!pass) throw std::runtime_error(message);
}

std::shared_ptr<const w::WorldCatalog> catalog() {
  static const auto content = std::make_shared<const w::WorldCatalog>(
      w::WorldCatalog::load(std::filesystem::path(WORLD_SOURCE_ROOT) / "data/catalog/catalog.json"));
  return content;
}

w::WorldInstance world() {
  return w::WorldInstance(core::WorldInstanceId(1),
      w::GardenMap::load(std::filesystem::path(WORLD_SOURCE_ROOT) / "data/maps/garden.compiled.json"),
      42, catalog());
}

std::array<double, 2> iris_against(w::Mob kind, w::BodyType body, bool rehearsal, bool dummy = false) {
  auto instance = world();
  auto rules = instance.combat_rules();
  if (rehearsal) rules = candidate::local_mechanic_rules(rules);
  instance.set_combat_rules(rules);
  const auto account = core::AccountId(1);
  instance.enqueue_join(account, core::ConnectionId(1));
  instance.enqueue_fixture("empty");
  instance.step(.05);
  instance.enqueue_loadout(account, {});
  instance.step(.05);
  const auto* player = instance.players().find_account(account);
  require(player && player->body.valid(), "controlled player exists");
  const auto point = instance.bodies().find(player->body)->position + core::Vec2{65, 0};
  const auto iris = instance.spawn_petal_from_catalog(
      player->life, w::Petal::iris, w::Rarity::common, point, 65, 0);
  const auto beetle = instance.spawn_mob(kind, point, 30, 10000);
  instance.profile(beetle)->damage = 0;
  instance.profile(beetle)->armor = 0;
  if (dummy) {
    auto* target=instance.profile(beetle);
    target->map_object=w::MapObjectKind::target_dummy;
    target->training_controls=w::EntityProfile::TrainingDummyControls{10,0,0,
        static_cast<std::uint8_t>(body==w::BodyType::armored ? 1 : 3)};
  }
  instance.step(.05);
  instance.erase_entity(iris);
  for (unsigned tick = 0; tick < 60; ++tick) instance.step(.05);

  std::array<double, 2> amounts{};
  for (const auto& event : instance.events()) {
    if (event.entity != beetle || event.type != "health-change") continue;
    const bool poison = event.damage_kind == w::DamageKind::poison;
    require(event.attack_type == (poison ? w::AttackType::poison : w::AttackType::soft),
            "Iris hit and its periodic payload use different attack types");
    require(event.body_type == body, "actual body type was counted");
    amounts[poison] += event.hit_damage;
  }
  require(dummy || std::abs(instance.profile(beetle)->health + amounts[0] + amounts[1] - 10000) < 1e-8,
          "checked damage reaches authoritative target health exactly once");
  return amounts;
}

bool hits_flank(candidate::LocalContactGeometry geometry,double offset) {
  auto instance = world();
  auto rules = instance.combat_rules();
  rules.mob_speed = 1;
  instance.set_combat_rules(candidate::local_mechanic_rules(rules, geometry));
  instance.enqueue_fixture("empty");
  instance.step(.03);
  const auto at = instance.spawn_point();
  const auto beetle = instance.spawn_mob(w::Mob::beetle, at, 40, 1000);
  instance.profile(beetle)->armor = 0;
  instance.profile(beetle)->damage = 0;
  const auto petal = instance.spawn_entity(
      w::EntityKind::petal, "test", at + core::Vec2{0, offset}, 1, 1000, core::AccountId(1));
  instance.profile(petal)->damage = 10;
  instance.profile(petal)->orbit = true;
  instance.profile(petal)->petal = w::Petal::basic;
  instance.step(.03);
  return instance.profile(beetle)->health < 1000;
}

// Use the local gateway's natural ecology and map routing. Its optional
// generated catalog is tested separately below; Iris is not an overlay row.
// Do not inject any rules into these tests: an unconnected preview helper
// must not be able to satisfy them. A catalog petal, not a damage event, is
// the input; the HP and the distinct impact / poison events are the output.
using GatewayWorld = florr::candidate_test::GardenAuthority;
const std::filesystem::path root{WORLD_SOURCE_ROOT};

std::array<double, 2> gateway_iris(w::Mob kind, w::BodyType body) {
  GatewayWorld state(root, true, true);
  florr::candidate_test::LocalProofSession session(state, true);
  namespace wire = florr::wire;
  namespace cf = wire::candidate::cf6185d2;
  const auto connection = core::ConnectionId(10);
  cf::Codec client;
  const auto hello = wire::Writer{}.u8(48).cstring(cf::protocol_version)
      .cstring("").cstring(cf::resource_build).bytes;
  const auto frames = session.open(connection, hello);
  require(frames.size() == 2, "missing candidate profile frames");
  for (const auto& frame : frames) (void)client.decode_server(frame);
  const auto request = [&](wire::Writer message) {
    cf::transform_reliable_payload(message.bytes);
    const auto replies = session.receive(connection, client.encode_client(
        wire::Writer{}.u8(1).varuint(1).append(message.bytes).bytes));
    require(replies.size() == 1, "missing candidate scene response");
    (void)client.decode_server(replies.front());
  };
  request(wire::Writer{}.varuint(1).varuint(30));
  request(wire::Writer{}.varuint(2).varuint(83).u8(1).u8(1).cstring("combat").cstring("").cstring("en"));
  request(wire::Writer{}.varuint(6).varuint(104).u8(1));
  const auto tick = [&]() {
    const auto update = session.advance();
    require(!update.empty() && update.size() <= 2, "missing combat snapshot");
    // A real drop or kill in the surrounding natural world may emit the
    // authoritative guest profile immediately before the same world tick.
    if (update.size() == 2) {
      const auto profile = client.decode_server(update.front());
      require(!profile.empty() && profile.front() == cf::reliable_opcode,
              "unexpected packet preceding the combat snapshot");
    }
    const auto scene = client.decode_server(update.back());
    require(!scene.empty() && scene.front() == 1, "missing combat world packet");
  };
  const auto player = state.player().value();
  auto& map = state.world();
  map.enqueue_loadout(player.owner, {});
  tick();
  const auto center = state.player()->position + core::Vec2{65, 0};
  const auto petal = map.spawn_petal_from_catalog(
      player.life, w::Petal::iris, w::Rarity::common, center, 65, 0);
  const auto mob = map.spawn_mob(kind, center + core::Vec2{24, 0}, 18, 10000);
  require(petal.valid() && mob.valid(), "could not arrange a controlled contact");
  map.profile(mob)->damage = 1000;
  map.profile(mob)->armor = 0;
  tick();
  map.enqueue_loadout(player.owner, {});
  for (int n=0; n<10; ++n) tick();
  std::array<double, 2> amounts{};
  std::array<int, 2> hits{};
  for (const auto& e : map.events()) {
    if (e.type != "health-change" || e.entity != mob) continue;
    const bool poison = e.damage_kind == w::DamageKind::poison;
    require(e.attack_type == (poison ? w::AttackType::poison : w::AttackType::soft) &&
            e.body_type == body, "unexpected source or target label in gateway");
    amounts[poison] += e.hit_damage;
    ++hits[poison];
  }
  require(hits[0] == 1 && hits[1] == 10, "expected a single Iris hit and 10 poison steps");
  require(std::abs(map.profile(mob)->health + amounts[0] + amounts[1] - 10000) < 1e-6,
          "gateway HP must reflect precisely the actual typed hits");
  std::cout << w::mob_sid(kind) << ": direct=" << amounts[0]
            << " poison(10)=" << amounts[1] << '\n';
  return amounts;
}

void check_gateway_damage() {
  const auto normal = gateway_iris(w::Mob::ladybug, w::BodyType::normal);
  const auto armored = gateway_iris(w::Mob::beetle, w::BodyType::armored);
  const auto tough = gateway_iris(w::Mob::ant_hole, w::BodyType::tough);
  const auto soft = gateway_iris(w::Mob::jellyfish, w::BodyType::soft);
  require(normal[0] > 0 && normal[1] > 0, "empty neutral baseline");
  for (int i=0; i<2; ++i) {
    require(std::abs(armored[i] - normal[i]*(i ? .7F : .5F)) < 1e-6,
            "gateway Armored did not reduce Soft and Poison independently");
    require(std::abs(tough[i] - normal[i]*.7F) < 1e-6, "gateway Tough matchup missing");
    require(std::abs(soft[i] - normal[i]*1.3F) < 1e-6, "gateway Soft matchup missing");
  }
}

// Candidate scaling, not a measurement of the official server. On a Super
// Starfish a Basic petal is small enough to fit between adjacent arms.
void check_starfish(w::WorldInstance& map) {
  // Let the natural population load before the probes: a full zone can
  // retire older events from the bounded log during its initial spawn.
  map.step(.05);
  const double clearance = w::mob_radius_for_rarity(
      w::Mob::starfish, map.catalog()->mob(w::Mob::starfish).simulation_radius, w::Rarity::super);
  const auto at = [&]() -> core::Vec2 {
    const auto bounds = map.map().bounds();
    for (double x=bounds.min_x+1000; x<bounds.max_x; x+=500) {
      for (double y=bounds.min_y+1000; y<bounds.max_y; y+=500) {
        const core::Vec2 p{x,y};
        if (map.map().bounds().contains(core::aabb_around(p, 1000)) &&
            !map.map().blocked(p, 1000) && map.map().reachable(p, clearance) &&
            !map.map().mob_blocked(p, clearance) && !map.map().shortcut(p)) return p;
      }
    }
    throw std::runtime_error("no clear patch for Ocean Starfish test");
  }();
  const auto target = map.spawn_mob_from_catalog(w::Mob::starfish, w::Rarity::super, at);
  require(target.valid(), "missing Super Starfish");
  auto* star = map.profile(target);
  star->armor = 0;
  star->damage = 1000;
  const double hp = star->health, radius = star->radius;
  const auto facing = map.bodies().find(target)->facing;
  const auto angle = std::atan2(facing.y, facing.x);
  const auto pr = map.catalog()->petal(w::Petal::basic).simulation_radius;
  std::map<core::EntityId, bool> expected;
  for (int arm=0; arm<5; ++arm) {
    for (bool tip : {true, false}) {
      const double a = angle + (2*arm + (tip ? 0 : 1))*std::numbers::pi/5;
      const auto point = at + core::Vec2{std::cos(a), std::sin(a)} * (radius*(tip ? 1.4 : .9));
      const auto probe = map.spawn_entity(w::EntityKind::petal, "probe", point,
                                          pr, 500, core::AccountId(1));
      require(probe.valid(), "missing Basic probe");
      map.profile(probe)->damage = 1;
      map.profile(probe)->orbit = true;
      map.profile(probe)->petal = w::Petal::basic;
      expected.emplace(probe, tip);
    }
  }
  map.step(.05);
  double actual = 0;
  std::map<core::EntityId, int> pairs, hits;
  for (const auto& e : map.events()) {
    if (e.entity != target) continue;
    if (e.type == "collision") ++pairs[e.attacker];
    if (e.type == "health-change") {
      require(expected.contains(e.attacker) && e.hit_damage > 0, "uncontrolled HP loss");
      ++hits[e.attacker];
      actual += e.hit_damage;
    }
  }
  require(std::abs(hp - map.profile(target)->health - actual) < 1e-6, "Starfish HP mismatch");
  for (const auto& [id, tip] : expected) {
    require(pairs[id] == int(tip) && hits[id] == int(tip),
            "Super Ocean Starfish arm tip missed or an open gap dealt damage");
  }
  std::cout << "Ocean Super Starfish: five arm hits, five gap misses, HP lost=" << actual << '\n';
}

void check_gateway_magic() {
  // Exercise the regular gateway join/input/tick path, without seeding mana
  // or installing any test-only combat flags.
  namespace sim = florr::sim;
  GatewayWorld state(root, false, true);
  const auto connection = core::ConnectionId(9);
  w::Loadout gear{};
  gear[0] = {w::Petal::magic_leaf, w::Rarity::common};
  gear[1] = {w::Petal::magic_cactus, w::Rarity::common};
  gear[2] = {w::Petal::magic_bubble, w::Rarity::common};
  state.world().enqueue_loadout(core::AccountId(1), gear);
  const auto flower = state.join(connection);
  const auto count = [&](std::string_view type) {
    int total = 0;
    for (const auto& event : state.world().events()) {
      if (event.type == type) ++total;
    }
    return total;
  };
  const auto down = static_cast<std::uint8_t>(sim::input_baseline_bit | sim::input_defend_bit);
  require(state.accept(connection, {1, down, 0, 0, 255, 1}), "idle defense accepted");
  for (unsigned n=0; n<87; ++n) state.tick();
  require(state.player()->max_mana > 150 && state.player()->mana > 5 &&
          count("mana-spent") == 1 && count("petal-propel") == 0,
          "idle defense must not drain the paid Magic Bubble from the gateway");
  const auto before = state.player()->position;
  require(state.accept(connection, {2, down, 0, 100, 255, 1}), "moving defense accepted");
  require(count("petal-propel") == 1 && count("mana-spent") == 1 &&
          state.player()->life == flower.life && state.player()->position.x > before.x + 20,
          "movement activates one already-paid Magic Bubble through live gateway rules");
}

void check_gateway_maps() {
  GatewayWorld primary(root, true, true);
  const auto player = primary.join(core::ConnectionId(1));
  const auto original = primary.persistent_snapshot().value();
  require(original.life == player.life, "missing live gateway actor");
  const auto index = core::load_json(root / "data/maps/index.json", 8*1024*1024);
  unsigned enabled = 0;
  bool tested_ocean = false;
  for (const auto& entry : index.at("maps").items()) {
    if (!entry.at("enabled").as_bool()) continue;
    const auto id = entry.at("mapId").as_string();
    const auto authored = w::GardenMap::load(root / "data/maps" / entry.at("compiled").as_string(),
                                            entry.at("sha256").as_string());
    auto snapshot = original;
    snapshot.position = authored.spawn_point();
    GatewayWorld restored(root, true, true);
    restored.prepare_persistent_resume(id, authored.source_sha256(), snapshot);
    auto& map = restored.world();
    require(map.map().map_id() == id, "wrong restored world");
    const auto& rules = map.combat_rules();
    require(rules.experimental_petal_hitboxes, "missing gateway hitboxes");
    require(rules.precise_magic_petals, "missing gateway magic rules");
    require(rules.typed_petal_projectiles, "missing gateway projectile rules");
    // Independent expectation in *server enum order*, not the order of
    // combat-type-evidence.mjs. Accidental row/column swaps must fail.
    constexpr float table[6][4]{
        // Normal, Soft, Tough, Armored
        {1, 1, 1, 1},          // Normal
        {1, 1.3F, .7F, .5F},   // Soft
        {1, 1, .7F, 1.3F},     // Blunt
        {1, .7F, 1.3F, 1},     // Pierce
        {1, 1.3F, 1, 1},       // Lightning
        {1, 1.3F, .7F, .7F},   // Poison
    };
    for (unsigned a=0; a<6; ++a) for (unsigned b=0; b<4; ++b)
      require(rules.matchups.get(static_cast<w::AttackType>(a),
                                  static_cast<w::BodyType>(b)) == table[a][b],
              "candidate gateway matchup table differs from tooltip");
    if (id == "ocean") {
      check_starfish(map);
      tested_ocean = true;
    }
    ++enabled;
  }
  require(enabled == 9 && tested_ocean, "incomplete gateway map coverage");
  const auto unchanged = world();
  require(!unchanged.combat_rules().precise_magic_petals &&
          !unchanged.combat_rules().experimental_petal_hitboxes &&
          !unchanged.combat_rules().typed_petal_projectiles &&
          !unchanged.combat_rules().matchups.get(w::AttackType::soft,w::BodyType::armored),
          "candidate startup mutated legacy defaults");
}

// Trigger a genuine catalog launch. Move just one shot onto the test target;
// its owner, rarity, ability, damage, trading and queued removal remain real.
struct ShotResult {
  double base{}, hp_loss{}, poison{};
  std::optional<w::AttackType> attack;
  std::optional<w::BodyType> body;
  int direct_hits{};
};

ShotResult shoot(w::Petal kind, w::Mob target_kind, bool candidate_mode, bool summon = false) {
  auto instance = world();
  if (candidate_mode)
    instance.set_combat_rules(candidate::local_mechanic_rules(instance.combat_rules()));
  const auto account = core::AccountId(1);
  const auto connection = core::ConnectionId(1);
  w::Loadout loadout{};
  if (kind == w::Petal::blueberries)
    loadout[0] = {w::Petal::magic_cactus, w::Rarity::unusual};
  instance.enqueue_fixture("empty");
  instance.step(.05);
  auto donor = world();
  donor.enqueue_fixture("empty");
  donor.enqueue_loadout(account, loadout);
  donor.enqueue_join(account, connection);
  donor.step(.05);
  auto transfer = donor.transfer_snapshot(account).value();
  transfer.mana = 100;
  require(instance.accept_transfer(transfer, transfer.position), "missing test player");
  instance.step(.05);
  const auto player = instance.players().find_account(account);
  const auto position = instance.bodies().find(player->body)->position;
  const auto origin = position + core::Vec2{65, 0};
  const auto initial = instance.spawn_petal_from_catalog(
      player->life, kind, w::Rarity::common, origin, 65, 0);
  require(initial.valid(), "could not materialize projectile petal");
  require(instance.enqueue_input(connection, player->life, {1, static_cast<std::uint8_t>(
      florr::sim::input_baseline_bit | florr::sim::input_attack_bit), 0, 0, 255, 1}),
      "attack input rejected");
  core::EntityId shot;
  for (unsigned i=0; i<24 && !shot.valid(); ++i) {
    instance.step(.05);
    for (const auto& e : instance.visible_entities()) {
      if (e.kind == w::EntityKind::projectile && e.petal == kind) { shot = e.id; break; }
    }
  }
  require(shot.valid(), "no real projectile launched");
  const auto point = position + core::Vec2{400, 0};
  instance.bodies().find(shot)->position = point;
  auto& source = *instance.profile(shot);
  source.velocity = {};
  source.previous_position = point;
  if (summon) source.native_projectile_type = 1;
  ShotResult result;
  result.base = source.damage;
  const auto target = instance.spawn_mob(target_kind, point, 18, 10000);
  require(target.valid(), "could not place projectile target");
  instance.profile(target)->damage = 1000;
  instance.profile(target)->armor = 0;
  instance.step(.05);
  result.hp_loss = 10000 - instance.profile(target)->health;
  if (kind == w::Petal::grapes) {
    // Prevent the same volley from refreshing poison on a second contact.
    for (const auto& entity : instance.visible_entities())
      if (entity.kind == w::EntityKind::projectile && entity.petal == kind)
        instance.erase_entity(entity.id);
    instance.enqueue_loadout(account, {});
    for (int tick=0; tick<16; ++tick) instance.step(.05);
  }
  for (const auto& event : instance.events()) {
    if (event.entity != target || event.type != "health-change") continue;
    if (event.damage_kind == w::DamageKind::poison) {
      require(event.attack_type == w::AttackType::poison, "Grapes poison inherited direct type");
      result.poison += event.hit_damage;
    } else if (event.attacker == shot) {
      ++result.direct_hits;
      result.attack = event.attack_type;
      result.body = event.body_type;
    }
  }
  require(result.base > 0 && result.direct_hits == 1, "not a single isolated projectile hit");
  require(std::abs(10000 - instance.profile(target)->health - result.hp_loss -
                   result.poison) < 1e-6, "unexpected projectile HP discrepancy");
  return result;
}

void check_projectile_types() {
  using P = w::Petal; using M = w::Mob;
  using A = w::AttackType; using B = w::BodyType;
  struct Case { P petal; M target; A attack; B body; float factor; };
  for (const auto& row : std::array{
      Case{P::peas, M::beetle, A::soft, B::armored, .5F},
      Case{P::grapes, M::beetle, A::soft, B::armored, .5F},
      Case{P::missile, M::cactus, A::pierce, B::tough, 1.3F},
      Case{P::blueberries, M::jellyfish, A::lightning, B::soft, 1.3F}}) {
    const auto old = shoot(row.petal, row.target, false);
    const auto local = shoot(row.petal, row.target, true);
    std::cout << w::petal_sid(row.petal) << ": projectile=" << old.hp_loss << " -> "
              << local.hp_loss << "; poison=" << old.poison << " -> " << local.poison << '\n';
    require(!old.attack && old.body == row.body && old.hp_loss == old.base,
            "legacy projectile or metadata changed");
    require(local.attack == row.attack && local.body == row.body &&
            std::abs(local.hp_loss - local.base * row.factor) < 1e-6,
            "candidate projectile failed to apply one direct multiplier");
    if (row.petal == P::grapes)
      require(old.poison == 0 && std::abs(local.poison - 25 * double(.7F)) < 1e-6,
              "Grapes: one separate poison multiplier on the catalog payload");
  }
  const auto summon = shoot(P::peas, M::beetle, true, true);
  require(!summon.attack && summon.hp_loss == summon.base,
          "summon projectile inherited a petal type from its visual");
}

// Invoked with a private launcher stage by tests/candidate/runtime-catalog.test.mjs.
// Verify actual materialized petals and slot timers, not just parsed JSON.
void check_staged_catalog(const std::filesystem::path& stage) {
  GatewayWorld state(root, true, true, stage);
  const auto player = state.join(core::ConnectionId(6));
  auto& map = state.world();
  const auto original = catalog();
  const auto changes = core::load_json(root / "data/candidates/cf6185d2-display-deltas.json", 65536);
  require(map.catalog()->behavior_sha256() == original->behavior_sha256() &&
          map.catalog()->has_behaviors(), "staging lost the behavior package");
  map.enqueue_loadout(player.owner, {});
  state.tick();
  const auto at = state.player()->position + core::Vec2{65, 0};
  const auto leaf = map.spawn_petal_from_catalog(
      player.life, w::Petal::leaf, w::Rarity::common, at, 65, 0);
  const auto target = map.spawn_mob(w::Mob::ladybug, at + core::Vec2{24, 0}, 18, 10000);
  require(leaf.valid() && target.valid(), "missing staged Leaf contact");
  map.profile(target)->damage = 1000;
  map.profile(target)->armor = 0;
  state.tick();
  require(original->petal(w::Petal::leaf).rarities[w::Rarity::common]->damage == 16 &&
          std::abs(map.profile(target)->health - 9980) < 1e-6,
          "the new Common Leaf base damage must reach actual HP");
  map.erase_entity(leaf);
  map.erase_entity(target);
  const auto dust_at = state.player()->position + core::Vec2{65, 0};
  const auto dust = map.spawn_petal_from_catalog(
      player.life, w::Petal::dust, w::Rarity::common, dust_at, 65, 0);
  const auto dust_target = map.spawn_mob(w::Mob::ladybug, dust_at + core::Vec2{20, 0}, 18, 10000);
  require(dust.valid() && dust_target.valid(), "missing staged Dust contact");
  map.profile(dust_target)->damage = 1000;
  map.profile(dust_target)->armor = 0;
  state.tick();
  constexpr auto common_dust_per_particle = 5.416666507720947;
  require(original->petal(w::Petal::dust).rarities[w::Rarity::common]->damage == 4.333333492279053 &&
          std::abs(map.profile(dust_target)->health - (10000 - common_dust_per_particle)) < 1e-6,
          "a single Common Dust particle must deal the new base damage to a Normal target");
  unsigned damage = 0, reloads = 0;
  const auto verify_deltas = [&](const auto& rows) {
    for (const auto& row : rows.items()) {
      const auto kind = w::petal_from_client(row.at("id").as_integer()).value();
      const auto rarity = w::rarity_from_client(row.at("rarity").as_integer()).value();
      const auto before = row.at("private").at(0).as_number();
      const auto after = row.at("official").at(0).as_number();
      const auto& baseline = *original->petal(kind).rarities[rarity];
      const auto id = map.spawn_petal_from_catalog(player.life, kind, rarity, player.position, 65, 0);
      require(id.valid(), "petal materialization failed");
      if (row.at("key").as_string() == "Damage") {
        require(baseline.damage == before && map.profile(id)->damage == after,
                "candidate petal did not receive its updated base damage");
        ++damage;
      } else {
        const auto slot = map.petal_states().back();
        require(kind == w::Petal::shovel && slot.entity == id &&
                baseline.reload_seconds == before/1000 && slot.reload_seconds == after/1000,
                "candidate Shovel did not receive its updated reload duration");
        ++reloads;
      }
    }
  };
  verify_deltas(changes.at("deltas"));
  verify_deltas(changes.at("ecbdece7Dust").at("deltas"));
  require(damage == 126 && reloads == 8, "unexpected candidate balance coverage");
  const auto fossil = candidate::preview_petal_from_client(119, 0).value();
  require(!w::petal_from_client(119) && !w::petal_from_sid("fossil") &&
          !original->find_petal(fossil) && original->petal_count() == 118 &&
          map.catalog()->petal_count() == 119 && w::petal_sid(fossil) == "fossil" &&
          w::client_petal(fossil) == 119 && !candidate::preview_petal_from_client(119, 9) &&
          !candidate::preview_petal_from_client(120, 0) &&
          !map.catalog()->petal(fossil).rarities[w::Rarity::unique],
          "Fossil leaked to legacy content or accepted an unknown tier");
  const auto starter = florr::app::candidate::PreviewProgress::initial(*map.catalog());
  constexpr std::array health{102, 306, 918, 2754, 8262, 24786, 74358, 223074, 669222};
  constexpr std::array damage_fossil{5, 15, 45, 135, 405, 1215, 3645, 10935, 32805};
  constexpr std::array armor{3.2, 9.6, 28.8, 86.4, 259.2, 777.6, 2332.8, 6998.3999, 20995.2012};
  for (unsigned i = 0; i < health.size(); ++i) {
    const auto rank = w::rarity_from_client(i).value();
    const auto& row = *map.catalog()->petal(fossil).rarities[rank];
    const auto types = w::catalog_combat_types(fossil, rank);
    const auto id = map.spawn_petal_from_catalog(player.life, fossil, rank, player.position, 65, 0);
    const auto* entity = map.profile(id);
    require(candidate::preview_petal_from_client(119, i) == fossil &&
            !starter.inventory[1190+i] && !row.droppable && !row.shoppable &&
            types.attack == w::AttackType::normal && types.body == w::BodyType::normal &&
            entity && entity->petal == fossil && entity->rarity == rank && entity->orbit &&
            entity->health == health[i] && entity->damage == damage_fossil[i] &&
            std::abs(entity->armor - armor[i]) < 1e-6 && map.petal_states().back().reload_seconds == 10,
            "Fossil must be a real armoured orbiting petal without automatic owner grants");
  }
  std::cout << "9 candidate-only Fossil tiers materialized with normal attack and body\n";
  std::cout << damage << " petal damage values, " << reloads << " Shovel reloads; old catalog intact\n";
}
}  // namespace

int main(int argc, char** argv) try {
  if (argc == 3 && std::string_view(argv[1]) == "--catalog") {
    check_staged_catalog(argv[2]);
    return 0;
  }
  check_projectile_types();
  check_gateway_damage();
  check_gateway_magic();
  check_gateway_maps();
  const auto neutral = iris_against(w::Mob::beetle,w::BodyType::armored,false);
  const auto local = iris_against(w::Mob::beetle,w::BodyType::armored,true);
  require(neutral[0] > 0 && neutral[1] > 0, "control records both components");
  require(std::abs(local[0] - neutral[0] * .5) < 1e-8, "Iris soft against Armored: one 0.5x");
  require(std::abs(local[1] - neutral[1] * static_cast<double>(.7F)) < 1e-8,
          "Iris poison against Armored: one 0.7x, not affected by Soft");
  const auto soft_neutral=iris_against(w::Mob::jellyfish,w::BodyType::soft,false);
  const auto soft_preview=iris_against(w::Mob::jellyfish,w::BodyType::soft,true);
  for (std::size_t i=0;i<soft_neutral.size();++i) {
    require(soft_neutral[i]>0 &&
            std::abs(soft_preview[i]-soft_neutral[i]*static_cast<double>(1.3F))<1e-8,
            "Iris against a Soft mob: one 1.3x in both damage channels");
  }
  const auto dummy_armored=iris_against(w::Mob::beetle,w::BodyType::armored,true,true);
  const auto dummy_soft=iris_against(w::Mob::beetle,w::BodyType::soft,true,true);
  require(dummy_armored[0]>0 && dummy_soft[0]>0 &&
          std::abs(dummy_soft[0]/dummy_armored[0]-2*static_cast<double>(1.3F))<1e-8,
          "one petal hits the training dummy differently after its body type changes");
  require(hits_flank(candidate::LocalContactGeometry::legacy_circle,39),
          "verified tooltip mode alone keeps circular collision");
  require(!hits_flank(candidate::LocalContactGeometry::diagram_preview,39),
          "explicit SVG preview differently resolves the same authoritative collision");
  require(hits_flank(candidate::LocalContactGeometry::diagram_preview,34) &&
          !hits_flank(candidate::LocalContactGeometry::diagram_preview,35),
          "real hit/miss straddles the modeled beetle flank boundary");
  std::cout << "Local gateway: 24 matchups on 9 maps, direct and periodic damage, neutral legacy" << std::endl;
  return 0;
} catch (const std::exception& err) {
  std::cerr << err.what() << std::endl;
  return 1;
}
