// Private fixture: the ordinary router has no Pyramid route. Two true
// candidate sessions join an explicitly registered deterministic resource.
#include "candidate_garden_authority.hpp"
#include "app/candidate/cf6185d2_local_save.hpp"
#include "core/json.hpp"

#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace florr;
namespace fs=std::filesystem;
using Save=app::candidate::LocalPreviewSave;
using Guest=candidate_test::GardenAuthority;
constexpr core::AccountId a(7),b(11);
constexpr core::ConnectionId first(11),peer(12),same_host_rejoin(13),cold(14),cold_peer(15);
void check(bool condition,const char* reason){if(!condition)throw std::runtime_error(reason);}
template<class F>void reject(F&& f,const char* why){
  try{f();}catch(const std::invalid_argument&){return;}
  throw std::runtime_error(why);
}
struct Scratch{
  fs::path path=fs::temp_directory_path()/("m28-seed-resume-"+std::to_string(
    std::chrono::steady_clock::now().time_since_epoch().count()));
  Scratch(){check(fs::create_directory(path),"scratch already exists");
    fs::permissions(path,fs::perms::owner_all,fs::perm_options::replace);}
  ~Scratch(){std::error_code e;fs::remove_all(path,e);}
};
fs::path profile(const fs::path& path){
  check(fs::create_directory(path),"unexpected synthetic save directory");
  fs::permissions(path,fs::perms::owner_all,fs::perm_options::replace);
  return path;
}
auto host(const fs::path& root,std::string_view geometry){
  auto s=std::make_shared<Guest::SharedWorld>(root,false,true,std::nullopt,true);
  auto map=std::make_shared<const world::GardenMap>(world::GardenMap::load_from_text(geometry));
  check(!s->router->maps().contains("pyramid")&&map->map_id()=="pyramid"&&map->collision_shapes().size()==3066,
        "expected disabled candidate Pyramid and a bounded isolated geometry");
  s->router->register_map(std::move(map));
  auto* seeded=s->router->open_admin_world("pyramid");
  check(seeded&&seeded->players().records().empty(),"unexpected seeded actor");
  seeded->step(.05); // Finish the empty-scene initializer before admitting snapshots.
  return s;
}
void only_in(const Guest& account,const Guest& other,core::WorldInstanceId id){
  const auto s=account.shared_world();
  check(&account.world()==&other.world()&&account.world().id()==id&&
        account.world().map().map_id()=="pyramid"&&
        account.player()&&other.player()&&account.player()->id!=other.player()->id,
        "not exactly one separate resident per account in the same maze");
  unsigned controls{},bodies{};
  for(const auto& [name,m]:s->router->worlds()){
    (void)name;
    for(const auto& [id,r]:m->players().records()){
      if (id!=a&&id!=b)continue;
      controls+=r.controller.valid();
      bodies+=r.body.valid()&&m->bodies().find(r.body)&&m->bodies().find(r.body)->alive;
    }
  }
  check(controls==2&&bodies==2,"duplicate or missing controller or living body");
}
void exercise(const fs::path& root,std::string geometry,std::string alternate){
  Scratch tmp;
  const auto a_path=profile(tmp.path/"account-a"), b_path=profile(tmp.path/"account-b");
  std::string a_token,b_token,a_public,b_public,old_hash;
  world::TransferPlayer kept;
  {
    const auto s=host(root,geometry);
    Guest x(s,a),y(s,b);
    Save ax(a_path),by(b_path);
    const auto id=ax.authorize(""),second=by.authorize("");
    a_token=id.token;a_public=id.public_id;b_token=second.token;b_public=second.public_id;
    check(a_token!=b_token&&a_public!=b_public,"synthetic profiles unexpectedly share identity");
    check(s->router->restore_map(a,"pyramid")&&s->router->restore_map(b,"pyramid"),
          "seeded membership could not join");
    check(!x.home_map(20),"Pyramid became a normal home choice");
    x.prepare_persistent_name(id.display_name);y.prepare_persistent_name(second.display_name);
    x.world().enqueue_level(a,34);y.world().enqueue_level(b,22);
    world::Loadout gear{};gear[0]={world::Petal::basic,world::Rarity::rare};
    gear[10]={world::Petal::rock,world::Rarity::unusual};
    x.world().enqueue_loadout(a,gear);
    const auto left=x.join(first),right=y.join(peer);
    const auto instance=x.world().id();
    only_in(x,y,instance);
    check(x.world().map().region_seed()==77,"unexpected initial seed");
    // Staged within two separate clear rooms, far from portal and other player.
    const core::Vec2 p{16128,16128},q{14080,16128};
    check(!x.world().map().blocked(p,25)&&!x.world().map().blocked(q,25),"unsafe fixture staging");
    x.world().bodies().find(left.id)->position=p;
    y.world().bodies().find(right.id)->position=q;
    x.world().profile(left.id)->health *= .65;
    check(x.queue(first,{1,0,0,100,255,1}),"seeded active movement was rejected");
    x.tick();
    const auto moving=x.player().value();
    check((moving.position-p).length()>1&&y.player()->position==q,"one avatar moved or controlled the other");
    check(x.queue(first,{2,0,0,0,255,1}),"could not stop movement");x.tick();
    const auto before_disconnect=x.player().value();
    x.leave(first);
    check(y.player()->life==right.life && y.player()->position==q, "other member changed on disconnect");
    const auto back=x.join(same_host_rejoin);
    check(back.id==left.id&&back.life==left.life&&back.position==before_disconnect.position&&
          !x.queue(first,{3,0,0,100,255,1}),"a living reconnect did not keep one life and retire the old controller");
    only_in(x,y,instance);
    kept=*x.persistent_snapshot();
    ax.record(x.world(),kept);old_hash=ax.actor()->map_hash;
    check(old_hash==x.world().map().resume_hash()&&old_hash!=x.world().map().source_sha256(),
      "live snapshot did not bind seed and resource");
    const auto alive_peer=*y.persistent_snapshot();
    by.record(y.world(),alive_peer);
    y.world().enqueue_kill(right.life);y.tick();
    by.record_death(y.world(),y.death_snapshot().value());
    check(by.actor()->dead() && by.actor()->map_hash==old_hash,"dead save not bound to same seed");
  }

  Save one(a_path),two(b_path);
  check(one.authorize(a_token).public_id==a_public&&two.authorize(b_token).public_id==b_public,
        "cold synthetic profile identity changed");
  const auto living=one.actor().value();
  const auto dead=two.actor().value();
  check(living.player.position==kept.position&&living.player.health==kept.health&&dead.dead()&&
        !living.player.life.valid()&&!living.player.connection.valid(),
        "local storage preserved transient controller IDs or lost real player state");

  const auto write_at=geometry.find("\"pyramidSeed\":77");
  check(write_at!=std::string::npos,"expected just one original seed field");
  auto false_seed=geometry;
  false_seed.replace(write_at,std::string("\"pyramidSeed\":77").size(),"\"pyramidSeed\":1");
  const auto truth=world::GardenMap::load_from_text(geometry);
  const auto forged=world::GardenMap::load_from_text(false_seed);
  check(truth.source_sha256()==forged.source_sha256() && truth.resume_hash()!=forged.resume_hash(),
        "same exported geometry hash with different seed went undetected");
  for(const auto& input:{std::cref(alternate),std::cref(false_seed)}){
    const auto wrong=host(root,input.get());
    Guest x(wrong,a),y(wrong,b);
    reject([&]{x.prepare_persistent_resume(living.map,living.map_hash,living.player);},"live save entered the wrong seed");
    reject([&]{y.prepare_persistent_resume(dead.map,dead.map_hash,dead.player);},"dead save entered the wrong seed");
    check(&x.world()==&wrong->primary && &y.world()==&wrong->primary && !x.player() && !y.player(),
          "refused seed installed route ownership");
  }

  const auto reboot=host(root,geometry);
  Guest x(reboot,a),y(reboot,b);
  const auto fixed=world::GardenMap::load(root/"data/maps/world/desert.compiled.json");
  check(fixed.resume_hash()==fixed.source_sha256(),"ordinary static save hash changed");
  auto invalid=living.player;invalid.position={-30,-30};
  reject([&]{x.prepare_persistent_resume(living.map,living.map_hash,invalid);},"blocked saved location accepted");
  check(&x.world()==&reboot->primary&&!x.player(),"failed position installed the pending route");
  x.prepare_persistent_resume(living.map,living.map_hash,living.player);
  // The local guest may open a socket and leave before clicking Ready.
  x.prepare_persistent_resume(living.map,living.map_hash,living.player);
  const auto loaded=x.join(cold);
  y.prepare_persistent_resume(dead.map,dead.map_hash,dead.player);
  const auto rescued=y.join(cold_peer);
  only_in(x,y,x.world().id());
  const auto inspected=x.player().value();
  check(inspected.id==loaded.id && inspected.position==kept.position && inspected.health==kept.health &&
        x.persistent_snapshot()->loadout==kept.loadout&&x.persistent_snapshot()->level==kept.level &&
        !x.queue(same_host_rejoin,{3,0,0,100,255,1}),"cold restart changed living position, HP, gear, or ownership");
  check(rescued.alive&&rescued.health>0&&rescued.invulnerable&&
        !y.world().map().blocked(rescued.position,25)&&y.persistent_snapshot()->level==22,
        "saved dead guest did not get its own protected life in the same seed");
  check(x.world().map().region_seed()==77&&x.world().map().resume_hash()==old_hash,
        "cold host did not use exact seed and geometry");
}
}
int main(int argc,char** argv){
  try{
    check(argc==4,"expected project root and two local geometry files");
    exercise(argv[1],core::read_text_file(argv[2],1024*1024),core::read_text_file(argv[3],1024*1024));
    std::cout<<"Two seeded members, unique living reconnect, SQLite live/dead restart, wrong-seed rejection, static hash unchanged\n";
  }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
