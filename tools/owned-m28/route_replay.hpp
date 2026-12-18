#pragma once

// Command-line-only proof: positions two synthetic guests on trusted authored
// geometry (not an HTTP operation); the ordinary engine must move the test
// player, charge the portal and transfer it. No production protocol involved.
#include "app/world_router.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <sstream>
#include <string_view>

namespace m28_owned_test {
namespace a = florr::app;
namespace c = florr::core;
namespace s = florr::sim;
namespace w = florr::world;

inline void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
inline void authored_routes(a::WorldRouter& router,w::WorldInstance& garden) {
  static constexpr c::AccountId traveller{1}, peer{2};
  static constexpr c::ConnectionId controller{1}, peer_controller{2};
  garden.enqueue_join(traveller,controller);
  garden.enqueue_join(peer,peer_controller);
  auto tick=[&]{
    router.step(.05,true);
    for(auto id:{traveller,peer})router.confirm_projection(id,*router.world_for(id));
  };
  auto actor=[&](c::AccountId id){
    auto* world=router.world_for(id);const auto* p=world->players().find_account(id);
    require(p&&p->phase==s::PlayerPhase::alive,"lost synthetic player");
    const auto view=world->view(p->body);require(view.has_value(),"missing synthetic body");return *view;
  };
  tick();
  const auto witness=actor(peer);
  std::uint32_t sequence{};
  auto input=[&](double angle,double distance){
    auto* world=router.world_for(traveller);const auto p=actor(traveller);
    require(world->enqueue_input(controller,p.life,{++sequence,s::input_baseline_bit,angle,distance,255,1}),
      "native input refused during portal traversal");
    tick();
  };
  auto place=[&](c::Vec2 point){
    auto* world=router.world_for(traveller);auto p=actor(traveller);
    require(!world->map().blocked(point,p.collision_radius),"blocked synthetic starting point");
    auto* body=world->bodies().find(p.id);require(body!=nullptr,"missing staged body");body->position=point;
    if(auto* profile=world->profile(p.id))profile->previous_position=point;
  };
  struct Leg{std::string_view from,to;};
  static constexpr Leg legs[]={{"garden","desert"},{"desert","garden"},{"garden","ocean"},
    {"ocean","jungle"},{"jungle","garden"},{"garden","sewers"},{"sewers","garden"},
    {"garden","ant_hell"},{"ant_hell","garden"},{"garden","factory"},{"factory","garden"}};
  for(const auto& leg:legs){
    auto* source=router.world_for(traveller);
    require(source->map().map_id()==leg.from,"wrong source world");
    const auto original=actor(traveller);
    const auto& warps=source->map().warps();
    const auto portal=std::find_if(warps.begin(),warps.end(),[&](const auto& p){
      return p.kind=="warp"&&p.map==leg.to;
    });
    require(portal!=warps.end(),"no authored warp to required world");
    bool approach=false;
    for(double r=100;r<=360&&!approach;r+=20)for(unsigned ray=0;ray<24;++ray){
      const double angle=ray*2*std::numbers::pi/24;
      const c::Vec2 d{r*std::cos(angle),r*std::sin(angle)};
      const auto p=portal->position+d;
      if(std::any_of(warps.begin(),warps.end(),[&](const auto& w){return w.kind=="warp"&&w.contains(p);}))continue;
      bool clear=true;
      for(unsigned i=0;i<=12;++i) clear&=!source->map().blocked(portal->position+d*(i/12.0),original.collision_radius);
      if(!clear)continue;
      place(p);approach=true;break;
    }
    require(approach,"no collision-clear approach to authored warp");
    input(0,0); // arm while safely outside the authentic trigger
    for(int i=0;i<65&&!portal->contains(actor(traveller).position);++i){
      const auto d=portal->position-actor(traveller).position;
      input(std::atan2(d.y,d.x),100);
    }
    require(portal->contains(actor(traveller).position),"ordinary movement never entered real warp");
    require(source->profile(actor(traveller).id)->charging_portal==&*portal,"actual warp never charged");
    for(int i=0;i<10;++i)input(0,0);
    require(router.world_for(traveller)==source,"warp incorrectly bypassed charge");
    for(int i=0;i<16&&router.world_for(traveller)==source;++i)input(0,0);
    const auto* destination=router.world_for(traveller);
    require(destination->map().map_id()==leg.to,"wrong warp destination");
    const auto arrived=actor(traveller);
    require(!source->bodies().find(original.id),"source body lingered");
    require(!destination->map().blocked(arrived.position,arrived.collision_radius),"arrived in a blocked cell");
    require(router.world_for(peer)==&garden&&actor(peer).id==witness.id,"unrelated guest changed world");
    require((actor(peer).position-witness.position).length()<1,"unrelated guest moved");
    std::cout << leg.from << " -> " << leg.to << " | moved, charged, arrived, peer stable\n";
  }
  // Isolate the wall from high-level mobs and combat impulses, which
  // are independent of a pure control-to-collision test. Use the dimensions
  // of a real authored Garden rectangle in a disposable empty physics scene.
  const auto& walls=garden.map().collision_shapes();
  const auto shape=std::find_if(walls.begin(),walls.end(),[](const auto& item){
    const auto b=item.bounds;
    return item.rectangle&&b.max_x-b.min_x>=70&&b.max_x-b.min_x<=400&&
      b.max_y-b.min_y>=120&&b.max_y-b.min_y<=400;
  });
  require(shape!=walls.end(),"no authored Garden rectangle for collision control");
  const auto width=shape->bounds.max_x-shape->bounds.min_x;
  const auto height=shape->bounds.max_y-shape->bounds.min_y;
  const auto middle=350+height*.5;
  std::ostringstream map;
  map << R"({"schema":"world.compiled-map/1","mapId":"wall_replay","source":{"sha256":"local"},)"
      << R"("grid":{"width":12,"height":12,"tileWidth":100},)"
      << R"("bounds":{"minX":0,"minY":0,"maxX":1200,"maxY":1200},)"
      << R"("playableRegion":{"minX":0,"minY":0,"maxX":1200,"maxY":1200},"spawn":[405,)" << middle
      << R"(],"collision":[[[500,350],[)" << 500+width << ",350],[" << 500+width << ',' << 350+height
      << "],[500," << 350+height
      << R"(]]],"spawnAreas":[],"checkpoints":[],"warps":[],"respawnAreas":[]})";
  w::WorldInstance collision(c::WorldInstanceId{99},w::GardenMap::load_from_text(map.str()));
  collision.enqueue_join(traveller,controller);
  collision.step(.05);
  const auto* local=collision.players().find_account(traveller);
  require(local&&local->phase==s::PlayerPhase::alive,"collision guest not spawned");
  const auto first=collision.view(local->body).value();
  const auto expected=collision.map().resolve_move(first.position,{400,0},first.collision_radius);
  require(expected.x>first.position.x+20&&expected.x<500,"wall coordinate control was not solid");
  for(std::uint32_t i=1;i<=28;++i){
    require(collision.enqueue_input(controller,first.life,{i,s::input_baseline_bit,0,140,255,1}),"wall input refused");
    collision.step(.05);
  }
  const auto after=collision.view(first.id).value();
  require(!collision.map().blocked(after.position,after.collision_radius)&&
          (after.position-expected).length()<1,"controlled player did not stop at isolated wall");
  std::cout << "Garden wall slice | stopped on correct side\n";
}
}
