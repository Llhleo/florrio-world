#include "app/candidate/cf6185d2_local_save.hpp"
#include "candidate_garden_session.hpp"

#include <array>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>

namespace {
using namespace florr;
using Save=app::candidate::LocalPreviewSave;
namespace fs=std::filesystem;

void check(bool ok,const char* error) {
  if (!ok) throw std::runtime_error(error);
}
void rejects(const auto& fn) {
  try { fn(); } catch (const std::exception&) { return; }
  throw std::runtime_error("Invalid candidate save or identity was accepted");
}
void private_permissions(const fs::path& path) {
  fs::permissions(path,fs::is_directory(path)?fs::perms::owner_all:
                 fs::perms::owner_read | fs::perms::owner_write,fs::perm_options::replace);
}
struct Temporary {
  fs::path root;
  Temporary() {
    std::array<unsigned char,16> random{};
    check(RAND_bytes(random.data(),static_cast<int>(random.size()))==1,"Could not make test directory");
    std::string name="world-candidate-save-";
    constexpr char digits[]="0123456789abcdef";
    for (auto c:random) {name+=digits[c>>4]; name+=digits[c&15];}
    root=fs::temp_directory_path()/name;
    check(fs::create_directory(root),"Could not make unique test directory");
    private_permissions(root);
  }
  ~Temporary() {
    std::error_code ignored;
    fs::remove_all(root,ignored); // Removes only this freshly allocated test directory.
  }
  fs::path directory(const char* name) const {
    const auto dir=root/name;
    check(fs::create_directory(dir),"Could not make test directory");
    private_permissions(dir);
    return dir;
  }
};
std::string file_contents(const fs::path& path) {
  std::ifstream file(path,std::ios::binary);
  check(bool(file),"Cannot read the scratch database");
  return std::string(std::istreambuf_iterator<char>(file),{});
}
// Synthetic account. No client token, account address or live store is needed
// to edit an offline save, and admin access must not authorize a game login.
void check_admin_guards(const fs::path& root,const fs::path& dir) {
  using namespace app::candidate;
  using namespace app::candidate::cf6185d2;
  candidate_test::GardenAuthority garden(root);
  auto& map=garden.world();
  const auto& catalog=*map.catalog();
  const auto index=PreviewProgress::index(world::Petal::basic,world::Rarity::common);
  std::string token;
  {
    Save save(dir);
    const auto settings=save.admin_tuning();
    check(settings.first==1 && settings.second==399,"New server settings must start at 1 and 399");
    save.store_admin_tuning(3,600);
    check(save.high_zone_density_percent()==250,"Existing TP/drop settings must not disable the density default");
    rejects([&]{ save.store_high_zone_density_percent(49); });
    rejects([&]{ save.store_high_zone_density_percent(401); });
    save.store_high_zone_density_percent(135);
    rejects([&]{ save.store_admin_tuning(0,600); });
    rejects([&]{ save.store_admin_tuning(3,398); });
    rejects([&]{ save.store_admin_tuning(3,994); });
    token=save.authorize("").token;
    check(save.choose_nickname("Test_A"),"Missing admin test name");
    garden.prepare_persistent_name("Test_A");
    garden.join(core::ConnectionId(7));
    auto snapshot=garden.persistent_snapshot().value();
    save.record(map,snapshot);
    auto items=save.progress(catalog);
    items.inventory[index]=9;
    items.mob_defeats[4]=23;
    save.record_progress(items);
    snapshot.health=0;
    save.record_death(map,snapshot);
  }
  const world::LoadoutPetal basic{world::Petal::basic,world::Rarity::common};
  {
    Save save(dir);
    check(save.admin_tuning()==std::pair{3u,600u},"Settings were not persistent");
    check(save.high_zone_density_percent()==135,"Density was not persistent");
    const auto before=save.admin_inventory(catalog);
    rejects([&]{(void)save.progress(catalog);});
    check(before.items.inventory[index]==9 && before.slots==5,"Wrong inventory or slot count");
    check(save.admin_edit(catalog,"bogus",basic,11,10)=="stale","Ignored stale revision");
    check(save.admin_edit(catalog,before.revision,basic,0,10)=="ownership","Lost required equipped copies");
    check(save.admin_edit(catalog,before.revision,basic,11,15)=="locked","Granted a locked slot");
    check(save.admin_edit(catalog,before.revision,basic,11,10).empty(),"Failed to edit backup slot");
    check(save.admin_edit(catalog,before.revision,basic,7,10)=="stale","Replayed a committed edit");
    const auto after=save.admin_inventory(catalog);
    check(after.equipped[10]==basic && after.items.inventory[index]==11 && save.actor()->dead(),
          "Edit corrupted death state, equipment or inventory");
    check(save.admin_edit(catalog,after.revision,std::nullopt,0,10).empty(),"Cannot clear equipment");
    rejects([&]{(void)save.progress(catalog);});
    check(save.queue_bulk_grant(false),"Could not queue existing unlock");
    check(save.admin_edit(catalog,save.admin_inventory(catalog).revision,basic,11,10)=="queued",
          "Inventory edit raced pending bulk");
  }
  {
    Save save(dir);
    check(save.authorize(token).public_id==save.public_id(),"Lost identity");
    const auto items=save.progress(catalog);
    check(save.actor()->dead()&&save.actor()->player.loadout[10].kind==world::Petal::none&&
          items.inventory[index]==11&&items.mob_defeats[4]==23,"Inventory transaction did not survive restart");
    check(save.apply_bulk_grant(catalog),"Bulk unlock no longer works");
    check(save.actor()->dead()&&save.progress(catalog).inventory[index]>=20,"Bulk lost previous progress");
  }
  check(owner_bonus_tp(200,false,600)==201 && owner_bonus_tp(199,false,600)==0 &&
        owner_bonus_tp(200,true,600)==594,"Invalid candidate TP cap");
  core::TalentSet selected;
  for(const auto& node:core::talent_definitions()) selected.insert(node.id);
  const auto all=talent_bits(selected);
  check(!validated_talent_bits(all,200,false,600) && validated_talent_bits(all,200,false,993) &&
        validated_talent_bits(all,200,true,399) && !validated_talent_bits(all,199,false,993),
        "Saved talent mask bypassed server budget");
}

void check_bulk_restart(const fs::path& root,const fs::path& dir) {
  using candidate_test::GardenAuthority;
  using app::candidate::PreviewProgress;
  GardenAuthority garden(root);
  auto& world=garden.world();
  auto catalog=world.catalog();
  std::string token,id;
  const auto basic=PreviewProgress::index(world::Petal::basic,world::Rarity::common);
  {
    Save save(dir);
    token=save.authorize("").token;
    id=save.public_id();
    check(!save.queue_bulk_grant(true),"Cannot unlock unused/incomplete account");
    check(save.choose_nickname("Bulk_A"),"Missing display name");
    garden.prepare_persistent_name("Bulk_A");
    garden.join(core::ConnectionId(5));
    const auto snapshot=garden.persistent_snapshot().value();
    save.record(world,snapshot);
    auto progress=save.progress(*catalog);
    progress.inventory[basic]=55;
    progress.mob_defeats[2]=8;
    save.record_progress(progress);
    auto dead=snapshot;
    dead.health=0;
    save.record_death(world,dead);
    check(save.queue_bulk_grant(true) && save.queue_bulk_grant(false) && save.bulk_state().pending==2,
          "Lower bulk mode replaced a queued full unlock or grant was lost");
    check(save.actor()->player.level==snapshot.level,"Queue applied before reconnect");
  }
  {
    Save save(dir);
    check(save.public_id()==id && save.bulk_state().pending==2,"Queue did not survive restart");
    rejects([&]{save.apply_bulk_grant(*catalog);});
    check(save.authorize(token).public_id==id && save.apply_bulk_grant(*catalog),"Valid returning player not granted");
    const auto actor=save.actor().value();
    const auto progress=save.progress(*catalog);
    check(actor.dead() && actor.player.level==200 && actor.player.talents.size()==96 &&
          core::talent_effects(actor.player.talents).slots==10 &&
          save.bulk_state().applied==2 && !save.has_owner_entitlement() &&
          progress.inventory[basic]==55 && progress.mob_defeats[2]==8,
          "Full bulk grant changed death, surplus inventory, counters or owner-only access");
    check(!save.apply_bulk_grant(*catalog),"An already applied request ran twice");
  }
  Save saved(dir);
  check(saved.actor()->dead() && saved.actor()->player.talents.size()==96 && saved.bulk_state().applied==2,
        "Applied entitlement did not survive another restart");
}

// Same authorized owner across three complete gateway lifetimes. The first
// saves a living critical-health state and then settles death; the second
// must not revive that stale location/HP; a later living rejoin must not heal.
void restart_native_settings(const fs::path& state) {
  namespace cf=wire::candidate::cf6185d2;
  using wire::Reader;
  const std::array sync{std::uint8_t{5},std::uint8_t{5},std::uint8_t{2},
                       std::uint8_t{1},std::uint8_t{17},std::uint8_t{1}};
  Reader startup(sync);
  check(cf::read_settings_preferences(startup).present==0 && startup.empty(),
        "A native bootstrap revision sync is not a user preference");
  cf::SettingsPreferences expected;
  expected.set(11,true);
  expected.set(13,false);
  const auto encoded=cf::settings_preferences_delta(expected);
  Reader fields(encoded.bytes);
  check(cf::read_settings_preferences(fields)==expected && fields.empty(),
        "A native Settings delta dropped the explicit off choice");
  for (const auto& malformed : {std::vector<std::uint8_t>{4,12,1,2,1},
                               std::vector<std::uint8_t>{4,12,1,1},
                               std::vector<std::uint8_t>{4,66,1,1,1}}) {
    rejects([&]{ Reader data(malformed); (void)cf::read_settings_preferences(data); });
    auto command=wire::Writer{}.varuint(1).varuint(cf::settings_delta_command).append(malformed).bytes;
    cf::transform_reliable_payload(command);
    check(!cf::decode_candidate_observations(wire::Writer{}.u8(1).varuint(1).append(command).bytes).complete,
          "Invalid native settings did not reject the whole command safely");
  }
  {
    // Original right-edge talent buttons produce whole-tree command 68 and
    // a native settings update for the zero-based active preset.
    auto command=wire::Writer{}.varuint(1).varuint(68).append(cf::CandidateTalentBits{})
        .varuint(2).varuint(cf::settings_delta_command).u8(4).u8(26).u8(1).u8(3).u8(1).bytes;
    cf::transform_reliable_payload(command);
    const auto observed=cf::decode_candidate_observations(
        wire::Writer{}.u8(1).varuint(1).append(command).bytes,true,true);
    check(observed.complete && observed.records.size()==2 &&
          observed.records.front().talent->action==cf::CandidateTalentObservation::Action::replace &&
          observed.records.back().talent_presets.active==3,
          "Native talent preset application stalled reliable commands");
    const cf::CandidateTalentBits selected{0x80,0x30};
    const auto native=wire::Writer{}.u8(23).u8(27).u8(17).u8(0).u8(14).append(selected).u8(1)
        .u8(0).u8(1).u8(3).u8(1).bytes;
    Reader input(native);
    cf::TalentPresetSettings settings;
    check(cf::read_settings_preferences(input,&settings).present==0 && input.empty() &&
          settings.active==3 && settings.saved[0]==selected && !settings.saved[1],
          "Native Settings preset nested length/selection was not retained");
    check(cf::settings_preferences_delta({},settings).bytes==native,
          "Server preset restoration does not use the original client field lengths");
  }
  {
    // Synthetic five-Basic starter row matching the ordinary cf O action:
    // index delta, 20 petal descriptors, zoom, extra selector, terminator.
    const auto row=[](std::uint8_t delta,int selector) {
      auto r=wire::Writer{}.u8(delta);
      for (int slot=0;slot<20;++slot) {
        r.varuint(slot<5?1:0);
        if (slot<5) r.u8(0);
      }
      r.f32(1.0);
      if(selector>=0) r.u8(static_cast<std::uint8_t>(selector));
      return r;
    };
    const auto settings=[](auto rows) {
      auto fields=wire::Writer{}.u8(3).varuint(static_cast<unsigned>(rows.bytes.size())).append(rows.bytes)
          .u8(24).u8(1).u8(1).u8(1); // independent tag 27, active talent 1
      return wire::Writer{}.varuint(static_cast<unsigned>(fields.bytes.size())).append(fields.bytes);
    };
    for(auto rows:{row(0,0).u8(1),row(0,-1).u8(1),row(0,0).append(row(3,1).bytes).u8(1)}) {
      const auto packet=settings(rows);
      Reader input(packet.bytes);
      cf::TalentPresetSettings presets;
      check(!cf::read_settings_preferences(input,&presets).present && input.empty() &&
            presets.active==1 && !presets.saved[0],"Gear Settings blocked following native talent selection");
    }
    for(auto rows:{row(0,5).u8(1), row(0,0).u8(1).u8(9), row(0,0)}) {
      const auto packet=settings(rows);
      rejects([&]{Reader r(packet.bytes); (void)cf::read_settings_preferences(r);});
    }
  }
  std::string token;
  {
    Save save(state);
    rejects([&]{save.record_preferences(expected);});
    token=save.authorize("").token;
    check(!save.preferences().present,"Fresh guest settings replaced native defaults");
    save.record_preferences(expected);
  }
  {
    Save save(state);
    (void)save.authorize(token);
    check(save.preferences()==expected,"Server restart lost the authenticated owner's Settings choices");
    check(!save.actor(),"Setting a preference rewrote the guest's absent actor");
  }
}

void equipment_preset_roundtrip(const fs::path& first,const fs::path& second) {
  namespace cf=wire::candidate::cf6185d2;
  cf::EquipmentPresets want,other;
  auto& a=want.saved[0].emplace();a.items[0]={1,0};a.zoom=1;
  auto& b=want.saved[1].emplace();b.items[5]={119,8};b.talent=3;b.zoom=0.625f;
  other.saved[19].emplace().talent=4;
  const auto forwarded=cf::settings_preferences_delta({}, {}, want);
  wire::Reader input(forwarded.bytes);cf::EquipmentPresets restored;
  check(!cf::read_settings_preferences(input,nullptr,&restored).present && input.empty() && restored==want,
        "The two native Settings equipment rows did not round trip");
  const auto command=[](unsigned flag, bool mask) {
    auto body=wire::Writer{}.varuint(16).varuint(69).u8(3);
    for (unsigned i=0;i<20;++i) body.u8(0);
    body.u8(static_cast<std::uint8_t>(flag));
    if (mask) body.append(cf::CandidateTalentBits{0x80});
    body.varuint(17).varuint(97).f32(1);
    cf::transform_reliable_payload(body.bytes);
    return cf::decode_candidate_observations(
        wire::Writer{}.u8(1).varuint(1).append(body.bytes).bytes,true,true);
  };
  const auto linked=command(1,true), plain=command(0,false);
  check(linked.complete && linked.records.size()==2 && linked.records[0].preset_selection &&
        linked.records[0].preset_selection->index==3 &&
        linked.records[0].preset_selection->linked_tree==cf::CandidateTalentBits{0x80} &&
        linked.records[1].kind==cf::BootstrapObservation::Kind::renderer_report &&
        plain.complete && plain.records.size()==2 && plain.records[0].preset_selection &&
        !plain.records[0].preset_selection->linked_tree && !command(1,false).complete && !command(2,true).complete,
        "Linked 69 did not preserve optional tree and following command framing");
  const auto wire_packet=cf::WorldProjection(1,1,0).equipment_page(32769,1).packet();
  wire::Reader head(wire_packet);
  check(head.u8()==1 && head.varuint()==1 && head.varuint()==1 && head.varuint()==0,"Unexpected test snapshot header");
  wire::Reader entity(head.take(head.varuint()));
  check(entity.varuint()==0 && entity.u16()==0 && entity.u8()==0 && entity.u32()==32769 &&
        entity.u8()==156 && entity.varuint()==1 && (entity.varuint()^1)==19 &&
        entity.u8()==1 && entity.varuint()==1 && entity.u32()==0 && entity.empty(),
        "Native page is field 19 with one byte, not field 20's float");
  std::string owner,guest;
  {
    Save save(first), visit(second);
    rejects([&]{(void)save.equipment_presets();});
    rejects([&]{save.record_equipment_presets(want);});
    owner=save.authorize("").token;
    guest=visit.authorize("").token;
    check(save.equipment_presets()==cf::EquipmentPresets{},"New/legacy save should not override the stock default");
    want.active=1;
    auto bad=want;bad.active=20;
    rejects([&]{save.record_equipment_presets(bad);});
    save.record_equipment_presets(want);
    visit.record_equipment_presets(other);
    check(!save.actor() && !visit.actor(),"Preset metadata changed an actor");
  }
  {
    Save save(first), visit(second);
    rejects([&]{(void)save.authorize(guest);});
    rejects([&]{(void)visit.authorize(owner);});
    (void)save.authorize(owner);
    (void)visit.authorize(guest);
    check(save.equipment_presets()==want && visit.equipment_presets()==other,
          "Equipment presets or applied page did not survive isolated owner restarts");
  }
}

void restart_after_death(const fs::path& root,const fs::path& state) {
  namespace cf=wire::candidate::cf6185d2;
  using wire::Writer;
  using Session=candidate_test::LocalProofSession;
  std::string token,public_id;
  constexpr double critical_hp=3.17;
  constexpr core::AccountId owner(1);
  const core::TalentSet talents{12,13,14,15,16,68,69,70,71,84,99};
  world::Loadout loadout{};
  loadout[0]={world::Petal::cactus,world::Rarity::ultra};
  loadout[1]=loadout[10]={world::Petal::corruption,world::Rarity::ultra};
  for (unsigned run=0;run<3;++run) {
    Save save(state);
    candidate_test::GardenAuthority garden(root,false,true);
    Session session(garden,true,[&](const auto& guest) {
      const auto entry=save.authorize(guest);
      if (!run) {
        token=entry.token;
        public_id=entry.public_id;
        check(save.choose_nickname("Death_200"),"Death fixture nickname");
        garden.prepare_persistent_name("Death_200");
        garden.world().enqueue_level(owner,200);
        garden.world().enqueue_talents(owner,talents);
        garden.world().enqueue_loadout(owner,loadout);
        garden.tick();
        auto progress=save.progress(*garden.world().catalog());
        progress.include_saved_loadout(loadout);
        save.record_progress(progress);
      } else {
        check(entry.public_id==public_id && entry.display_name=="Death_200","Changed owner after restart");
        const auto& actor=save.actor().value();
        check(actor.dead()==(run==1),"Only a confirmed death may persist a pending respawn");
        garden.prepare_persistent_resume(actor.map,actor.map_hash,actor.player);
      }
      return Session::GuestProfile{entry.token,public_id,"Death_200",save.progress(*garden.world().catalog())};
    },[&](const auto& world,const auto& actor){save.record(world,actor);},{},
      [&](const auto& name){return save.choose_nickname(name);},
      [&](const auto& world,const auto& actor){save.record_death(world,actor);});
    const core::ConnectionId socket(run+10);
    cf::Codec client;
    const auto consume=[&](auto frames) {
      for (auto& packet:frames) packet=client.decode_server(packet);
      return frames.size();
    };
    const auto send=[&](Writer data) {
      cf::transform_reliable_payload(data.bytes);
      return consume(session.receive(socket,client.encode_client(Writer{}.u8(1).varuint(1).append(data.bytes).bytes)));
    };
    check(consume(session.open(socket,Writer{}.u8(48).cstring(cf::protocol_version)
          .cstring(run?token:"").cstring(cf::resource_build).bytes))==2,"No restarted profile");
    check(send(Writer{}.varuint(1).varuint(30))==1 &&
          send(Writer{}.varuint(2).varuint(83).u8(1).u8(1).cstring("test").cstring("").cstring("en"))==1 &&
          !garden.player() && (!run || save.actor()->dead()==(run==1)),
          "A socket opening changed the actor or consumed a death before Ready");
    check(send(Writer{}.varuint(5).varuint(104).u8(1))==1,"No restarted Ready");
    // This fixture measures the cooldown *after* a real successful save,
    // so first let the newly equipped Second Chance arm on the game clock.
    // Do not advance on reconnect: that would mask a lost cooldown.
    if (!run) for (int i=0;i<201;++i) (void)consume(session.advance());
    const auto fresh=garden.player().value();
    auto& world=garden.world();
    auto* body=world.profile(fresh.id);
    check(!save.actor()->dead() && fresh.alive && fresh.name=="Death_200" && fresh.max_health>65535 &&
          garden.persistent_snapshot()->level==200 && garden.persistent_snapshot()->talents==talents &&
          garden.persistent_snapshot()->loadout==loadout,"Restart lost actor metadata");
    if (run==1) {
      check(fresh.health==fresh.max_health && fresh.invulnerable &&
            body->status.spawn_protected_until>=world.elapsed()+4.9,
            "confirmed death was lost on restart: stale critical HP returned without respawn");
      const auto cp=garden.persistent_snapshot()->checkpoint;
      check(cp && cp->death_count==1,"Restarted death didn't consume one checkpoint respawn");
      check(garden.persistent_snapshot()->second_chance_remaining>29,
            "Restart incorrectly reset Second Chance's previously consumed cooldown");
    } else if (run==2) {
      check(fresh.health==critical_hp && !fresh.invulnerable && body->status.spawn_protected_until==0 &&
            body->status.invulnerable_until<=world.elapsed(),
            "An actual living reconnect was healed or given respawn protection");
    }
    if (run<=1) {
      body->health=critical_hp;
      if (!run) {
        const auto& points=world.map().checkpoints();
        check(!points.empty(),"Missing Garden checkpoint");
        const auto& cp=*std::max_element(points.begin(),points.end(),[](const auto& a,const auto& b) {
          return a.level<b.level;
        });
        world.restore_checkpoint(owner,{"garden",cp.id,cp.level,134,0,true});
      }
      save.record(world,*garden.persistent_snapshot()); // Real stale positive-HP state on disk.
    }
    if (!run) {
      // A normal hostile contact invokes Second Chance. A later settled
      // death must still persist its cooldown, not reset it with the HP.
      const auto shot=world.spawn_entity(world::EntityKind::projectile,"incoming fixture",fresh.position,1,100);
      auto* hazard=world.profile(shot);
      hazard->petal=world::Petal::missile;
      hazard->hostile=true;
      hazard->damage=fresh.max_health*2;
      hazard->lifetime=2;
      check(consume(session.advance())==1 && garden.player()->alive && garden.player()->health==1 &&
            garden.persistent_snapshot()->second_chance_remaining>29,"Missing real Second Chance cooldown");
      world.enqueue_kill(fresh.life);
      check(consume(session.advance())==1 && !garden.player()->alive && save.actor()->dead(),
            "True death did not settle and persist before projection");
      loadout[1]={};
      check(save.actor()->player.loadout==loadout,
            "Death did not release just the active Corruption slot");
    }
    {
      const auto idx=app::candidate::PreviewProgress::index(world::Petal::corruption,world::Rarity::ultra);
      check(save.progress(*world.catalog()).inventory.at(idx)==2,
            "Confirmed death or cold rejoin changed Corruption stock");
    }
    if (run==2) {
      // The shared world's clock owner can settle death before this player's
      // socket has a chance to publish it. Close must not leave an old live save.
      world.enqueue_kill(fresh.life);
      garden.tick();
      check(!garden.player()->alive && !save.actor()->dead(),"missing pre-publication death window");
    }
    session.close(socket);
    if (run==2) check(save.actor()->dead(),"disconnect lost a death already settled by another peer");
  }
}

void live_restart(const fs::path& root,const fs::path& state) {
  const auto saved_file=state/Save::database_filename;
  std::string token,name,public_id;
  world::TransferPlayer saved;
  app::candidate::PreviewProgress granted;
  {
    Save store(state);
    const auto entry=store.authorize("");
    rejects([&]{Save competing_process(state);});
    token=entry.token;
    name=entry.display_name;
    public_id=entry.public_id;
    check(token.starts_with(Save::token_prefix) && token.size()==68 && name.size()==13 &&
          token!=public_id && !store.actor(),"Fresh candidate owner");
    rejects([&]{ (void)store.authorize(""); });
    rejects([&]{ (void)store.authorize("cf-test-guest"); });
    rejects([&]{ (void)store.authorize("cf6-"+std::string(64,'1')); });

    candidate_test::GardenAuthority authority(root);
    authority.prepare_persistent_name(name);
    const auto first=authority.join(core::ConnectionId(10));
    check(first.name==name && first.alive,"Authoritative persistent name");
    auto& world=authority.world();
    world.enqueue_level(first.owner,42);
    world.enqueue_talents(first.owner,{7});
    world::Loadout gear{};
    gear[0]={world::Petal::rose,world::Rarity::rare};
    world.enqueue_loadout(first.owner,gear);
    const auto& cp=world.map().checkpoints().at(0);
    world.restore_checkpoint(first.owner,{world.map().map_id(),cp.id,cp.level,19,1,true});
    check(authority.accept(core::ConnectionId(10),{1,4,0,100,255,1}),"Could not move real player");
    saved=authority.persistent_snapshot().value();
    check(saved.position!=first.position && saved.level==42 && saved.talents.contains(7) &&
          saved.loadout[0]==gear[0] && saved.checkpoint && saved.checkpoint->checkpoint_id==cp.id,
          "Wrong authoritative persisted fields");
    store.record(world,saved);
    unsigned variants=0;
    for (unsigned type=1;type<=118;++type) {
      const auto kind=world::petal_from_client(type);
      if (!kind) continue;
      const auto* item=world.catalog()->find_petal(*kind);
      for (unsigned rank=0;rank<10;++rank) {
        const auto rarity=world::rarity_from_client(rank);
        if (!item || !rarity || !item->rarities[*rarity]) continue;
        granted.inventory.at(type*10+rank)=20;
        ++variants;
      }
    }
    check(variants==1030,"Expected all supported legacy petal variants");
    granted.mob_defeats[9]=21;
    store.record_progress(granted);
    check(file_contents(saved_file).find(token)==std::string::npos,"Bearer token was persisted in plaintext");
  }
  {
    Save reopened(state);
    check(reopened.authorize(token).public_id==public_id,"Guest changed after reopening");
    const auto value=reopened.actor().value();
    check(value.player.position==saved.position && value.player.level==saved.level &&
          value.player.loadout==saved.loadout && value.player.talents==saved.talents &&
          value.player.checkpoint && value.player.checkpoint->death_count==1 &&
          !value.player.life.valid() && !value.player.connection.valid(),
          "Reopened actor changed or retained ephemeral session IDs");
    candidate_test::GardenAuthority authority(root);
    rejects([&]{authority.prepare_persistent_resume("desert",value.map_hash,value.player);});
    rejects([&]{authority.prepare_persistent_resume(value.map,std::string(64,'0'),value.player);});
    auto blocked=value.player;
    blocked.position={-10000,-10000};
    rejects([&]{authority.prepare_persistent_resume(value.map,value.map_hash,blocked);});
    authority.prepare_persistent_resume(value.map,value.map_hash,value.player);
    const auto loaded=authority.join(core::ConnectionId(20));
    check(loaded.alive && loaded.name==name && loaded.position==saved.position &&
          authority.persistent_snapshot()->loadout==saved.loadout &&
          authority.persistent_snapshot()->level==saved.level &&
          authority.persistent_snapshot()->checkpoint->death_count==1 &&
          authority.world().players().find_connection(core::ConnectionId(10))==nullptr,
          "World did not restore the actor under the new connection");
  }
  // Pre-name binaries persisted only the actor, digest and progress. Recreate
  // that exact v1 layout in this private fixture before upgrading it.
  {
    sqlite3* raw{};
    check(sqlite3_open(saved_file.string().c_str(),&raw)==SQLITE_OK,"Cannot open private fixture");
    std::unique_ptr<sqlite3,decltype(&sqlite3_close)> db(raw,sqlite3_close);
    check(sqlite3_exec(db.get(),"DROP TABLE cf_preview_name",nullptr,nullptr,nullptr)==SQLITE_OK,
          "Cannot reconstruct the old private v1 fixture");
  }
  {
    using namespace wire::candidate::cf6185d2;
    using wire::Writer;
    using Session=candidate_test::LocalProofSession;
    candidate_test::GardenAuthority garden(root,false,true);
    Save store(state);
    check(store.needs_nickname() && !store.choose_nickname("Map_777"),"Unauthenticated nickname write");
    Session session(garden,true,[&](const auto& guest) {
      auto owner=store.authorize(guest);
      const auto& actor=store.actor().value();
      garden.prepare_persistent_resume(actor.map,actor.map_hash,actor.player);
      return Session::GuestProfile{owner.token,owner.public_id,owner.display_name,
                                   store.progress(*garden.world().catalog()),store.needs_nickname()};
    },[&](const auto& world,const auto& actor){store.record(world,actor);},{},
      [&](const auto& nick){return store.choose_nickname(nick);});
    core::ConnectionId peer(27);
    Codec codec;
    for (const auto& frame:session.open(peer,Writer{}.u8(48).cstring(protocol_version)
        .cstring(token).cstring(resource_build).bytes)) (void)codec.decode_server(frame);
    const auto send=[&](Writer body){
      transform_reliable_payload(body.bytes);
      auto result=session.receive(peer,codec.encode_client(Writer{}.u8(1).varuint(1).append(body.bytes).bytes));
      for (auto& frame:result) frame=codec.decode_server(frame);
      return result;
    };
    (void)send(Writer{}.varuint(1).varuint(30));
    (void)send(Writer{}.varuint(2).varuint(83).u8(1).u8(1).cstring("test").cstring("").cstring("en"));
    const auto nick=[](unsigned n,std::string_view value){return Writer{}.varuint(n).varuint(91).cstring(value);};
    const auto ready=[](unsigned n){return Writer{}.varuint(n).varuint(104).u8(1);};
    const auto before=file_contents(saved_file);
    for (auto invalid:{"","ab","Ab_","X_-yZ","X--yZ","Ab!C","abcdefghijklmn","ABC 中文"})
      check(send(nick(5,invalid).append(ready(6).bytes)).empty(),"Invalid nickname accepted");
    check(send(ready(5)).empty() && send(nick(5,"Valid").append(nick(6,"Other").bytes)).empty() &&
          send(nick(5,"Valid").varuint(6).varuint(99)).empty() &&
          send(nick(5,"Valid").varuint(6).varuint(45).varuint(2)).empty() &&
          send(ready(5).append(nick(6,"Valid").bytes)).empty() &&
          store.needs_nickname() && before==file_contents(saved_file) && !garden.player(),
          "A rejected name, partial batch or premature Ready changed the owner");
    const auto reports=Writer{}.varuint(3).varuint(97).f32(1)
        .varuint(4).varuint(15).u8(2).u32(fixture_region);
    auto accepted=send(Writer{reports}.append(nick(5,"Map_777").bytes).append(ready(6).bytes));
    FreshProfile profile{public_id,"Map_777"};
    profile.inventory=granted.inventory;
    profile.mob_defeats=granted.mob_defeats;
    profile.visited_main_maps=31; // Garden, Desert, Ocean, Jungle and Hel.
    profile.experience=core::level_experience_thresholds.at(saved.level-1);
    profile.talents=CandidateTalentBits{0x80}; // persisted sixth slot, talent 7
    check(accepted.size()==2 && accepted.front()==fresh_guest_profile_packet(1,3,profile) &&
          !garden.player() && !store.needs_nickname() && store.actor()->player.name=="Map_777" &&
          store.progress(*garden.world().catalog())==granted,
          "The nickname submission launched a life or changed the expected profile");
    check(send(nick(5,"Other")).empty() && send(nick(7,"Other")).empty() &&
          !store.choose_nickname("Other") && send(ready(7)).size()==1,
          "Nickname was not permanent or the lobby lost Ready");
    const auto named=garden.persistent_snapshot().value();
    check(named.name=="Map_777" && named.level==saved.level && named.position==saved.position &&
          named.talents==saved.talents && named.loadout==saved.loadout &&
          named.checkpoint && named.checkpoint->checkpoint_id==saved.checkpoint->checkpoint_id,
          "Entering after naming changed the old actor's state");
    session.close(peer);
  }
  {
    candidate_test::GardenAuthority garden(root);
    Save restored(state);
    const auto owner=restored.authorize(token);
    check(!restored.needs_nickname() && !restored.choose_nickname("Renamed") &&
          owner.public_id==public_id && owner.token==token && owner.display_name=="Map_777" &&
          restored.actor()->player.name==owner.display_name && restored.actor()->player.loadout==saved.loadout &&
          restored.actor()->player.level==saved.level && restored.actor()->player.talents==saved.talents &&
          restored.progress(*garden.world().catalog())==granted,
          "Restart lost the display ID, identity, progress or equipment");
    rejects([&]{(void)restored.authorize("Map_777");});
  }
}
// Exercise the real fixed-clock presenter and simulation, not a HUD-only replay.
void gameplay_progress(const fs::path& root,const fs::path& state) {
  using namespace wire::candidate::cf6185d2;
  using wire::Writer;
  using world::Petal;
  using world::Rarity;
  candidate_test::GardenAuthority garden(root);
  using Session=candidate_test::LocalProofSession;
  auto save=std::make_unique<Save>(state);
  Save::Admission owner;
  bool fail_commit=true;
  Session session(garden,true,
      [&](std::string_view token) {
        owner=save->authorize(token);
        garden.prepare_persistent_name(owner.display_name);
        return Session::GuestProfile{owner.token,owner.public_id,owner.display_name,
                                     save->progress(*garden.world().catalog())};
      },
      [&](const auto& world,const auto& actor){save->record(world,actor);},
      [&](const auto& progress){
        if (fail_commit) throw std::runtime_error("Simulated durable write failure");
        save->record_progress(progress);
      });
  const auto basic=world::client_petal(Petal::basic);
  const auto iris=world::client_petal(Petal::iris);
  const auto rank=world::client_rarity(Rarity::rare);
  const core::ConnectionId peer(9);
  Codec codec;
  const auto hello=Writer{}.u8(48).cstring(protocol_version).cstring("").cstring(resource_build).bytes;
  const auto open=session.open(peer,hello);
  (void)codec.decode_server(open.at(0));
  FreshProfile initial{owner.public_id,owner.display_name};
  initial.inventory[basic*10]=5;
  check(codec.decode_server(open.at(1))==fresh_guest_profile_packet(1,2,initial),
        "Fresh profile must own five Basic, no phantom Fossil or gallery kills");
  const auto command=[&](Writer body) {
    transform_reliable_payload(body.bytes);
    return session.receive(peer,codec.encode_client(Writer{}.u8(1).varuint(1).append(body.bytes).bytes));
  };
  const auto contains=[](const auto& bytes,const Writer& record) {
    return std::search(bytes.begin(),bytes.end(),record.bytes.begin(),record.bytes.end())!=bytes.end();
  };
  const auto hud=[](unsigned slot,unsigned type,unsigned rarity) {
    auto body=Writer{}.u32(fixture_player).u8(156).varuint(1).varuint(14^1)
        .varuint((slot+1)^1).varuint(type);
    if (type) body.u8(rarity);
    return body.varuint(1).varuint(1);
  };
  for (auto body:{Writer{}.varuint(1).varuint(30),
      Writer{}.varuint(2).varuint(83).u8(1).u8(1).cstring("fixture").cstring("").cstring("en")})
    (void)codec.decode_server(command(body).at(0));
  const auto ready=codec.decode_server(command(Writer{}.varuint(6).varuint(104).u8(1)).at(0));
  for (unsigned i=0;i<5;++i) check(contains(ready,hud(i,basic,0)),"Missing initial HUD slot");
  const auto equip=[&](unsigned n,unsigned slot) {
    return Writer{}.varuint(n).varuint(36).u8(slot).varuint(iris).u8(rank);
  };
  const auto replace=[&](unsigned n,unsigned slot) {
    return Writer{}.varuint(n).varuint(61).u8(slot).varuint(basic).u8(0).append(equip(n+1,slot).bytes);
  };
  Codec::Bytes reliable;
  auto seq=2u;
  const auto step=[&] {
    Codec::Bytes result;
    for (const auto& packet:session.advance()) {
      auto decoded=codec.decode_server(packet);
      if (decoded.front()==1) result=std::move(decoded);
      else if (decoded.front()==5) {
        reliable=std::move(decoded);
        ++seq;
      }
    }
    return result;
  };
  (void)command(replace(7,0));
  (void)step();
  check(garden.persistent_snapshot()->loadout[0].kind==Petal::basic,"Unowned petal accepted");
  const auto player=garden.player().value();
  const auto item=garden.world().spawn_drop(Petal::iris,Rarity::rare,player.position,player.life);
  for (int i=0;i<9;++i) (void)step();
  check(garden.world().view(item) && reliable.empty(),"Failed save consumed the drop or issued credit");
  fail_commit=false;
  for (int i=0;i<15 && garden.world().view(item);++i) (void)step();
  initial.inventory[iris*10+rank]=1;
  check(seq==3 && reliable==fresh_guest_profile_packet(1,3,initial),"Pickup did not publish exactly one owned Iris");
  check(!garden.world().view(item),"A nearby drop was never collected");
  (void)command(replace(9,0).varuint(11).varuint(99));
  (void)command(Writer{}.varuint(9).varuint(61).u8(0).varuint(basic).u8(0).append(equip(10,1).bytes));
  (void)step();
  check(garden.persistent_snapshot()->loadout[0].kind==Petal::basic,"Partial batch equipped an item");
  (void)command(equip(9,10)); // inaccessible with five native primary + five reserve slots
  (void)command(equip(10,0)); // occupied, missing the original descriptor
  (void)command(Writer{}.varuint(11).varuint(61).u8(0).varuint(basic).u8(1).append(equip(12,0).bytes));
  (void)step();
  check(garden.persistent_snapshot()->loadout[0].kind==Petal::basic,"Stale replacement allowed");
  (void)command(replace(13,0).append(replace(15,1).bytes));
  const auto changed=step();
  auto worn=garden.persistent_snapshot()->loadout;
  check(worn[0]==world::LoadoutPetal{Petal::iris,Rarity::rare} && worn[1].kind==Petal::basic &&
        worn[6].kind==Petal::none && contains(changed,hud(0,iris,rank)),
        "Locked slot, duplicated item or HUD differing from applied loadout");
  bool projected=false;
  for (int i=0;i<180 && !projected;++i) {
    const auto frame=i?step():changed;
    unsigned basics=0;
    for (const auto& entity:garden.world().entities_in_interest(player.position,400)) {
      if (entity.kind!=world::EntityKind::petal || entity.owner_life!=player.life) continue;
      if (entity.petal==Petal::basic) ++basics;
      if (entity.petal!=Petal::iris || entity.rarity!=Rarity::rare) continue;
      const auto handle=session.projected_handle(entity.id);
      check(handle.has_value(),"Iris orbiting entity hidden by presenter");
      projected=contains(frame,Writer{}.u32(*handle).u8(156).varuint(1).varuint(0).u8(15)
          .varuint(0).u8(0).varuint(5^1).varuint(iris).u8(rank));
    }
    check(basics<=4,"Unequipped Basic kept orbiting");
  }
  check(projected,"Orbiting Iris entity did not match the equipped HUD");
  const auto petals=garden.world().entities_in_interest(player.position,400);
  const auto petal=std::find_if(petals.begin(),petals.end(),[&](const auto& entry) {
    return entry.owner_life==player.life && entry.petal==Petal::basic;
  });
  check(petal!=petals.end(),"Missing Basic for a controlled combat encounter");
  const auto mob=garden.world().spawn_mob(world::Mob::ladybug,petal->position,20,1);
  const auto before=seq;
  for (int i=0;i<25 && seq==before;++i) (void)step();
  const auto species=world::client_mob(world::Mob::ladybug);
  initial.mob_defeats[species*gallery_rarities]=1;
  check(!garden.world().view(mob) && seq==before+1 &&
        reliable==fresh_guest_profile_packet(1,seq,initial),"Mob kill never reached the native profile");
  transform_reliable_payload(std::span<std::uint8_t>(reliable).subspan(3));
  std::array<std::uint8_t,85> masks{};
  masks.at(species)=1;
  const auto extension=Writer{}.varuint(3).varuint(87).varuint(85).append(masks).varuint(1).varuint(1);
  check(contains(reliable,extension),"Gallery did not encode the defeated species and rarity");
  const auto remove=[](unsigned n,unsigned slot,unsigned type,unsigned rarity) {
    return Writer{}.varuint(n).varuint(61).u8(slot).varuint(type).u8(rarity);
  };
  const auto ack=[](const Codec::Bytes& frame) {
    wire::Reader in(frame);
    (void)in.u8(); (void)in.varuint(); (void)in.varuint();
    return in.varuint();
  };
  (void)command(remove(17,1,basic,0).varuint(18).varuint(99));
  check(ack(step())==16 && garden.persistent_snapshot()->loadout==worn,
        "Partial unequip command cleared a worn item");
  (void)command(remove(17,1,basic,0));
  const auto removed=step();
  worn[1]={};
  check(ack(removed)==17 && garden.persistent_snapshot()->loadout==worn &&
        contains(removed,hud(1,0,0)),
        "Standalone native unequip did not clear the slot and acknowledge the command");
  (void)command(remove(17,0,iris,rank)); // already acknowledged
  (void)command(remove(18,0,basic,0)); // stale occupant descriptor
  check(ack(step())==18 && garden.persistent_snapshot()->loadout==worn,
        "Stale or repeated unequip removed another item or blocked input");
  (void)command(Writer{}.varuint(19).varuint(36).u8(5).varuint(basic).u8(0));
  worn[10]={Petal::basic,Rarity::common};
  const auto alternate=step();
  check(ack(alternate)==19 && garden.persistent_snapshot()->loadout==worn &&
        contains(alternate,hud(5,basic,0)),
        "Native reserve equip was blocked after unequip");
  const auto swap=[](unsigned sequence,unsigned first,unsigned a,unsigned ar,
                     unsigned second,unsigned b,unsigned br) {
    auto edit=Writer{}.varuint(sequence).varuint(59).u8(first).varuint(a);
    if (a) edit.u8(ar);
    edit.u8(second).varuint(b);
    if (b) edit.u8(br);
    return edit;
  };
  (void)command(swap(20,0,iris,rank,5,iris,rank)); // stale reserve occupancy
  check(ack(step())==20 && garden.persistent_snapshot()->loadout==worn,
        "Stale swap was not a processed no-op");
  (void)command(swap(21,0,iris,rank,16,0,0)); // locked reserve slot
  check(ack(step())==21 && garden.persistent_snapshot()->loadout==worn,
        "Swap moved a petal to a locked reserve slot");
  (void)command(swap(22,0,iris,rank,5,basic,0).u8(23).u8(99));
  check(ack(step())==21 && garden.persistent_snapshot()->loadout==worn,
        "Partial swap changed either worn item");
  (void)command(swap(22,0,iris,rank,5,basic,0));
  std::swap(worn[0],worn[10]);
  const auto swapped=step();
  check(ack(swapped)==22 && garden.persistent_snapshot()->loadout==worn &&
        contains(swapped,hud(0,basic,0)) && contains(swapped,hud(5,iris,rank)),
        "Native two-descriptor swap did not exchange primary and reserve items");
  (void)command(swap(23,5,iris,rank,1,0,0));
  std::swap(worn[10],worn[1]);
  check(ack(step())==23 && garden.persistent_snapshot()->loadout==worn,
        "Native swap into an empty slot did not move exactly one copy");
  session.close(peer);
  save.reset();
  Save reopened(state);
  rejects([&]{(void)reopened.progress(*garden.world().catalog());});
  (void)reopened.authorize(owner.token);
  const auto restored=reopened.progress(*garden.world().catalog());
  check(restored.inventory==initial.inventory && restored.mob_defeats==initial.mob_defeats &&
        reopened.actor()->player.loadout==worn,"Restart lost gear, inventory or Gallery");
  candidate_test::GardenAuthority resumed(root);
  const auto& data=reopened.actor().value();
  resumed.prepare_persistent_resume(data.map,data.map_hash,data.player);
  const auto returned=resumed.join(core::ConnectionId(20));
  check(returned.alive && resumed.persistent_snapshot()->loadout==worn,
        "Restored actor did not equip the saved loadout");
}
// The allowance belongs to the authenticated saved owner, independently of
// the character's choices. Drive all 96 edits through the reliable session.
void full_talent_refund(const fs::path& root,const fs::path& state,bool entitled) {
  namespace cf=wire::candidate::cf6185d2;
  using wire::Writer;
  using Session=candidate_test::LocalProofSession;
  using florr::core::TalentSet;
  std::string credential;
  {
    Save store(state);
    const auto guest=store.authorize("");
    credential=guest.token;
    check(store.choose_nickname("Owner_200"),"Failed to name disposable talent owner");
    candidate_test::GardenAuthority garden(root,false,true);
    garden.prepare_persistent_name("Owner_200");
    garden.world().enqueue_level(core::AccountId(1),200);
    garden.join(core::ConnectionId(10));
    store.record(garden.world(),*garden.persistent_snapshot());
  }
  if (entitled) {
    sqlite3* raw{};
    check(sqlite3_open((state/Save::database_filename).string().c_str(),&raw)==SQLITE_OK,
          "Could not open disposable owner marker database");
    std::unique_ptr<sqlite3,decltype(&sqlite3_close)> db(raw,sqlite3_close);
    check(sqlite3_exec(db.get(),"INSERT INTO cf_preview_owner_unlock "
                               "SELECT slot,digest FROM cf_preview_guest WHERE slot=1",
                       nullptr,nullptr,nullptr)==SQLITE_OK,
          "Could not bind disposable account entitlement");
  }
  std::vector<unsigned> order;
  TalentSet all;
  for (unsigned depth=0;depth<96;++depth) {
    for (const auto& node:core::talent_definitions()) {
      if (!all.contains(node.id) && std::ranges::all_of(node.deps,[&](auto id){return all.contains(id);})) {
        all.insert(node.id);
        order.push_back(node.id);
      }
    }
  }
  check(all.size()==96 && app::candidate::cf6185d2::full_tree_tp()==993,"Owner budget fixture drift");
  for (unsigned run=0;run<(entitled?3u:1u);++run) {
    Save store(state);
    candidate_test::GardenAuthority garden(root,false,true);
    Session session(garden,true,[&](auto token) {
      const auto guest=store.authorize(token);
      check(store.full_owner_unlock()==entitled,"Wrong authorization after restart");
      const auto& actor=store.actor().value();
      garden.prepare_persistent_resume(actor.map,actor.map_hash,actor.player);
      return Session::GuestProfile{guest.token,guest.public_id,guest.display_name,
        store.progress(*garden.world().catalog()),false,store.full_owner_unlock()};
    },[&](const auto& world,const auto& actor){store.record(world,actor);},{},
      [&](const auto& name){return store.choose_nickname(name);},{},true);
    const core::ConnectionId socket(20+run);
    cf::Codec client;
    const auto open=[&] {
      for (const auto& bytes:session.open(socket,Writer{}.u8(48).cstring(cf::protocol_version)
                .cstring(credential).cstring(cf::resource_build).bytes)) (void)client.decode_server(bytes);
    };
    const auto send=[&](Writer commands) {
      cf::transform_reliable_payload(commands.bytes);
      const auto packet=client.encode_client(Writer{}.u8(1).varuint(1).append(commands.bytes).bytes);
      for (const auto& bytes:session.receive(socket,packet)) (void)client.decode_server(bytes);
    };
    auto sequence=5u;
    const auto advance=[&](const TalentSet& expected,bool change) {
      auto packets=session.advance();
      check(packets.size()==(change?2u:1u),"Native talent update count was not transactional");
      for (auto& packet:packets) packet=client.decode_server(packet);
      wire::Reader snapshot(packets.back());
      check(snapshot.u8()==1 && snapshot.varuint()==1 && snapshot.varuint()>0 &&
            snapshot.varuint()==sequence,"Native talent edit was not fully acknowledged");
      check(garden.persistent_snapshot()->talents==expected && store.actor()->player.talents==expected &&
            store.full_owner_unlock()==entitled,"Edited choices or independent entitlement diverged");
      if (change) {
        std::array<std::uint8_t,14> bits{};
        for (const auto id:expected) bits.at(id/8)|=static_cast<std::uint8_t>(1u<<(id%8));
        const auto has=[](const auto& bytes,const Writer& record) {
          return std::search(bytes.begin(),bytes.end(),record.bytes.begin(),record.bytes.end())!=bytes.end();
        };
        check(packets.front().front()==5,"Talent mutation omitted the reliability envelope");
        cf::transform_reliable_payload(std::span<std::uint8_t>(packets.front()).subspan(3));
        auto field=Writer{}.varuint(0).varuint(entitled?16:14).append(bits);
        if (entitled) field.u16(594);
        check(has(packets.front(),field) &&
              has(packets.back(),Writer{}.u32(cf::fixture_player).u8(156).varuint(1).varuint(17^1u)
                     .append(bits).varuint(1)), "Native account mask, flower mask, or retained budget mismatch");
      }
    };
    const auto buy_every_talent=[&] {
      if (!entitled) {
        TalentSet expected;
        unsigned spent=0;
        for (const auto id:order) {
          const auto* node=core::talent_definition(id);
          const auto allowed=spent+node->cost<=399 &&
              std::ranges::all_of(node->deps,[&](auto parent){return expected.contains(parent);});
          if (allowed) {
            expected.insert(id);
            spent+=node->cost;
          }
          send(Writer{}.varuint(++sequence).varuint(71).varuint(id));
          advance(expected,allowed);
        }
        check(expected!=all && spent<=399,"Ordinary guest exceeded the standard TP budget");
        return;
      }
      // The wire bounds a complete reliable batch at 32 records. Native
      // long-presses purchase small prerequisite chains, not one 96-record
      // synthetic envelope. Check every permanent edit under the same ACK.
      TalentSet expected;
      for (std::size_t begin=0;begin<order.size();begin+=16) {
        Writer commands;
        for (std::size_t i=begin;i<std::min(begin+16,order.size());++i) {
          auto id=order[i];
          commands.varuint(++sequence).varuint(71).varuint(id);
          expected.insert(id);
        }
        send(std::move(commands));
        advance(expected,true);
      }
      check(expected==all,"The authorized owner could not buy the entire tree");
    };
    open();
    send(Writer{}.varuint(1).varuint(30));
    send(Writer{}.varuint(2).varuint(83).u8(1).u8(1).cstring("owner fixture").cstring("").cstring("en"));
    send(Writer{}.varuint(sequence).varuint(104).u8(1));
    check(garden.persistent_snapshot()->talents==(run==2?all:TalentSet{}),
          "Cold restart loaded a stale talent selection");
    if (run<2) buy_every_talent();
    if (entitled && run==0) {
      TalentSet remaining=all;
      Writer refunds;
      for (const auto node:{56,55,54,53,52}) {
        refunds.varuint(++sequence).varuint(8).varuint(node);
        remaining.erase(node);
      }
      send(std::move(refunds)); // native descendants-before-parent batch
      advance(remaining,true);
      Writer rebuy;
      for (const auto node:{52,53,54,55,56}) rebuy.varuint(++sequence).varuint(71).varuint(node);
      send(std::move(rebuy));
      advance(all,true);
      send(Writer{}.varuint(++sequence).varuint(20));
      advance({},true);
    }
    session.close(socket);
  }
}

// The v12 native tree sends prerequisite purchases first. Exercise the
// decoded commands through the clocked session, not a synthetic UI callback.
void talent_progress(const fs::path& root,const fs::path& state) {
  using namespace wire::candidate::cf6185d2;
  using wire::Writer;
  using Session=candidate_test::LocalProofSession;
  std::string credential;
  for (unsigned attempt=0;attempt<2;++attempt) {
    Save store(state);
    candidate_test::GardenAuthority garden(root,false,true);
    Session session(garden,true,[&](const auto& guest) {
      auto owner=store.authorize(guest);
      if (attempt==0) {
        check(store.choose_nickname("Talent_11"),"Cannot name talent fixture");
        credential=owner.token;
        garden.prepare_persistent_name("Talent_11");
        garden.world().enqueue_level(core::AccountId(1),11); // 20 TP
        garden.tick();
        auto progress=store.progress(*garden.world().catalog());
        progress.inventory[world::client_petal(world::Petal::basic)*10]=6;
        store.record_progress(progress);
      } else {
        const auto& actor=store.actor().value();
        garden.prepare_persistent_resume(actor.map,actor.map_hash,actor.player);
      }
      return Session::GuestProfile{owner.token,owner.public_id,"Talent_11",
          store.progress(*garden.world().catalog()),false,false,{},store.talent_presets()};
    },[&](const auto& world,const auto& actor){store.record(world,actor);},{},
      [&](const auto& name){return store.choose_nickname(name);},{},true,{},
      [&](const auto& value){store.record_talent_presets(value);});
    const core::ConnectionId peer(15+attempt);
    Codec client;
    const auto unpack=[&](auto frames) {
      for (auto& packet:frames) packet=client.decode_server(packet);
      return frames;
    };
    const auto open=unpack(session.open(peer,Writer{}.u8(48).cstring(protocol_version)
      .cstring(credential).cstring(resource_build).bytes));
    const auto send=[&](Writer body,unsigned epoch=1) {
      transform_reliable_payload(body.bytes);
      return unpack(session.receive(peer,client.encode_client(Writer{}.u8(1).varuint(epoch).append(body.bytes).bytes)));
    };
    const auto has=[](const auto& bytes,const Writer& record) {
      return std::search(bytes.begin(),bytes.end(),record.bytes.begin(),record.bytes.end())!=bytes.end();
    };
    const auto bits=[](const core::TalentSet& selected) {
      std::array<std::uint8_t,14> result{};
      for (auto id:selected) result.at(id/8)|=static_cast<std::uint8_t>(1u<<(id%8));
      return result;
    };
    const auto profile=[&](Codec::Bytes packet,const core::TalentSet& selected) {
      check(packet.front()==5,"Missing reliable profile");
      transform_reliable_payload(std::span<std::uint8_t>(packet).subspan(3));
      check(has(packet,Writer{}.varuint(0).varuint(14).append(bits(selected)).varuint(4)
                .varuint(2).u16(31).varuint(1)),"Native talent, map profile extension sequence including Hel");
    };
    const auto flower=[&](const auto& packet,const core::TalentSet& selected) {
      check(has(packet,Writer{}.u32(fixture_player).u8(156).varuint(1).varuint(17^1)
                .append(bits(selected)).varuint(1)),"Native flower talent field");
    };
    const auto step=[&](unsigned expected,const core::TalentSet& selected,bool change) {
      const auto frames=unpack(session.advance());
      check(frames.size()==(change?2:1),"Expected one authoritative talent refresh per changed tick");
      wire::Reader in(frames.back());
      check(in.u8()==1 && in.varuint()==1 && in.varuint()>0 && in.varuint()==expected,"Talent input ACK");
      check(garden.persistent_snapshot()->talents==selected && store.actor()->player.talents==selected,
            "Talent never applied to actor and durable slot");
      if (change) {
        profile(frames.front(),selected);
        flower(frames.back(),selected);
      }
    };
    (void)send(Writer{}.varuint(1).varuint(30));
    const auto lobby=send(Writer{}.varuint(2).varuint(83).u8(1).u8(1).cstring("test").cstring("").cstring("en"));
    if (attempt) {
      check(lobby.size()==3,"Durable presets were not projected in native lobby Settings");
      const auto expected=settings_preferences_delta({},store.talent_presets());
      check(lobby.back()==reliable_packet(1,4,settings_delta_command,expected.bytes),
            "Durable preset content was not sent to the original client's settings parser");
    }
    const auto buy=[](unsigned n,unsigned talent){return Writer{}.varuint(n).varuint(71).varuint(talent);};
    const auto refund=[](unsigned n,unsigned talent){return Writer{}.varuint(n).varuint(8).varuint(talent);};
    check(send(buy(3,7)).empty(),"Lobby issued a talent");
    const auto ready=send(Writer{}.varuint(5).varuint(104).u8(1));
    check(ready.size()==1 && garden.persistent_snapshot()->level==11,"Talent owner not ready");
    if (attempt) {
      profile(open.at(1),{7,12,13});
      flower(ready.front(),{7,12,13});
      check(garden.world().talent_stats(garden.player()->owner).slots==6 &&
            garden.persistent_snapshot()->loadout[5].kind==world::Petal::basic &&
            garden.persistent_snapshot()->max_health==core::level_health(11,1.69),"Restart lost effects or equipment");
      (void)send(refund(6,12)); // refund the whole dependent subtree
      step(6,{7},true);
      (void)send(Writer{}.varuint(7).varuint(20));
      step(7,{},true);
      check(garden.persistent_snapshot()->loadout[5].kind==world::Petal::none &&
            garden.persistent_snapshot()->max_health==core::level_health(11) &&
            store.progress(*garden.world().catalog()).inventory.at(world::client_petal(world::Petal::basic)*10)==6,
            "Refund did not clear a locked slot, lost ownership or left stale health");
      // A click, a drag and a reset can arrive in distinct envelopes on
      // the same server tick. Do not persist an item in a now locked slot.
      (void)send(buy(8,7));
      (void)send(Writer{}.varuint(9).varuint(36).u8(5).varuint(world::client_petal(world::Petal::basic)).u8(0));
      (void)send(Writer{}.varuint(10).varuint(20));
      step(10,{},false);
      check(garden.persistent_snapshot()->loadout[5].kind==world::Petal::none,
            "Same-tick slot refund retained an inaccessible item");
    } else {
      (void)send(buy(6,7),2);
      (void)send(buy(7,7));
      (void)send(buy(6,7).varuint(7).varuint(71).u8(128));
      (void)send(buy(6,7).varuint(7).varuint(76));
      step(5,{},false);
      (void)send(buy(6,7).varuint(7).varuint(97).f32(1).append(buy(8,12).bytes).append(buy(9,13).bytes));
      check(garden.persistent_snapshot()->talents.empty(),"Talent applied before tick");
      step(9,{7,12,13},true);
      check(garden.world().talent_stats(garden.player()->owner).slots==6 &&
            garden.persistent_snapshot()->max_health==core::level_health(11,1.69),"Purchased talents had no effect");
      (void)send(refund(9,7)); // covered by ACK
      (void)send(buy(10,20)); // removed ID
      (void)send(buy(11,9)); // missing prerequisite
      (void)send(buy(12,14).append(buy(13,15).bytes)); // unaffordable, no partial buys
      step(13,{7,12,13},false);
      (void)send(Writer{}.varuint(14).varuint(36).u8(5).varuint(world::client_petal(world::Petal::basic)).u8(0));
      step(14,{7,12,13},false);
      check(garden.persistent_snapshot()->loadout[5].kind==world::Petal::basic,"New slot cannot equip");
      TalentPresetSettings presets;
      presets.active=4;
      presets.saved[0]=CandidateTalentBits{};
      presets.saved[4]=bits({7,12,13});
      const auto settings=[&](unsigned n,const auto& value) {
        return Writer{}.varuint(n).varuint(settings_delta_command)
            .append(settings_preferences_delta({},value).bytes);
      };
      (void)send(settings(15,presets));
      step(15,{7,12,13},false);
      check(store.talent_presets()==presets,"Native Settings did not save five-slot build within the account");
      const auto replace=[&](unsigned n,const auto& selected) {
        return Writer{}.varuint(n).varuint(68).append(bits(selected));
      };
      TalentPresetSettings illegal;
      illegal.saved[4]=bits({13}); // No required Health I.
      (void)send(settings(16,illegal));
      step(16,{7,12,13},false);
      check(store.talent_presets()==presets,"Invalid preset overwrote the stored valid build");
      (void)send(replace(17,core::TalentSet{13}));
      step(17,{7,12,13},false);
      (void)send(replace(18,core::TalentSet{7,12,13,14,15}));
      step(18,{7,12,13},false); // Together >20 earned TP, all nodes legal.
      (void)send(replace(19,core::TalentSet{}));
      step(19,{},true);
      check(garden.persistent_snapshot()->loadout[5].kind==world::Petal::none,"Preset switch left a locked slot equipped");
      (void)send(replace(20,core::TalentSet{7,12,13}));
      step(20,{7,12,13},true);
      (void)send(Writer{}.varuint(21).varuint(36).u8(5).varuint(world::client_petal(world::Petal::basic)).u8(0));
      step(21,{7,12,13},false);
      EquipmentPresets gear;
      gear.saved[0].emplace().talent=0;
      auto& build=gear.saved[1].emplace();
      build.talent=4;
      build.items[5]={1,0};
      (void)send(Writer{}.varuint(22).varuint(settings_delta_command)
          .append(settings_preferences_delta({}, {}, gear).bytes));
      step(22,{7,12,13},false);
      const auto select=[](unsigned n,std::uint8_t index,unsigned petal,int slot,
                           const std::optional<CandidateTalentBits>& mask) {
        auto command=Writer{}.varuint(n).varuint(69).u8(index);
        for (int i=0;i<20;++i) {
          command.varuint(slot==i?petal:0);
          if (petal && slot==i) command.u8(0);
        }
        command.u8(mask.has_value() ? 1 : 0);
        if (mask) command.append(*mask);
        return command;
      };
      const auto starting=garden.persistent_snapshot()->loadout;
      (void)send(select(23,0,119,0,CandidateTalentBits{}));
      step(23,{7,12,13},false);
      (void)send(select(24,0,0,-1,bits({7,12,13,14,15})));
      step(24,{7,12,13},false);
      (void)send(select(25,0,0,-1,std::nullopt));
      step(25,{7,12,13},false);
      check(garden.persistent_snapshot()->loadout==starting && store.talent_presets().active==4,
            "Unowned gear or invalid/absent linked tree changed one part of the pair");
      (void)send(select(26,0,0,-1,CandidateTalentBits{}));
      step(26,{},true);
      check(garden.persistent_snapshot()->loadout==world::Loadout{} && store.talent_presets().active==0,
            "Valid linked reset did not change equipment and tree together");
      (void)send(select(27,1,1,5,bits({7,12,13})));
      step(27,{7,12,13},true);
      check(garden.persistent_snapshot()->loadout[5].kind==world::Petal::basic &&
            store.talent_presets().active==4,"Linked tree did not unlock its gear before applying it");
      (void)send(refund(28,7)); // no tick, not ACKed, no change even on close
    }
    session.close(peer);
  }
  Save reopened(state);
  (void)reopened.authorize(credential);
  check(reopened.actor()->player.talents.empty(),"Reset was not durable");
}
}  // namespace

