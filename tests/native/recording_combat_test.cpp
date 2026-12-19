#include "app/candidate/cf6185d2_mechanics.hpp"
#include "world/world_catalog.hpp"
#include "world/world_instance.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <string>
#include <tuple>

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
bool near(double a, double b, double epsilon = 1e-6) {
  return std::abs(a - b) <= epsilon;
}
std::shared_ptr<const w::WorldCatalog> catalog() {
  static const auto result = std::make_shared<const w::WorldCatalog>(
      w::WorldCatalog::load(std::string(WORLD_SOURCE_ROOT) + "/data/catalog/catalog.json"));
  return result;
}
std::unique_ptr<w::WorldInstance> make_world(w::Loadout loadout = {}) {
  auto map = w::GardenMap::load_from_text(R"({
    "schema":"world.compiled-map/1","mapId":"fixture","source":{"sha256":"test"},
    "grid":{"width":100,"height":100,"tileWidth":64},
    "bounds":{"minX":0,"minY":0,"maxX":6400,"maxY":6400},
    "playableRegion":{"minX":0,"minY":0,"maxX":6400,"maxY":6400},
    "spawn":[3000,3000],"collision":[],"spawnAreas":[],"checkpoints":[],"warps":[],
    "respawnAreas":[{"x":2900,"y":2900,"width":200,"height":200,"center":[3000,3000]}]
  })");
  auto world = std::make_unique<w::WorldInstance>(core::WorldInstanceId(92), std::move(map),
                                                  17, catalog());
  world->enqueue_loadout(core::AccountId(1), loadout);
  world->enqueue_level(core::AccountId(1), 55);
  world->enqueue_join(core::AccountId(1), core::ConnectionId(1));
  world->enqueue_fixture("empty");
  world->step(.05);
  const auto* player = world->players().find_account(core::AccountId(1));
  world->profile(player->body)->status.invulnerable_until = 0;
  return world;
}
const sim::PlayerRecord& player(const w::WorldInstance& world) {
  return *world.players().find_account(core::AccountId(1));
}
core::Vec2 center(const w::WorldInstance& world) {
  return world.bodies().find(player(world).body)->position;
}
core::EntityId dummy(w::WorldInstance& world, core::Vec2 position, double health = 100000) {
  const auto id = world.spawn_mob(w::Mob::rock, position, 5, health);
  world.profile(id)->damage = 0;
  world.profile(id)->armor = 0;
  return id;
}
core::EntityId contact_petal(w::WorldInstance& world, w::Petal kind, core::Vec2 position) {
  const auto id = world.spawn_entity(w::EntityKind::petal, "contact fixture", position, 3, 100,
                                     player(world).account, player(world).life);
  auto* value = world.profile(id);
  value->petal = kind;
  value->orbit = true;
  return id;
}
core::EntityId hostile_hit(w::WorldInstance& world, double damage) {
  const auto id = world.spawn_entity(w::EntityKind::projectile, "incoming fixture", center(world),
                                     1, 100);
  auto* value = world.profile(id);
  value->petal = w::Petal::missile;
  value->hostile = true;
  value->damage = damage;
  value->lifetime = 2;
  return id;
}
double attr(w::Petal kind, w::Rarity rarity, const std::string& key) {
  return catalog()->petal(kind).rarities[rarity]->attributes.at(key);
}
core::EntityId equipped(const w::WorldInstance& world, std::size_t index) {
  for (const auto& slot : world.petal_states()) {
    if (slot.loadout_slot == index) return slot.entity;
  }
  return {};
}

void claw_uses_current_target_health() {
  struct Case {
    const char* name;
    bool candidate;
    w::Rarity rarity;
    double start_fraction, durability, armor;
    w::Mob mob;
    double expected_damage;
  };
  // Each frame settles ten contact exchanges; using stationary enemies also
  // allows the threshold to be crossed during, not just between, frames.
  const Case cases[]{
      {"80 percent exactly", true, w::Rarity::common, .8, 1, 0, w::Mob::rock, 50},
      {"crosses threshold within one tick", true, w::Rarity::common, .801, 1, 0, w::Mob::rock, 150},
      {"rare Claw at half durability", true, w::Rarity::rare, 1, .5, 0, w::Mob::rock, 9225},
      {"armor blocks both parts", true, w::Rarity::common, 1, 1, 110, w::Mob::rock, 0},
      {"Mecha Flower halves before armor", true, w::Rarity::common, 1, 1, 12, w::Mob::mecha_flower, 405},
      {"Gambler halves before armor", true, w::Rarity::common, 1, 1, 12, w::Mob::gambler, 405},
      {"stable server unchanged", false, w::Rarity::common, 1, 1, 0, w::Mob::rock, 50},
  };
  for (const auto& test : cases) {
    auto world = make_world();
    auto rules = world->combat_rules();
    if (test.candidate)
      rules = florr::app::candidate::cf6185d2::local_mechanic_rules(rules);
    // Isolate this mechanic from body-class matchup multipliers.
    rules.matchups = {};
    world->set_combat_rules(rules);
    const auto point = center(*world) + core::Vec2{200, 0};
    const auto target = world->spawn_mob(test.mob, point, 5, 100000);
    auto* victim = world->profile(target);
    victim->damage = 0;
    victim->armor = test.armor;
    victim->health *= test.start_fraction;
    victim->status.shock_until = 100;
    const auto start = victim->health;
    const auto attacker = contact_petal(*world, w::Petal::claw, point);
    auto* source = world->profile(attacker);
    source->rarity = test.rarity;
    source->damage = test.rarity == w::Rarity::rare ? 45 : 5;
    source->health *= test.durability;
    source->armor = 1000000;  // isolate from other entities such as Mecha Flower's Cogs
    world->step(.01);
    const double actual = start - world->profile(target)->health;
    check(near(actual, test.expected_damage), std::string("Claw: ") + test.name +
          ", actual damage = " + std::to_string(actual));
  }
}

// Actual catalog mob, petal contact, typed world projection, death and reward pipeline.
void candidate_wild_undead_beetles() {
  auto run = [&](w::Mob species, w::Rarity rank, double seconds, bool candidate) {
    auto world = make_world();
    if (candidate) world->set_combat_rules(
        florr::app::candidate::cf6185d2::local_mechanic_rules(world->combat_rules()));
    unsigned credits = 0;
    world->set_mob_defeat_handler([&](const w::MobDefeat& defeat) {
      if (defeat.account == player(*world).account && defeat.kind == species &&
          defeat.rarity == rank && !defeat.key.empty()) ++credits;
      return true;
    });
    const auto pos = core::Vec2{4500, 4500};
    const auto target = world->spawn_mob_from_catalog(species, rank, pos);
    auto* mob = world->profile(target);
    mob->health = 6; // Isolate only the final exchange; keep catalog max HP, type and rank.
    mob->damage = 0;
    mob->status.shock_until = 100;
    const auto source = contact_petal(*world, w::Petal::basic, pos);
    world->profile(source)->damage = 1e12;
    world->step(.01);
    const auto first = world->view(target);
    auto count = [&](std::string_view name) {
      return std::count_if(world->events().begin(), world->events().end(), [&](const auto& event) {
        return event.type == name && event.entity == target;
      });
    };
    if (seconds == 0 || !candidate) {
      check(!first, "control mob/legacy rule still dies on lethal hit");
      return;
    }
    check(first && near(first->health, 1) && (first->effect_flags & 20u) == 20u &&
          count("mob-undead") == 1 && count("death") == 0 && credits == 0,
          "wild beetle's lethal contact should retain 1 HP with native Undead bits");
    if (!first) return;
    // A real poison tick and a subsequent petal cannot extend the first deadline.
    auto& status = world->profile(target)->status;
    status.poison_source = source;
    status.poison_life = player(*world).life;
    status.poison_dps = 100;
    status.poison_until = world->elapsed() + seconds + 1;
    for (unsigned n = 0; n < static_cast<unsigned>(seconds * 20) - 1; ++n) world->step(.05);
    auto last = world->view(target);
    check(last && near(last->health, 1) && (last->effect_flags & 20u) == 20u &&
          count("mob-undead") == 1 && count("death") == 0 && credits == 0,
          "repeated damage must not end, refresh or settle an active Undead mob");
    world->step(.05);
    check(!world->view(target) && count("death") == 1,
          "catalog time ends Undead, even without another killing blow");
    world->step(.05);
    check(count("death") == 1 && credits == 1, "Undead expiry must grant exactly one recorded defeat");
  };
  for (unsigned r = 0; r < w::rarity_count; ++r)
    run(w::Mob::beetle_mummy, static_cast<w::Rarity>(r), r + 1.0, true);
  run(w::Mob::beetle_pharaoh, w::Rarity::super, 8, true);
  run(w::Mob::beetle, w::Rarity::common, 0, true);
  run(w::Mob::beetle_mummy, w::Rarity::common, 0, false);
}

void claw_shared_and_indirect_damage() {
  auto world = make_world();
  auto rules = florr::app::candidate::cf6185d2::local_mechanic_rules(world->combat_rules());
  rules.matchups = {};
  world->set_combat_rules(rules);
  const auto point = center(*world) + core::Vec2{300, 0};
  const auto source = contact_petal(*world, w::Petal::claw, point);
  world->profile(source)->damage = 5;
  const auto near_id = world->spawn_mob(w::Mob::termite_worker, point, 5, 100000);
  const auto far_id = world->spawn_mob(w::Mob::termite_worker, point + core::Vec2{400, 0}, 5, 100000);
  for (const auto id : {near_id, far_id}) {
    auto* termite = world->profile(id);
    termite->armor = termite->damage = 0;
    termite->status.shock_until = 100;
  }
  world->step(.01);
  for (const auto id : {near_id, far_id}) {
    const auto loss = 100000 - world->profile(id)->health;
    check(near(loss, 525), "A shared physical hit gets no second Claw bonus: " + std::to_string(loss));
  }
  // A delayed payload can retain an attacking petal as source without
  // being a new Claw contact. Set its attribution without adding a second hit.
  const auto isolated = dummy(*world, point + core::Vec2{900, 0}, 100000);
  auto& status = world->profile(isolated)->status;
  status.poison_source = source;
  status.poison_life = player(*world).life;
  status.poison_dps = 60;
  status.poison_until = world->elapsed() + .05;
  world->step(.05);
  check(near(world->profile(isolated)->health, 99997),
        "A distant poison tick attributed to a Claw does not gain contact damage");
}

