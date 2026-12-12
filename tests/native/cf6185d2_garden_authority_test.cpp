#include "candidate_garden_authority.hpp"

#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
void expect(bool ok, std::string_view note) {
  if (!ok) throw std::runtime_error(std::string(note));
}
}

int main(int argc, char** argv) {
  using namespace florr;
  namespace w = florr::world;
  if (argc != 2) return 2;
  candidate_test::GardenAuthority authority(argv[1]);
  expect(!authority.player(), "must not spawn a player before entry");
  auto first = authority.join(core::ConnectionId(10));
  expect(authority.world().map().map_id() == "garden", "existing Garden map");
  expect(!authority.world().map().blocked(first.position, first.collision_radius), "real safe spawn");
  const auto wrong = sim::PlayerInput{1, sim::input_baseline_bit, 0, 100, 255, 1};
  expect(!authority.accept(core::ConnectionId(11), wrong), "unbound session cannot move");
  expect(authority.accept(core::ConnectionId(10), wrong), "valid normalized input reaches authority");
  auto moved = authority.player().value();
  expect(moved.position.x > first.position.x + 5 && moved.position.y == first.position.y,
         "authoritative Garden player moves from input");
  expect(authority.accept(core::ConnectionId(10), {2,sim::input_baseline_bit,0,0,255,1}), "stop");
  const auto stopped = authority.player().value();
  authority.leave(core::ConnectionId(10));
  expect(!authority.accept(core::ConnectionId(10), {3,sim::input_baseline_bit,0,100,255,1}),
         "closed socket cannot feed the world");
  const auto resumed = authority.join(core::ConnectionId(11));
  expect(stopped.life == resumed.life && stopped.id == resumed.id &&
         stopped.position == resumed.position, "same account rebinds without resetting position");
  const auto petals = authority.world().petal_states();
  expect(!petals.empty(), "actual loadout supplies live Basic petals");
  const auto petal = authority.world().view(petals.front().entity).value();
  const auto target=authority.world().spawn_mob(w::Mob::ladybug,petal.position,18,40);
  expect(target.valid(), "test mob spawns in the actual Garden");
  const auto health=authority.world().view(target)->health;
  authority.tick();
  const auto after=authority.world().view(target);
  expect(!after || after->health < health, "the existing combat engine applies a real contact hit");
  std::cout << "Garden authority: safe join, accepted input, real movement, contact damage and reconnect\n";
}
