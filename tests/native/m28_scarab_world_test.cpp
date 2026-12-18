// Real simulations, no listeners or persistent identities. The isolated
// catalog overlay and deterministic selection fixture are deliberately not
// available from a launcher, gateway, admin command, or production map.
#include "app/candidate/cf6185d2_local_save.hpp"
#include "app/candidate/cf6185d2_projection.hpp"
#include "app/candidate/modern_progress_store.hpp"
#include "core/json.hpp"
#include "world/world_instance.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <map>
#include <stdexcept>
#include <utility>
#include <vector>

namespace florr::world {
struct ScarabAuthorityFixture {
  static void attach(WorldCatalog& c, const core::JsonValue& manifest) {
    if (manifest.at("targetBuild").as_string()!="35adb4f26da97ae97769676c24d3f4136108e638" ||
        manifest.at("canActivate").as_bool() || c.find_mob(trial_scarab.kind) ||
        c.find_mob(trial_scarab_golden.kind) || c.find_petal(trial_crystal_shard.kind))
      throw std::logic_error("Unexpected production or already staged catalog");
    const auto& types=manifest.at("displayCatalog");
    const auto& rows=types.at("scarabs").items();
    if (rows.size()!=2)throw std::logic_error("Unproven mob table");
    for (unsigned i=0;i<2;++i) {
      const auto id=i?trial_scarab_golden:trial_scarab;
      const auto& r=rows[i];
      if (r.at("id").as_integer()!=id.client_id || r.at("sid").as_string()!=id.sid ||
          r.at("bodyType").as_string()!="armored" || r.at("damageType").as_string()!="normal" ||
          r.at("commonHp").as_number()!=20 || r.at("commonDamage").as_number()!=10 ||
          r.at("commonArmor").as_number()!=1 || r.at("crystalDropCount").as_integer()!=(i?10:1))
        throw std::logic_error("Unverified Common Scarab data");
      MobDefinition m;
      m.kind=id.kind;
      m.name=i?"Golden Scarab":"Scarab";
      m.status=CatalogStatus::exported;
      // Stationary and 22-unit collision disc are explicit layout controls,
      // not a claim about the actual mob's movement or hitbox.
      m.ai=MobAI::stationary;
      m.simulation_radius=m.simulation_radius_min=m.simulation_radius_max=22;
      MobRarityRules base;
      base.rarity=Rarity::common;base.exported=true;
      base.health=r.at("commonHp").as_number();base.damage=r.at("commonDamage").as_number();
      base.armor=r.at("commonArmor").as_number();
      m.rarities[Rarity::common]=base;
      c.mob_by_kind_.emplace(m.kind,c.mobs_.size());
      c.mobs_.push_back(std::move(m));  // No drop rate, rarity roll, or AI guessed.
    }

    const auto& item=types.at("crystalShard");
    if(item.at("id").as_integer()!=trial_crystal_shard.client_id ||
       item.at("sid").as_string()!=trial_crystal_shard.sid ||
       item.at("commonHp").as_number()!=5 || item.at("commonDamage").as_number()!=10 ||
       item.at("commonCooldownMs").as_number()!=2500)
      throw std::logic_error("Unverified Crystal identity");
    PetalDefinition shard;
    shard.kind=trial_crystal_shard.kind;shard.name=item.at("name").as_string();
    PetalRarityRules base;
    base.rarity=Rarity::common;base.exported=true;
    base.health=5;base.damage=10;base.reload_seconds=2.5;
    shard.rarities[Rarity::common]=base;
    c.petal_by_kind_.emplace(shard.kind,c.petals_.size());
    c.petals_.push_back(std::move(shard));
  }
};
}

