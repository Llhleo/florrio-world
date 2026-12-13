#include "candidate_garden_authority.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace florr;
using world::Petal;
using world::Rarity;

int failures = 0;
void check(bool condition, const char* message) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << message << '\n';
  }
}

constexpr core::ConnectionId controller(10);
constexpr core::AccountId account(1);
struct Case {
  candidate_test::GardenAuthority game;
  world::WorldInstance& map;
  world::WorldEntityView actor;
  unsigned sequence{};
  Case(const char* root, const world::Loadout& row)
      : game(root), map(game.world()) {
    map.enqueue_loadout(account, row);
    actor = game.join(controller);
    steps(18);
  }
  void steps(unsigned n) { while (n--) game.tick(); }
  void send(std::uint8_t bits, double angle = 0, double distance = 0) {
    if (!game.queue(controller, {++sequence, bits, angle, distance, 255, 1}))
      throw std::runtime_error("Rejected fixture input");
  }
  core::EntityId equipped(unsigned index) const {
    for (const auto& state : map.petal_states()) {
      if (state.owner_life == actor.life && state.loadout_slot == index) return state.entity;
    }
    throw std::runtime_error("Missing test slot");
  }
  std::size_t pops() const {
    return std::ranges::count_if(map.events(), [&](const auto& e) {
      return e.type == "petal-propel" && e.life == actor.life;
    });
  }
  core::Vec2 position() const { return game.player()->position; }
};

void short_press(const char* root) {
  world::Loadout row{};
  row[0] = {Petal::bubble, Rarity::ultra};
  Case c(root, row);
  const auto previous = c.position();
  const auto bubble = c.equipped(0);
  const auto direction = core::normalized_or(previous - c.map.view(bubble)->position, {}, 1e-9);
  c.send(sim::input_defend_bit, 0, 100);
  c.send(0);
  c.steps(1);
  const auto travel = c.position() - previous;
  check(c.pops() == 1 && !c.map.view(bubble), "a down-up pair inside one frame must pop Bubble once");
  check((travel - direction * (1400 * .125 * (1 - std::pow(.992, 50)))).length() < .001,
        "tap uses the displayed Bubble's previous position, not the stale movement sample");
  check(!c.game.player()->defend && !c.game.player()->attack,
        "a short Bubble press must not stick the flower in defense");
  c.steps(17);
  check(c.pops() == 1 && c.equipped(0).valid(), "a released tap must not repeat after reload");
  check(!c.game.queue(controller, {1, sim::input_defend_bit, 0, 0, 255, 1}),
        "replayed tap was accepted");
  c.send(0);
  c.steps(1);
  check(c.pops() == 1, "a rejected input must not trigger a second pop");
}

void edge_lifetime(const char* root) {
  world::Loadout row{};
  row[0] = {Petal::bubble, Rarity::eternal};
  Case c(root, row);
  c.send(sim::input_attack_bit);
  c.steps(1);
  check(c.pops() == 0, "attack must not activate Bubble");
  c.send(sim::input_defend_bit);
  c.send(0);
  c.send(sim::input_defend_bit);
  c.send(0);
  c.steps(1);
  check(c.pops() == 1, "double tap inside one tick must pop once");
  c.send(sim::input_defend_bit);
  c.send(0);
  c.steps(2);
  check(c.pops() == 1, "tap during activation must not trigger later");
  c.send(sim::input_defend_bit);
  c.steps(1);
  check(c.pops() == 2, "the next valid press must still work");
  c.steps(1);
  c.send(sim::input_defend_bit);
  c.send(0);
  c.steps(1);
  check(c.pops() == 2, "a held packet followed by release is not a fresh edge");
  check(c.map.enqueue_input(controller, core::LifeId(123456),
                            {++c.sequence, sim::input_defend_bit, 0, 100, 255, 1}),
        "could not stage stale test input");
  c.send(0);
  c.steps(1);
  check(c.pops() == 2, "a stale life's tap must not leak into the next accepted sample");

  auto rules = c.map.combat_rules();
  rules.bubble_controls = false;
  c.map.set_combat_rules(rules);
  c.send(sim::input_defend_bit);
  c.send(0);
  c.steps(1);
  check(c.pops() == 2, "legacy controls must not respond to new tap behavior");
  c.send(sim::input_defend_bit);
  c.steps(3);
  check(c.pops() == 3, "legacy Eternal hold timing changed");
  c.steps(1);
  check(c.pops() == 4, "legacy Eternal should activate on the third tick");
}

void hold_intervals(const char* root) {
  constexpr std::array intervals{54, 47, 40, 33, 26, 19, 12, 7, 2};
  for (unsigned i = 0; i < intervals.size(); ++i) {
    world::Loadout row{};
    row[0] = {Petal::bubble, *world::rarity_from_client(i)};
    Case c(root, row);
    c.send(sim::input_defend_bit);
    c.steps(1);
    check(c.pops() == 1, "an armed Bubble must pop immediately on defense");
    c.steps(intervals[i] - 1);
    check(c.pops() == 1, "do not cut the reload or activation delay short");
    c.steps(1);
    if (c.pops() != 2) {
      std::cerr << "Bubble tier " << i << " expected repeat tick " << intervals[i] << '\n';
      check(false, "held defense must honor reload plus activation without an extra tick");
    }
  }
}

void moon_and_opposition(const char* root) {
  world::Loadout row{};
  row[0] = {Petal::bubble, Rarity::mythic};
  row[1] = {Petal::moon, Rarity::common};
  Case c(root, row);
  const auto start = c.position();
  const auto moon = c.equipped(1);
  c.map.bodies().find(moon)->position = start + core::Vec2{230, 0};
  c.map.bodies().find(c.equipped(0))->position = start + core::Vec2{230, 65};
  c.send(sim::input_defend_bit);
  c.steps(1);
  const auto recoil = c.map.profile(moon)->knockback;
  check(std::abs(recoil.x) < .001 && recoil.y < -900,
        "a Bubble orbiting a separated Moon must push opposite the Moon-relative offset");
  check((c.map.profile(c.actor.id)->knockback - recoil).length() < .001,
        "the Moon and flower receive the same summed recoil");

  row[1] = row[0];
  Case pair(root, row);
  const auto origin = pair.position();
  pair.send(sim::input_defend_bit);
  pair.steps(1);
  check(pair.pops() == 2 && (pair.position() - origin).length() < .001,
        "two ordinary opposite Bubbles still cancel and both reload");

  row[2] = {Petal::basic, Rarity::common};
  row[3] = row[2];
  Case adjacent(root, row);
  const auto before = adjacent.position();
  adjacent.send(sim::input_defend_bit);
  adjacent.steps(1);
  check(adjacent.pops() == 2 && (adjacent.position() - before).length() > 75,
        "two neighboring Bubbles must still stack");
}
}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) return 2;
  short_press(argv[1]);
  edge_lifetime(argv[1]);
  hold_intervals(argv[1]);
  moon_and_opposition(argv[1]);
  return failures != 0;
}
