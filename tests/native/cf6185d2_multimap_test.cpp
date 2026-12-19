#include "candidate_garden_session.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace {
using namespace florr;
void require(bool value, std::string_view message) {
  if (!value) throw std::runtime_error(std::string(message));
}
struct ReadySeat {
  core::ConnectionId connection;
  candidate_test::GardenAuthority garden;
  candidate_test::LocalProofSession session;
  wire::candidate::cf6185d2::Codec client;
  ReadySeat(const std::shared_ptr<candidate_test::GardenAuthority::SharedWorld>& shared,
      unsigned account,bool opt_in=true)
    : connection(account),garden(shared,core::AccountId(account)),session(garden,true) {
    session.enable_team_play([](const auto&){});
    if (opt_in) session.enable_scheduled_fresh_ready();
    open(false);
  }
  auto decode(candidate_test::LocalProofSession::Frames frames) {
    for (auto& frame:frames)frame=client.decode_server(frame);
    return frames;
  }
  auto send(wire::Writer inner) {
    wire::candidate::cf6185d2::transform_reliable_payload(inner.bytes);
    return decode(session.receive(connection,client.encode_client(wire::Writer{}.u8(1).varuint(1)
        .append(inner.bytes).bytes)));
  }
  auto ready(unsigned seq=5,bool activate=true) {
    return send(wire::Writer{}.varuint(seq).varuint(104).u8(activate?1:0));
  }
  auto advance(bool step) { return decode(session.advance(step)); }
  void open(bool returning) {
    namespace cf=wire::candidate::cf6185d2;
    client.reset();
    (void)decode(session.open(connection,wire::Writer{}.u8(48).cstring(cf::protocol_version)
        .cstring(returning?"cf-test-guest":"").cstring(cf::resource_build).bytes));
    require(send(wire::Writer{}.varuint(1).varuint(30)).size()==1,"no initial map request");
    require(send(wire::Writer{}.varuint(2).varuint(83).u8(1).u8(1).cstring("test").cstring("").cstring("en")).size()==1,
        "no initial home frame");
  }
  void reconnect(unsigned id,bool returning) {
    connection=core::ConnectionId(id);
    open(returning);
  }
};
void check_session_death_source(const std::filesystem::path& root) {
  namespace cf=wire::candidate::cf6185d2;
  auto shared=std::make_shared<candidate_test::GardenAuthority::SharedWorld>(
      root,false,true,std::nullopt,true);
  ReadySeat seat(shared,151,false);
  require(!seat.ready().empty() && seat.garden.player()->alive,"No candidate test victim");
  const auto player=seat.garden.player().value();
  auto& world=seat.garden.world();
  world.enqueue_loadout(player.owner,{});
  auto* player_profile=world.profile(player.id);
  player_profile->health=1;
  player_profile->status.invulnerable_until=0;
  player_profile->status.spawn_protected_until=0;
  const auto insect=world.spawn_mob(world::Mob::ladybug,player.position+core::Vec2{25,0},18,50000);
  world.profile(insect)->damage=50000;
  const auto packets=seat.advance(true);
  const auto source=world.profile(player.id)->killer_mob;
  require(!seat.garden.player()->alive && source &&
              source->first==world::Mob::ladybug && source->second==world::Rarity::common,
          "Real collision did not kill the synthetic guest with Ladybug");
  const auto record=[](bool known) {
    auto field=wire::Writer{}.u32(cf::fixture_view).u8(156).varuint(1).varuint(83^1);
    if (known) field.varuint(1).varuint(world::client_mob(world::Mob::ladybug)).u8(0);
    else field.varuint(0).cstring("");
    return field.varuint(1).bytes;
  };
  const auto seen=[](const auto& frames,const auto& exact) {
    return std::ranges::any_of(frames,[&](const auto& frame) {
      return std::search(frame.begin(),frame.end(),exact.begin(),exact.end())!=frame.end();
    });
  };
  require(seen(packets,record(true)),"Actual candidate death did not publish its known mob descriptor");
  const auto continued=seat.send(wire::Writer{}.varuint(6).varuint(76).varuint(7).varuint(56).u8(2)
      .varuint(8).varuint(62));
  require(seen(continued,record(false)),"Continue failed to clear its previous known death source");
  world.erase_entity(insect);
  (void)seat.ready(9);
  for (int i=0;i<4 && !seat.garden.player()->alive;++i) (void)seat.advance(true);
  const auto fresh=seat.garden.player().value();
  require(fresh.alive && fresh.life!=player.life,"A named death interrupted the new life");
  seat.garden.world().enqueue_kill(fresh.life);
  const auto unknown=seat.advance(true);
  require(!seat.garden.player()->alive && !seen(unknown,record(true)),
          "A later source-less death inherited a dead player's prior killer");
  std::cout<<"Candidate source: real Ladybug contact; native view, Continue clear, and unknown death passed\n";
}

