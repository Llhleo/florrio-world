#include "app/candidate/cf6185d2_mechanics.hpp"
#include "world/world_instance.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace core = florr::core;
namespace w = florr::world;
namespace {
int failures{};
void check(bool ok, const std::string& label) {
  if (!ok) { ++failures; std::cerr << "FAIL " << label << '\n'; }
}
const core::AccountId first{1}, second{2};
const auto catalog = std::make_shared<const w::WorldCatalog>(w::WorldCatalog::load(
    std::string(WORLD_SOURCE_ROOT) + "/data/catalog/catalog.json"));

std::unique_ptr<w::WorldInstance> arena(w::Loadout equipment = {}, unsigned level = 20,
                                        bool hel = false, w::Loadout other = {}) {
  static const auto garden = std::make_shared<const w::GardenMap>(w::GardenMap::load(
      std::string(WORLD_SOURCE_ROOT) + "/data/maps/garden.compiled.json"));
  static const auto underworld = std::make_shared<const w::GardenMap>(w::GardenMap::load(
      std::string(WORLD_SOURCE_ROOT) + "/data/maps/world/hel.compiled.json"));
  auto world = std::make_unique<w::WorldInstance>(core::WorldInstanceId(1),
                                                  hel ? underworld : garden, 42, catalog);
  for (const auto id : {first, second}) {
    world->enqueue_join(id, core::ConnectionId(id == first ? 1 : 2));
    world->enqueue_level(id, id == first ? 60 : level);
  }
  world->enqueue_fixture("empty");
  world->step(0.05);
  for (auto id : {first, second}) {
    auto body = world->players().find_account(id)->body;
    world->bodies().find(body)->position = world->spawn_point() +
        core::Vec2{id == first ? -240.0 : 240.0, 0};
    world->profile(body)->status.invulnerable_until = 0;
    world->profile(body)->status.spawn_protected_until = 0;
  }
  world->enqueue_loadout(first, equipment);
  world->enqueue_loadout(second, other);
  world->step(0.05);
  return world;
}

w::Loadout corrupt(w::Rarity rarity = w::Rarity::super, unsigned slot = 0) {
  w::Loadout result{};
  result[slot] = {w::Petal::corruption, rarity};
  return result;
}
int hits(const w::WorldInstance& world, core::EntityId source, core::EntityId target) {
  return static_cast<int>(std::ranges::count_if(world.events(), [&](const auto& event) {
    return event.type == "health-change" && event.attacker == source &&
           event.entity == target && event.value < 0;
  }));
}
auto pet(w::WorldInstance& world, core::AccountId account, core::Vec2 point, double damage) {
  const auto id = world.spawn_mob(w::Mob::ant_soldier, point, 20, 100);
  auto* value = world.profile(id);
  value->owner = account;
  value->owner_life = world.players().find_account(account)->life;
  value->damage = damage;
  value->armor = 0;
  value->status.shock_until = world.elapsed() + 10;
  return id;
}
void flower_case(const std::string& label, bool expected, w::Loadout equipment,
                 unsigned level = 20, bool hel = false, bool protected_spawn = false,
                 w::Loadout other = {}) {
  auto world = arena(equipment, level, hel, other);
  const auto a = world->players().find_account(first)->body;
  const auto b = world->players().find_account(second)->body;
  if (protected_spawn) world->profile(b)->status.spawn_protected_until = world->elapsed() + 5;
  world->bodies().find(a)->position = world->bodies().find(b)->position = world->spawn_point();
  world->step(0.05);
  check(hits(*world, a, b) == int(expected) && hits(*world, b, a) == int(expected), label);
}
void owned_contacts() {
  for (int variant : {0,1,2}) {
    auto world = arena(variant == 1 ? corrupt() : w::Loadout{}, 20, variant == 2);
    const auto a = world->players().find_account(first)->body;
    const auto b = world->players().find_account(second)->body;
    const auto point = world->spawn_point();
    auto x = pet(*world, first, point, 15);
    auto y = pet(*world, second, point, 7);
    world->step(0.05);
    const bool enemy = variant != 0;
    check(hits(*world, x, y) == int(enemy) && hits(*world, y, x) == int(enemy) &&
              world->profile(x)->health == (enemy ? 93 : 100) &&
              world->profile(y)->health == (enemy ? 85 : 100),
          "opposing summons trade once; friendly summons never trade " + std::to_string(variant));
    check(((world->bodies().find(x)->position - world->bodies().find(y)->position).length() > 1)
              == enemy, "summon collision follows allegiance " + std::to_string(variant));
    world->bodies().find(x)->position = world->bodies().find(a)->position;
    world->bodies().find(y)->position = world->bodies().find(b)->position;
    world->step(0.05);
    check(!hits(*world, x, a) && !hits(*world, y, b) && !hits(*world, a, x) && !hits(*world, b, y),
          "owner immune to own summons");
    world->bodies().find(x)->position = world->bodies().find(b)->position;
    world->bodies().find(y)->position = world->bodies().find(a)->position;
    world->step(0.05);
    check(hits(*world, x, b) == int(enemy) && hits(*world, b, x) == int(enemy) &&
              hits(*world, a, y) == int(enemy) && hits(*world, y, a) == int(enemy),
          "summon vs opposing flower trades once " + std::to_string(variant));
  }
}
void eggs_and_digger() {
  for (const auto kind : {w::Petal::ant_egg, w::Petal::beetle_egg}) {
    auto equipment = corrupt();
    if (kind == w::Petal::ant_egg) equipment[0] = {w::Petal::relic, w::Rarity::ultra};
    auto world = arena(equipment);
    const auto life = world->players().find_account(first)->life;
    auto egg = world->spawn_petal_from_catalog(life, kind, w::Rarity::ultra,
                                                world->spawn_point(), 65, 0);
    world->profile(egg)->health = 0;
    world->step(0.05);
    auto expected = kind == w::Petal::ant_egg ? w::Mob::termite_soldier : w::Mob::beetle_hel;
    bool found = false;
    for (const auto& entity : world->visible_entities()) {
      auto* p = world->profile(entity.id);
      if (!p || p->kind != w::EntityKind::mob || p->owner != first || p->petal != kind) continue;
      found = true;
      check(p->mob == expected, "egg selects converted species " + std::string(w::mob_sid(expected)));
      const auto& stats = catalog->petal(kind).rarities[w::Rarity::ultra]->attributes;
      check(p->damage == stats.at("mob_damage") && p->max_health == stats.at("mob_health"),
            "converted egg uses egg health and damage, not wild values");
      check(entity.radius == (kind == w::Petal::ant_egg ? 40 : 80) &&
                entity.collision_radius == entity.radius, "compact, matched display and hit radii");
    }
    check(found, "egg hatches");
  }
  for (bool hostile : {false, true}) {
    auto world = arena(hostile ? corrupt() : w::Loadout{});
    auto point = world->spawn_point();
    auto ally = pet(*world, first, point, 15);
    auto digger = world->spawn_mob(w::Mob::digger, point, 20, 100);
    world->profile(digger)->status.shock_until = world->elapsed() + 3;
    world->profile(digger)->damage = 7;
    world->step(0.05);
    check(hits(*world, ally, digger) == int(hostile) && hits(*world, digger, ally) == int(hostile),
          "only a corrupted owner fights Digger");
  }
}
void protected_structures_and_aura() {
  for (const auto kind : {w::Mob::termite_mound, w::Mob::assembler}) {
    auto world = arena();
    const auto point = world->spawn_point();
    auto helper = pet(*world, first, point, 13);
    auto structure = world->spawn_mob(kind, point, 30, 100);
    auto* building = world->profile(structure);
    building->damage = 10;
    building->armor = 0;
    building->status.shock_until = world->elapsed() + 3;
    world->step(0.05);
    check(!hits(*world, helper, structure) && !hits(*world, structure, helper),
          "summons ignore structures " + std::string(w::mob_sid(kind)));
  }
  auto world = arena(corrupt(w::Rarity::eternal));
  auto other = world->players().find_account(second)->body;
  check(world->view(other)->appearance_flags & 512u, "nearby flower receives Eternal aura");
  world->bodies().find(other)->position = world->spawn_point() + core::Vec2{900,0};
  world->step(0.05);
  check(!(world->view(other)->appearance_flags & 512u), "aura clears outside range");
}

void connection() {
  w::Loadout wearer{};
  wearer[0] = {w::Petal::relic, w::Rarity::ultra};
  auto control = arena();
  const auto base = control->profile(control->players().find_account(first)->body)->max_health;
  for (int variant : {0,1,2}) {
    auto ally = variant ? wearer : w::Loadout{};
    if (variant == 2) ally[1] = {w::Petal::corruption, w::Rarity::super};
    auto world = arena(wearer,20,false,ally);
    auto a = world->players().find_account(first)->body;
    auto b = world->players().find_account(second)->body;
    auto pct = catalog->petal(w::Petal::relic).rarities[w::Rarity::ultra]->attributes.at(
        "flower_health_perc");
    check(std::abs(world->profile(a)->max_health - base*(1+pct)) < .001,
          "Relic applies its percentage to actual health");
    auto point = world->bodies().find(a)->position;
    auto villain = world->spawn_mob(w::Mob::ant_worker, point, 10, 2000);
    world->profile(villain)->damage = 40;
    world->profile(villain)->status.shock_until = world->elapsed() + 3;
    auto termite = world->spawn_mob(w::Mob::termite_soldier, point + core::Vec2{0,200},20,100);
    auto* pal = world->profile(termite);
    pal->owner = first;
    pal->owner_life = world->players().find_account(first)->life;
    pal->armor = 0;
    pal->status.shock_until = world->elapsed() + 3;
    auto wild = world->spawn_mob(w::Mob::termite_worker, point + core::Vec2{0,300},20,100);
    world->profile(wild)->status.shock_until = world->elapsed() + 3;
    world->step(0.05);
    check(hits(*world, villain, a) == 1 && hits(*world, villain, termite) == 1 &&
          hits(*world, villain, b) == (variant == 1 ? 1 : 0) && !hits(*world, villain, wild),
          "Relic does not share with enemies, wild termites or unrelated flowers");
    check(std::abs((100 - world->profile(termite)->health) -
                   40.0 / (variant == 1 ? 3 : 2)) < .001,
          "connection splits once, not recursively");
  }
}
// A real Rose is equipped, charged and consumed by an injured flower. The
// second player is outside Rose's search radius but inside the Relic radius.
void relic_healing() {
  enum class Case { linked, legacy, hostile, reserve, not_wearing, far, cap, debuff, third, aura };
  for (auto variant : {Case::linked, Case::legacy, Case::hostile, Case::reserve,
                       Case::not_wearing, Case::far, Case::cap, Case::debuff, Case::third,
                       Case::aura}) {
    w::Loadout gear{}, other{};
    gear[0] = {w::Petal::rose, w::Rarity::common};
    if (variant != Case::not_wearing)
      gear[1] = {w::Petal::relic, variant == Case::aura ? w::Rarity::eternal : w::Rarity::ultra};
    if (variant != Case::aura)
      other[variant == Case::reserve ? 10 : 0] = {w::Petal::relic, w::Rarity::ultra};
    auto world = arena(gear, 20, variant == Case::hostile, other);
    if (variant != Case::legacy)
      world->set_combat_rules(florr::app::candidate::cf6185d2::local_mechanic_rules(
          world->combat_rules()));
    const auto a = world->players().find_account(first)->body;
    const auto b = world->players().find_account(second)->body;
    if (variant == Case::far)
      world->bodies().find(b)->position = world->bodies().find(a)->position + core::Vec2{3000, 0};
    core::EntityId c{};
    if (variant == Case::third) {
      const core::AccountId third{3};
      world->enqueue_join(third, core::ConnectionId(3));
      world->enqueue_loadout(third, other);
      world->step(.05);
      c = world->players().find_account(third)->body;
      world->bodies().find(c)->position = world->bodies().find(a)->position + core::Vec2{0, 480};
    }
    if (variant == Case::debuff) {
      auto& status = world->profile(b)->status;
      status.healing_debuffs.emplace_back(.5, world->elapsed() + 20);
      status.refresh_healing_debuffs(world->elapsed());
    }
    world->profile(a)->health -= 40;
    world->profile(b)->health -= variant == Case::cap ? 1 : 40;
    if (c.valid()) world->profile(c)->health -= 40;
    const auto start_a = world->profile(a)->health, start_b = world->profile(b)->health;
    const auto start_c = c.valid() ? world->profile(c)->health : 0;
    for (int tick = 0; tick < 150 && world->profile(a)->health == start_a; ++tick) world->step(.05);
    const auto heal = catalog->petal(w::Petal::rose).rarities[w::Rarity::common]->heal.value();
    const int count = c.valid() ? 3 :
        (variant == Case::linked || variant == Case::cap || variant == Case::debuff ? 2 : 1);
    const auto expected_b = variant == Case::cap ? 1 :
        (count > 1 ? (heal / count) * (variant == Case::debuff ? .5 : 1) : 0);
    check(std::abs((world->profile(a)->health - start_a) - heal / count) < 1e-8,
          "Rose settles once on original wearer; case " + std::to_string(int(variant)));
    check(std::abs((world->profile(b)->health - start_b) - expected_b) < 1e-8,
          "Relic respects allegiance, distance, equipment, cap, debuff, legacy and aura; case " +
          std::to_string(int(variant)));
    if (c.valid()) check(std::abs((world->profile(c)->health - start_c) - heal / 3) < 1e-8,
                         "third wearer receives the remaining installment exactly once");
  }
}

void corruption_lifecycle() {
  for (const auto rank : {w::Rarity::ultra, w::Rarity::super}) {
    auto gear = corrupt(rank);
    gear[1] = {w::Petal::basic, w::Rarity::common};
    gear[10] = {w::Petal::corruption, w::Rarity::ultra};
    auto world = arena(gear);
    auto life = world->players().find_account(first)->life;
    auto changed = gear;
    std::swap(changed[0], changed[1]);
    world->enqueue_loadout(first, changed);
    world->step(.05);
    check(*world->loadout(first) == gear, "cannot replace or hide active Corruption while alive");
    changed = gear;
    changed[1] = {};
    world->enqueue_loadout(first, changed);
    world->step(.05);
    check(*world->loadout(first) == changed, "unrelated slots remain editable");
    world->enqueue_kill(life);
    world->step(.05);
    changed[0] = {};
    check(*world->loadout(first) == changed, "death frees active slot without touching reserve");
    world->enqueue_respawn(core::ConnectionId(1), life);
    world->step(.05);
    const auto* current = world->players().find_account(first);
    check(current && current->life != life && !(world->view(current->body)->appearance_flags & 512u),
          "fresh life is not stuck corrupted");
  }
}
}  // namespace

int main() {
  try {
    flower_case("normal allies", false, {});
    flower_case("backup Corruption is inert", false, corrupt(w::Rarity::super,10));
    flower_case("Lv19 is neutral", false, corrupt(), 19);
    flower_case("Lv20 is an enemy", true, corrupt());
    flower_case("two corrupt flowers are enemies", true, corrupt(), 20, false, false, corrupt());
    flower_case("protected spawn is neutral", false, corrupt(), 20, false, true);
    flower_case("Hel PvP without Corruption", true, {}, 20, true);
    owned_contacts();
    eggs_and_digger();
    protected_structures_and_aura();
    connection();
    relic_healing();
    corruption_lifecycle();
  } catch (const std::exception& error) {
    std::cerr << "EXCEPTION " << error.what() << '\n'; return 2;
  }
  if (!failures) std::cout << "allegiance OK\n";
  return failures != 0;
}