void sewers_sponge_debt_and_release() {
  w::Loadout loadout{};
  loadout[0] = {w::Petal::sponge, w::Rarity::unusual};
  auto world = make_world(loadout);
  const auto flower = player(*world).body;
  const auto sponge = equipped(*world, 0);
  const auto before = world->profile(flower)->health;
  const auto baseline = make_world();
  check(near(world->profile(flower)->max_health,
             baseline->profile(player(*baseline).body)->max_health * .5),
        "Sponge halves the flower's exported base maximum health");
  hostile_hit(*world, 60);
  world->step(.05);
  check(near(world->profile(flower)->health, before) &&
            near(world->profile(sponge)->petal_counter, 60),
        "Sponge stores the entire incoming physical hit without consuming petal HP");
  check(world->petal_slot_status(player(*world).life)[0].counter == 60,
        "Sponge exposes its unpaid damage through the native loadout-slot number");
  for (int i = 0; i < 20; ++i) world->step(.05);
  check(near(world->profile(flower)->health, before - 10) &&
            near(world->profile(sponge)->petal_counter, 50),
        "Unusual Sponge repays a hit at its exported six-second constant rate");
  check(world->petal_slot_status(player(*world).life)[0].counter == 50,
        "Sponge's native slot number follows the remaining debt after repayment");
  world->erase_entity(sponge);
  world->step(.05);
  check(near(world->profile(flower)->health, before - 60),
        "destroying Sponge immediately returns the complete unpaid damage to its owner");

  auto poisoned = make_world(loadout);
  const auto target = player(*poisoned).body;
  const auto start = poisoned->profile(target)->health;
  poisoned->profile(target)->status.poison_dps = 60;
  poisoned->profile(target)->status.poison_until = poisoned->elapsed() + .05;
  poisoned->step(.05);
  check(near(poisoned->profile(target)->health, start - 3) &&
            near(poisoned->profile(equipped(*poisoned, 0))->petal_counter, 0),
        "poison bypasses Sponge and never enters its displayed debt");

  auto buried = make_world(loadout);
  const auto buried_flower = player(*buried).body;
  const auto buried_sponge = equipped(*buried, 0);
  hostile_hit(*buried, 60);
  buried->step(.05);
  buried->profile(buried_flower)->status.burrow_until = buried->elapsed() + 1;
  const auto cursor = buried->event_cursor();
  buried->step(.05);
  double released{};
  for (auto it = buried->events_after(cursor); it != buried->events().end(); ++it) {
    if (it->entity == buried_flower && it->type == "health-change" &&
        (it->cause == "sponge-destroyed" || it->cause == "sponge-repayment"))
      released -= it->value;
  }
  check(!buried->profile(buried_sponge) && near(released, 60),
        "Shovel suppression destroys Sponge and returns its full debt through burrow protection");
}

void sewers_totem_last_hit_and_independent_stacks() {
  w::Loadout loadout{};
  loadout[0] = {w::Petal::totem, w::Rarity::unusual};
  auto world = make_world(loadout);
  const auto flower = player(*world).body;
  const auto totem = equipped(*world, 0);
  world->profile(flower)->health = 10;
  world->step(.05);
  check(near(world->profile(flower)->health, 10) &&
            world->profile(totem)->petal_counter == 0,
        "Totem has no passive healing before the flower lands a killing hit");
  check(world->petal_slot_status(player(*world).life)[0].counter == 0,
        "an active empty Totem keeps its native zero visible");
  const auto kill = [&] {
    const auto victim = dummy(*world, center(*world) + core::Vec2{20, 0}, 1);
    world->step(.05);
    check(!world->profile(victim), "the flower's body damage lands the last hit");
  };
  kill();
  check(world->profile(totem)->petal_counter == 1,
        "a mob last hit increments the native number above Totem");
  check(world->petal_slot_status(player(*world).life)[0].counter == 1,
        "Totem sends the kill stack count through its native loadout-slot number");
  for (int i = 0; i < 20; ++i) world->step(.05);
  check(near(world->profile(flower)->health, 13),
        "one Unusual Totem stack heals at the exported three HP per second");
  kill();
  check(world->profile(totem)->petal_counter == 2,
        "another kill gives an independent healing stack");
  for (int i = 0; i < 180; ++i) world->step(.05);
  check(world->profile(totem)->petal_counter == 1,
        "the first ten-second stack expires without resetting the later kill's timer");
  world->erase_entity(totem);
  world->step(.05);
  const auto replacement = equipped(*world, 0);
  check(replacement != totem && world->profile(replacement) &&
            world->profile(replacement)->petal_counter == 0,
        "destroying Totem discards every stack instead of transferring them to the replacement");
}

void sewers_talisman_equipped_evasion() {
  w::Loadout loadout{};
  loadout[0] = {w::Petal::talisman, w::Rarity::mythic};
  loadout[1] = {w::Petal::talisman, w::Rarity::ultra};
  auto world = make_world(loadout);
  const auto flower = player(*world).body;
  const double expected = 1 -
      (1 - attr(w::Petal::talisman, w::Rarity::mythic, "flower_evasion")) *
      (1 - attr(w::Petal::talisman, w::Rarity::ultra, "flower_evasion"));
  check(near(world->profile(flower)->evasion, expected),
        "mixed-rarity Talisman evasion combines independent failures multiplicatively");
  for (const auto& slot : world->petal_states()) {
    world->profile(slot.entity)->health = 0;
  }
  world->step(.05);
  check(!equipped(*world, 0).valid() && !equipped(*world, 1).valid() &&
            near(world->profile(flower)->evasion, expected),
        "Talisman's flower evasion remains active while both petal sprites recharge");
  for (int i = 0; i < 100; ++i) {
    hostile_hit(*world, 1);
    world->step(.05);
  }
  const auto dodges = std::count_if(world->events().begin(), world->events().end(),
      [&](const auto& event) { return event.type == "damage-dodged" && event.entity == flower; });
  check(dodges > 0 && dodges < 100,
        "Talisman produces distinct damage-dodged events while physical hits can still land");
  const double before_poison = world->profile(flower)->health;
  world->profile(flower)->status.poison_dps = 60;
  world->profile(flower)->status.poison_until = world->elapsed() + .05;
  world->step(.05);
  check(near(world->profile(flower)->health, before_poison - 3),
        "Talisman's physical evasion never cancels poison repayment intervals");
}

void sewers_nazar_three_charges() {
  w::Loadout loadout{};
  loadout[0] = {w::Petal::nazar, w::Rarity::legendary};
  auto world = make_world(loadout);
  const auto flower = player(*world).body;
  const double before = world->profile(flower)->health;
  for (int hit = 0; hit < 3; ++hit) {
    hostile_hit(*world, 100);
    world->step(.05);
    check(near(world->profile(flower)->health, before - (hit + 1) * 2),
          "each Nazar charge reduces a separate incoming hit by 98 percent");
    if (hit < 2) check(near(world->petal_slot_status(player(*world).life)[0].health_fraction,
                            (2.0 - hit) / 3),
                       "Nazar's remaining charges use the same native slot-health mask as Battery");
  }
  check(!equipped(*world, 0).valid() &&
            near(world->petal_slot_status(player(*world).life)[0].health_fraction, 0),
        "Nazar enters its full petal reload immediately after the third consumed charge");
  hostile_hit(*world, 100);
  world->step(.05);
  check(near(world->profile(flower)->health, before - 106),
        "Nazar cannot replenish depleted charges during derived-stat recomputation");
  for (int tick = 0; tick < 300; ++tick) world->step(.05);
  check(equipped(*world, 0).valid(), "Nazar materializes again after its rarity reload");
  const double reloaded_health = world->profile(flower)->health;
  hostile_hit(*world, 100);
  world->step(.05);
  check(near(world->profile(flower)->health, reloaded_health - 2),
        "a reloaded Nazar starts with fresh mitigation charges");

  auto poisoned = make_world(loadout);
  const auto target = player(*poisoned).body;
  const double start = poisoned->profile(target)->health;
  poisoned->profile(target)->status.poison_dps = 60;
  poisoned->profile(target)->status.poison_until = poisoned->elapsed() + .2;
  for (int tick = 0; tick < 4; ++tick) poisoned->step(.05);
  check(near(poisoned->profile(target)->health, start - 3 * .06 - 3) &&
            !equipped(*poisoned, 0).valid(),
        "poison consumes Nazar's three charges on successive damage intervals");
}

void sewers_bulb_exported_radius_and_activation() {
  w::Loadout loadout{};
  loadout[0] = {w::Petal::bulb, w::Rarity::ultra};
  auto world = make_world(loadout);
  const auto moth = world->spawn_mob_from_catalog(w::Mob::moth, w::Rarity::common,
                                                 center(*world) + core::Vec2{1800, 0});
  world->profile(moth)->speed = 0;
  world->profile(moth)->damage = 0;
  for (int tick = 0; tick < 7; ++tick) world->step(.05);
  check(std::none_of(world->events().begin(), world->events().end(),
      [&](const auto& event) { return event.type == "provoked" && event.entity == moth; }),
      "Bulb waits for its exported activation delay before provoking a distant mob");
  for (int tick = 0; tick < 3; ++tick) world->step(.05);
  check(std::any_of(world->events().begin(), world->events().end(),
      [&](const auto& event) {
        return event.type == "provoked" && event.entity == moth &&
               near(event.value, attr(w::Petal::bulb, w::Rarity::ultra, "radius"));
      }), "Ultra Bulb uses its exported 2100-unit radius rather than the Common radius");
}

