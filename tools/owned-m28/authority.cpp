#include "app/world_router.hpp"
#include "route_replay.hpp"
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
namespace a = florr::app;

namespace {
constexpr std::size_t limit = 8;
struct Control { std::uint32_t seq{}; double angle{}, distance{}; unsigned flags{}; const w::WorldInstance* submitted_to{}; };
using Room = std::map<std::uint64_t, Control>;

// Scope snapshots to the actual authoritative world. The HTTP supervisor
// returns a guest's own zone only; no remote state shares an entity index.
void zone(const w::WorldInstance& world, const a::WorldRouter& router,
          const Room& room, const std::vector<c::Vec2>& centers) {
  std::cout << "{\"map\":\"" << world.map().map_id() << "\",\"players\":[";
  std::set<c::EntityId> seen;
  std::vector<w::WorldEntityView> entities;
  bool comma=false;
  for (const auto& [id, control] : room) {
    (void)control;
    const c::AccountId account{id};
    if (router.world_for(account)!=&world) continue;
    if (comma) std::cout << ',';
    comma=true;
    const auto* player=world.players().find_account(account);
    const auto alive=player&&player->phase==s::PlayerPhase::alive;
    const auto body=alive?world.view(player->body):std::nullopt;
    std::cout << "{\"id\":" << id << ",\"phase\":\""
              << (body?"alive":player&&player->phase==s::PlayerPhase::dead?"dead":"joining") << '"';
    if (body) {
      std::cout << ",\"x\":" << body->position.x << ",\"y\":" << body->position.y
                << ",\"hp\":" << body->health << ",\"maxHp\":" << body->max_health;
      if (const auto* profile=world.profile(player->body);profile&&profile->charging_portal)
        std::cout << ",\"charging\":\"" << profile->charging_portal->map << '"';
      for (auto& entity:world.entities_in_interest(body->position,1000)) {
        if (entity.alive&&entities.size()<140&&seen.insert(entity.id).second)
          entities.emplace_back(std::move(entity));
      }
    }
    std::cout << '}';
  }
  std::cout << "],\"entities\":[";
  comma=false;
  for (const auto& e:entities) {
    if (comma) std::cout << ',';
    comma=true;
    std::cout << "{\"key\":\"" << e.id.world.value() << '-' << e.id.slot << '-' << e.id.generation
              << "\",\"kind\":\"" << w::entity_kind_name(e.kind) << "\",\"owner\":" << e.owner.value()
              << ",\"x\":" << e.position.x << ",\"y\":" << e.position.y << ",\"r\":" << e.radius
              << ",\"hp\":" << e.health << ",\"maxHp\":" << e.max_health
              << ",\"rank\":" << static_cast<unsigned>(e.rarity)
              << ",\"species\":" << static_cast<unsigned>(e.mob)
              << ",\"petal\":" << static_cast<unsigned>(e.petal) << '}';
  }
  std::cout << "],\"walls\":[";
  std::size_t walls{};
  for (const auto& shape:world.map().collision_shapes()) {
    if (shape.points.size()<3||shape.points.size()>32||walls>=48) continue;
    const auto in_view=std::any_of(centers.begin(),centers.end(),[&shape](auto pos){
      return shape.bounds.min_x<=pos.x+1250&&shape.bounds.max_x>=pos.x-1250&&
             shape.bounds.min_y<=pos.y+1250&&shape.bounds.max_y>=pos.y-1250;
    });
    if (!in_view) continue;
    if (walls++) std::cout << ',';
    std::cout << '[';
    bool next=false;
    for (auto p:shape.points) {
      if (next) std::cout << ',';
      next=true;
      std::cout << p.x << ',' << p.y;
    }
    std::cout << ']';
  }
  std::cout << "],\"portals\":[";
  comma=false;
  for (const auto& portal:world.map().warps()) {
    if (portal.kind!="warp"||!router.maps().contains(portal.map)) continue;
    if (comma) std::cout << ',';
    comma=true;
    std::cout << "{\"to\":\"" << portal.map << "\",\"x\":"
              << portal.position.x << ",\"y\":" << portal.position.y << '}';
  }
  std::cout << "]}";
}

void output(const a::WorldRouter& router, const Room& room, std::uint64_t ticks) {
  std::map<const w::WorldInstance*,std::vector<c::Vec2>> active;
  for (const auto& [id, control]:room) {
    (void)control;
    const c::AccountId account{id};
    const auto* world=router.world_for(account);
    auto& centers=active[world];
    const auto* p=world->players().find_account(account);
    if (p) if (const auto view=world->view(p->body);view&&view->alive) centers.push_back(view->position);
  }
  std::cout << "{\"v\":1,\"tick\":" << ticks << ",\"zones\":[";
  bool comma=false;
  for (const auto& [world, centers]:active) {
    if (comma) std::cout << ',';
    comma=true;
    zone(*world,router,room,centers);
  }
  std::cout << "]}\n" << std::flush;
}
bool end(std::istringstream& cmd) { cmd >> std::ws; return cmd.eof(); }
}

