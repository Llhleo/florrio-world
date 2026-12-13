#include "app/candidate/cf6185d2_lifecycle.hpp"
#include "candidate_garden_session.hpp"
#include "core/json.hpp"

#include <array>
#include <filesystem>
#include <iostream>
#include <set>
#include <stdexcept>

namespace {
using namespace florr;
namespace cf=app::candidate::cf6185d2;
void check(bool ok,std::string_view reason) {
  if (!ok) throw std::runtime_error(std::string(reason));
}
void check_map(const std::filesystem::path& root,const core::JsonValue& entry,
               const std::shared_ptr<const world::WorldCatalog>& catalog) {
  const auto name=entry.at("mapId").as_string();
  world::WorldInstance map(core::WorldInstanceId(1),
      world::GardenMap::load(root/"data/maps"/entry.at("compiled").as_string(),
                            entry.at("sha256").as_string()),42,catalog);
  const core::AccountId owner(1), other(2);
  const core::ConnectionId socket(10), foreign(11);
  map.enqueue_fixture("empty");
  map.enqueue_name(owner,"Lifecycle");
  map.enqueue_join(owner,socket);
  map.step(.05);
  const auto first=*map.players().find_connection(socket);
  check(first.phase==sim::PlayerPhase::alive && first.life.valid(),"no authoritative initial player");
  check(!cf::queue_bound_respawn(map,owner,socket,first.life),"living player could force a respawn");
  map.enqueue_kill(first.life); // controlled death, not a network command
  map.step(.05);
  check(map.players().find_connection(socket)->phase==sim::PlayerPhase::dead &&
            !map.bodies().find(first.body)->alive,"death did not settle");
  check(!cf::queue_bound_respawn(map,owner,foreign,first.life),"unknown socket controls respawn");
  check(!cf::queue_bound_respawn(map,other,socket,first.life),"wrong account controls respawn");
  check(!cf::queue_bound_respawn(map,owner,socket,core::LifeId{}),"missing life controls respawn");
  check(cf::queue_bound_respawn(map,owner,socket,first.life),"current dead life not accepted");
  map.step(.05);
  const auto second=*map.players().find_connection(socket);
  check(second.phase==sim::PlayerPhase::alive && second.life!=first.life &&
            !map.bodies().find(first.body),"new life not installed or corpse leaked");
  const auto respawn=map.view(second.body).value();
  const auto* profile=map.profile(second.body);
  check(profile && profile->status.invulnerable_until >= map.elapsed()+4.9 &&
             profile->status.spawn_protected_until >= map.elapsed()+4.9 &&
             respawn.name=="Lifecycle" &&
             !map.map().blocked(respawn.position,respawn.collision_radius),
        name+": respawn lost protection, nickname, or safe location");
  check(!cf::queue_bound_respawn(map,owner,socket,first.life),"stale life respawn accepted");
  bool moved=false;
  unsigned seq=1;
  for (const float angle:std::array<float,4>{0,1.5707963f,3.1415927f,4.712389f}) {
    check(map.enqueue_input(socket,second.life,{seq++,sim::input_baseline_bit,angle,100,255,1}),
          "new life did not accept control");
    map.step(.05);
    if ((map.view(second.body)->position-respawn.position).length()>0.5) {
      moved=true;
      break;
    }
  }
  check(moved,"new life did not move");
  map.enqueue_leave(socket,sim::LeaveKind::disconnected);
  map.step(.05);
  check(!cf::queue_bound_respawn(map,owner,socket,second.life),"disconnected socket remained bound");
  map.enqueue_join(owner,foreign);
  map.step(.05);
  check(map.players().find_connection(foreign)->life==second.life,"rejoin silently changed the life");
  std::cout << name << ": death, guarded respawn, protected motion and rejoin\n";
}
void check_transfer_camera_input(const std::filesystem::path& root) {
  namespace wirecf=wire::candidate::cf6185d2;
  candidate_test::GardenAuthority authority(root,true,true);
  candidate_test::LocalProofSession session(authority,true);
  wirecf::Codec client;
  const core::ConnectionId socket(1);
  const auto open=session.open(socket,wire::Writer{}.u8(48).cstring(wirecf::protocol_version)
      .cstring("").cstring(wirecf::resource_build).bytes);
  for (const auto& packet:open) (void)client.decode_server(packet);
  const auto transact=[&](wire::Writer command) {
    wirecf::transform_reliable_payload(command.bytes);
    return session.receive(socket,client.encode_client(
        wire::Writer{}.u8(1).varuint(1).append(command.bytes).bytes));
  };
  for (auto command:{wire::Writer{}.varuint(1).varuint(30),
      wire::Writer{}.varuint(2).varuint(83).u8(1).u8(1).cstring("fixture").cstring("").cstring("en"),
      wire::Writer{}.varuint(6).varuint(104).u8(1)}) {
    const auto response=transact(command);
    check(response.size()==1,"initial response missing from lifecycle");
    (void)client.decode_server(response.front());
  }

  const auto camera=[](unsigned n,float angle=1.57084f,float distance=61310.6f) {
    return wire::Writer{}.varuint(n).varuint(7).varuint(4).f32(angle).f32(distance).u8(255).f32(1);
  };
  const auto advance=[&](unsigned expected_ack) {
    const auto replies=session.advance();
    check(replies.size()==1,"missing transfer tick");
    const auto frame=client.decode_server(replies.front());
    wire::Reader packet(frame);
    check(packet.u8()==1 && packet.varuint()==1,"invalid transfer envelope");
    const auto tick=packet.varuint();
    const auto actual=packet.varuint();
    if (actual!=expected_ack) throw std::runtime_error("wrong transfer cursor at "+std::to_string(tick)+
      ": wanted "+std::to_string(expected_ack)+", saw "+std::to_string(actual));
    return tick;
  };
  check(transact(camera(7)).empty(),"implausible movement accepted before transfer");
  advance(6);
  const auto& warps=authority.world().map().warps();
  const auto portal=std::find_if(warps.begin(),warps.end(),[](const auto& warp) {
    return warp.kind=="warp" && warp.map=="desert";
  });
  check(portal!=warps.end(),"missing Desert portal");
  authority.world().bodies().find(authority.player()->id)->position=portal->position;
  unsigned arrived{};
  for (unsigned i=0;i<30 && authority.world().map().map_id()=="garden";++i) arrived=advance(6);
  check(authority.world().map().map_id()=="desert","missed transfer");
  const auto landing=authority.player()->position;
  check(session.receive(socket,client.encode_client(wire::Writer{}.u8(2).varuint(1).varuint(arrived).bytes)).empty(),
        "unexpected destination receipt reply");
  check(transact(camera(7,0)).empty(),"orthogonal input forced a projection");
  advance(6);
  check(transact(camera(8)).empty(),"noncontiguous input forced a projection");
  advance(6);
  check(transact(camera(7).varuint(8).varuint(99)).empty(),"unknown suffix forced a projection");
  advance(6);
  check(transact(camera(7)).empty(),"camera artifact applied synchronously");
  advance(7);
  check(authority.player()->position==landing && !authority.player()->attack,
        "camera artifact moved the player or applied an attack");
  check(transact(camera(7).append(camera(8,0.56f,330).bytes)).empty(),"mixed camera batch projected early");
  advance(8);
  check(authority.player()->position.x>landing.x && authority.player()->position.y>landing.y,
        "fresh controls did not resume after the camera artifact");
  for (unsigned i=0;i<20;++i) advance(8);
  check(transact(camera(9)).empty(),"stale camera input allowed outside the transfer window");
  advance(8);
  // Periodic native renderer reports carry no simulation input. A truncated,
  // malformed or mixed unknown tail must not advance the reliable cursor.
  const auto report=[](unsigned n,unsigned flags=2){
    return wire::Writer{}.varuint(n).varuint(15).u8(flags).u32(wirecf::fixture_region);
  };
  for (const auto& bad:{report(9,4),wire::Writer{}.varuint(9).varuint(15).u8(2).u16(0),
                        wire::Writer{}.varuint(9).varuint(97).f32(0),report(9).varuint(10).varuint(99)}) {
    check(transact(bad).empty(),"malformed renderer report flushed a frame");
    advance(8);
  }
  const auto still=authority.player()->position;
  check(transact(report(9).varuint(10).varuint(97).f32(1)).empty(),"renderer report stepped the world");
  advance(10);
  check(authority.player()->position==still && !authority.player()->attack,
        "a renderer report was applied as a player command");
  check(transact(report(11).append(camera(12,0.56f,330).bytes)).empty(),"coalesced controls applied early");
  advance(12);
  check(authority.player()->position!=still,"renderer report blocked the following real control");
}
void check_death_projection(const std::filesystem::path& root,bool suffix) {
  namespace wirecf=wire::candidate::cf6185d2;
  candidate_test::GardenAuthority authority(root);
  candidate_test::LocalProofSession session(authority,true);
  wirecf::Codec client;
  const core::ConnectionId socket(1);
  const auto open=session.open(socket,wire::Writer{}.u8(48).cstring(wirecf::protocol_version)
      .cstring("").cstring(wirecf::resource_build).bytes);
  for (const auto& packet:open) (void)client.decode_server(packet);
  const auto transact=[&](wire::Writer command) {
    wirecf::transform_reliable_payload(command.bytes);
    return session.receive(socket,client.encode_client(
        wire::Writer{}.u8(1).varuint(1).append(command.bytes).bytes));
  };
  for (auto command:{wire::Writer{}.varuint(1).varuint(30),
      wire::Writer{}.varuint(2).varuint(83).u8(1).u8(1).cstring("fixture").cstring("").cstring("en"),
      wire::Writer{}.varuint(6).varuint(104).u8(1)}) {
    const auto response=transact(command);
    check(response.size()==1,"initial response missing from lifecycle");
    (void)client.decode_server(response.front());
  }
  const auto before=authority.player().value();
  authority.world().enqueue_kill(before.life);
  const auto death=session.advance();
  check(death.size()==1,"settled death needs a native snapshot");
  const auto bytes=client.decode_server(death.front());
  wire::Reader packet(bytes);
  check(packet.u8()==1 && packet.varuint()==1 && packet.varuint()==4 &&
            packet.varuint()==6,"invalid death envelope");
  (void)packet.varuint(); // snapshot payload length
  const auto count=packet.varuint();
  (void)packet.take(2+4*count+1); // deletions and separator
  check(packet.u32()==wirecf::fixture_player && packet.u8()==156 &&
            packet.varuint()==1 && packet.varuint()==0 && packet.u8()==6,
        "native death status did not update the followed actor to layer 6");
  check(session.advance().empty(),"same corpse republished as a new death");
  check(transact(wire::Writer{}.varuint(7).varuint(7).varuint(4)
      .f32(0).f32(100).u8(255).f32(1)).empty(),"dead actor accepted movement");
  check(authority.player()->position==before.position && !authority.player()->alive,
        "dead actor moved or respawned without a verified command");
  const auto motion=[](unsigned sequence) {
    return wire::Writer{}.varuint(sequence).varuint(7).varuint(5).f32(0).f32(210).u8(255).f32(1);
  };
  const auto expect_ack=[&](unsigned sequence) {
    const auto replies=session.advance();
    check(replies.size()==1,"missing dead input acknowledgement");
    const auto bytes=client.decode_server(replies.front());
    wire::Reader ack(bytes);
    check(ack.u8()==1 && ack.varuint()==1,"invalid dead input envelope");
    const auto tick=ack.varuint();
    check(bytes==wirecf::WorldProjection(1,tick,sequence).packet(),
        "a dead input response must acknowledge without republishing an actor");
    const auto actor=authority.player().value();
    check(!actor.alive && !actor.attack && actor.position==before.position && actor.life==before.life,
          "acknowledging dead input must not simulate the actor");
  };
  expect_ack(7);
  check(transact(motion(7)).empty() && session.advance().empty(),"repeated input generated another ACK");
  check(transact(motion(10)).empty() && session.advance().empty(),"sequence gap incorrectly acknowledged");
  check(transact(motion(8).varuint(9).varuint(99)).empty() && session.advance().empty(),
        "unknown request incorrectly acknowledged valid prefix");
  // Exceed the maximum of a single reliable batch in total without ever
  // accepting an oversized packet, or reviving the player before Continue.
  for (unsigned n=8;n<80;n+=2) {
    check(transact(motion(n).append(motion(n+1).bytes)).empty(),"dead input was applied synchronously");
    expect_ack(n+1);
  }
  const auto continue_batch=[](std::uint8_t exit_status) {
    return wire::Writer{}.varuint(80).varuint(76)
        .varuint(81).varuint(56).u8(exit_status)
        .varuint(82).varuint(62);
  };
  check(transact(continue_batch(1)).empty(),"wrong exit status hid the death screen");
  check(transact(wire::Writer{}.varuint(83).varuint(104).u8(1)).empty(),
        "bare Ready bypassed the settled death screen");
  check(transact(continue_batch(2).varuint(83).varuint(104).u8(1)).empty(),
        "a Ready bundled with Continue skipped the lobby");
  check(transact(continue_batch(2).append(motion(84).bytes)).empty(),"gap after Continue was accepted");
  check(transact(continue_batch(2).varuint(83).varuint(99)).empty(),"unknown Continue suffix accepted");
  const auto lobby=suffix ? transact(continue_batch(2).append(motion(83).bytes)) : transact(continue_batch(2));
  check(lobby.size()==1,"verified native Continue batch did not lead back to Ready");
  const auto lobby_bytes=client.decode_server(lobby.front());
  wire::Reader waiting(lobby_bytes);
  check(waiting.u8()==1 && waiting.varuint()==1 && waiting.varuint()>4 &&
            waiting.varuint()==(suffix?83u:82u),"Continue needs to acknowledge its verified control suffix");
  (void)waiting.varuint();
  const auto erased=waiting.varuint();
  (void)waiting.u16();
  bool corpse=false;
  for (std::uint32_t i=0;i<erased;++i) corpse|=waiting.u32()==wirecf::fixture_player;
  check(corpse && !authority.player()->alive,"lobby did not remove the corpse safely");
  check(transact(wire::Writer{}.varuint(82).varuint(104).u8(1)).empty(),
        "stale post-death Ready accepted");
  check(transact(wire::Writer{}.varuint(84).varuint(104).u8(1)).empty(),
        "Ready stepped a clocked world synchronously");
  const auto fresh=session.advance();
  check(fresh.size()==1,"next authoritative edge did not project the new life");
  const auto next_bytes=client.decode_server(fresh.front());
  wire::Reader next(next_bytes);
  check(next.u8()==1 && next.varuint()==1 && next.varuint()>4 &&
            next.varuint()==84,"fresh life acknowledgement missing");
  (void)next.varuint();
  const auto deleted=next.varuint();
  (void)next.take(2+4*deleted+1);
  check(next.u32()==core::WireHandle::from_parts(1,2).value(),"new native actor reused stale handle");
  check(authority.player()->alive && authority.player()->life!=before.life &&
            authority.world().map().map_id()=="garden","respawn lost the authoritative life or region");
}

}
int main(int argc,char** argv) try {
  if (argc!=2) return 2;
  const std::filesystem::path root=argv[1];
  check_transfer_camera_input(root);
  check_death_projection(root,false);
  check_death_projection(root,true);
  const auto index=core::load_json(root/"data/maps/index.json",8*1024*1024);
  const auto catalog=std::make_shared<const world::WorldCatalog>(
      world::WorldCatalog::load(root/"data/catalog/catalog.json"));
  std::set<std::string> tested;
  for (const auto& entry:index.at("maps").items()) {
    if (!entry.at("enabled").as_bool()) continue;
    check_map(root,entry,catalog);
    tested.emplace(entry.at("mapId").as_string());
  }
  check(tested==std::set<std::string>{"garden","desert","ocean","jungle","hel","sewers","ant_hell",
                                     "factory","training_grounds"},"enabled-map set has changed");
} catch (const std::exception& e) {
  std::cerr << e.what() << '\n';
  return 1;
}