void blood_stinger_charges_on_materialization() {
  using florr::app::candidate::cf6185d2::local_mechanic_rules;
  using P = w::Petal;
  using R = w::Rarity;
  const core::AccountId account(1);
  const auto enable = [](w::WorldInstance& world) {
    world.set_combat_rules(local_mechanic_rules(world.combat_rules()));
  };
  const auto wait_for = [](w::WorldInstance& world, std::size_t index) {
    for (unsigned tick = 0; tick < 900 && !equipped(world, index).valid(); ++tick)
      world.step(.05);
    return equipped(world, index);
  };
  for (const auto [candidate, expected] : {std::pair{false, 200.0}, {true, 195.0}}) {
    auto world = make_world();
    if (candidate) enable(*world);
    const auto flower = player(*world).body;
    world->profile(flower)->health = 200;
    w::Loadout loadout{};
    loadout[0] = {P::blood_stinger, R::common};
    world->enqueue_loadout(account, loadout);
    world->step(.05);
    check(!equipped(*world, 0).valid() && near(world->profile(flower)->health, 200),
          "Blood Stinger does not charge for an unfilled equipment slot");
    const auto first = wait_for(*world, 0);
    check(first.valid() && near(world->view(flower)->health, expected),
          "Common Blood Stinger spends exactly 5 authoritative HP on appearance, candidate only");
    if (!candidate || !first.valid()) continue;
    for (unsigned i = 0; i < 10; ++i) world->step(.05);
    check(near(world->profile(flower)->health, expected),
          "an orbiting Stinger cannot charge again each tick");

    // Break the actual worn petal in a real world contact, not a synthetic HP
    // event. While it progresses through cooldown the flower must not pay.
    const auto mob = dummy(*world, world->bodies().find(first)->position);
    world->profile(mob)->damage = 1000;
    world->step(.05);
    check(!world->profile(first) && !equipped(*world, 0).valid() &&
          near(world->profile(flower)->health, expected),
          "petal collision breaks the 1-HP Stinger without charging until it materializes");
    world->erase_entity(mob);
    const auto second = wait_for(*world, 0);
    check(second.valid() && second != first && near(world->profile(flower)->health, expected - 5),
          "ordinary 7.5-second recharge costs 5 HP exactly once on next generation");
    world->enqueue_loadout(account, {});
    world->step(.05);
    check(!world->profile(second) && near(world->profile(flower)->health, expected - 5),
          "unequipping a Stinger neither costs health nor leaves the old copy");
  }

  // The Mythic tooltip inherits the complete Legendary row; Ultra changes it.
  for (const auto [rank, copies, per_copy] :
       {std::tuple{R::mythic, 3U, 405.0}, {R::ultra, 5U, 420.8883361816406}}) {
    auto world = make_world();
    enable(*world);
    const auto flower = player(*world).body;
    world->profile(flower)->health = 4000;
    w::Loadout loadout{};
    loadout[0] = {P::blood_stinger, rank};
    world->enqueue_loadout(account, loadout);
    const auto mark = world->event_cursor();
    check(wait_for(*world, 0).valid(), "multi-copy Stinger completes real equipment cooldown");
    const auto charges = std::count_if(world->events_after(mark), world->events().end(),
        [&](const auto& event) { return event.entity == flower && event.type == "health-change" &&
            event.cause == "blood-stinger-spawn" && near(event.value, -per_copy); });
    check(charges == copies && near(world->profile(flower)->health, 4000 - copies * per_copy),
          "Mythic/Ultra cost is the exact inherited tooltip times three/five materialized copies");
  }

  auto world = make_world();
  enable(*world);
  world->enqueue_talents(account, {68});
  for (unsigned i = 0; i < 220; ++i) world->step(.05);
  const auto flower = player(*world).body;
  const auto flower_life = player(*world).life;
  const auto materialize = [&](P kind, R rarity = R::common) {
    const auto spawned = world->spawn_petal_from_catalog(flower_life, kind, rarity,
                                                         center(*world), 65, 0);
    check(spawned.valid(), "real catalog materialization succeeds");
    return spawned;
  };
  world->profile(flower)->health = 2;
  world->profile(flower)->status.invulnerable_until = world->elapsed() + 1;
  materialize(P::blood_stinger);
  world->step(.05);
  check(near(world->profile(flower)->health, 2), "existing invulnerability prevents self cost");
  world->profile(flower)->status.invulnerable_until = 0;
  materialize(P::blood_stinger);
  materialize(P::blood_stinger);
  world->step(.05);
  check(near(world->profile(flower)->health, 1) &&
        world->profile(flower)->status.second_chance_until == 0,
        "multiple self costs are nonlethal and do not consume ready Second Chance");

  // Use the regular Cotton/Sponge materializer and the ordinary settlement
  // path. Both repayment and early removal must retain the nonlethal property.
  {
    w::Loadout loadout{};
    loadout[0] = {P::cotton, R::unusual};
    auto padded = make_world(loadout);
    enable(*padded);
    const auto body = player(*padded).body;
    const auto cotton = equipped(*padded, 0);
    padded->profile(body)->health = 2;
    const auto cotton_health = padded->profile(cotton)->health;
    padded->spawn_petal_from_catalog(player(*padded).life, P::blood_stinger, R::common,
                                    center(*padded), 65, 0);
    padded->step(.05);
    check(near(padded->profile(body)->health, 2) &&
          near(padded->profile(cotton)->health, cotton_health - 5),
          "Cotton covers the self cost without draining flower HP");
  }

  for (const bool remove : {false, true}) {
    w::Loadout loadout{};
    loadout[0] = {P::sponge, R::unusual};
    auto deferred = make_world(loadout);
    enable(*deferred);
    const auto body = player(*deferred).body;
    const auto sponge = equipped(*deferred, 0);
    deferred->profile(body)->health = 2;
    deferred->spawn_petal_from_catalog(player(*deferred).life, P::blood_stinger, R::common,
                                       center(*deferred), 65, 0);
    deferred->step(.05);
    check(near(deferred->profile(sponge)->petal_counter, 5) &&
          near(deferred->profile(body)->health, 2), "Sponge defers the full self cost");
    if (remove) deferred->enqueue_loadout(account, {});
    for (unsigned i = 0; i < 70; ++i) deferred->step(.05);
    check(player(*deferred).phase == sim::PlayerPhase::alive &&
          near(deferred->profile(body)->health, 1),
          "deferred and early-released self cost both preserve the 1-HP floor");
  }

  hostile_hit(*world, 100);
  world->step(.05);
  check(player(*world).phase == sim::PlayerPhase::alive &&
        world->profile(flower)->status.second_chance_until > world->elapsed(),
        "real hostile damage can still trigger Second Chance after Stinger");

  w::Loadout linked_gear{};
  linked_gear[0] = {P::relic, R::common};
  auto linked = make_world(linked_gear);
  enable(*linked);
  const core::AccountId second_account(2);
  linked->enqueue_loadout(second_account, linked_gear);
  linked->enqueue_join(second_account, core::ConnectionId(2));
  linked->step(.05);
  const auto& wearer = player(*linked);
  const auto& ally = *linked->players().find_account(second_account);
  const auto health = linked->profile(wearer.body)->health;
  const auto allied_health = linked->profile(ally.body)->health;
  linked->spawn_petal_from_catalog(wearer.life, P::blood_stinger, R::common,
                                  center(*linked), 65, 0);
  linked->step(.05);
  check(near(linked->profile(wearer.body)->health, health - 5) &&
        near(linked->profile(ally.body)->health, allied_health),
        "self cost is not redirected to a second connected Relic wearer");
}

void sewers_second_chance_and_sponge_swap() {
  for (const auto [talent, duration] : {std::pair{68U, .3}, std::pair{84U, 1.5}}) {
    auto world = make_world();
    world->enqueue_talents(core::AccountId(1), {talent});
    world->step(.05);
    const auto flower = player(*world).body;
    world->profile(flower)->health = 10;
    hostile_hit(*world, 100);
    world->step(.05);
    check(near(world->profile(flower)->health, 1) &&
              near(world->profile(flower)->status.second_chance_until - world->elapsed(), duration),
          "Second Chance leaves one HP and uses its selected rarity's immunity duration");
    hostile_hit(*world, 100);
    world->step(.05);
    check(near(world->profile(flower)->health, 1),
          "Second Chance blocks subsequent lethal hits throughout its immunity state");
    while (world->elapsed() + 1e-9 < world->profile(flower)->status.second_chance_until)
      world->step(.05);
    hostile_hit(*world, 100);
    world->step(.05);
    check(player(*world).phase == sim::PlayerPhase::dead,
          "Second Chance cannot reactivate after immunity ends while its cooldown remains");
  }

  w::Loadout loadout{};
  loadout[0] = {w::Petal::sponge, w::Rarity::unusual};
  auto world = make_world(loadout);
  world->enqueue_talents(core::AccountId(1), {84});
  world->step(.05);
  const auto flower = player(*world).body;
  const auto sponge = equipped(*world, 0);
  world->profile(flower)->health = 10;
  hostile_hit(*world, 6000);
  world->step(.05);
  world->step(.05);
  check(near(world->profile(flower)->health, 1) &&
            world->profile(sponge)->petal_counter > 5900,
        "Sponge's periodic repayment can trigger Second Chance while retaining unpaid damage");
  world->enqueue_loadout(core::AccountId(1), {});
  world->step(.05);
  check(!world->profile(sponge) && player(*world).phase == sim::PlayerPhase::alive &&
            world->profile(flower)->health > 0,
        "swapping Sponge during Second Chance releases and clears all debt inside immunity");
  const double after_swap = world->profile(flower)->health;
  for (int tick = 0; tick < 40; ++tick) world->step(.05);
  check(near(world->profile(flower)->health, after_swap),
        "cleared Sponge damage does not return after Second Chance expires");
}

void second_chance_ten_second_enable_gate() {
  using florr::app::candidate::cf6185d2::local_mechanic_rules;
  const core::AccountId account(1);
  constexpr double sample = .001;
  const auto modern_world = [&] {
    auto world = make_world();
    world->set_combat_rules(local_mechanic_rules(world->combat_rules()));
    return world;
  };
  const auto advance_to = [](w::WorldInstance& world, double until) {
    while (world.elapsed() + 1e-10 < until)
      world.step(std::min(1.0, until - world.elapsed()));
  };
  const auto enable = [&](w::WorldInstance& world) {
    world.enqueue_talents(account, {68});
    world.step(.05);
    return world.elapsed();
  };
  const auto attack_at = [&](w::WorldInstance& world, double when, bool enabled, const char* reason) {
    advance_to(world, when - sample);
    const auto id = player(world).body;
    world.profile(id)->health = 10;
    const auto cursor = world.event_cursor();
    hostile_hit(world, 100);
    world.step(sample);
    const bool triggered = std::any_of(world.events_after(cursor), world.events().end(),
        [](const auto& event) { return event.type == "second-chance"; });
    check(triggered == enabled && (enabled
        ? player(world).phase == sim::PlayerPhase::alive && near(world.profile(id)->health, 1)
        : player(world).phase == sim::PlayerPhase::dead), reason);
  };

  auto legacy = make_world();
  attack_at(*legacy, enable(*legacy) + .05, true, "Legacy Second Chance is immediately available");
  auto early = modern_world();
  attack_at(*early, enable(*early) + 10 - sample, false, "Second Chance cannot trigger one millisecond early");
  auto exact = modern_world();
  const auto first = enable(*exact);
  advance_to(*exact, first + 5);
  exact->enqueue_talents(account, {68});
  exact->step(.05);
  exact->enqueue_talents(account, {22, 68, 84});
  exact->step(.05);
  w::Loadout other{};
  other[1] = {w::Petal::basic, w::Rarity::common};
  exact->enqueue_loadout(account, other);
  exact->step(.05);
  attack_at(*exact, first + 10, true, "Exact 10s counts despite no-op, other talents, rank and equipment edits");
  check(near(exact->profile(player(*exact).body)->status.second_chance_until - exact->elapsed(), 1.5),
        "Talent upgrade during warm-up still uses the upgraded immunity");
  // A reset of the talent never cancels an already-running longer cooldown.
  advance_to(*exact, first + 12);
  exact->enqueue_talents(account, {});
  exact->step(.05);
  const auto reenabled_after_use = enable(*exact);
  attack_at(*exact, reenabled_after_use + 10, false, "Re-enabling cannot shorten a true Second Chance cooldown");

  for (bool after : {false, true}) {
    auto toggled = modern_world();
    const auto start = enable(*toggled);
    advance_to(*toggled, start + 3);
    toggled->enqueue_talents(account, {});
    toggled->step(.05);
    advance_to(*toggled, start + 5);
    const auto second_enable = enable(*toggled);
    attack_at(*toggled, second_enable + 10 - (after ? 0 : sample), after,
              "Only actual disabling and re-enabling starts a new ten-second gate");
  }

  auto reconnect = modern_world();
  const auto rebind_begin = enable(*reconnect);
  const auto held_life = player(*reconnect).life;
  advance_to(*reconnect, rebind_begin + 4);
  reconnect->enqueue_leave(core::ConnectionId(1), sim::LeaveKind::disconnected);
  reconnect->step(.05);
  reconnect->enqueue_join(account, core::ConnectionId(2));
  reconnect->step(.05);
  check(player(*reconnect).life == held_life, "Fixture rebind keeps the same live simulation actor");
  attack_at(*reconnect, rebind_begin + 10, true, "Same live account rebind does not count as new enable");

  auto source = modern_world();
  const auto started = enable(*source);
  advance_to(*source, started + 4.5);
  const auto incoming = source->transfer_snapshot(account);
  check(incoming.has_value() && near(incoming->second_chance_remaining, 5.5),
        "Existing authoritative readiness carries unchanged over transfer/save");
  if (incoming) {
    auto other_map = modern_world();
    other_map->expire_account(account);
    check(other_map->accept_transfer(*incoming, {3000, 3000}),
          "A true world transfer restores the account readiness");
    attack_at(*other_map, other_map->elapsed() + 5.5, true, "Transfer keeps remaining readiness");

    // Cold restore of a previously learned talent is not a new toggle.
    // Retain ordinary five-second respawn protection as an independent gate.
    auto dead_actor = *incoming;
    dead_actor.health = 0;
    dead_actor.second_chance_remaining = 0;
    auto cold = modern_world();
    cold->expire_account(account);
    check(cold->stage_saved_respawn(dead_actor), "Saved death restore staged");
    cold->step(.05);
    const auto boundary = cold->elapsed();
    check(near(cold->profile(player(*cold).body)->status.spawn_protected_until - boundary, 5),
          "Ordinary respawn protection still lasts five seconds after cold restore");
    attack_at(*cold, boundary + 5.05, true, "Restore of an already enabled talent doesn't add a fresh warm-up");
  }
}

