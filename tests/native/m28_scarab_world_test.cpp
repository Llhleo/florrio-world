// Real simulations, no listeners or persistent identities. The isolated
// catalog overlay and deterministic selection fixture are deliberately not
// available from a launcher, gateway, admin command, or production map.
#include "app/candidate/cf6185d2_local_save.hpp"
#include "app/candidate/cf6185d2_projection.hpp"
#include "app/candidate/modern_progress_store.hpp"
#include "app/candidate/modern35_crystal_catalog.hpp"
#include "app/candidate/modern35_scarab_ranks.hpp"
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
  static void attach(WorldCatalog& c, const core::JsonValue& manifest,
                     const RarityTable<MobRarityRules>& verifiedRanks) {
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
      const auto& common = verifiedRanks[Rarity::common];
      if (!common || common->health!=r.at("commonHp").as_number() ||
          common->damage!=r.at("commonDamage").as_number() ||
          common->armor!=r.at("commonArmor").as_number())
        throw std::logic_error("Scarab rank evidence disagrees with the pinned Common row");
      m.rarities=verifiedRanks;
      c.mob_by_kind_.emplace(m.kind,c.mobs_.size());
      c.mobs_.push_back(std::move(m));  // No drop rate, rarity roll, or AI guessed.
    }

    Modern35CrystalCatalogOverlay::add_crystal(c,manifest);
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
// The raw values below are independent frozen display expectations; synthetic
// actors verify the selected server catalog actually reaches the combat loop.
void check_shard_authority(const fs::path& root, std::shared_ptr<const world::WorldCatalog> catalog) {
  const auto shard=world::trial_crystal_shard.kind;
  constexpr std::array hp{5,15,45,135,405,1215,3645,10935,32805};
  constexpr std::array damage{10,30,90,270,810,2430,7290,21870,65610};
  const auto& entry=catalog->petal(shard);
  check(!entry.rarities[world::Rarity::unique] && !world::petal_from_client(120) &&
        !world::petal_from_sid("crystal"),"unexpected Unique tier or legacy input");
  for(std::size_t i=0;i<hp.size();++i) {
    const auto rank=world::rarity_registry.at(i).kind;
    const auto& row=entry.rarities[rank];
    check(row && row->health==hp[i] && row->damage==damage[i] && row->reload_seconds==2.5,
          "missing or wrong authoritative Crystal Shard rank");
  }
  const auto map=std::make_shared<world::GardenMap>(world::GardenMap::load(root/"data/maps/world/garden.compiled.json"));
  for(std::size_t i=0;i<hp.size();++i) {
    const auto rank=world::rarity_registry.at(i).kind;
    const auto types=world::catalog_combat_types(shard,rank);
    check(types.attack==world::AttackType::normal && types.body==world::BodyType::normal,
          "shard did not use normal attack and body");
    world::WorldInstance scene(core::WorldInstanceId(17),map,73,catalog);
    scene.enqueue_fixture("empty");
    world::Loadout gear{};gear[0]={shard,rank};
    scene.enqueue_loadout(owner,gear);
    scene.enqueue_join(owner,owner_socket);
    scene.step(.05);
    const auto states=scene.petal_states();
    check(states.size()==1 && states[0].kind==shard && states[0].reload_seconds==2.5,
          "equipped shard has absent or wrong slot");
    const auto id=states[0].entity;
    const auto* profile=scene.profile(id);
    check(profile && profile->petal==shard && profile->rarity==rank &&
          profile->health==hp[i] && profile->max_health==hp[i] && profile->damage==damage[i],
          "spawned shard body disagrees with visible stats");
    check(!scene.digest().empty(),"cannot snapshot equipped shard");
    rejects([&]{cf::WorldProjection(1,2,2).entity(32775,32771,scene.view(id).value());});
    gear[0]={shard,world::Rarity::unique};
    rejects([&]{scene.enqueue_loadout(owner,gear);});
    if(i)continue;
    // One ordinary contact, no injected damage. Let orbit settle first;
    // pin the controlled target only at the contact tick.
    for(int step=0;step<20;++step)scene.step(.05);
    const auto mob=scene.spawn_mob_from_catalog(world::trial_scarab.kind,
        world::Rarity::common,scene.view(id)->position);
    const auto cursor=scene.event_cursor();
    scene.step(.05);
    const auto received=std::find_if(scene.events_after(cursor),scene.events().end(),[&](const auto& e){
      return e.entity==mob && e.attacker==id && e.owner==owner && e.type=="health-change" &&
             e.attack_type==world::AttackType::normal && e.body_type==world::BodyType::armored &&
             e.value==-9 && e.health_after==11;
    });
    check(received!=scene.events().end(),"actual shard did not deal 10 minus 1 armor");
    check(!scene.view(id),"Common shard did not break on actual contact");
    check(scene.erase_entity(mob),"could not clear synthetic target");
    const auto broken=scene.elapsed();
    for(int step=1;step<=54;++step) {
      scene.step(.05);
      const auto slot=scene.petal_states().at(0);
      if(scene.profile(slot.entity)) {
        const auto elapsed=scene.elapsed()-broken;
        check(elapsed>=2.45-1e-8 && elapsed<=2.55+1e-8 &&
              scene.profile(slot.entity)->health==5,"invalid shard reload/recovery");
        break;
      }
      check(step!=54,"broken shard never reappeared");
    }
  }
}
void verify_unusual_contact(const fs::path& root,
                             const std::shared_ptr<const world::WorldCatalog>& catalog) {
  for (const auto kind : {world::trial_scarab.kind,world::trial_scarab_golden.kind}) {
    for (const auto petal : {world::Petal::basic,world::trial_crystal_shard.kind}) {
      // Basic is the control; Crystal tests both 35 additions in one real
      // collision, independent of the persisted Common pickup trial.
      world::WorldInstance arena(core::WorldInstanceId(9),world::GardenMap::load(
        root/"data/maps/world/garden.compiled.json"),73,catalog);
      arena.enqueue_fixture("empty");
      world::Loadout equipped{};
      equipped[0]={petal,world::Rarity::common};
      arena.enqueue_loadout(owner,equipped);
      arena.enqueue_join(owner,owner_socket);
      for (int i=0;i<5;++i) arena.step(.05);
      const auto petals=arena.petal_states();
      const auto attacker=std::find_if(petals.begin(),petals.end(),[&](const auto& item){
        return item.kind==petal && item.entity.valid() && arena.view(item.entity);
      });
      check(attacker!=petals.end(),"expected contact petal did not launch");
      const auto where=arena.view(attacker->entity)->position;
      const auto cursor=arena.event_cursor();
      const auto mob=arena.spawn_mob_from_catalog(kind,world::Rarity::unusual,where);
      arena.step(.016);
      const auto hit=std::find_if(arena.events_after(cursor),arena.events().end(),[&](const auto& e){
        return e.entity==mob && e.attacker==attacker->entity && e.owner==owner &&
               e.type=="health-change" && e.value<0;
      });
      check(hit!=arena.events().end() && hit->attack_type==world::AttackType::normal &&
            hit->body_type==world::BodyType::armored && hit->value==-8 && hit->health_after==67,
            "Unusual Scarab contact with Basic or Crystal did not resolve 10 minus 2 armor");
    }
  }
  std::cout<<"Both Unusual Scarabs: real Normal versus Armored Basic and Crystal hits, -8 HP, 75 -> 67.\n";
}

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
  // Ordinary worlds must still reject #120 at the authority, not just at display.
  {
    world::WorldInstance unchanged(core::WorldInstanceId(17),world::GardenMap::load(
      root/"data/maps/world/garden.compiled.json"),73,std::make_shared<world::WorldCatalog>(stock));
    world::Loadout gear{};gear[0]={world::trial_crystal_shard.kind,world::Rarity::common};
    rejects([&]{unchanged.enqueue_loadout(owner,gear);});
  }
  const auto target=manifest.at("targetBuild").as_string();
  rejects([&]{world::Modern35CrystalCatalogOverlay::add_crystal(stock,core::parse_json(
       R"({"targetBuild":"not-the-pinned-client","canActivate":false})"));});
  rejects([&]{world::Modern35CrystalCatalogOverlay::add_crystal(stock,core::parse_json(
       "{\"targetBuild\":\""+target+"\",\"canActivate\":true}"));});
  check(!stock.find_petal(world::trial_crystal_shard.kind),"failed candidate guard mutated default catalog");
  const auto ranks = cand::modern35::load_scarab_combat_ranks(
      root/"data/candidates/modern35-scarab-ranks.json");
  world::ScarabAuthorityFixture::attach(stock,manifest,ranks);
  rejects([&]{world::Modern35CrystalCatalogOverlay::add_crystal(stock,manifest);});
  const auto catalog = std::make_shared<const world::WorldCatalog>(std::move(stock));
  check_shard_authority(root,catalog);
  verify_unusual_contact(root,catalog);
  world::WorldInstance scene(core::WorldInstanceId(7),world::GardenMap::load(
    root/"data/maps/world/garden.compiled.json"),73,catalog);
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

  // Exercise the full kept ladder through real spawned profiles and keep both
  // unbound high-rank policy slots out of the authority layer.
  for (const auto kind : {world::trial_scarab.kind, world::trial_scarab_golden.kind}) {
    const auto& table=scene.catalog()->mob(kind).rarities;
    check(!table[world::Rarity::eternal] && !table[world::Rarity::unique],
          "unbound stock display slot leaked into an authority rank");
    for (const auto tier : {world::Rarity::common,world::Rarity::unusual,world::Rarity::rare,
                            world::Rarity::epic,world::Rarity::legendary,world::Rarity::mythic,
                            world::Rarity::ultra,world::Rarity::super}) {
      const auto& row=ranks[tier];
      check(row.has_value(),"pinned 35 Scarab authority is still Common-only (no Unusual or Super rows)");
      const auto entity=scene.spawn_mob_from_catalog(kind,tier,reserve);
      const auto* p=scene.profile(entity);
      const auto types=world::catalog_combat_types(kind,tier);
      check(p && p->health==row->health && p->max_health==row->health && p->damage==row->damage &&
            p->armor==row->armor && types.attack==world::AttackType::normal &&
            types.body==world::BodyType::armored,"retained Scarab combat rank drift");
      rejects([&]{cf::WorldProjection(1,2,2).entity(32775,32771,scene.view(entity).value());});
      check(scene.erase_entity(entity),"failed to erase rank profile isolated fixture");
    }
  }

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
  try{
    check(argc==2||argc==3,"expected project root and optional staged candidate directory");
    const fs::path root=argv[1];
    exercise(root);
    if(argc==3){
      // Optional real staged base: no changes on disk or to the ordinary CF catalog.
      const auto cf_baseline=cand::cf6185d2::load_staged_catalog(root,argv[2]);
      check(cf_baseline.petal_count()==119 && !cf_baseline.find_petal(world::trial_crystal_shard.kind),
            "ordinary CF gained a modern-only shard");
      const auto manifest=core::load_json(root/"data/candidates/modern35-sync.json");
      auto upgraded=cf_baseline;
      const auto ranks=cand::modern35::load_scarab_combat_ranks(
          root/"data/candidates/modern35-scarab-ranks.json");
      world::ScarabAuthorityFixture::attach(upgraded,manifest,ranks);
      const auto catalog=std::make_shared<const world::WorldCatalog>(upgraded);
      check_shard_authority(root,catalog);
      verify_unusual_contact(root,catalog);
      check(upgraded.petal_count()==120 && upgraded.find_petal(world::preview_fossil.kind) &&
            cf_baseline.petal_count()==119,"staged 35 extension altered or lost old CF entries");
    }
  }
  catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
  std::cout<<"Crystal Shard: 9 authoritative equips, contact, break/reload; real Scarab combat -> personal ground shard -> SQLite (1/10 and no selected loot); CF rejects 85/86/120\n";
}
