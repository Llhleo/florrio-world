#include "app/candidate/cf6185d2_projection.hpp"
#include "wire/candidate/cf6185d2_scene.hpp"

#include <charconv>
#include <iomanip>
#include <iostream>
#include <string_view>

namespace {
double coordinate(std::string_view text) {
  double number{};
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
  if (error != std::errc{} || end != text.data() + text.size() || !std::isfinite(number) || number < 0 || number > 65536)
    throw std::invalid_argument("Invalid local map fixture coordinate");
  return number;
}
}

int main(int argc, char** argv) {
  try {
    using namespace florr;
    using namespace wire::candidate::cf6185d2;
    if (argc != 4 && argc != 7) throw std::invalid_argument("Expected local fixture map and coordinates, with at most one switch");
    const core::Vec2 point{coordinate(argv[2]), coordinate(argv[3])};
    world::WorldEntityView actor;
    actor.kind = world::EntityKind::player;
    actor.position = point;
    actor.name = "CfScene";
    actor.radius = 25;
    actor.health = actor.max_health = 100;
    FreshProfile profile{"cf-test-guest", "CfFixture"};
    profile.inventory[1190] = 7;
    profile.progress[141] = 37;
    // A deliberately synthetic view baseline. No server routes, accounts,
    // production stores, movement, spawn simulation, or warps participate.
    std::vector<Codec::Bytes> plain{
        guest_identity_packet(1, 1, "cf-test-guest"), fresh_guest_profile_packet(1, 2, profile),
        empty_snapshot_packet(1, 1, 1),
        WorldProjection(1, 2, 2).region(fixture_region, argv[1]).view(fixture_view, 0, point, 1, true).packet(),
        WorldProjection(1, 3, 5).entity(fixture_player, fixture_region, actor).view(fixture_view, fixture_player, point).packet(),
    };
    if (argc == 7) {
      actor.position = {coordinate(argv[5]),coordinate(argv[6])};
      const auto next_region = fixture_region + 32768, next_player = fixture_player + 32768;
      plain.push_back(WorldProjection(1,4,5).erase(fixture_player).erase(fixture_region)
        .region(next_region,argv[4]).entity(next_player,next_region,actor)
        .view(fixture_view,next_player,actor.position).packet());
    }
    Codec codec;
    for (const auto& packet : plain) {
      for (const auto byte : codec.encode_server(packet))
        std::cout << std::hex << std::setfill('0') << std::setw(2) << unsigned(byte);
      std::cout << '\n';
    }
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