void sequential_contacts() {
  auto world = make_world();
  const auto point = core::Vec2{3500, 3000};
  const auto corn = world->spawn_entity(w::EntityKind::petal, "Corn", point, 17, 145800,
                                       player(*world).account, player(*world).life);
  auto* petal = world->profile(corn);
  petal->petal = w::Petal::corn;
  petal->rarity = w::Rarity::ultra;
  petal->orbit = true;
  petal->damage = 5832;
  const auto dummy = world->spawn_mob(w::Mob::rock, point, 75, 1e10);
  auto* mob = world->profile(dummy);
  mob->map_object = w::MapObjectKind::target_dummy;
  mob->damage = 810;
  mob->armor = 65;
  double expected_damage = 0;
  for (int hit = 0; hit < 10; ++hit) expected_damage += 5832 * (145800 - hit * 810.) / 145800 - 65;
  world->step(.04);
  check(std::abs(world->profile(corn)->health - (145800 - 8100)) < 1e-8,
        "recorded Corn/Dummy contact loses ten successive hits in one simulation tick");
  check(std::abs(world->profile(dummy)->health - (1e10 - expected_damage)) < 1e-4,
        "each outgoing hit reads new petal health and applies the target armor separately");
  int hits = 0, retaliation = 0;
  for (const auto& event : world->events()) {
    if (event.type != "health-change") continue;
    hits += event.entity == dummy && event.attacker == corn;
    retaliation += event.entity == corn && event.attacker == dummy;
  }
  check(hits == 10 && retaliation == 10, "native feedback retains individual exchanges");

  // Only two further exchanges can start with this petal alive. The remaining
  // queued rounds must not deal damage after it breaks.
  world->profile(corn)->health = 1000;
  const double before = world->profile(dummy)->max_health;  // Dummy heals at the next tick.
  world->profile(dummy)->armor = 0;
  world->bodies().find(corn)->position = point;
  world->step(.04);
  check(!world->profile(corn), "low remaining durability breaks on the second retaliation");
  const double final_damage = 5832.0 * (1000 + 190) / 145800;
  check(std::abs(world->profile(dummy)->health - (before - final_damage)) < 1e-4,
        "broken petals cannot complete the other eight queued contact rounds: damage=" +
            std::to_string(before - world->profile(dummy)->health) +
            ", expected=" + std::to_string(final_damage));

  auto lethal_world = make_world();
  const auto attacker = lethal_world->spawn_entity(w::EntityKind::petal, "Corn", point, 17, 1000,
      player(*lethal_world).account, player(*lethal_world).life);
  auto* attacker_profile = lethal_world->profile(attacker);
  attacker_profile->petal = w::Petal::corn;
  attacker_profile->orbit = true;
  attacker_profile->damage = 1000;
  const auto victim = lethal_world->spawn_mob(w::Mob::rock, point, 75, 100);
  auto* victim_profile = lethal_world->profile(victim);
  victim_profile->map_object = w::MapObjectKind::target_dummy;
  victim_profile->damage = 10;
  victim_profile->armor = 0;
  lethal_world->step(.04);
  const auto* surviving_petal = lethal_world->profile(attacker);
  check(surviving_petal && std::abs(surviving_petal->health - 990) < 1e-8,
        "the lethal exchange retaliates once, then a dead mob cannot start another round");
  hits = retaliation = 0;
  for (const auto& event : lethal_world->events()) {
    if (event.type != "health-change") continue;
    hits += event.entity == victim && event.attacker == attacker;
    retaliation += event.entity == attacker && event.attacker == victim;
  }
  check(hits == 1 && retaliation == 1, "dead mobs do not emit the nine remaining exchanges");
}

void petal_health_scaled_contacts() {
  for (const double health : {1000.0, 500.0, 250.0}) {
    auto world = make_world();
    const auto point = center(*world) + core::Vec2{200, 0};
    const auto petal = contact_petal(*world, w::Petal::basic, point);
    auto* source = world->profile(petal);
    source->health = health;
    source->max_health = 1000;
    source->damage = 20;
    source->armor = 3;
    const auto target = world->spawn_mob(w::Mob::rock, point, 5, 1000);
    auto* mob = world->profile(target);
    check(near(mob->armor, *catalog()->mob(w::Mob::rock).rarities[w::Rarity::common]->armor),
          "custom-health mob spawns retain their catalog armor");
    mob->armor = 3;
    mob->damage = 8;

    world->step(.05);
    double first = 0;
    for (int hit = 0; hit < 10; ++hit) first += std::max(0.0, (health - 5 * hit) / 1000 * 20 - 3);
    check(near(mob->health, 1000 - first) && near(source->health, health - 50),
          "each of ten hits scales by remaining petal health before the target's flat armor");
    // This fixture has no orbit slot. Put it back in contact after the radial
    // correction so the next assertion isolates damage, rather than motion.
    world->bodies().find(petal)->position = point;
    world->step(.05);
    double second = 0;
    for (int hit = 10; hit < 20; ++hit) second += std::max(0.0, (health - 5 * hit) / 1000 * 20 - 3);
    check(near(mob->health, 1000 - first - second) && near(source->health, health - 100) &&
              near(source->damage, 20),
          "later contacts use the petal's new health while mob damage and base petal damage stay fixed");

    mob->armor = source->armor = 100;
    const double mob_health = mob->health;
    const double petal_health = source->health;
    world->bodies().find(petal)->position = point;
    world->step(.05);
    check(near(mob->health, mob_health) && near(source->health, petal_health),
          "armor above achieved damage blocks health loss without healing either participant");
  }

  auto triangle_world = make_world();
  const auto point = center(*triangle_world) + core::Vec2{200, 0};
  const auto triangle = contact_petal(*triangle_world, w::Petal::triangle, point);
  triangle_world->profile(triangle)->health = 50;
  const auto target = dummy(*triangle_world, point);
  triangle_world->profile(target)->armor = 3;
  triangle_world->step(.05);
  const double damage = attr(w::Petal::triangle, w::Rarity::common, "triangle_base_damage") * .5;
  check(near(triangle_world->profile(target)->health, 100000 - 10 * std::max(0.0, damage - 3)),
        "Triangle applies its health fraction after computing its special base damage");

  w::Loadout loadout{};
  loadout[0] = {w::Petal::bone, w::Rarity::unusual};
  auto bone_world = make_world(loadout);
  check(near(bone_world->profile(equipped(*bone_world, 0))->armor,
             attr(w::Petal::bone, w::Rarity::unusual, "armor")),
        "equipped petals load their armor at the selected rarity");
}

void mitigated_mob_armor() {
  for (const double damage : {20.0, 200.0}) {
    auto world = make_world();
    const auto point = center(*world) + core::Vec2{200, 0};
    const auto petal = contact_petal(*world, w::Petal::basic, point);
    world->profile(petal)->health = 50;
    world->profile(petal)->damage = damage;
    const auto target = world->spawn_mob_from_catalog(w::Mob::beetle_nazar, w::Rarity::common, point);
    auto* mob = world->profile(target);
    mob->health = mob->max_health = 10000;
    mob->damage = 0;
    mob->status.shock_until = 10;
    const double health = mob->health;
    const double applied = std::max(0.0, damage * .5 * .02 - mob->armor);
    world->step(.05);
    const double uncharged = std::max(0.0, damage * .5 - mob->armor);
    check(near(mob->health, health - 3 * applied - 7 * uncharged),
          "three charged hits and seven ordinary hits each subtract the target armor");
    const auto recorded = std::count_if(world->events().begin(), world->events().end(),
        [&](const auto& event) {
          return event.entity == target && event.type == "health-change" &&
                 near(event.value, -applied);
        });
    check(recorded == (applied > 0 ? 3 : 0),
          "mitigated hits record only their actual health loss for native feedback and credit");
  }
}

