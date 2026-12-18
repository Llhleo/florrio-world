// Test entry, never a network listener or a public map. A disposable ordinary
// WorldRouter uses an authored Desert and a locally registered pinned maze.
#include "app/world_router.hpp"
#include "world/world_catalog.hpp"
#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
namespace{
using namespace florr;
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
void round_trip(const std::filesystem::path& root,std::string_view maze_json){
 const auto catalog=std::make_shared<world::WorldCatalog>(world::WorldCatalog::load(root/"data/catalog/catalog.json"));
 world::WorldInstance desert(core::WorldInstanceId(1),world::GardenMap::load(root/"data/maps/world/desert.compiled.json"),1,catalog);
 auto maze=std::make_shared<world::GardenMap>(world::GardenMap::load_from_text(maze_json));
 check(maze->map_id()=="pyramid" && maze->warps().size()==1 && maze->collision_shapes().size()==3066,"wrong maze");
 app::WorldRouter router(desert,catalog);
 router.register_map(maze);
 const core::AccountId id(31);const core::ConnectionId socket(7),replacement(8);
 world::Loadout equip{};equip[0]={world::Petal::basic,world::Rarity::rare};equip[10]={world::Petal::rock,world::Rarity::unusual};
 desert.enqueue_name(id,"Pyramid QA");desert.enqueue_level(id,27);desert.enqueue_loadout(id,equip);desert.enqueue_join(id,socket);
 router.step(.05);
 const auto original=*desert.players().find_account(id);
 check(original.phase==sim::PlayerPhase::alive,"no Desert flower");
 auto unchanged=[&](world::WorldInstance& m,core::ConnectionId conn){
  const auto s=m.transfer_snapshot(id);
  check(s && s->connection==conn && s->level==27 && s->name=="Pyramid QA" && s->loadout==equip && s->health>0 && s->health<=s->max_health,"lost player state");
 };
 unchanged(desert,socket);
 auto ticks=[&](int count){for(int i=0;i<count;++i)router.step(.05);};
 // Stages a living flower on the existing Desert gate; does not call transfer().
 check(router.position_at_warp(id,458),"authored Desert gate missing");
 const auto hp=desert.profile(original.body)->health;
 ticks(19);check(router.world_for(id)==&desert,"charged too soon");
 ticks(3);auto* pyr=router.world_for(id);
 check(pyr!=&desert && pyr->map().map_id()=="pyramid","Desert gate did not transfer");
 const auto guest=*pyr->players().find_account(id); auto entry=pyr->view(guest.body)->position;
 check(guest.phase==sim::PlayerPhase::alive && guest.life!=original.life && !desert.bodies().find(original.body),"stale actor");
 check(!maze->blocked(entry,25) && maze->warps().front().contains(entry) && std::abs(hp-pyr->profile(guest.body)->health)<.01,"unsafe entry or HP changed");
 unchanged(*pyr,socket);
 router.confirm_projection(id,*pyr); // synthetic receipt; wire is tested separately
 ticks(30);check(router.world_for(id)==pyr,"bounced at arrival");
 auto input=[&](core::ConnectionId conn,unsigned seq,float angle,unsigned dist){
  check(pyr->enqueue_input(conn,guest.life,{seq,sim::input_baseline_bit,angle,static_cast<float>(dist),255,1}),"movement rejected");
 };
 unsigned seq=1; for(int i=0;i<14;++i){input(socket,seq++,-1.5707963f,100);ticks(1);}input(socket,seq++,0,0);ticks(1);
 auto off=pyr->view(guest.body)->position;
 check(!maze->warps().front().contains(off) && !maze->blocked(off,25),"failed to walk off gate");
 pyr->enqueue_leave(socket,sim::LeaveKind::disconnected);ticks(1);pyr->enqueue_join(id,replacement);ticks(1);
 auto resumed=*pyr->players().find_account(id);
 check(resumed.body==guest.body && resumed.life==guest.life && resumed.controller==replacement &&
   (pyr->view(resumed.body)->position-off).length()<.01,"reconnect did not retain living body");
 unchanged(*pyr,replacement);

 int n=0;
 for(;n<50;++n){input(replacement,seq++,1.5707963f,100);ticks(1);if(maze->warps().front().contains(pyr->view(guest.body)->position))break;}
 check(n<50,"failed to walk onto return gate");
 input(replacement,seq++,0,0);ticks(18);check(router.world_for(id)==pyr,"early return");ticks(4);
 check(router.world_for(id)==&desert,"failed to exit");
 unchanged(desert,replacement);
 auto home=*desert.players().find_account(id);
 check(home.life!=original.life && home.life!=guest.life && !pyr->bodies().find(guest.body) &&
       (desert.view(home.body)->position-core::Vec2{22528,13550}).length()<96,"invalid return anchor or stale maze body");
 router.confirm_projection(id,desert);ticks(32);
 check(router.world_for(id)==&desert && router.operations().size()==2,"bounced at return");
 for(const auto& [key,op]:router.operations()){(void)key;check(op.phase==app::TransferPhase::completed && op.source_spin_completed,"incomplete charge or commit");}
}
}
int main(int argc,char**argv){
 try{check(argc==2,"expected repo path");
 std::string data;std::array<char,4096>buf{};
 while(std::cin.read(buf.data(),buf.size())||std::cin.gcount()){
  data.append(buf.data(),static_cast<std::size_t>(std::cin.gcount()));check(data.size()<=1024*1024,"map exceeds limit");
 }
 round_trip(argv[1],data);std::cout<<"round trip + living reconnect passed\n";
 }catch(const std::exception&e){std::cerr<<e.what()<<"\n";return 1;}
}
