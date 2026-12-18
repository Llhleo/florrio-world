#include "app/candidate/cf6185d2_mechanics.hpp"
#include "app/world_router.hpp"
#include "world/world_instance.hpp"

#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
namespace w=florr::world;
namespace app=florr::app;
namespace core=florr::core;
namespace sim=florr::sim;
namespace cf=app::candidate::cf6185d2;
const core::AccountId owner(1),teammate(2),unrelated(3);
const core::ConnectionId socket(11),reconnect(12);
constexpr double dt=.05;
constexpr auto rank=w::Rarity::common;
namespace fs=std::filesystem;
void check(bool ok,const std::string& why){if(!ok)throw std::runtime_error(why);}
bool near(double x,double y){return std::abs(x-y)<1e-8;}

auto scene(const std::string& id,const fs::path& root,bool m28,core::WorldInstanceId instance=core::WorldInstanceId(1)){
  auto game=std::make_unique<w::WorldInstance>(instance,w::GardenMap::load(root/"data/maps/world"/(id+".compiled.json")),
      42,std::make_shared<const w::WorldCatalog>(w::WorldCatalog::load(root/"data/catalog/catalog.json")));
  if(m28) game->set_combat_rules(cf::local_mechanic_rules(game->combat_rules()));
  // Finish the empty ecology fixture before placing any real players.
  game->enqueue_fixture("empty");game->step(dt);
  return game;
}
w::Loadout gear(w::Petal kind,bool relic=false){
  w::Loadout r{};r[0]={kind,rank};
  r[1]=relic?w::LoadoutPetal{w::Petal::relic,w::Rarity::ultra}:w::LoadoutPetal{w::Petal::basic,rank};
  return r;
}
const sim::PlayerRecord& player(const w::WorldInstance& map,core::AccountId account=owner){
  return *map.players().find_account(account);
}
core::EntityId petal(const w::WorldInstance& map,w::Petal kind,core::LifeId life={}){
  if(!life.valid())life=player(map).life;
  for(const auto& slot:map.petal_states())
    if(slot.owner_life==life&&slot.kind==kind) return slot.entity;
  return {};
}
void input(w::WorldInstance& map,core::ConnectionId conn,unsigned seq,bool defend){
  check(map.enqueue_input(conn,player(map).life,{seq,static_cast<std::uint8_t>(defend?sim::input_defend_bit:0),
      0,0,255,1}),"real defense/neutral input was rejected");
}
double health(const w::WorldInstance& map,core::AccountId a=owner){return map.profile(player(map,a).body)->health;}
void wound(w::WorldInstance& map,core::AccountId a=owner,double amount=10){
  map.profile(player(map,a).body)->health=amount;
}
double rate(const w::WorldInstance& map,w::Petal kind){
  return map.catalog()->petal(kind).rarities[rank]->attributes.at("heal_per_second")*
     map.player_stats(player(map).life).heal_multiplier;
}
void warm(w::WorldInstance& map,w::Petal kind,std::string label,double hp=10){
  // Do not use a fake timer; wait for actual native slot materialization.
  check(!petal(map,kind).valid(),label+": active before first full charge");
  const auto from=map.elapsed();
  const double full=map.catalog()->petal(kind).rarities[rank]->reload_seconds.value()*
    map.player_stats(player(map).life).reload_multiplier;
  for(unsigned i=0;i<250&&!petal(map,kind).valid();++i){
    map.step(dt);check(near(health(map),hp),label+": granted pre-charge healing");
  }
  check(petal(map,kind).valid(),label+": never completed charge");
  check(map.elapsed()-from >= full-dt-1e-8,label+": materialized before the quoted full charge");
  map.step(dt);
  check(near(health(map),hp+rate(map,kind)*dt),label+": first ready tick did not heal exactly once");
}
void lifecycle(const fs::path& root){
  for(auto kind:{w::Petal::leaf,w::Petal::yucca,w::Petal::starfish}){
    const std::string name(w::petal_sid(kind));
    auto map=scene("garden",root,true);
    map->enqueue_loadout(owner,gear(kind));map->enqueue_join(owner,socket);map->step(dt);
    const auto initial=player(*map);
    const auto basic=petal(*map,w::Petal::basic);
    check(basic.valid(),"non-healing equipment should not wait for this policy");
    wound(*map);
    input(*map,socket,1,kind==w::Petal::yucca);
    warm(*map,kind,name+" fresh entry");

    // Already-active personal aura survives the normal depleted-contact path.
    const auto ready=petal(*map,kind);
    map->profile(ready)->health=0;
    wound(*map);
    map->step(dt);
    check(!map->view(ready)&&!petal(*map,kind).valid()&&near(health(*map),10+dt*rate(*map,kind)),
          name+" ordinary break unexpectedly switched off healing");
    for(int step=0;step<4;++step)map->step(dt);
    check(near(health(*map),10+5*dt*rate(*map,kind)),name+" normal recharge lost aura");

    map->enqueue_leave(socket,sim::LeaveKind::disconnected);map->step(dt);
    map->enqueue_join(owner,reconnect);map->step(dt);
    check(player(*map).life==initial.life&&player(*map).body==initial.body,"same-world reconnect rebuilt life");
    input(*map,reconnect,2,kind==w::Petal::yucca);
    wound(*map);map->step(dt);
    check(near(health(*map),10+dt*rate(*map,kind)), name+" same connected life lost readiness");

    // Deliberately force a fresh charge by changing a committed talent set
    // while the previously charged petal is still ordinarily broken.
    wound(*map);
    map->enqueue_talents(owner,{22}); // Medic I; changes the actual healing multiplier.
    map->step(dt);
    check(near(health(*map),10),name+" talent reconfiguration leaked healing");
    check(petal(*map,w::Petal::basic)==basic,"talent change interrupted a non-healing slot");
    warm(*map,kind,name+" talent change");

    if(kind==w::Petal::yucca){
      input(*map,reconnect,3,false);wound(*map);map->step(dt);
      check(near(health(*map),10),"active Yucca healed outside defense");
      input(*map,reconnect,4,true);map->step(dt);
      check(near(health(*map),10+dt*rate(*map,kind)),"Yucca failed to resume while defending");
    }
    if(kind==w::Petal::starfish){
      const auto threshold=map->profile(player(*map).body)->max_health*.75;
      wound(*map,owner,threshold);map->step(dt);
      check(near(health(*map),threshold),"Starfish healed exactly at 75%");
      wound(*map,owner,threshold+.01);map->step(dt);
      check(near(health(*map),threshold+.01),"Starfish healed above 75%");
      wound(*map,owner,threshold-.01);map->step(dt);
      const auto final=threshold-.01+dt*rate(*map,kind);
      check(near(health(*map),final),"Starfish failed to heal once just below 75%");
      map->step(dt);
      check(near(health(*map),final),"Starfish kept ticking after crossing 75%");
    }

    // The real transfer path preserves state/HP but starts a fresh aura charge.
    auto into=scene("desert",root,true,core::WorldInstanceId(2));
    wound(*map);
    const auto snap=map->transfer_snapshot(owner).value();
    check(into->can_receive_transfer(owner,into->spawn_point())&&
          map->detach_transfer(owner,snap.life)&&into->accept_transfer(snap,into->spawn_point()),
          "authority could not move living player between actual map resources");
    check(petal(*into,w::Petal::basic).valid()&&near(health(*into),10),"portal changed unrelated equipment or HP");
    input(*into,reconnect,56,kind==w::Petal::yucca);
    warm(*into,kind,name+" destination transfer");
  }
  auto old=scene("garden",root,false);
  old->enqueue_loadout(owner,gear(w::Petal::leaf));old->enqueue_join(owner,socket);old->step(dt);
  check(petal(*old,w::Petal::leaf).valid(),"legacy fresh equip was delayed");
  wound(*old);old->step(dt);
  check(near(health(*old),10+dt*rate(*old,w::Petal::leaf)),"legacy Leaf no longer heals immediately");
}
void relic(const fs::path& root){
  auto map=scene("garden",root,true);
  using w::Petal;
  const auto leaf=gear(Petal::leaf,true);
  w::Loadout linked{};linked[0]={Petal::relic,w::Rarity::ultra};
  map->enqueue_loadout(owner,leaf);map->enqueue_loadout(teammate,linked);map->enqueue_loadout(unrelated,{});
  map->enqueue_join(owner,socket);map->enqueue_join(teammate,core::ConnectionId(20));map->enqueue_join(unrelated,core::ConnectionId(30));
  map->step(dt);
  const auto at=map->bodies().find(player(*map).body)->position;
  map->bodies().find(player(*map,teammate).body)->position=at+core::Vec2{175,0};
  map->bodies().find(player(*map,unrelated).body)->position=at+core::Vec2{0,175};
  for(auto who:{owner,teammate,unrelated})wound(*map,who);
  check(!petal(*map,Petal::leaf).valid()&&petal(*map,Petal::relic).valid(),"opening warm-up affected Relic or missed Leaf");
  for(unsigned i=0;i<200&&!petal(*map,Petal::leaf).valid();++i){
    map->step(dt);
    for(auto who:{owner,teammate,unrelated})check(near(health(*map,who),10),"Leaf shared uncharged healing");
  }
  check(petal(*map,Petal::leaf).valid(),"Relic test never reached readiness");
  const auto amount=dt*rate(*map,Petal::leaf)/2;
  map->step(dt);
  check(near(health(*map,owner),10+amount)&&near(health(*map,teammate),10+amount)&&
        near(health(*map,unrelated),10),"ready Leaf did not share one installment with the other wearer only");
}
}
int main(int argc,char** argv){
  try{check(argc==2,"expected project root");lifecycle(argv[1]);relic(argv[1]);
      std::cout<<"Native m28 warming, live input, ordinary break, force reload, same-life reconnect, portal, 75% and Relic passed; legacy unchanged\n";}
  catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