void modern_rock_and_fly_balance() {
  using florr::app::candidate::cf6185d2::local_mechanic_rules;
  std::vector<bool> dodges[2];
  for (const bool modern : {false, true}) {
    auto world = make_world();
    auto rules = world->combat_rules();
    if (modern) rules = local_mechanic_rules(rules);
    // Compare actual settled values with an identical chart, not menu labels.
    rules.matchups.set(w::AttackType::normal, w::BodyType::armored, 1);
    rules.matchups.set(w::AttackType::blunt, w::BodyType::armored, 1.3);
    world->set_combat_rules(rules);
    const auto point = center(*world) + core::Vec2{650, 0};
    for (const auto& rank : w::rarity_registry) {
      if (rank.kind == w::Rarity::unique) continue;  // No authoritative stats.
      const auto fly = world->spawn_mob_from_catalog(w::Mob::fly, rank.kind, point);
      const auto original = *catalog()->mob(w::Mob::fly).rarities[rank.kind];
      const auto* f = world->profile(fly);
      check(w::client_mob(f->mob) == 42 && f->rarity == rank.kind &&
                near(f->max_health, *original.health * (modern ? 4 : 1)) &&
                near(f->health, f->max_health) && near(f->evasion, modern ? .60 : .90) &&
                near(f->damage, *original.damage) && near(f->armor, *original.armor),
            "Fly spawn uses its own rank HP and evasion override without changing damage/armor");
      world->erase_entity(fly);

      // Test the actual Rock contact at all nine observed ranks. The player's
      // armored Rock petal has its own descriptor and stays a distinct class.
      const auto rock = world->spawn_mob_from_catalog(w::Mob::rock, rank.kind, point);
      const auto armored = contact_petal(*world, w::Petal::rock, point);
      const auto base = world->profile(rock)->damage;
      const auto cursor = world->event_cursor();
      world->step(.05);
      const auto hit = std::find_if(world->events_after(cursor), world->events().end(),
          [&](const auto& event) {
            return event.type == "health-change" && event.attacker == rock && event.entity == armored;
          });
      check(hit != world->events().end() && hit->body_type == w::BodyType::armored &&
                hit->attack_type == (modern ? w::AttackType::normal : w::AttackType::blunt) &&
                near(hit->hit_damage, base * (modern ? 1 : 1.3)),
            "Rock contact reaches an armored entity as normal only in m28");
      world->erase_entity(armored);
      world->erase_entity(rock);
    }
    const auto related_name = world->spawn_mob_from_catalog(w::Mob::firefly, w::Rarity::common, point);
    const auto* firefly = world->profile(related_name);
    check(w::client_mob(firefly->mob) == 54 && near(firefly->max_health, 40) &&
                near(firefly->evasion, 0), "Firefly is not Fly");
    world->erase_entity(related_name);
    // An explicit fixture health value is not a request for catalog health.
    const auto explicit_health = world->spawn_mob(w::Mob::fly, point, 14, 99);
    check(near(world->profile(explicit_health)->health, 99), "explicit HP is left intact");
    world->erase_entity(explicit_health);
    const auto fly = world->admin_spawn_mob(w::Mob::fly, w::Rarity::common, point);
    auto* f = world->profile(fly);
    check(f && near(f->health, modern ? 20 : 5), "admin catalog spawning uses the same rule");
    if (!f) continue;
    f->status.shock_until = world->elapsed() + 60;
    f->armor = 0;
    for (int i = 0; i < 96; ++i) {
      const auto shot = world->spawn_entity(w::EntityKind::projectile, "Evasion fixture",
          world->bodies().find(fly)->position, 2, 1, player(*world).account, player(*world).life);
      auto* projectile = world->profile(shot);
      projectile->petal = w::Petal::pollen;
      projectile->damage = .08;
      projectile->lifetime = .5;
      const auto cursor = world->event_cursor();
      world->step(.05);
      const auto evades = std::count_if(world->events_after(cursor), world->events().end(),
          [&](const auto& event) { return event.entity == fly && event.type == "damage-dodged"; });
      const auto damage = std::count_if(world->events_after(cursor), world->events().end(),
          [&](const auto& event) { return event.entity == fly && event.type == "health-change"; });
      check(evades + damage == 1, "one normal hit makes exactly one Fly evasion decision");
      dodges[modern].push_back(evades == 1);
    }
    const auto previous_health = f->health;
    f->status.poison_dps = 4;
    f->status.poison_until = world->elapsed() + .1;
    f->status.poison_life = player(*world).life;
    world->step(.05);
    check(f->health < previous_health, "Fly never applies physical evasion to poison");
    world->erase_entity(fly);
    // The ordinary in-game Fly comes from Garbage. Verify it uses the same
    // catalog policy, without altering the existing hatch timing or species.
    const auto bag = world->spawn_mob_from_catalog(w::Mob::garbage, w::Rarity::common, {1600, 1600});
    const auto cursor = world->event_cursor();
    for (int i = 0; i < 51; ++i) world->step(.20);
    const auto hatch = std::find_if(world->events_after(cursor), world->events().end(),
        [](const auto& event) { return event.type == "mob-summon" && event.cause == "fly"; });
    const auto* child = hatch == world->events().end() ? nullptr : world->profile(hatch->entity);
    check(world->profile(bag) && child && child->mob == w::Mob::fly &&
              child->rarity == w::Rarity::common && near(child->max_health, modern ? 20 : 5) &&
              near(child->evasion, modern ? .60 : .90),
          "Garbage's timed Fly hatch gets the same HP and evasion policy");

  }
  const auto legacy = std::count(dodges[0].begin(), dodges[0].end(), true);
  const auto modern = std::count(dodges[1].begin(), dodges[1].end(), true);
  check(legacy > 74 && legacy < 96 && modern > 43 && modern < 73 &&
            dodges[0].size() == dodges[1].size() &&
            std::ranges::equal(dodges[1], dodges[0], [](bool a, bool b) { return !a || b; }),
        "fixed-seed normal-hit rolls distinguish the two thresholds without changing draw order");
}

void damaged_petal_projectile() {
  w::Loadout loadout{};
  loadout[0] = {w::Petal::missile, w::Rarity::common};
  auto world = make_world(loadout);
  auto* source = world->profile(equipped(*world, 0));
  source->health = source->max_health * .4;
  const double damage = source->damage * .4;
  const auto target = dummy(*world, center(*world) + core::Vec2{1000, 1000}, 1000);
  world->profile(target)->armor = 3;
  world->enqueue_input(core::ConnectionId(1), player(*world).life,
                       {1, sim::input_baseline_bit | sim::input_attack_bit, 0, 0, 255, 1});
  bool launched{};
  for (int tick = 0; tick < 40 && near(world->profile(target)->health, 1000); ++tick) {
    world->step(.05);
    for (const auto& entity : world->visible_entities()) {
      if (entity.kind != w::EntityKind::projectile || entity.petal != w::Petal::missile) continue;
      const auto* projectile = world->profile(entity.id);
      check(near(projectile->health / projectile->max_health, .4),
            "launched petals preserve their remaining health fraction");
      if (!launched) {
        world->bodies().find(target)->position =
            entity.position + core::normalized_or(projectile->velocity, {1, 0}, 1e-9) * 70;
      }
      launched = true;
    }
  }
  check(launched && near(world->profile(target)->health, 1000 - 10 * std::max(0.0, damage - 3)),
        "a damaged Missile applies scaled damage and armor to each of ten contacts: expected " +
            std::to_string(1000 - 10 * std::max(0.0, damage - 3)) + ", got " +
            std::to_string(world->profile(target)->health));
}

void battery_does_not_stop_moving_targets() {
  w::Loadout loadout{};
  loadout[0] = {w::Petal::battery, w::Rarity::common};
  auto world = make_world(loadout);
  const auto own = player(*world).body;
  world->profile(own)->damage = 0;
  world->profile(own)->status.spawn_protected_until = 0;
  const auto mover = dummy(*world, center(*world) + core::Vec2{170, 0});
  world->profile(mover)->knockback = {90, 32};
  const auto impact = dummy(*world, center(*world) + core::Vec2{15, 0});
  world->profile(impact)->damage = 10;
  world->step(.03);
  check(world->profile(mover)->health < 100000,
        "real body contact triggered a Battery arc on the moving second target");
  check(world->profile(mover)->knockback.length() > 1 &&
        !world->profile(mover)->status.shocked(world->elapsed()),
        "Battery damage preserves the target's existing inertia and imposes no fixed stun");
  check(near(world->petal_slot_status(player(*world).life)[0].health_fraction, 2.0 / 3),
        "body contact consumes one of Battery's three charges");
  auto projectile_world = make_world(loadout);
  const auto projectile_life = player(*projectile_world).life;
  projectile_world->profile(player(*projectile_world).body)->status.spawn_protected_until = 0;
  const auto nearby = dummy(*projectile_world, center(*projectile_world) + core::Vec2{90, 0});
  hostile_hit(*projectile_world, 10);
  projectile_world->step(.03);
  check(near(projectile_world->profile(nearby)->health, 100000) &&
            near(projectile_world->petal_slot_status(projectile_life)[0].health_fraction, 1),
        "projectile hits do not discharge Battery");
}

void native_hostile_missile_durability() {
  using florr::app::candidate::cf6185d2::local_mechanic_rules;
  for (const std::uint8_t type : {1, 2, 3, 6, 7}) {
    auto world = make_world();
    world->set_combat_rules(local_mechanic_rules(world->combat_rules()));
    const auto point = center(*world) + core::Vec2{200, 0};
    const auto petal = contact_petal(*world, w::Petal::basic, point);
    world->profile(petal)->damage = 10;
    const auto shot = world->spawn_entity(w::EntityKind::projectile, "Native hostile missile", point, 3, 100);
    auto* projectile = world->profile(shot);
    projectile->petal = w::Petal::missile;
    projectile->native_projectile_type = type;
    projectile->hostile = true;
    projectile->damage = 20;
    projectile->projectile_age = .05;
    projectile->lifetime = 1;
    const auto both = [&] {
      world->bodies().find(petal)->position = point;
      world->bodies().find(shot)->position = point;
      world->profile(petal)->orbit_velocity = {};
      world->profile(shot)->velocity = {};
    };
    const auto applied = [&](auto cursor, core::EntityId source, core::EntityId target) {
      return std::count_if(world->events_after(cursor), world->events().end(), [&](const auto& hit) {
        return hit.type == "health-change" && hit.attacker == source && hit.entity == target;
      });
    };
    auto events = world->event_cursor();
    world->step(.05);
    const auto* current = world->profile(shot);
    check(current && near(current->health, 90) && near(world->profile(petal)->health, 80) &&
              applied(events, shot, petal) == 1 && applied(events, petal, shot) == 1,
          "A native missile loses 10 HP, hits once for 20 and survives Type " + std::to_string(type));
    if (!current) continue;
    both();
    world->step(.05);
    current = world->profile(shot);
    check(current && near(current->health, 82) && near(world->profile(petal)->health, 62),
          "Second contact scales both sides from their pre-contact HP");
    if (!current) continue;
    const auto behind = contact_petal(*world, w::Petal::basic, point + core::Vec2{3, 0});
    both();
    world->profile(petal)->damage = 10000;
    events = world->event_cursor();
    world->step(.05);
    check(!world->profile(shot) && near(world->profile(behind)->health, 100) &&
              applied(events, shot, behind) == 0,
          "A broken missile cannot damage later contacts in the same sweep");
    const auto fading = world->spawn_entity(w::EntityKind::projectile, "Native timeout", point + core::Vec2{500, 0}, 3, 100);
    auto* expiring = world->profile(fading);
    expiring->native_projectile_type = type;
    expiring->hostile = true;
    expiring->projectile_age = .05;
    expiring->lifetime = .01;
    events = world->event_cursor();
    world->step(.05);
    check(!world->profile(fading) && std::count_if(world->events_after(events), world->events().end(),
          [&](const auto& e) { return e.type == "projectile-expired" && e.entity == fading; }) == 1,
          "Durability does not change lifetime expiration");
  }
  // Ordinary launch/contact does not get a new policy unless the known
  // detached hostile descriptor is selected in the new candidate.
  for (const bool modern : {false, true}) {
    for (const std::uint8_t type : {0, 5, 8, 11, 2}) {
      auto world = make_world();
      if (modern) world->set_combat_rules(local_mechanic_rules(world->combat_rules()));
      if (modern && type == 2) continue;
      const auto point = center(*world) + core::Vec2{200, 0};
      const auto petal = contact_petal(*world, w::Petal::basic, point);
      world->profile(petal)->damage = 10;
      const auto shot = world->spawn_entity(w::EntityKind::projectile, "Unchanged hostile arc", point, 3, 100);
      auto* p = world->profile(shot);
      p->petal = w::Petal::missile;
      p->native_projectile_type = type;
      p->hostile = true;
      p->damage = 20;
      p->projectile_age = .05;
      p->lifetime = 1;
      world->step(.05);
      check(!world->profile(shot) && near(world->profile(petal)->health, 80),
            "Legacy/default and unlisted projectile descriptors retain existing contact behavior");
    }
  }
}