int main(int argc, char** argv) {
  const bool replay=argc==5&&std::string_view(argv[4])=="--verify-authored-routes";
  if (argc!=4&&!replay) { std::cerr << "Usage: m28_owned_authority COMPILED_GARDEN RUNTIME_CATALOG MAP_INDEX [--verify-authored-routes]\n"; return 2; }
  try {
    auto catalog=std::make_shared<const w::WorldCatalog>(w::WorldCatalog::load(argv[2]));
    w::WorldInstance garden(c::WorldInstanceId{1},w::GardenMap::load(argv[1]),116,catalog);
    garden.set_ecology_budget(160);
    a::WorldRouter router(garden,catalog);
    router.set_initializer([](auto& world){world.set_ecology_budget(std::max<std::size_t>(160,world.spawn_area_count()));});
    router.load_maps(argv[3]);
    if (replay) {m28_owned_test::authored_routes(router,garden);return 0;}
    Room room;
    std::vector<c::AccountId> after_leave;
    std::uint64_t ticks{};
    std::cout << "{\"ready\":true,\"v\":1}\n" << std::flush;
    std::string line;
    while (std::getline(std::cin,line)) {
      if (line.size()>128) return 3;
      std::istringstream cmd(line);
      std::string name; cmd >> name;
      if (name=="tick"&&end(cmd)) {
        for (auto& [id,ctl]:room) {
          auto* world=router.world_for(c::AccountId{id});
          if (ctl.submitted_to&&ctl.submitted_to!=world) ctl.angle=ctl.distance=ctl.flags=0;
          ctl.submitted_to=world;
          const auto* p=world->players().find_account(c::AccountId{id});
          if (p&&p->phase==s::PlayerPhase::alive) {
            const auto flags=static_cast<std::uint8_t>(ctl.flags|s::input_baseline_bit);
            world->enqueue_input(c::ConnectionId{id},p->life,{++ctl.seq,flags,ctl.angle,ctl.distance,255,1.0});
          }
        }
        router.step(.05,true);
        for (const auto& [id,ctl]:room) {
          (void)ctl;
          const c::AccountId account{id};
          // The in-process owner supplies full map snapshots, not incremental
          // versions. There is no partial/differential projection to await.
          router.confirm_projection(account,*router.world_for(account));
        }
        for (const auto account:after_leave) router.retire_persisted_account(account);
        after_leave.clear();
        output(router,room,++ticks);
        continue;
      }
      std::uint64_t id{};cmd >> id;
      if (!cmd||!id||id>1000000000) continue;
      const c::AccountId account{id};
      if (name=="join"&&end(cmd)&&room.size()<limit&&!room.contains(id)) {
        garden.enqueue_name(account,"Bloom_"+std::to_string(id));
        garden.enqueue_join(account,c::ConnectionId{id});
        room.emplace(id,Control{});
      } else if (name=="leave"&&end(cmd)&&room.erase(id)) {
        router.world_for(account)->enqueue_leave(c::ConnectionId{id},s::LeaveKind::voluntary);
        after_leave.push_back(account);
      } else if (name=="respawn"&&end(cmd)&&room.contains(id)) {
        auto* world=router.world_for(account);
        const auto* p=world->players().find_account(account);
        if (p&&p->phase==s::PlayerPhase::dead) world->enqueue_respawn(c::ConnectionId{id},p->life);
      } else if (name=="input") {
        double angle{},distance{};unsigned flags{};
        if (cmd>>angle>>distance>>flags&&end(cmd)&&room.contains(id)&&
            std::isfinite(angle)&&std::abs(angle)<=3.142&&
            std::isfinite(distance)&&distance>=0&&distance<=512&&flags<=3) {
          auto& ctl=room.at(id);
          ctl.angle=angle;ctl.distance=distance;ctl.flags=flags;
        }
      }
    }
  } catch (const std::exception& e){std::cerr << e.what() << '\n';return 1;}
}
