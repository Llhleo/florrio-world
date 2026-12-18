// QA-only bounded in-memory adapter to the server's real collision and swept-disc movement.
#include "core/hash.hpp"
#include "world/garden_map.hpp"
#include <array>
#include <iostream>
#include <stdexcept>
#include <vector>
namespace {
using florr::core::Vec2;
void check(bool ok,const char *why){if(!ok)throw std::runtime_error(why);}
bool near(Vec2 a,Vec2 b){return (a-b).length()<.001;}
Vec2 center(int i){return {1792.+2048*(i%15),1792.+2048*(i/15)};}
}
int main(){
 try{
  std::array<char,4096> buf{};std::string input;
  while(std::cin.read(buf.data(),buf.size())||std::cin.gcount()){
   input.append(buf.data(),static_cast<std::size_t>(std::cin.gcount()));
   check(input.size()<=1024*1024,"map too large");
  }
  const auto m=florr::world::GardenMap::load_from_text(input);
  check(m.map_id()=="pyramid" && m.width()==63 && m.height()==63 && m.tile_size()==512 &&
        m.collision_shapes().size()==3066,"wrong map");
  auto spawn=m.spawn_point(),root=center(217);
  check(near(spawn,{16384,32128}) && !m.blocked(spawn,25),"blocked spawn");
  auto a=m.resolve_move(spawn,{0,root.y-spawn.y},25);
  check(near(a,{spawn.x,root.y}) && near(m.resolve_move(a,{root.x-a.x,0},25),root),"blocked entrance");
  std::array<std::vector<int>,225> adjacent;
  int open=0,closed=0;std::string edges;
  for(int i=0;i<225;++i){
   const auto p=center(i);check(!m.blocked(p,100),"blocked room center");
   for(int d:{1,15}){
    if(d==1 ? i%15==14 : i/15==14)continue;
    const auto j=i+d;const auto q=center(j);
    const auto walk=[&](Vec2 from,Vec2 to){
     const auto delta=to-from;
     const auto end=m.resolve_move(from,delta,25);
     check(!m.blocked(end,25),"wall tunnelling");
     auto stepped=from;
     for(int n=0;n<32;n++)stepped=m.resolve_move(stepped,delta*(1./32),25);
     check(near(stepped,end),"long sweep != 64-unit movement");
     return near(end,to);
    };
    const bool pass=walk(p,q);check(pass==walk(q,p),"one-way passage");
    edges+=pass?'1':'0';
    if(pass){++open;adjacent[i].push_back(j);adjacent[j].push_back(i);}else{++closed;}
   }
  }
  std::array<bool,225> seen{};std::vector<int> reached{217};seen[217]=true;
  for(std::size_t k=0;k<reached.size();++k)for(int j:adjacent[reached[k]])if(!seen[j]){
   seen[j]=true;reached.push_back(j);
  }
  std::cout<<open<<" "<<closed<<" "<<reached.size()<<" "<<florr::core::sha256_hex(edges)<<"\n";
 }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