void native_missile_sweep_and_owner_controls() {
  using florr::app::candidate::cf6185d2::local_mechanic_rules;
  auto world = make_world();
  world->set_combat_rules(local_mechanic_rules(world->combat_rules()));
  const auto flower = player(*world).body;
  const auto owner = player(*world).account;
  const auto life = player(*world).life;
  const auto origin = center(*world);
  const auto fire = [&](core::Vec2 point, bool hostile, std::uint8_t type, double hp = 100) {
    const auto id = world->spawn_entity(w::EntityKind::projectile, "Native fixture shot",
        point, 3, hp, hostile ? core::AccountId{} : owner, hostile ? core::LifeId{} : life);
    auto* shot = world->profile(id);
    shot->hostile = hostile;
    shot->native_projectile_type = type;
    shot->petal = w::Petal::missile;
    shot->damage = 20;
    shot->lifetime = 2;
    shot->projectile_age = .05;
    return id;
  };
  const auto point = origin + core::Vec2{400, 0};
  const auto intercept = contact_petal(*world, w::Petal::basic, point);
  world->profile(intercept)->damage = 10;
  const auto fast = fire(point - core::Vec2{125, 0}, true, 2);
  world->profile(fast)->velocity = {5000, 0};
  auto cursor = world->event_cursor();
  world->step(.05);
  const auto* bullet = world->profile(fast);
  check(bullet && near(bullet->health, 90) && near(world->profile(intercept)->health, 80) &&
            (world->bodies().find(fast)->position - point).length() > 100,
        "Swept native collision catches a crossing shot even outside the interceptor broadphase");
  const auto events_for = [&](auto start, core::EntityId id, std::string_view kind) {
    return std::count_if(world->events_after(start), world->events().end(),
          [&](const auto& event) { return event.entity == id && event.type == kind; });
  };
  check(events_for(cursor, fast, "projectile-hit") == 1, "Fast crossing emits one resolved projectile hit");
  world->erase_entity(fast);

  // An attached enemy missile is still damageable from its outside, but
  // never retaliates until launch. Use an inert carrier to keep the pose fixed.
  const auto carrier = world->spawn_mob(w::Mob::rock, point + core::Vec2{250, 0}, 5, 1000);
  const auto mounted = fire(point, true, 2);
  world->bodies().find(carrier)->facing = {1, 0};
  auto* attached = world->profile(mounted);
  attached->projectile_attached = true;
  attached->projectile_source = carrier;
  attached->projectile_offset = {-250, 0};
  world->bodies().find(intercept)->position = point;
  cursor = world->event_cursor();
  world->step(.05);
  const auto* mounted_view = world->profile(mounted);
  check(mounted_view && mounted_view->projectile_attached && near(mounted_view->health, 92) &&
            near(world->profile(intercept)->health, 80) &&
            events_for(cursor, mounted, "projectile-hit") == 0,
        "Attached missile remains a one-way interceptable target");
  world->erase_entity(mounted);
  world->erase_entity(intercept);

  auto* body = world->profile(flower);
  body->status.spawn_protected_until = world->elapsed() + 5;
  const auto protected_hp = body->health;
  const auto assault = fire(origin, true, 3, 10000);
  auto* stinger = world->profile(assault);
  stinger->poison_on_hit = 10;
  stinger->poison_seconds = 2;
  cursor = world->event_cursor();
  world->step(.05);
  check(near(body->health, protected_hp) && body->status.poison_until <= world->elapsed() &&
            near(world->profile(assault)->health, 10000) && events_for(cursor, assault, "projectile-hit") == 0,
        "Spawn-protected flower is neither hit nor poisoned by a durable missile");
  body->status.spawn_protected_until = 0;
  // Separation still runs while protected, so force a second real overlap.
  world->bodies().find(assault)->position = world->bodies().find(flower)->position;
  const auto body_hit = body->damage;
  cursor = world->event_cursor();
  world->step(.05);
  check(near(body->health, protected_hp - 20) && body->status.poison_until > world->elapsed() &&
            near(world->profile(assault)->health, 10000 - body_hit) &&
            events_for(cursor, assault, "projectile-hit") == 1,
        "Vulnerable flower and native dart trade once and retain native poison payload");
  world->erase_entity(assault);

  const auto ally = world->spawn_entity(w::EntityKind::mob, "Summon", point, 7, 100, owner, life);
  world->profile(ally)->mob = w::Mob::rock;
  world->profile(ally)->damage = 10;
  const auto friendly = fire(point, false, 2);
  world->step(.05);
  check(world->profile(friendly) && near(world->profile(ally)->health, 100),
        "An owned native shot cannot damage an allied summon");
  world->erase_entity(friendly);
  const auto hostile = fire(point, true, 7);
  cursor = world->event_cursor();
  world->step(.05);
  check(world->profile(hostile) && near(world->profile(hostile)->health, 90) &&
            near(world->profile(ally)->health, 80) &&
            std::any_of(world->events_after(cursor), world->events().end(), [&](const auto& event) {
              return event.type == "health-change" && event.entity == hostile &&
                     event.owner == owner && event.attacker == ally && event.attacker_life == life;
            }), "Summon intercepts once with its own attribution; enemy ownership is not adopted");
}

void lightning_factions_and_projectile_bounces() {
  auto world = make_world();
  const auto origin = center(*world) + core::Vec2{200, 0};
  const auto first = dummy(*world, origin);
  const auto second = dummy(*world, origin + core::Vec2{200, 0});
  const auto last = dummy(*world, origin + core::Vec2{400, 0});
  const auto ally = dummy(*world, origin + core::Vec2{50, 0});
  world->profile(ally)->owner = player(*world).account;
  world->profile(ally)->owner_life = player(*world).life;
  const auto missile = world->spawn_entity(w::EntityKind::projectile, "native missile",
                                           origin + core::Vec2{80, 0}, 2, 100);
  auto* projectile = world->profile(missile);
  projectile->petal = w::Petal::missile;
  projectile->native_projectile_type = 2;
  projectile->hostile = true;
  projectile->lifetime = 10;
  const auto source = contact_petal(*world, w::Petal::lightning, origin);
  world->profile(source)->chain_damage = 100;
  world->profile(source)->chain_bounces = 3;
  world->step(.05);
  check(near(world->profile(first)->health, 99900) &&
            near(world->profile(second)->health, 99900),
        "Lightning applies equal full damage to each reached hostile mob");
  check(near(world->profile(last)->health, 100000) &&
            near(world->profile(ally)->health, 100000),
        "a hostile projectile consumes a bounce and allied mobs are excluded");
  check(world->profile(missile) && near(world->profile(missile)->health, 100) &&
            world->profile(missile)->status.shock_until == 0,
        "Lightning's projectile hop neither damages nor stuns the projectile");
  check(!world->profile(source), "one Lightning contact consumes its petal exactly once");
  const auto arcs = std::count_if(world->events().begin(), world->events().end(),
                                  [](const auto& event) { return event.type == "lightning-arc"; });
  check(arcs == 3, "one Lightning activation emits exactly its three native arcs");
}

void bone_armor_and_fang_applied_damage() {
  auto world = make_world();
  const auto point = center(*world) + core::Vec2{200, 0};
  const auto bone = contact_petal(*world, w::Petal::bone, point);
  world->profile(bone)->health = world->profile(bone)->max_health = 1000;
  world->profile(bone)->armor = 40;
  const auto rock = dummy(*world, point);
  world->profile(rock)->damage = 30;
  double remaining_health = 1000;
  double remaining_armor = 40;
  auto contact_round = [&] {
    for (int hit = 0; hit < 10; ++hit) {
      remaining_health -= std::max(0.0, 30 - remaining_armor);
      remaining_armor *= .5;
    }
  };
  contact_round();
  world->step(.05);
  check(world->profile(bone) && near(world->profile(bone)->health, remaining_health) &&
            near(world->profile(bone)->armor, remaining_armor),
        "Bone halves armor after every hit, including the completely blocked first hit");
  world->bodies().find(bone)->position = point;
  contact_round();
  world->step(.05);
  check(world->profile(bone) && near(world->profile(bone)->health, remaining_health) &&
            near(world->profile(bone)->armor, remaining_armor),
        "Bone's next contact uses the armor remaining from all previous hits");

  auto fang_world = make_world();
  auto* flower = fang_world->profile(player(*fang_world).body);
  flower->health = 100;
  flower->status.heal_reduction = .5;
  flower->status.heal_reduction_until = 10;
  const auto fang_point = center(*fang_world) + core::Vec2{200, 0};
  const auto fang = contact_petal(*fang_world, w::Petal::fang, fang_point);
  fang_world->profile(fang)->damage = 100;
  dummy(*fang_world, fang_point, 30);
  const double fraction = attr(w::Petal::fang, w::Rarity::common, "damage_healed");
  fang_world->step(.05);
  check(near(flower->health, 100 + 30 * fraction * .5),
        "Fang heals from applied damage including overkill and normal healing reduction");
}