void check_public_fresh_ready_uses_existing_world_step(const std::filesystem::path& root) {
  auto shared=std::make_shared<candidate_test::GardenAuthority::SharedWorld>(
      root,true,true,std::nullopt,true,true);
  ReadySeat a(shared,101), b(shared,102), c(shared,103);
  auto& garden=a.garden.world();
  const auto before=garden.tick();
  const auto r1=a.ready(), r2=b.ready(), r3=c.ready();
  require(garden.tick()==before,"three Ready requests inserted "+std::to_string(garden.tick()-before)+
      " world steps instead of waiting for the next scheduled edge");
  require(r1.empty()&&r2.empty()&&r3.empty()&&!a.garden.player()&&!b.garden.player()&&!c.garden.player(),
      "fresh native Ready must not publish or materialize a body before the designated step");
  require(a.ready().empty()&&b.ready(6).empty(),"Ready replay or repeat published two initial bodies");
  require(b.advance(false).empty()&&garden.tick()==before,"a non-clock owner's timer re-stepped the world");
  require(!a.advance(true).empty()&&garden.tick()==before+1,"designated scheduled step did not create a native player");
  require(!b.advance(false).empty()&&!c.advance(false).empty()&&garden.tick()==before+1,
      "one shared step did not materialize all three native initial projections");
  require(a.garden.player()&&b.garden.player()&&c.garden.player()&&
      a.garden.player()->id!=b.garden.player()->id&&b.garden.player()->id!=c.garden.player()->id&&
      a.garden.player()->id!=c.garden.player()->id,"all three followed accounts need one distinct living body");
  for (ReadySeat* seat:{&a,&b,&c}) {
    const auto player=seat->garden.player().value();
    const auto* profile=garden.profile(player.id);
    require(player.alive&&profile&&profile->status.spawn_protected_until>=garden.elapsed()+4.9&&
        profile->status.spawn_protected_until<=garden.elapsed()+5.1,
        "batched first life changed ordinary five-second protection");
  }
  const auto life=a.garden.player()->life;
  a.session.close(a.connection);
  a.reconnect(104,true);
  const auto reconnect_now=garden.tick();
  require(!a.ready().empty()&&garden.tick()==reconnect_now+1&&a.garden.player()->alive&&
      a.garden.player()->life==life,"an existing living account was incorrectly delayed or recreated");
  std::cout<<"Fresh Ready: three requests, zero extra world steps, three initial frames on one scheduled step\n";
}
void check_fresh_ready_cancellation_and_legacy(const std::filesystem::path& root) {
  auto shared=std::make_shared<candidate_test::GardenAuthority::SharedWorld>(
      root,true,true,std::nullopt,true,true);
  ReadySeat driver(shared,201,false), canceled(shared,202), disconnected(shared,203), unpublished(shared,204),
      other_map(shared,205);
  auto& garden=driver.garden.world();
  const auto before=garden.tick();
  require(!driver.ready().empty()&&garden.tick()==before+1&&driver.garden.player()->alive,
      "default synchronous/legacy Ready path changed");
  require(canceled.ready().empty()&&disconnected.ready().empty()&&unpublished.ready().empty(),
      "new fresh pending players leaked an initial scene");
  const auto queued=garden.tick();
  require(!canceled.ready(6,false).empty()&&garden.tick()==queued,"native Ready cancel advanced the world");
  disconnected.session.close(disconnected.connection);
  require(garden.tick()==queued&&!canceled.garden.player()&&!disconnected.garden.player(),
      "disconnect or cancel left an early body or inserted a step");
  require(!driver.advance(true).empty()&&garden.tick()==queued+1&&!canceled.garden.player()&&
      !disconnected.garden.player()&&unpublished.garden.player()->alive,
      "canceled/disconnected queue created a ghost at the next shared step");
  unpublished.session.close(unpublished.connection);
  require(!garden.players().find_connection(unpublished.connection),
      "disconnect after assignment but before first projection retained a controlled ghost");
  disconnected.reconnect(208,false);
  require(canceled.ready(7).empty()&&disconnected.ready().empty(),
      "cancel or socket replacement prevented a new deliberate Ready");
  require(!driver.advance(true).empty()&&!canceled.advance(false).empty()&&
       !disconnected.advance(false).empty(),"fresh subsequent requests did not become playable");
  require(other_map.send(wire::Writer{}.varuint(3).varuint(45).varuint(1)).size()==1,
      "native Desert selection failed");
  require(!other_map.ready().empty()&&other_map.garden.player()->alive&&
      other_map.garden.world().map().map_id()=="desert","non-Garden entry changed its existing path");
  const auto old=canceled.garden.player().value();
  garden.enqueue_kill(old.life);
  require(!driver.advance(true).empty()&&!canceled.advance(false).empty()&&!canceled.garden.player()->alive,
      "ordinary death did not publish for the opted-in guest");
  require(!canceled.send(wire::Writer{}.varuint(8).varuint(76).varuint(9).varuint(56).u8(2)
               .varuint(10).varuint(62)).empty(),"ordinary Continue did not return to picker");
  (void)canceled.ready(11);
  require(!driver.advance(true).empty()&&!canceled.advance(false).empty()&&canceled.garden.player()->alive&&
      canceled.garden.player()->life!=old.life,"ordinary respawn was changed by fresh Ready batching");
  std::cout<<"Fresh Ready: cancellation, before/after assignment disconnect, route/respawn and legacy checked\n";
}
void check_transfer_history(const std::filesystem::path& root) {
  using app::TransferPhase;
  const auto a=core::AccountId(1), b=core::AccountId(2);
  const auto ca=core::ConnectionId(1), cb=core::ConnectionId(2);
  candidate_test::GardenAuthority first(root,false,true,std::nullopt,true);
  candidate_test::GardenAuthority second(first.shared_world(),b);
  auto& router=*first.shared_world()->router;
  auto& garden=first.world();
  const auto aLife=first.join(ca).life, bLife=second.join(cb).life;
  for (unsigned i=0;i<8192;++i) {
    const auto row=router.transfer(i%2?a:b,core::ConnectionId(99),aLife,"desert",{},
                                   "history-"+std::to_string(i));
    require(row.reason=="stale-life-or-controller","transfer history fixture did not retain rejection");
  }
  const auto ax=router.transfer(a,ca,aLife,"desert",{},"a-first");
  const auto bx=router.transfer(b,cb,bLife,"ocean",{},"b-first");
  require(ax.phase==TransferPhase::active && bx.phase==TransferPhase::active,
          "independent transfers cannot commit on populated history");
  auto& desert=first.world();
  auto& ocean=second.world();
  const auto replay=[&](core::AccountId id,std::string map,std::string key) {
    return router.transfer(id,{}, {},std::move(map),{},std::move(key));
  };
  require(router.transfer(a,ca,ax.destination_life,"ocean",{},"pending-a").reason=="transfer-pending",
          "a second transfer started before the receiving scene was acknowledged");
  router.confirm_projection(a,garden);
  router.confirm_projection(a,ocean);
  router.confirm_projection(b,desert);
  require(replay(a,"desert","a-first").phase==TransferPhase::active &&
          replay(b,"ocean","b-first").phase==TransferPhase::active,
          "a stale or wrong-account map completed a transfer");
  router.confirm_projection(a,desert);
  router.confirm_projection(a,desert);
  const auto completed=replay(a,"desert","a-first");
  require(completed.replayed && completed.phase==TransferPhase::completed &&
          replay(a,"ocean","a-first").reason=="operation-conflict" &&
          replay(b,"ocean","b-first").phase==TransferPhase::active,
          "a valid or duplicate receipt altered unrelated/replayed history");

  const auto secondAx=router.transfer(a,ca,ax.destination_life,"garden",{},"a-retired");
  require(secondAx.phase==TransferPhase::active,"completed history prevented the next transfer");
  router.confirm_projection(a,desert);
  require(replay(a,"garden","a-retired").phase==TransferPhase::active,
          "the previous destination completed a newer transfer");
  first.leave(ca);
  router.retire_persisted_account(a);
  require(replay(b,"ocean","b-first").phase==TransferPhase::active &&
          !router.operations().contains({a,"a-retired"}),
          "retirement kept stale transfer history or lost another guest's operation");

  const auto newConnection=core::ConnectionId(3);
  const auto freshLife=first.join(newConnection).life;
  const auto again=router.transfer(a,newConnection,freshLife,"desert",{},"a-first");
  require(again.phase==TransferPhase::active && !again.replayed,
          "retired guest's old index blocked a fresh transfer");
  router.confirm_projection(a,first.world());
  router.confirm_projection(b,ocean);
  require(replay(a,"desert","a-first").phase==TransferPhase::completed &&
          replay(b,"ocean","b-first").phase==TransferPhase::completed,
          "one of the independent new or outstanding operations did not reconfirm");

  for (unsigned i=0;router.operations().size()<16384;++i) {
    const auto rejected=router.transfer(core::AccountId(9),{},{},"garden",{},"fill-"+std::to_string(i));
    require(rejected.reason=="stale-life-or-controller","history failed to reach its original cap");
  }
  require(router.transfer(a,newConnection,again.destination_life,"garden",{},"over-cap").reason==
              "transfer-capacity" &&
          replay(a,"desert","a-first").phase==TransferPhase::completed &&
          router.operations().size()==16384,"optimization changed capped history or idempotency");
  std::cout<<"Indexed candidate transfer checks: mixed history, two owners, stale receipt, retirement and cap\n";
}