namespace {
using namespace florr;
namespace fs=std::filesystem;
namespace cand=app::candidate;
namespace modern=cand::modern_progress;
namespace cf=wire::candidate::cf6185d2;
using core::Vec2;

constexpr auto mode=modern::OptIn::isolated_candidate_copy;
constexpr core::AccountId owner(21), spectator(11); // non-owner is considered first
constexpr core::ConnectionId owner_socket(6), other_socket(8);
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class F>void rejects(F&& f){
  try{f();}catch(const std::exception&){return;}
  throw std::runtime_error("CF accepted modern-only content");
}
struct Scratch{
  const fs::path dir=fs::temp_directory_path()/("m28-scarab-world-"+std::to_string(
    std::chrono::steady_clock::now().time_since_epoch().count()));
  Scratch(){
    check(fs::create_directory(dir),"could not create scratch area");
    fs::permissions(dir,fs::perms::owner_all,fs::perm_options::replace);
  }
  ~Scratch(){std::error_code e;fs::remove_all(dir,e);}
};
void create_profile(const fs::path& source,const fs::path& target){
  check(fs::create_directory(source),"could not create synthetic profile");
  fs::permissions(source,fs::perms::owner_all,fs::perm_options::replace);
  {
    cand::LocalPreviewSave s(source);
    (void)s.authorize("");
    cand::PreviewProgress start;
    start.inventory[1190]=5;  // Confirm ordinary old-client fields survive.
    s.record_progress(start);
  }
  modern::Store::migrate_copy(mode,source,target);
}
void alter_synthetic_db(const fs::path& profile,const char* sql){
  sqlite3* raw=nullptr;
  const auto status=sqlite3_open_v2((profile/modern::Store::filename).string().c_str(),&raw,
      SQLITE_OPEN_READWRITE|SQLITE_OPEN_NOFOLLOW,nullptr);
  std::unique_ptr<sqlite3,decltype(&sqlite3_close)> db(raw,sqlite3_close);
  check(status==SQLITE_OK && sqlite3_exec(raw,sql,nullptr,nullptr,nullptr)==SQLITE_OK,"could not inject isolated SQLite fault");
}
struct Pick {
  std::int64_t receipt{};
  std::string key;
  std::uint32_t quantity{};
  auto payload() const {return modern::SelectedCrystalDrop{key,120,0,quantity};}
};
void exercise(const fs::path& root){
  Scratch tmp;
  const auto owner_profile=tmp.dir/"owner",other_profile=tmp.dir/"other";
  create_profile(tmp.dir/"old-owner",owner_profile);
  create_profile(tmp.dir/"old-other",other_profile);
  std::vector<Pick> verified;
  const auto manifest=core::load_json(root/"data/candidates/modern35-sync.json");
  auto stock=world::WorldCatalog::load(root/"data/catalog/catalog.json");
  check(!stock.find_mob(world::trial_scarab.kind) && !stock.find_mob(world::trial_scarab_golden.kind) &&
        !stock.find_petal(world::trial_crystal_shard.kind),"ordinary host catalog unexpectedly changed");
  world::ScarabAuthorityFixture::attach(stock,manifest);
  world::WorldInstance scene(core::WorldInstanceId(7),world::GardenMap::load(
    root/"data/maps/world/garden.compiled.json"),73,std::make_shared<world::WorldCatalog>(std::move(stock)));
  auto rules=scene.combat_rules();
  rules.personal_drops=true;
  scene.set_combat_rules(rules);
  scene.enqueue_fixture("empty");
  world::Loadout equipped{};
  // A real orbiting petal should clear 20 HP after armor. Use Common for
  // visible nonlethal contact first; no direct HP or kill helper.
  equipped[0]={world::Petal::basic,world::Rarity::common};
  scene.enqueue_loadout(owner,equipped);
  scene.enqueue_loadout(spectator,{});
  scene.enqueue_join(owner,owner_socket);
  scene.enqueue_join(spectator,other_socket);
  scene.step(.05);
  const auto a=*scene.players().find_account(owner);
  const auto b=*scene.players().find_account(spectator);
  check(a.phase==sim::PlayerPhase::alive&&b.phase==sim::PlayerPhase::alive,"test actors failed to join");
  const auto home=scene.view(a.body)->position;
  const auto good_reserve=[&](Vec2 p){return !scene.map().blocked(p,30) && !scene.map().shortcut(p);};
  Vec2 reserve{};
  for(auto d:std::array<Vec2,4>{{{400,0},{0,400},{-400,0},{0,-400}}})
    if(good_reserve(home+d)){reserve=home+d;break;}
  check(reserve.finite()&&reserve.length()>0,"no spectator staging point");
  auto place=[&](core::EntityId who,Vec2 at){
    check(good_reserve(at),"actor staging is not clear");
    scene.bodies().find(who)->position=at;
  };

  {
    modern::Store progress(mode,owner_profile);
    modern::Store unaffected(mode,other_profile);
    const auto before=*unaffected.read();
    std::map<std::string,std::int64_t> deaths;
    std::optional<world::MobDefeat> last;
    std::int64_t assigned{};
    scene.set_mob_defeat_handler([&](const world::MobDefeat& e){
      if (e.account!=owner || e.rarity!=world::Rarity::common ||
          (e.kind!=world::trial_scarab.kind && e.kind!=world::trial_scarab_golden.kind))
        throw std::runtime_error("non-authoritative kill or wrong owner");
      auto [it,fresh]=deaths.try_emplace(e.key,assigned+1);
      if (fresh) ++assigned;
      const auto id=e.kind==world::trial_scarab.kind?85U:86U;
      check(progress.record_scarab_defeat(it->second,id,0)==fresh,"wrong defeat persistence/replay result");
      last=e;
      return true;
    });
    Pick expected;
    unsigned bad_pick=0, good_pick=0, attempted_pick=0;
    scene.set_pickup_handler([&](core::AccountId account,const world::DroppedItem& d){
      // Both actual WorldInstance eligibility and the durable callback must
      // reject a wrong owner; not a claim about official pickup radius.
      if(account!=owner || d.owner!=a.life || d.kind!=world::trial_crystal_shard.kind ||
          d.rarity!=world::Rarity::common || d.key!=expected.key || d.count!=expected.quantity) {
        ++bad_pick;return false;
      }
      ++attempted_pick;
      (void)progress.collect_selected_crystal_drop(expected.receipt,expected.payload());
      ++good_pick;
      return true;
    });

    unsigned total=0, control_sequence=0;
    for (const auto [kind,quantity]:std::array<std::pair<world::Mob,unsigned>,3>{{
        {world::trial_scarab.kind,1},{world::trial_scarab_golden.kind,10},{world::trial_scarab.kind,0}}}) {
      place(a.body,home);place(b.body,reserve);
      last.reset();
      const auto cursor=scene.event_cursor();
      const auto delay=scene.elapsed();
      Vec2 fight{};
      for(auto d:std::array<Vec2,4>{{{83,0},{0,83},{-83,0},{0,-83}}})
        if(good_reserve(home+d)){fight=home+d;break;}
      check(fight.length()>0,"no natural melee staging location");
      const auto mob=scene.spawn_mob_from_catalog(kind,world::Rarity::common,fight);
      const auto* p=scene.profile(mob);
      const auto types=world::catalog_combat_types(kind,world::Rarity::common);
      check(p && p->health==20 && p->max_health==20 && p->damage==10 && p->armor==1 &&
         types.attack==world::AttackType::normal && types.body==world::BodyType::armored,
         "world actor disagrees with pinned Common stats");
      const auto view=scene.view(mob).value();
      rejects([&]{cf::WorldProjection(1,2,2).entity(32775,32771,view);});
      for(int step=0;step<400&&!last;++step){
        // Follow actual knockback with normal movement input; no forced damage
        // or repositioning during the fight.
        const auto target=scene.view(mob);
        if(target){
          const auto delta=target->position-scene.view(a.body)->position;
          check(scene.enqueue_input(owner_socket,a.life,{++control_sequence,0,
                std::atan2(delta.y,delta.x),delta.length()>98?100.:0.,255,1}),
                "owner movement input was rejected");
        }
        scene.step(.05);
      }
      check(last && last->kind==kind && !scene.view(mob) && scene.elapsed()>delay,
        "actual orbiting petal did not defeat the Scarab");
      check(std::any_of(scene.events_after(cursor),scene.events().end(),[&](const auto& e){
        return e.entity==mob && e.owner==owner && e.type=="reward-contribution" && e.value>0;
      }),"no real combat contribution arrived");
      const auto hit=std::find_if(scene.events_after(cursor),scene.events().end(),[&](const auto& e){
        return e.entity==mob && e.owner==owner && e.type=="health-change" &&
               e.attack_type==world::AttackType::normal && e.body_type==world::BodyType::armored &&
               e.value<0 && e.health_after>0;
      });
      check(hit!=scene.events().end() && hit->value==-9 && hit->health_after==11,
        "first Basic collision did not settle against native normal/armored typing and 1 armor");
      const auto death=std::find_if(scene.events_after(cursor),scene.events().end(),[&](const auto& e){
        return e.entity==mob && e.type=="death" && e.owner==owner;
      });
      check(death!=scene.events().end(),"real kill location not captured");
      const auto loot_position=death->position;
      // Clear the final steering sample before arranging the spatial pickup.
      check(scene.enqueue_input(owner_socket,a.life,{++control_sequence,0,0,0,255,1}),"failed to stop owner");
      scene.step(.05);
      check(scene.drops().empty()&&progress.read()->crystal(0)==total,"unverified automatic drop or inventory grant");
      if (!quantity) continue;  // An independently defeated actor has no selected loot.
      const auto key=deaths.at(last->key);
      // Explicit selection in this isolated scenario, using only count from
      // the stock catalog. WorldInstance now owns the real ground item.
      const auto entity=scene.spawn_drop(world::trial_crystal_shard.kind,world::Rarity::common,loot_position,a.life,quantity);
      const auto d=scene.drops().front();
      expected={key,d.key,quantity};
      check(d.entity==entity && progress.stage_selected_crystal_drop(key,expected.payload()),"failed to bind authority item");
      // All legacy projection paths still fail closed on ID 120.
      const auto item=scene.view(entity).value();
      rejects([&]{cf::WorldProjection(1,2,2).entity(32775,32771,item);});
      rejects([&]{cf::WorldProjection(1,2,2).item_drop(32775,32771,item,120,0);});
      place(a.body,reserve);place(b.body,loot_position);
      for(int i=0;i<18;++i)scene.step(.05);
      check(scene.view(entity)&&!bad_pick&&progress.read()->crystal(0)==total && unaffected.read()==before,
        "another player picked up the personal drop");
      place(b.body,reserve);place(a.body,loot_position);
      alter_synthetic_db(owner_profile,"CREATE TRIGGER failed_world_pickup BEFORE UPDATE OF collected "
        "ON m28_scarab_trial BEGIN SELECT RAISE(ABORT,'test-only fault'); END");
      const auto attempts=attempted_pick;
      scene.step(.05);
      check(attempted_pick==attempts+1 && scene.view(entity) && progress.read()->crystal(0)==total,
            "SQLite rollback did not leave the original personal drop retryable");
      alter_synthetic_db(owner_profile,"DROP TRIGGER failed_world_pickup");
      const auto confirms=good_pick;
      for(int i=0;i<24&&scene.view(entity);++i)scene.step(.05);
      total+=quantity;
      check(!scene.view(entity)&&good_pick==confirms+1&&!bad_pick&&progress.read()->crystal(0)==total,
        "owner pickup did not atomically commit exactly once");
      verified.push_back(expected);
    }
    check(deaths.size()==3 && good_pick==2 && total==11 && unaffected.read()==before,
      "independent encounters or player isolation failed");
    const auto r=*progress.read();
    check(r.inventory[1190]==5 && r.mob_defeats[85*8]==2 && r.mob_defeats[86*8]==1,
      "Gallery or existing inventory did not persist");
    scene.set_pickup_handler({});scene.set_mob_defeat_handler({});
  }
  modern::Store reopened(mode,owner_profile);
  modern::Store other(mode,other_profile);
  check(reopened.read()->crystal(0)==11&&other.read()->crystal(0)==0,"reopen lost personal ownership");
  for(const auto& p:verified)
    check(!reopened.collect_selected_crystal_drop(p.receipt,p.payload()),"reopen double-counted a ground item");
  check(reopened.read()->crystal(0)==11,"durable receipts changed on replay");
}
}
int main(int argc,char** argv){
  try{check(argc==2,"expected project root");exercise(argv[1]);}
  catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
  std::cout<<"Real Scarab combat -> personal ground shard -> SQLite (1/10 and no selected loot); CF rejects 85/86/120\n";
}