void cotton_overflow_and_lotus_slot_order() {
  w::Loadout loadout{};
  loadout[0] = {w::Petal::cotton, w::Rarity::common};
  loadout[1] = {w::Petal::cotton, w::Rarity::common};
  auto world = make_world(loadout);
  const auto first = equipped(*world, 0);
  const auto second = equipped(*world, 1);
  world->profile(first)->health = 3;
  world->profile(second)->health = 4;
  const double before = world->profile(player(*world).body)->health;
  hostile_hit(*world, 10);
  world->step(.05);
  check(!world->profile(first) && !world->profile(second) &&
            near(world->profile(player(*world).body)->health, before - 3),
        "Cotton spends health left to right and carries overflow through to the flower");

  for (const bool lotus_first : {false, true}) {
    loadout = {};
    loadout[lotus_first ? 0 : 1] = {w::Petal::lotus, w::Rarity::common};
    loadout[lotus_first ? 1 : 0] = {w::Petal::cotton, w::Rarity::common};
    auto order = make_world(loadout);
    const auto cotton = equipped(*order, lotus_first ? 1 : 0);
    order->profile(cotton)->health = 100;
    auto& status = order->profile(player(*order).body)->status;
    status.poison_dps = 40;
    status.poison_until = order->elapsed() + 1;
    order->step(.1);
    const double lost = lotus_first ? 4 - .1 * attr(w::Petal::lotus, w::Rarity::common,
                                                   "poison_resistance") : 4;
    check(near(order->profile(cotton)->health, 100 - lost),
          "Cotton before Lotus absorbs raw poison; Lotus before Cotton negates poison first");
  }
}

double independent_poison(double dt, bool lotus) {
  w::Loadout loadout{};
  if (lotus) loadout[0] = {w::Petal::lotus, w::Rarity::common};
  auto world = make_world(loadout);
  auto* flower = world->profile(player(*world).body);
  const double before = flower->health;
  const double now = world->elapsed();
  const auto source = [&](std::uint32_t slot) { return core::EntityId{world->id(), slot, 1}; };
  flower->status.poison_effects = {
      {10, now + .2, source(10), core::LifeId(100), core::AccountId(1), w::Mob::none},
      {20, now + .1, source(11), core::LifeId(100), core::AccountId(1), w::Mob::none},
      {30, now + .2, source(12), core::LifeId(101), core::AccountId(2), w::Mob::none},
      {40, now + .2, source(13), {}, {}, w::Mob::spider},
      {15, now + .2, source(14), {}, {}, w::Mob::spider},
      {5, now + .2, source(15), {}, {}, w::Mob::bee}};
  for (double passed = 0; passed < .2 - 1e-9; passed += dt) world->step(dt);
  return before - flower->health;
}
void poison_groups_and_partial_expiry() {
  check(near(independent_poison(.1, false), 18) &&
            near(independent_poison(.05, false), 18),
        "poison adds different players/species while one player's or species' poison uses its strongest source");
  check(near(independent_poison(.1, true), 15.2) &&
            near(independent_poison(.05, true), 15.2),
        "independent poison groups share one finite Lotus budget per interval");

  auto world = make_world();
  const auto point = center(*world) + core::Vec2{200, 0};
  const auto pincer = contact_petal(*world, w::Petal::pincer, point);
  world->profile(pincer)->poison_on_hit = 20;
  world->profile(pincer)->poison_seconds = .15;
  const auto target = dummy(*world, point);
  world->step(.05);
  world->erase_entity(pincer);
  world->step(.1);
  world->step(.1);
  check(near(world->profile(target)->health, 99997),
        "Pincer poison survives source destruction and integrates the final partial interval");
}

void dandelion_healing_debuff_stacks_and_expiry() {
  auto world = make_world();
  const auto body = player(*world).body;
  const auto hit = [&](double seconds) {
    const auto seed = hostile_hit(*world, 1);
    auto* value = world->profile(seed);
    value->petal = w::Petal::dandelion;
    value->native_projectile_type = 1;
    value->heal_reduction_on_hit = .2;
    value->heal_reduction_seconds = seconds;
    world->step(.05);
  };
  hit(.2);
  check(near(world->profile(body)->status.heal_reduction, .2),
        "one native Dandelion hit applies its exported healing reduction");
  hit(.4);
  check(near(world->profile(body)->status.heal_reduction, .4),
        "independent Dandelion hits stack rather than replacing one strongest value");
  world->step(.2);
  check(near(world->profile(body)->status.heal_reduction, .2),
        "expiring one Dandelion hit preserves the other hit's remaining duration");
  world->step(.25);
  check(near(world->profile(body)->status.heal_reduction, 0),
        "the last Dandelion expiration restores normal healing");
  for (unsigned count = 0; count < 6; ++count) hit(30);
  check(near(world->profile(body)->status.heal_reduction, 1),
        "multiple Dandelion hits can stop healing without producing negative healing");
}

void live_buffs_and_health_growth() {
  auto world = make_world();
  const auto life = player(*world).life;
  const auto spawn = [&](w::Petal kind, w::Rarity rarity) {
    return world->spawn_petal_from_catalog(life, kind, rarity, center(*world), 65, 0);
  };
  spawn(w::Petal::magnet, w::Rarity::common);
  const auto magnet = spawn(w::Petal::magnet, w::Rarity::rare);
  spawn(w::Petal::poo, w::Rarity::common);
  const auto poo = spawn(w::Petal::poo, w::Rarity::rare);
  world->step(.05);
  check(near(world->player_stats(life).pickup_bonus,
             attr(w::Petal::magnet, w::Rarity::rare, "pick_up_range")) &&
            near(world->player_stats(life).aggro_multiplier,
                 1 - attr(w::Petal::poo, w::Rarity::rare, "mob_aggro_range")),
        "Magnet and Poo enable only their highest-rarity equipped copy");
  world->profile(magnet)->health = 0;
  world->profile(poo)->health = 0;
  world->step(.05);
  check(near(world->player_stats(life).pickup_bonus, 0) &&
            near(world->player_stats(life).aggro_multiplier, 1),
        "recharging Magnet and Poo stop contributing without enabling weaker copies");

  auto growth = make_world();
  auto* flower = growth->profile(player(*growth).body);
  flower->health = flower->max_health * .4;
  w::Loadout loadout{};
  loadout[0] = {w::Petal::cactus, w::Rarity::common};
  loadout[1] = {w::Petal::soil, w::Rarity::common};
  growth->enqueue_loadout(player(*growth).account, loadout);
  growth->step(.05);
  check(near(flower->health / flower->max_health, .4) &&
            growth->player_stats(player(*growth).life).speed_multiplier < 1,
        "Cactus/Soil growth preserves health percentage and Soil applies its documented speed penalty");
  growth->enqueue_loadout(player(*growth).account, {});
  growth->step(.05);
  check(near(flower->health / flower->max_health, .4),
        "Removing Cactus/Soil must preserve health percentage");

}

void root_selects_highest_equipped() {
  for (const bool reverse : {false, true}) {
    w::Loadout loadout{};
    loadout[reverse ? 2 : 0] = {w::Petal::root, w::Rarity::common};
    loadout[1] = {w::Petal::root, w::Rarity::unusual};
    loadout[reverse ? 0 : 2] = {w::Petal::root, w::Rarity::unusual};
    auto world = make_world(loadout);
    const std::size_t active_slot = reverse ? 0 : 1;
    const auto counters = [&] {
      return world->petal_slot_status(player(*world).life);
    };
    check(counters()[active_slot].counter == 0,
          "the selected Root exposes a visible zero before the first layer");
    for (int step = 0; step < 45; ++step) world->step(.05);
    auto* flower = world->profile(player(*world).body);
    const double armor = attr(w::Petal::root, w::Rarity::unusual, "flower_armor");
    check(near(flower->armor, armor),
          "Root uses only one highest-rarity slot regardless of slot order or duplicates");
    for (std::size_t slot = 0; slot < 3; ++slot) {
      check(slot == active_slot ? counters()[slot].counter == 1 : !counters()[slot].counter,
            "only the highest-rarity leftmost Root displays its current layer count");
    }
    const double health = flower->health;
    hostile_hit(*world, armor + 5);
    world->step(.05);
    check(near(flower->health, health - 5) && near(flower->armor, 0),
          "a physical hit uses and consumes one active Root layer");
    check(counters()[active_slot].counter == 0,
          "a physical hit immediately updates the visible Root counter to zero");
    hostile_hit(*world, armor + 5);
    world->step(.05);
    check(near(flower->health, health - 10 - armor),
          "an empty active Root does not fall back to charged lower or duplicate slots");
    for (unsigned step = 0; step < 22; ++step) world->step(1);
    check(counters()[active_slot].counter == 10,
          "the visible Root count stops at the exported ten-layer limit");
    world->enqueue_loadout(player(*world).account, {});
    world->step(.05);
    check(!counters()[active_slot].counter,
          "removing Root clears the native slot counter");
  }
}

void glass_contact_cooldown() {
  auto world = make_world();
  const auto point = center(*world) + core::Vec2{200, 0};
  const auto glass = contact_petal(*world, w::Petal::glass, point);
  world->profile(glass)->damage = 10;
  const auto target = dummy(*world, point);
  world->profile(target)->damage = 100;
  world->step(.05);
  for (unsigned i = 0; i < 18; ++i) {
    world->bodies().find(glass)->position = point;
    world->step(.05);
  }
  check(near(world->profile(target)->health, 99990) &&
            near(world->profile(glass)->health, 100),
        "Glass neither takes contact damage nor repeatedly hits the same target inside one second");
  world->bodies().find(glass)->position = point;
  world->step(.1);
  check(near(world->profile(target)->health, 99980),
        "Glass can hit that target again after its one-second cooldown");
}

void sandstorm_phases_through_petals() {
  auto world = make_world();
  const auto point = center(*world) + core::Vec2{200, 0};
  const auto petal = contact_petal(*world, w::Petal::basic, point);
  world->profile(petal)->health = world->profile(petal)->max_health = 1000;
  world->profile(petal)->damage = 20;
  const auto target = world->spawn_entity(w::EntityKind::mob, "Sandstorm fixture", point, 50, 1000);
  world->profile(target)->mob = w::Mob::sandstorm;
  world->profile(target)->damage = 10;
  world->step(.04);
  check(world->bodies().find(petal) && world->bodies().find(petal)->position == point &&
            near(world->profile(target)->health, 809) && near(world->profile(petal)->health, 900),
        "Sandstorm phases through petals while retaining damage in both directions");
}

void triangle_equipment_scaling() {
  for (const unsigned count : {1u, 3u}) {
    w::Loadout loadout{};
    for (unsigned i = 0; i < count; ++i)
      loadout[i] = {w::Petal::triangle, w::Rarity::common};
    loadout[4] = {w::Petal::triangle, w::Rarity::rare};
    auto world = make_world(loadout);
    const auto point = center(*world) + core::Vec2{200, 0};
    contact_petal(*world, w::Petal::triangle, point);
    const auto target = dummy(*world, point);
    world->step(.05);
    const double expected = attr(w::Petal::triangle, w::Rarity::common, "triangle_base_damage") +
        attr(w::Petal::triangle, w::Rarity::common, "triangle_bonus_damage") * (count - 1);
    check(near(world->profile(target)->health, 100000 - 10 * expected),
          "Triangle uses same-rarity equipped originals, excluding itself and other rarities");
  }
}