void check_home_picker(const std::filesystem::path& root) {
  namespace cf=wire::candidate::cf6185d2;
  using wire::Writer;
  using Session=candidate_test::LocalProofSession;
  candidate_test::GardenAuthority authority(root,false,true);
  require(authority.home_map_mask()==31 && authority.home_map(4) && authority.home_map(4)->map_id()=="hel" &&
          !authority.home_map(5) && !authority.home_map(7) && !authority.home_map(16) &&
          !authority.home_map(17),"native picker advertised a non-main map");
  Session session(authority,true);
  cf::Codec client;
  core::ConnectionId connection(1);
  const auto send=[&](Writer inner,unsigned epoch=1) {
    cf::transform_reliable_payload(inner.bytes);
    auto frames=session.receive(connection,client.encode_client(Writer{}.u8(1).varuint(epoch).append(inner.bytes).bytes));
    for (auto& packet:frames) packet=client.decode_server(packet);
    return frames;
  };
  const auto open=[&](std::string_view guest) {
    client.reset();
    for (const auto& packet:session.open(connection,Writer{}.u8(48).cstring(cf::protocol_version)
        .cstring(guest).cstring(cf::resource_build).bytes)) (void)client.decode_server(packet);
    require(send(Writer{}.varuint(1).varuint(30)).size()==1,"no initial map request");
    require(send(Writer{}.varuint(2).varuint(83).u8(1).u8(1).cstring("test").cstring("").cstring("en")).size()==1,
            "no initial home frame");
  };
  const auto pick=[](unsigned seq,unsigned row) {return Writer{}.varuint(seq).varuint(45).varuint(row);};
  const auto ready=[](unsigned seq) {return Writer{}.varuint(seq).varuint(104).u8(1);};
  open("");
  require(send(pick(3,1),2).empty() && send(pick(3,5)).empty() && send(pick(3,7)).empty() &&
          send(pick(3,1).varuint(4).varuint(99)).empty() &&
          send(Writer{}.varuint(3).varuint(45).u8(0x80)).empty() &&
          send(ready(5).append(pick(6,2).bytes)).empty(),
          "invalid/unavailable/partial selector applied");
  auto requested=send(Writer{}.varuint(3).varuint(97).f32(1).append(pick(4,1).bytes));
  require(requested.size()==1 && !authority.player() && authority.world().map().map_id()=="garden",
          "click before Ready mutated the world");
  wire::Reader reply(requested.front());
  require(reply.u8()==1 && reply.varuint()==1 && reply.varuint()==3 && reply.varuint()==4,
          "selection ack missing or out of sequence");
  (void)reply.varuint();
  require(reply.varuint()==1 && reply.u16()==0 && reply.u32()==cf::fixture_region &&
          reply.u8()==0 && reply.u32()==65539,"preview did not replace exactly the region");
  require(send(pick(4,2)).empty(),"replayed selector replaced the preview");
  const auto cancel=[](unsigned seq){return Writer{}.varuint(seq).varuint(104).u8(0);};
  require(send(ready(5).append(cancel(6).bytes)).size()==1 && !authority.player(),
          "cancelled Ready started a life or failed to acknowledge");
  require(send(cancel(6).append(ready(7).bytes)).size()==1 && authority.world().map().map_id()=="desert" &&
          authority.player()->alive,"selection did not take effect on Ready");
  auto& desert=authority.world();
  const auto first=authority.player().value();
  require(send(pick(8,2)).empty() && authority.world().map().map_id()=="desert",
          "a live game bypassed portals");
  world::Loadout gear{};
  gear[0]={world::Petal::rose,world::Rarity::rare};
  desert.enqueue_level(first.owner,42);
  desert.enqueue_talents(first.owner,{7});
  desert.enqueue_loadout(first.owner,gear);
  for (const auto& packet:session.advance()) (void)client.decode_server(packet);
  session.close(connection);
  connection=core::ConnectionId(2);
  open("cf-test-guest");
  require(send(pick(3,2)).size()==1,"could not preview Ocean");
  session.close(connection);
  require(authority.world().map().map_id()=="desert" && authority.player()->life==first.life,
          "closing in preview lost original player");
  connection=core::ConnectionId(3);
  open("cf-test-guest");
  require(send(pick(3,3).append(pick(4,2).bytes).append(ready(5).bytes)).size()==2 &&
          authority.world().map().map_id()=="ocean" && !desert.bodies().find(first.id),
          "last coalesced choice lost or previous actor not removed");
  const auto ocean=authority.persistent_snapshot().value();
  require(ocean.level==42 && ocean.talents.contains(7) && ocean.name==first.name && ocean.loadout==gear,
          "switch lost server-owned name, gear, talents or level");
  authority.world().enqueue_kill(ocean.life);
  for (const auto& packet:session.advance()) (void)client.decode_server(packet);
  require(!authority.player()->alive && send(pick(6,0)).empty(),"death modal bypassed");
  require(send(Writer{}.varuint(6).varuint(76).varuint(7).varuint(56).u8(2)
               .varuint(8).varuint(62)).size()==1,"no Continue lobby");
  require(send(pick(9,0)).size()==1 && send(cancel(10)).size()==1 && !authority.player()->alive &&
          send(cancel(10).append(ready(11).bytes)).empty(),"death lobby cancellation blocked a subsequent Ready");
  require(session.advance().size()==1 && authority.player()->alive &&
          authority.world().map().map_id()=="garden" && authority.persistent_snapshot()->loadout==gear &&
          authority.world().profile(authority.player()->id)->status.spawn_protected_until>=authority.world().elapsed()+4.9,
          "cross-map respawn failed or lost protection");
  // The client may leave the document before Continue, or after Continue
  // but before Ready. A new document cannot display the old death transition.
  auto& garden=authority.world();
  const auto& points=garden.map().checkpoints();
  const auto& cp=*std::max_element(points.begin(),points.end(),[](const auto& a,const auto& b) {
    return a.level<b.level;
  });
  garden.restore_checkpoint(first.owner,{"garden",cp.id,cp.level,19,0,true});
  for (unsigned attempt=0;attempt<2;++attempt) {
    const auto old=authority.player().value();
    garden.enqueue_kill(old.life);
    require(session.advance().size()==1 && !authority.player()->alive,"did not settle Garden death");
    if (attempt) require(send(Writer{}.varuint(6).varuint(76).varuint(7).varuint(56).u8(2)
                        .varuint(8).varuint(62)).size()==1,"missing Continue before disconnect");
    session.close(connection);
    connection=core::ConnectionId(connection.value()+1);
    open("cf-test-guest");
    require(!authority.player()->alive && authority.player()->life==old.life &&
            garden.checkpoint_progress(first.owner)->death_count==attempt,
            "reopening without Ready revived the player or consumed a checkpoint");
    require(send(ready(5)).size()==1 && authority.player()->alive && authority.player()->life!=old.life &&
            !garden.bodies().find(old.id),"rejoining a dead account projected its corpse instead of a new life");
    const auto fresh=authority.persistent_snapshot().value();
    const auto& protection=garden.profile(authority.player()->id)->status;
    require(fresh.name==first.name && fresh.account==first.owner && fresh.level==42 && fresh.talents.contains(7) &&
            fresh.loadout==gear && fresh.health>0 && fresh.checkpoint && fresh.checkpoint->checkpoint_id==cp.id &&
            fresh.checkpoint->death_count==attempt+1 && protection.invulnerable_until>=garden.elapsed()+4.9 &&
            protection.spawn_protected_until>=garden.elapsed()+4.9 && !garden.petal_states().empty(),
            "dead reconnect lost identity, gear, protection or checkpoint accounting");
    require(send(ready(5)).empty() && authority.player()->life==fresh.life,
            "retransmitted Ready produced another life");
  }
  session.close(connection);
  connection=core::ConnectionId(connection.value()+1);
  open("cf-test-guest");
  require(send(pick(3,4)).size()==1 && authority.world().map().map_id()=="garden" &&
          send(ready(5)).size()==1 && authority.world().map().map_id()=="hel" &&
          authority.player()->alive && authority.persistent_snapshot()->loadout==gear,
          "Hel preview must commit only on Ready and preserve the owned loadout");
  const auto hel=authority.player().value();
  session.close(connection);
  connection=core::ConnectionId(connection.value()+1);
  open("cf-test-guest");
  require(send(ready(5)).size()==1 && authority.world().map().map_id()=="hel" &&
          authority.player()->life==hel.life && authority.player()->position==hel.position,
          "Hel reconnect replaced a living player");
  require(send(Writer{}.varuint(6).varuint(76).varuint(7).varuint(56).u8(4).varuint(8).varuint(62)).size()==1 &&
          !authority.player() && authority.world().map().map_id()=="garden" &&
          send(ready(9)).size()==1 && authority.player()->alive &&
          authority.persistent_snapshot()->loadout==gear, "Abandon from Hel did not safely return to Garden");
  std::cout<<"Native home picker: preview, coalesced choices, fresh life, reconnect, death and retained gear\n";
}