int main(int argc,char** argv) {
  try {
    if (argc!=2) throw std::invalid_argument("Expected project root");
    using namespace wire::candidate::cf6185d2;
    using wire::Writer;
    const auto reordered=[](bool complete,unsigned final_type=30) {
      Writer body;
      body.varuint(1).varuint(83).u8(1).u8(1).cstring("ua").cstring("").cstring("en")
          .varuint(2).varuint(10).varuint(2).u16(0).u8(1).varuint(0).f64(0);
      if (complete) body.varuint(3).varuint(final_type);
      transform_reliable_payload(body.bytes);
      return Writer{}.u8(1).varuint(1).append(body.bytes).bytes;
    };
    check(reordered_guest_opening(reordered(true)) && !reordered_guest_opening(reordered(false)) &&
          !reordered_guest_opening(reordered(true,29)), "Invalid reordered bootstrap grammar");
    // A replay that proves the actual session gate, not just the detector.
    for (const bool settings:{false,true}) {
      candidate_test::GardenAuthority world(argv[1]);
      candidate_test::LocalProofSession session(world,true,{},{},{},{},{},settings);
      const core::ConnectionId peer(10);
      const auto hello=Writer{}.u8(guest_opcode).cstring(protocol_version).cstring("").cstring(resource_build).bytes;
      auto codec=Codec{};
      const auto profile=session.open(peer,hello);
      check(profile.size()==2,"Settings emitted before the strict opening handshake");
      for (const auto& frame:profile) (void)codec.decode_server(frame);
      const auto send=[&](const auto& logical) {return session.receive(peer,codec.encode_client(logical));};
      check(send(reordered(false)).empty(),"An incomplete reordered prefix was ACKed");
      const auto first=send(reordered(true));
      check(first.size()==1,"No empty snapshot for a complete alternate bootstrap");
      check(codec.decode_server(first[0])==WorldProjection(1,1,3).packet(),"Wrong alternate bootstrap ACK");
      check(send(Writer{}.u8(2).varuint(1).varuint(9).bytes).empty(),"Wrong tick advanced alternate admission");
      const auto lobby=send(Writer{}.u8(2).varuint(1).varuint(1).bytes);
      check(lobby.size()==(settings?2:1),"Exact alternate receipt did not publish a lobby and its enabled settings");
      const auto unpacked=codec.decode_server(lobby[0]);
      wire::Reader reader(unpacked);
      check(reader.u8()==1 && reader.varuint()==1 && reader.varuint()==2 && reader.varuint()==3,
            "Alternate lobby falsely acknowledged another request");
      if (settings) check(codec.decode_server(lobby[1])==
            reliable_packet(1,3,full_settings_command,Writer{}.varuint(1).varuint(1).bytes),
            "Native settings defaults did not follow the lobby acknowledgement");
    }
    Temporary temporary;
    const auto presets=temporary.directory("native-talent-presets");
    using Presets=Save::TalentPresets;
    Presets expected_presets;
    expected_presets.active=4;
    expected_presets.saved[0]=CandidateTalentBits{}; // Explicitly saved zero-talent build.
    expected_presets.saved[4]=app::candidate::cf6185d2::talent_bits({7,12,13});
    std::string preset_token;
    {
      Save store(presets);
      rejects([&]{(void)store.talent_presets();});
      rejects([&]{store.record_talent_presets(expected_presets);});
      preset_token=store.authorize("").token;
      check(store.talent_presets()==Presets{},"Fresh preview account has unexpected talent presets");
      store.record_talent_presets(expected_presets);
      auto bad=expected_presets;
      bad.active=5;
      rejects([&]{store.record_talent_presets(bad);});
      check(!store.actor(),"Saving presets rewrote the account's active actor");
    }
    {
      Save store(presets);
      rejects([&]{(void)store.authorize("");});
      rejects([&]{(void)store.talent_presets();});
      (void)store.authorize(preset_token);
      check(store.talent_presets()==expected_presets,"Account talent presets did not survive restart");
    }
    check_admin_guards(argv[1],temporary.directory("admin-edits"));
    check_bulk_restart(argv[1],temporary.directory("bulk-restart"));
    restart_native_settings(temporary.directory("native-settings"));
    equipment_preset_roundtrip(temporary.directory("equipment-owner"),temporary.directory("equipment-guest"));
    restart_after_death(argv[1],temporary.directory("death-restart"));
    gameplay_progress(argv[1],temporary.directory("profile"));
    talent_progress(argv[1],temporary.directory("talents"));
    full_talent_refund(argv[1],temporary.directory("full-talent-owner"),true);
    full_talent_refund(argv[1],temporary.directory("ordinary-talent-owner"),false);
    const auto good=temporary.directory("candidate-only");
    live_restart(argv[1],good);
    const auto legacy_dir=temporary.directory("foreign-private");
    const auto legacy=legacy_dir/Save::database_filename;
    {
      sqlite3* raw{};
      check(sqlite3_open(legacy.string().c_str(),&raw)==SQLITE_OK,"Failed unrelated database fixture");
      std::unique_ptr<sqlite3,decltype(&sqlite3_close)> db(raw,sqlite3_close);
      check(sqlite3_exec(db.get(),"CREATE TABLE guard(value TEXT); INSERT INTO guard VALUES('keep');",
                         nullptr,nullptr,nullptr)==SQLITE_OK,"Failed unrelated database fixture");
    }
    private_permissions(legacy);
    const auto immutable=file_contents(legacy);
    rejects([&]{Save cannot_open(legacy_dir);});
    check(file_contents(legacy)==immutable,"Candidate mutated an unrelated SQLite database");
    const auto symlink=temporary.root/"dir-link";
    fs::create_directory_symlink(good,symlink);
    rejects([&]{Save cannot_link(symlink);});
    const auto mixed=temporary.directory("unrelated");
    std::ofstream(mixed/"other")<<"verify this was not changed";
    rejects([&]{Save cannot_share(mixed);});
    check(!fs::exists(mixed/Save::database_filename),"Candidate created data in an unrelated directory");
    std::cout<<"Candidate durable actor: random owner, restart data, map/collision checks, isolated database\n";
  } catch(const std::exception& error) {
    std::cerr<<error.what()<<'\n';
    return 1;
  }
}