double web_damage(double dt) {
  auto world = make_world();
  const auto point = center(*world) + core::Vec2{500, 0};
  const auto target = dummy(*world, point);
  const auto ground = [&](core::AccountId account, core::LifeId life, double damage) {
    const auto id = world->spawn_entity(w::EntityKind::petal, "electric web", point, 100, 1,
                                         account, life);
    auto* value = world->profile(id);
    value->petal = w::Petal::electric_web;
    value->effect_radius = 100;
    value->damage = damage;
    value->lifetime = world->elapsed() + 2;
  };
  ground(core::AccountId(1), player(*world).life, 40);
  ground(core::AccountId(1), player(*world).life, 60);
  ground(core::AccountId(2), core::LifeId(101), 30);
  for (double passed = 0; passed < .2 - 1e-9; passed += dt) world->step(dt);
  return 100000 - world->profile(target)->health;
}
void electric_web_damage_rate() {
  check(near(web_damage(.1), 18) && near(web_damage(.05), 18),
        "Electric Web DPS is independent of step size; one owner's webs do not stack and different owners do");
}

void equipped_web_ground_lifecycle() {
  for (const auto kind : {w::Petal::web, w::Petal::electric_web}) {
    w::Loadout loadout{};
    loadout[0] = {kind, w::Rarity::ultra};
    auto world = make_world(loadout);
    const auto life = player(*world).life;
    const auto flower = player(*world).body;
    const auto original = equipped(*world, 0);
    const auto input = [&](std::uint32_t sequence, std::uint8_t flags) {
      world->enqueue_input(core::ConnectionId(1), life,
          {sequence, static_cast<std::uint8_t>(sim::input_baseline_bit | flags), 0, 0, 0, 1});
    };
    input(1, sim::input_attack_bit);
    core::EntityId shot;
    for (unsigned tick = 0; tick < 30 && !shot.valid(); ++tick) {
      world->step(.05);
      for (const auto& entity : world->visible_entities()) {
        if (entity.petal == kind && world->profile(entity.id)->web_flight) shot = entity.id;
      }
    }
    check(shot.valid() && shot == original && world->view(shot)->kind == w::EntityKind::petal,
          "Web launches the same native petal handle without allocating a missile entity");
    check(world->petal_states().front().reload_remaining == 0,
          "Web has not begun reloading while its original petal is flying");
    input(2, 0);
    core::EntityId ground;
    for (unsigned tick = 0; tick < 30 && !ground.valid(); ++tick) {
      world->step(.05);
      for (const auto& entity : world->visible_entities()) {
        if (entity.kind == w::EntityKind::petal && entity.petal == kind && entity.native_web)
          ground = entity.id;
      }
    }
    check(ground.valid() && !world->profile(shot),
          "a flying Web becomes a native ground Web instead of leaving its petal sprite");
    const auto* web = world->profile(ground);
    if (!web) continue;
    check(web->owner_life == life && web->owner == player(*world).account &&
              web->projectile_source == flower && !web->orbit,
          "a landed Web preserves its owner life and native flower source link");
    check(near(web->radius, attr(kind, w::Rarity::ultra, "radius")) &&
              near(web->radius, 200) && near(web->lifetime - world->elapsed(), 10),
          "Ultra Web has its exported 200-unit ground radius and ten-second lifetime");
    const auto projected = world->view(ground);
    check(projected && projected->native_web && projected->projectile_source == flower &&
              near(projected->radius, 200),
          "the real ground lifecycle projects the native Web component and radius");
    for (unsigned tick = 0; tick < 202; ++tick) world->step(.05);
    check(!world->profile(ground), "a landed Web expires after its ten-second duration");
  }
}

void web_radial_launch_break_and_slow_channels() {
  for (const auto flags : {sim::input_attack_bit, sim::input_defend_bit}) {
    w::Loadout loadout{};
    loadout[0] = {w::Petal::web, w::Rarity::ultra};
    auto world = make_world(loadout);
    const auto life = player(*world).life;
    const auto petal = equipped(*world, 0);
    // Let the exported half-second activation arm in the neutral stance.
    for (int tick = 0; tick < 12; ++tick) world->step(.05);
    auto* value = world->profile(petal);
    world->bodies().find(petal)->position = center(*world) + core::Vec2{65, 0};
    value->orbit_velocity = {0, .1};
    const auto launch_position = world->bodies().find(petal)->position;
    // Aim upward while the Web is to the right of its flower.
    world->enqueue_input(core::ConnectionId(1), life,
        {1, static_cast<std::uint8_t>(sim::input_baseline_bit | flags),
         1.5707963267948966, 0, 0, 1});
    world->step(.025);
    value = world->profile(petal);
    const double decay = std::pow(.992, 25);
    check(value && value->web_flight && !value->orbit &&
              near(value->velocity.x, 2200 * decay) && near(value->velocity.y, 100 * decay),
          "attack and defend launch Web radially and retain its tangential orbit velocity");
    check((world->bodies().find(petal)->position - launch_position -
           core::Vec2{2200, 100} * (.125 * (1 - decay))).length() < 1e-6,
          "Web flight uses the recorded native .992/ms damping and125ms travel kernel");
    check(world->petal_states().front().entity == petal &&
              world->petal_states().front().reload_remaining == 0,
          "the in-flight Web still occupies its equipped slot before reloading");
    const auto last_position = world->bodies().find(petal)->position;
    value->velocity = {10.5, 0};
    world->step(.025);
    core::EntityId ground;
    for (const auto& entity : world->visible_entities())
      if (entity.native_web) ground = entity.id;
    check(ground.valid() && !world->profile(petal) &&
              (world->bodies().find(ground)->position - last_position).length() < 1e-6,
          "Web settles at its preceding position when the damped speed falls below10");
    check(near(world->petal_states().front().reload_remaining,
               world->petal_states().front().reload_seconds) &&
              world->petal_states().front().reload_remaining > 0,
          "Web starts its full reload at landing");
  }
  {
    w::Loadout loadout{};
    loadout[0] = {w::Petal::web, w::Rarity::ultra};
    auto world = make_world(loadout);
    const auto petal = equipped(*world, 0);
    const auto position = world->bodies().find(petal)->position;
    world->profile(petal)->health = 0;
    world->step(.025);
    bool deployed = false;
    for (const auto& entity : world->visible_entities())
      deployed |= entity.native_web && (entity.position - position).length() < 1e-6;
    check(deployed && !world->profile(petal),
          "destroying an unlaunched Web also deploys its native ground web");
  }
  {
    w::Loadout loadout{};
    loadout[0] = {w::Petal::web, w::Rarity::ultra};
    auto world = make_world(loadout);
    const auto petal = equipped(*world, 0);
    const auto position = world->bodies().find(petal)->position;
    world->enqueue_loadout(player(*world).account, {});
    world->step(.025);
    bool deployed = false;
    for (const auto& entity : world->visible_entities())
      deployed |= entity.native_web && (entity.position - position).length() < 1e-6;
    check(deployed && world->petal_states().empty(),
          "unequipping Web deploys it at the old petal position without leaving an equipped slot");
  }
  auto world = make_world();
  const auto point = center(*world) + core::Vec2{1200, 0};
  const auto target = dummy(*world, point);
  auto* mob = world->profile(target);
  mob->rarity = w::Rarity::common;
  mob->status.slow_factor = .4;
  mob->status.slow_until = 100;
  const auto create_web = [&](w::Petal kind) {
    const auto id = world->spawn_entity(w::EntityKind::petal, "web contact fixture", point,
        200, 1, player(*world).account, player(*world).life);
    auto* web = world->profile(id);
    web->petal = kind;
    web->rarity = w::Rarity::ultra;
    web->native_web = true;
    web->effect_radius = 200;
    web->lifetime = world->elapsed() + 10;
    return id;
  };
  const auto first = create_web(w::Petal::web);
  const auto second = create_web(w::Petal::web);
  const auto electric = create_web(w::Petal::electric_web);
  for (const auto rarity : {w::Rarity::common, w::Rarity::unusual, w::Rarity::rare}) {
    mob->rarity = rarity;
    world->step(.025);
    const int gap = 6 - w::client_rarity(rarity);
    const double factor = std::pow(.7, std::pow(1.5, gap));
    check(near(mob->status.web_slow_factor, factor) &&
              near(mob->status.movement_scale(world->elapsed()), factor * .4),
          "recorded Ultra Web factors combine with other slow sources and do not stack webs");
  }
  world->erase_entity(first);
  world->erase_entity(second);
  world->erase_entity(electric);
  world->step(.025);
  check(near(mob->status.web_slow_factor, 1) &&
            near(mob->status.movement_scale(world->elapsed()), .4),
        "the next movement tick loses Web slowing immediately while other slow survives");
  const auto expiring = create_web(w::Petal::web);
  world->profile(expiring)->lifetime = world->elapsed() + .025;
  world->step(.025);
  check(!world->profile(expiring) && mob->status.web_slow_factor < 1,
        "the Web expiry frame completes its final slowed movement interval");
  world->step(.025);
  check(near(mob->status.web_slow_factor, 1),
        "the first movement frame after Web expiry has no residual slowing");
}
}  // namespace

int main() {
  candidate_wild_undead_beetles();
  claw_uses_current_target_health();
  claw_shared_and_indirect_damage();
  sewers_sponge_debt_and_release();
  sewers_totem_last_hit_and_independent_stacks();
  sewers_talisman_equipped_evasion();
  sewers_nazar_three_charges();
  sewers_bulb_exported_radius_and_activation();
  blood_stinger_charges_on_materialization();
  sewers_second_chance_and_sponge_swap();
  second_chance_ten_second_enable_gate();
  sequential_contacts();
  petal_health_scaled_contacts();
  mitigated_mob_armor();
  modern_rock_and_fly_balance();
  damaged_petal_projectile();
  native_hostile_missile_durability();
  native_missile_sweep_and_owner_controls();
  lightning_factions_and_projectile_bounces();
  battery_does_not_stop_moving_targets();
  bone_armor_and_fang_applied_damage();
  cotton_overflow_and_lotus_slot_order();
  poison_groups_and_partial_expiry();
  dandelion_healing_debuff_stacks_and_expiry();
  live_buffs_and_health_growth();
  root_selects_highest_equipped();
  glass_contact_cooldown();
  sandstorm_phases_through_petals();
  triangle_equipment_scaling();
  electric_web_damage_rate();
  equipped_web_ground_lifecycle();
  web_radial_launch_break_and_slow_channels();
  if (failures) return 1;
  std::cout << "Recorded combat interactions passed\n";
}