void check_voluntary_quit(const std::filesystem::path& root) {
  namespace cf=wire::candidate::cf6185d2;
  using wire::Writer;
  candidate_test::GardenAuthority authority(root,false,true);
  candidate_test::LocalProofSession session(authority,true);
  authority.prepare_persistent_name("LeaveTest");
  core::ConnectionId connection(11);
  cf::Codec client;
  const auto send=[&](Writer inner,unsigned epoch=1) {
    cf::transform_reliable_payload(inner.bytes);
    auto packets=session.receive(connection,client.encode_client(
        Writer{}.u8(1).varuint(epoch).append(inner.bytes).bytes));
    for (auto& packet:packets) packet=client.decode_server(packet);
    return packets;
  };
  const auto open=[&](std::string_view name) {
    client.reset();
    for (const auto& packet:session.open(connection,Writer{}.u8(48).cstring(cf::protocol_version)
        .cstring(name).cstring(cf::resource_build).bytes)) (void)client.decode_server(packet);
    require(send(Writer{}.varuint(1).varuint(30)).size()==1,"no initial quit test map request");
    require(send(Writer{}.varuint(2).varuint(83).u8(1).u8(1).cstring("fixture").cstring("").cstring("en")).size()==1,
            "no quit test home projection");
  };
  const auto ready=[](unsigned seq){return Writer{}.varuint(seq).varuint(104).u8(1);};
  const auto leave=[](unsigned seq,unsigned status){return Writer{}.varuint(seq).varuint(76)
      .varuint(seq+1).varuint(56).u8(status).varuint(seq+2).varuint(62);};
  open("");
  require(send(Writer{}.varuint(3).varuint(45).varuint(1)).size()==1 &&
          send(ready(5)).size()==1 && authority.world().map().map_id()=="desert","quit test did not enter Desert");
  auto& desert=authority.world();
  auto actor=authority.player().value();
  world::Loadout gear{};
  gear[0]={world::Petal::rose,world::Rarity::rare};
  desert.enqueue_level(actor.owner,42);
  desert.enqueue_talents(actor.owner,{7});
  desert.enqueue_loadout(actor.owner,gear);
  for (const auto& packet:session.advance()) (void)client.decode_server(packet);
  // Early, late, wrong-epoch and death exits cannot retire a live flower.
  require(send(Writer{}.varuint(6).varuint(76).varuint(7).varuint(56).u8(3)).empty() &&
          send(Writer{}.varuint(6).varuint(62)).empty() &&
          send(leave(6,2)).empty() && send(leave(6,5)).empty() && send(leave(6,3),2).empty() &&
          send(leave(7,3)).empty() && send(leave(6,3).append(ready(9).bytes)).empty() &&
          authority.player()->id==actor.id,"malformed quit mutated the active run");
  const auto wait=send(leave(6,3));
  require(wait.size()==1 && !session.active() && !authority.player() &&
          !desert.bodies().find(actor.id) && authority.world().map().map_id()=="garden",
          "native Abandon game did not leave an active run and restore the Garden picker");
  require(send(leave(6,3)).empty(),"duplicate quit did not stay idempotent");
  const auto ack=wait.front();
  wire::Reader r(ack);
  require(r.u8()==1 && r.varuint()==1 && r.varuint()!=0 && r.varuint()==8,
          "voluntary quit lobby did not acknowledge native leave command");
  const auto inside_spawn=[&](const auto& fresh) {
    const auto& areas=authority.world().map().respawn_areas();
    return std::any_of(areas.begin(),areas.end(),[&](const auto& area){
      const auto [x,y]=fresh.position;
      const auto& b=area.bounds;
      return x>=b.min_x+fresh.radius && x<=b.max_x-fresh.radius &&
             y>=b.min_y+fresh.radius && y<=b.max_y-fresh.radius;
    });
  };
  const auto confirm_spawn=[&] {
    auto fresh=authority.player().value();
    const auto snap=authority.persistent_snapshot().value();
    const auto& p=authority.world().profile(fresh.id)->status;
    require(fresh.alive && snap.health==snap.max_health && inside_spawn(fresh) &&
            p.invulnerable_until>=authority.world().elapsed()+4.9 &&
            p.spawn_protected_until>=authority.world().elapsed()+4.9 &&
            snap.name=="LeaveTest" && snap.account==actor.owner && snap.level==42 &&
            snap.loadout==gear && snap.talents.contains(7),"voluntary quit did not preserve account and safe Garden spawn");
    return fresh;
  };
  require(send(leave(6,3).append(ready(9).bytes)).size()==1,"replayed exit suppressed an explicit Ready");
  const auto garden=confirm_spawn();
  require(send(leave(10,3)).size()==1 && !authority.player(),"second native quit did not clear the flower");
  session.close(connection);
  connection=core::ConnectionId(12);
  open("cf-test-guest");
  require(send(ready(5)).size()==1,"same-process quit then reload did not show Ready");
  const auto second=confirm_spawn();
  require(second.life!=garden.life && (second.position-garden.position).length()>1.,
          "Garden reused a life or always spawned at one fixed point");
  require(send(leave(6,3)).size()==1 &&
          send(Writer{}.varuint(9).varuint(45).varuint(2)).size()==1 &&
          send(ready(10)).size()==1 && authority.world().map().map_id()=="ocean" &&
          authority.persistent_snapshot()->loadout==gear,"explicit Ocean selection did not override default Garden");
  auto& ocean=authority.world();
  const auto sea=authority.player().value();
  const auto worn_before_quit=authority.persistent_snapshot()->loadout;
  const auto queued_unequip=Writer{}.varuint(11).varuint(61).u8(0)
      .varuint(world::client_petal(worn_before_quit[0].kind))
      .u8(world::client_rarity(worn_before_quit[0].rarity));
  // A user clicking while the latest in-run edit has not been ACKed can
  // send the two requests together. Abandon must win before applying
  // the pending edit, without discarding or changing any owned item.
  const auto abandon=queued_unequip.bytes;
  require(send(queued_unequip).empty(),"quit test edit unexpectedly published early");
  require(send(Writer{}.append(abandon).append(leave(12,4).bytes)).size()==1 &&
          !authority.player() && authority.world().map().map_id()=="garden" &&
          !ocean.bodies().find(sea.id),"portrait Abandon or a retransmitted equipment edit stalled return to lobby");
  require(send(Writer{}.append(abandon).append(leave(12,4).bytes).append(ready(15).bytes)).size()==1 &&
          authority.persistent_snapshot()->loadout==worn_before_quit,
          "stale equipment or leave replay stalled Ready or applied during Abandon");
  confirm_spawn();
  auto& garden_after_quit=authority.world();
  const auto victim=authority.player().value();
  // Client view may be one authoritative tick behind combat. Its click
  // remains Abandon (status 3), even after the server published death.
  garden_after_quit.enqueue_kill(victim.life);
  for (const auto& packet:session.advance()) (void)client.decode_server(packet);
  require(authority.player() && !authority.player()->alive,"quit race test did not settle death");
  // Simulate a newly coalesced (not retransmitted) live gear request
  // from the old view and the full Abandon triple arriving after death.
  const auto fresh_edit=Writer{}.varuint(16).varuint(61).u8(0)
      .varuint(world::client_petal(worn_before_quit[0].kind))
      .u8(world::client_rarity(worn_before_quit[0].rarity)).bytes;
  const auto fresh_quit=Writer{}.append(fresh_edit).append(leave(17,3).bytes).bytes;
  const auto compact=[](unsigned seq,unsigned next) {return Writer{}.varuint(seq).varuint(76)
      .varuint(next).varuint(62);};
  require(send(compact(16,17)).empty() && authority.player() && !authority.player()->alive,
          "a compact voluntary leave must not replace the explicit dead-run status");
  require(send(Writer{}.append(fresh_quit).append(ready(20).bytes)).empty() && authority.player() &&
          !authority.player()->alive,"a racing Abandon allowed an embedded Ready");
  require(send(Writer{}.append(fresh_quit)).size()==1 && !authority.player() && !session.active(),
          "a native Abandon coalesced with a fresh edit and racing death stayed at Loading");
  require(send(ready(20)).size()==1,"Abandon after death did not enable deliberate Ready");
  confirm_spawn();
  require(send(compact(21,22)).empty() && session.active(),
          "compact leave was accepted without an explicit alternate home choice");
  require(send(leave(21,3)).size()==1 &&
          send(compact(24,25)).empty(), "compact leave must not be processed from the lobby");
  require(send(Writer{}.varuint(24).varuint(45).varuint(2)).size()==1 &&
          send(ready(25)).size()==1 && authority.world().map().map_id()=="ocean",
          "no active selected home for the compact quit test");
  const auto second_ocean=authority.player().value();
  require(send(Writer{}.varuint(26).varuint(76)).empty() &&
          send(compact(26,28)).empty() && send(compact(26,27),2).empty() &&
          send(compact(26,27).append(ready(28).bytes)).empty() &&
          session.active() && authority.player()->id==second_ocean.id,
          "partial, out-of-order or compound compact leave mutated the active run");
  require(send(compact(26,27)).size()==1 && !session.active() && !authority.player() &&
          authority.world().map().map_id()=="garden" && !ocean.bodies().find(second_ocean.id),
          "native compact Abandon after selecting an alternate start stayed Loading");
  require(send(compact(26,27)).empty() &&
          send(compact(26,27).append(ready(28).bytes)).size()==1,
          "replayed compact Abandon suppressed deliberate Ready or left twice");
  confirm_spawn();
  std::cout<<"Native voluntary quit: compact and status forms, pending edit, replay, death race, Garden and chosen map\n";
}

