#include "world/world_instance.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>

namespace w = florr::world;
namespace c = florr::core;
namespace s = florr::sim;

namespace {
constexpr std::size_t limit = 8;
struct Control { std::uint32_t seq{}; double angle{}, distance{}; unsigned flags{}; };
using Room = std::map<std::uint64_t, Control>;

// Only trusted loopback gateway sends this internal protocol. Do not print
// account tokens or load/save profiles. All ids last for this worker only.
void output(const w::WorldInstance& world, const Room& room) {
  std::set<c::EntityId> seen;
  std::cout << "{\"v\":1,\"tick\":" << world.tick() << ",\"players\":[";
  bool comma = false;
  std::vector<w::WorldEntityView> entities;
  std::vector<c::Vec2> active_centers;
  for (const auto& [id, control] : room) {
    (void)control;
    if (comma) std::cout << ',';
    comma = true;
    const auto* player = world.players().find_account(c::AccountId{id});
    const auto alive = player && player->phase == s::PlayerPhase::alive;
    const auto body = alive ? world.view(player->body) : std::nullopt;
    std::cout << "{\"id\":" << id << ",\"phase\":\""
              << (body ? "alive" : player && player->phase == s::PlayerPhase::dead ? "dead" : "joining") << '"';
    if (body) {
      active_centers.push_back(body->position);
      std::cout << ",\"x\":" << body->position.x << ",\"y\":" << body->position.y
                << ",\"hp\":" << body->health << ",\"maxHp\":" << body->max_health;
      for (auto& entity : world.entities_in_interest(body->position, 1000)) {
        if (entity.alive && seen.insert(entity.id).second && entities.size()<450)
          entities.emplace_back(std::move(entity));
      }
    }
    std::cout << '}';
  }
  std::cout << "],\"entities\":[";
  comma = false;
  for (const auto& e : entities) {
    if (comma) std::cout << ',';
    comma = true;
    std::cout << "{\"key\":\"" << e.id.slot << '-' << e.id.generation << "\",\"kind\":\""
              << w::entity_kind_name(e.kind) << "\",\"owner\":" << e.owner.value()
              << ",\"x\":" << e.position.x << ",\"y\":" << e.position.y << ",\"r\":" << e.radius
              << ",\"hp\":" << e.health << ",\"maxHp\":" << e.max_health
              << ",\"rank\":" << static_cast<unsigned>(e.rarity)
              << ",\"species\":" << static_cast<unsigned>(e.mob)
              << ",\"petal\":" << static_cast<unsigned>(e.petal) << '}';
  }
  std::cout << "],\"walls\":[";
  std::size_t walls{};
  for (const auto& shape : world.map().collision_shapes()) {
    if (shape.points.size()<3 || shape.points.size()>32 || walls>=96) continue;
    const auto in_view=std::any_of(active_centers.begin(),active_centers.end(),[&shape](auto pos){
      return shape.bounds.min_x<=pos.x+1250 && shape.bounds.max_x>=pos.x-1250 &&
             shape.bounds.min_y<=pos.y+1250 && shape.bounds.max_y>=pos.y-1250;
    });
    if (!in_view) continue;
    if (walls++) std::cout << ',';
    std::cout << '[';
    bool next=false;
    for (auto p : shape.points) {
      if (next) std::cout << ',';
      next=true;
      std::cout << p.x << ',' << p.y;
    }
    std::cout << ']';
  }
  std::cout << "]}\n" << std::flush;
}
bool end(std::istringstream& cmd) { cmd >> std::ws; return cmd.eof(); }
}

int main(int argc, char** argv) {
  if (argc!=3) { std::cerr << "Usage: m28_owned_authority COMPILED_GARDEN RUNTIME_CATALOG\n"; return 2; }
  try {
    auto catalog = std::make_shared<const w::WorldCatalog>(w::WorldCatalog::load(argv[2]));
    w::WorldInstance world(c::WorldInstanceId{1}, w::GardenMap::load(argv[1]), 116, std::move(catalog));
    world.set_ecology_budget(160);
    Room room;
    std::cout << "{\"ready\":true,\"v\":1}\n" << std::flush;
    std::string line;
    while (std::getline(std::cin, line)) {
      if (line.size()>128) return 3;
      std::istringstream cmd(line);
      std::string name; cmd >> name;
      if (name=="tick" && end(cmd)) {
        for (auto& [id, ctl] : room) {
          const auto* p=world.players().find_account(c::AccountId{id});
          if (p && p->phase == s::PlayerPhase::alive) {
            const auto flags=static_cast<std::uint8_t>(ctl.flags | s::input_baseline_bit);
            world.enqueue_input(c::ConnectionId{id}, p->life, {++ctl.seq, flags, ctl.angle, ctl.distance, 255, 1.0});
          }
        }
        world.step(.05);
        output(world, room);
        continue;
      }
      std::uint64_t id{}; cmd >> id;
      if (!cmd || !id || id>1000000000) continue;
      if (name=="join" && end(cmd) && room.size()<limit && !room.contains(id)) {
        world.enqueue_name(c::AccountId{id}, "Bloom_"+std::to_string(id));
        world.enqueue_join(c::AccountId{id}, c::ConnectionId{id});
        room.emplace(id,Control{});
      } else if (name=="leave" && end(cmd) && room.erase(id)) {
        world.enqueue_leave(c::ConnectionId{id}, s::LeaveKind::voluntary);
        world.enqueue_expire(c::AccountId{id});
      } else if (name=="respawn" && end(cmd) && room.contains(id)) {
        const auto* p=world.players().find_account(c::AccountId{id});
        if (p && p->phase==s::PlayerPhase::dead) world.enqueue_respawn(c::ConnectionId{id}, p->life);
      } else if (name=="input") {
        double angle{}, distance{}; unsigned flags{};
        if (cmd >> angle >> distance >> flags && end(cmd) && room.contains(id) &&
            std::isfinite(angle) && std::abs(angle)<=3.142 &&
            std::isfinite(distance) && distance>=0 && distance<=512 && flags<=3) {
          auto& ctl=room.at(id);
          ctl.angle=angle; ctl.distance=distance; ctl.flags=flags;
        }
      }
    }
  } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