struct Leg {
  std::string_view from, to;
  std::string_view portal;
  unsigned kind;
  world::Mob target;
};
constexpr std::array<Leg,11> route{{
    {"garden","desert","111",2,world::Mob::cactus}, {"desert","jungle","150",4,world::Mob::leafbug},
    {"jungle","ocean","153",3,world::Mob::starfish}, {"ocean","garden","151",1,world::Mob::ladybug},
    {"garden","sewers","113",17,world::Mob::silverfish}, {"sewers","garden","12",1,world::Mob::ladybug},
    {"garden","factory","264",19,world::Mob::spider_mecha}, {"factory","garden","28",1,world::Mob::ladybug},
    {"garden","ant_hell","115",7,world::Mob::ant_soldier},
    {"ant_hell","jungle","49",4,world::Mob::leafbug},
    {"jungle","garden","137",1,world::Mob::ladybug},
}};
}
int main(int argc,char** argv) {
  if (argc==3 && std::string_view(argv[2])=="--death-source-only") {
    try { check_session_death_source(argv[1]); }
    catch (const std::exception& error) { std::cerr<<error.what()<<"\n"; return 1; }
    return 0;
  }
  if (argc!=2) return 2;
  using namespace florr;
  try {
    check_session_death_source(argv[1]);
    check_public_fresh_ready_uses_existing_world_step(argv[1]);
    check_fresh_ready_cancellation_and_legacy(argv[1]);
  } catch (const std::exception& error) {
    std::cerr<<error.what()<<"\n";
    return 1;
  }
  check_transfer_history(argv[1]);
  check_home_picker(argv[1]);
  check_voluntary_quit(argv[1]);
  candidate_test::GardenAuthority authority(argv[1],false,true);
  auto connection=core::ConnectionId(1);
  namespace cf=wire::candidate::cf6185d2;
  candidate_test::LocalProofSession session(authority,true);
  cf::Codec client;
  unsigned sequence=7;
  const auto open=[&](std::string_view guest) {
    client.reset();
    sequence=7;
    const auto frames=session.open(connection,wire::Writer{}.u8(48).cstring(cf::protocol_version)
        .cstring(guest).cstring(cf::resource_build).bytes);
    require(frames.size()==2,"profile responses");
    for (const auto& frame:frames) (void)client.decode_server(frame);
    const auto request=[&](wire::Writer request) {
      cf::transform_reliable_payload(request.bytes);
      const auto frames=session.receive(connection,client.encode_client(
          wire::Writer{}.u8(1).varuint(1).append(request.bytes).bytes));
      require(frames.size()==1,"entry scene response");
      (void)client.decode_server(frames[0]);
    };
    request(wire::Writer{}.varuint(1).varuint(30));
    request(wire::Writer{}.varuint(2).varuint(83).u8(1).u8(1).cstring("fixture").cstring("").cstring("en"));
    request(wire::Writer{}.varuint(6).varuint(104).u8(1));
  };
  open("");
  auto& router=*authority.shared_world()->router;
  for (unsigned i=0;i<8192;++i) {
    const auto owner=core::AccountId(i%2?1:90);
    const auto old=router.transfer(owner,core::ConnectionId(99),{},"desert",{},
                                  "native-history-"+std::to_string(i));
    require(old.reason=="stale-life-or-controller","native receipt fixture failed to retain route history");
  }
  const auto advance=[&](unsigned expected_kind,std::string_view destination={}) {
    const auto frames=session.advance();
    require(frames.size()==1,"single player's scene not projected");
    const auto logical=client.decode_server(frames[0]);
    wire::Reader reader(logical);
    require(reader.u8()==1 && reader.varuint()==1,"snapshot envelope");
    const auto tick=reader.varuint();
    (void)reader.varuint(); // command acknowledgement
    (void)reader.varuint(); // block length
    const auto deleted=reader.varuint();
    (void)reader.u16();
    bool old_region_deleted=false;
    for (std::uint32_t i=0;i<deleted;++i)
      old_region_deleted|=core::WireHandle(reader.u32()).slot()==3;
    (void)reader.u8();
    if (expected_kind && authority.world().map().map_id()==destination) {
      require(old_region_deleted,"previous native region survived transfer");
      const auto handle=reader.u32();
      require(core::WireHandle(handle).slot()==3 && reader.u8()==158 &&
                  reader.varuint()==3 && reader.varuint()==2 && reader.varuint()==1,
              "destination region geometry was not initialized");
      (void)reader.take(19); // rotation, parent, Y/X/radius, flags
      require(reader.u32()==handle && reader.u8()==156 &&
                  reader.varuint()==1 && reader.varuint()==(50u^1u) &&
                  reader.varuint()==expected_kind,"client baseline used the wrong map ID");
      (void)session.receive(connection,client.encode_client(
          wire::Writer{}.u8(2).varuint(1).varuint(tick).bytes));
    } else {
      require(!old_region_deleted,"unexpected region change");
    }
  };
  const auto control=[&](unsigned sequence,float angle,float distance) {
    auto inner=wire::Writer{}.varuint(sequence).varuint(7).varuint(4)
        .f32(angle).f32(distance).u8(255).f32(1);
    cf::transform_reliable_payload(inner.bytes);
    require(session.receive(connection,client.encode_client(
        wire::Writer{}.u8(1).varuint(1).append(inner.bytes).bytes)).empty(),
        "clocked control should not step the world");
    advance(0);
  };
  for (const auto& leg:route) {
    auto& source=authority.world();
    require(source.map().map_id()==leg.from,leg.from);
    const auto old=authority.player().value();
    const auto portal=std::find_if(source.map().warps().begin(),source.map().warps().end(),
        [&](const auto& p){return p.kind=="warp" && p.map==leg.to &&
            p.id.ends_with(std::string("/")+std::string(leg.portal));});
    require(portal!=source.map().warps().end(),"authored entrance missing");
    // Pre-position outside the trigger. Only encoded gameplay commands
    // can move the player through the actual authored entrance.
    auto* body=source.bodies().find(old.id);
    require(body,"missing source body");
    bool approach=false;
    for (int radius=40;radius<=440 && !approach;radius+=10) {
      for (unsigned ray=0;ray<16;++ray) {
        const double angle=ray*6.283185307179586/16;
        const core::Vec2 d{std::cos(angle)*radius,std::sin(angle)*radius};
        const auto pt=portal->position+d;
        if (std::any_of(source.map().warps().begin(),source.map().warps().end(),
                [&](const auto& warp){return warp.kind=="warp" && warp.contains(pt);})) continue;
        bool clear=true;
        for (int n=0;n<=10;++n)
          clear&=!source.map().blocked(portal->position+d*(n/10.0),old.collision_radius);
        if (!clear) continue;
        body->position=pt;
        approach=true;
        break;
      }
    }
    require(approach,"no safe playable approach to authored entrance");
    advance(0);
    for (int step=0;step<70 && !portal->contains(authority.player()->position);++step) {
      const auto delta=portal->position-authority.player()->position;
      control(sequence++,static_cast<float>(std::atan2(delta.y,delta.x)),100);
    }
    require(portal->contains(authority.player()->position),
            std::string(leg.from)+": wire movement never entered the portal");
    control(sequence++,0,0);
    for (int step=0;step<10;++step) advance(0);
    require(authority.world().map().map_id()==leg.from,"portal skipped its real dwell");
    for (int step=0;step<15 && authority.world().map().map_id()==leg.from;++step)
      advance(leg.kind,leg.to);
    require(authority.world().map().map_id()==leg.to,
            std::string("authoritative portal did not transition to ")+std::string(leg.to));
    const auto arrived=authority.player().value();
    require(old.life!=arrived.life && !source.bodies().find(old.id),"source life leaked");
    require(!authority.world().map().blocked(arrived.position,arrived.collision_radius),
            "destination blocked");
    session.close(connection);
    connection=core::ConnectionId(connection.value()+1);
    open("cf-test-guest");
    const auto resumed=authority.player().value();
    require(arrived.id==resumed.id && arrived.life==resumed.life &&
                authority.world().map().map_id()==leg.to,"rejoin restored the wrong map or life");
    bool moved=false;
    for (const auto angle:std::array<float,4>{0,1.5707963f,3.1415927f,4.712389f}) {
      control(sequence++,angle,95);
      if ((authority.player()->position-resumed.position).length()>0.5) {
        moved=true;
        break;
      }
    }
    require(moved && authority.world().map().map_id()==leg.to,
            "post-rejoin control never reached the destination world");
    control(sequence++,0,0);
    auto& destination=authority.world();
    // Standardize health/armor and put a biome-specific test mob at a live
    // Basic petal. This checks the actual shared combat engine in each map,
    // not official per-mob damage, natural ecology, or browser attack timing.
    core::EntityId target;
    for (const auto& slot:destination.petal_states()) {
      const auto petal=destination.view(slot.entity);
      if (!petal || !petal->alive || destination.map().shortcut(petal->position) ||
          destination.map().blocked(petal->position,12)) continue;
      target=destination.spawn_mob(leg.target,petal->position,12,100);
      break;
    }
    require(target.valid(),"could not place a local combat target");
    auto* mob=destination.profile(target);
    mob->armor=0;
    for (int step=0;step<4;++step) {
      const auto current=destination.view(target);
      if (!current || current->health<100) break;
      advance(0);
    }
    require(destination.view(target).has_value() &&
                destination.view(target)->health<100,std::string(leg.to)+": Basic petal never landed a real hit");
    destination.erase_entity(target);
    std::cout << leg.from << " -> " << leg.to
              << ": transfer, rejoin, movement, and Basic hit\n";
  }
}
