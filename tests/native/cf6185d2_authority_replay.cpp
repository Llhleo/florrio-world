#include "candidate_garden_session.hpp"
#include "candidate_portal_trial.hpp"
#include "app/candidate/cf6185d2_projection.hpp"
#include "core/json.hpp"
#include "wire/candidate/cf6185d2_scene.hpp"
#include "wire/candidate/cf6185d2_hello.hpp"

#include <charconv>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>

namespace {
using namespace florr;
using namespace florr::wire;
using namespace florr::wire::candidate::cf6185d2;
using florr::candidate_test::LocalProofSession;
using florr::candidate_test::authority_projection;
using florr::candidate_test::initial_frames;

constexpr core::ConnectionId fixture_connection(10);

std::string hex(std::span<const std::uint8_t> bytes) {
  constexpr char digits[] = "0123456789abcdef";
  std::string result;
  result.reserve(bytes.size() * 2);
  for (auto byte : bytes) {
    result.push_back(digits[byte >> 4]);
    result.push_back(digits[byte & 15]);
  }
  return result;
}
Codec::Bytes from_hex(std::string_view line) {
  if (line.empty() || line.size() > 16384 || line.size() % 2)
    throw std::invalid_argument("Invalid native replay frame size");
  Codec::Bytes frame;
  const auto nibble = [](char value) {
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    throw std::invalid_argument("Invalid native replay frame encoding");
  };
  for (std::size_t i = 0; i < line.size(); i += 2)
    frame.push_back(static_cast<std::uint8_t>(16 * nibble(line[i]) + nibble(line[i+1])));
  return frame;
}

struct Motion {
  std::uint32_t ready_sequence;
  std::uint32_t sequence;
  CandidateControl control;
};
Motion read_motion(std::istream& frames, unsigned after_frame_count=0) {
  Codec incoming;
  std::uint32_t ready=0;
  std::string line;
  unsigned count=0;
  while (count++ < 48 && std::getline(frames,line)) {
    const auto msg=observe_bootstrap_frame(incoming.decode_client(from_hex(line)));
    if (!msg || msg->epoch != 1) continue;
    if (msg->kind == BootstrapObservation::Kind::ready_request && msg->tick_or_sequence >= 5)
      ready=std::max(ready,msg->tick_or_sequence);
    if (ready && count > after_frame_count && msg->kind == BootstrapObservation::Kind::moved_input &&
        msg->tick_or_sequence > ready && msg->control.has_value() && msg->control->buttons <= 255) {
      return {ready,msg->tick_or_sequence,*msg->control};
    }
  }
  throw std::runtime_error("No decoded native movement after real Ready");
}

std::string local_analogue(bool include_ready,std::uint32_t sequence=5) {
  Codec client;
  const auto v=[&client](Writer record) {
    transform_reliable_payload(record.bytes);
    return hex(client.encode_client(Writer{}.u8(1).varuint(1).append(record.bytes).bytes)) + "\n";
  };
  std::string input;
  if (include_ready) input += v(Writer{}.varuint(sequence).varuint(104).u8(1));
  input += v(Writer{}.varuint(sequence+1).varuint(7).varuint(4).f32(0).f32(100).u8(255).f32(1));
  return input;
}

void check_gate() {
  std::istringstream unrelated(local_analogue(false));
  bool rejected=false;
  try { (void)read_motion(unrelated); } catch (const std::runtime_error&) { rejected=true; }
  if (!rejected) throw std::runtime_error("Movement without Ready was accepted");
  std::istringstream ordered(local_analogue(true));
  const auto motion=read_motion(ordered);
  if (motion.sequence!=6 || motion.control.buttons!=4 || motion.control.distance!=100)
    throw std::runtime_error("Exact local analogue changed field order");
  std::istringstream old(local_analogue(true));
  rejected=false;
  try { (void)read_motion(old,2); } catch (const std::runtime_error&) { rejected=true; }
  if (!rejected) throw std::runtime_error("A movement before the triggering observation was accepted");
  std::istringstream ready_after_more_controls(local_analogue(true,7));
  const auto later=read_motion(ready_after_more_controls);
  if (later.ready_sequence!=7 || later.sequence!=8)
    throw std::runtime_error("A later real Ready sequence was not preserved");
}

// A private pipe for browser proof only (no listener, no external credentials,
// bounded input). A single process stays alive across synthetic socket changes.
void stdio_session(candidate_test::GardenAuthority& garden,bool lifecycle=false,bool route=false,bool isolated_portal=false,bool pyramid_trial=false,bool crystal_trial=false) {
  candidate_test::PortalTrial portal;
  LocalProofSession session(garden,lifecycle);
  bool encountered=false;
  std::string line;
  for (unsigned received=0;received<(route?2048u:512u) && std::getline(std::cin,line);++received) {
    if (line.size()>16432) throw std::length_error("Oversized candidate session command");
    std::istringstream in(line);
    std::string command,payload,trailing;
    unsigned id{};
    if (!(in>>command>>id) || !id || id>1024 || (lifecycle && id!=10 && !(route && id==11)))
      throw std::invalid_argument("Invalid fixture input");
    const core::ConnectionId connection(id);
    LocalProofSession::Frames replies;
    if (command=="OPEN" || command=="RX") {
      if (!(in>>payload) || (in>>trailing)) throw std::invalid_argument("Invalid fixture payload");
      replies=command=="OPEN" ? session.open(connection,from_hex(payload)) :
                                  session.receive(connection,from_hex(payload));
    } else if (command=="CLOSE" && !(in>>trailing)) {
      session.close(connection);
    } else if (route && command=="STAGE" && session.active() && (in>>payload) && !(in>>trailing)) {
      portal.stage(garden,payload,pyramid_trial,crystal_trial);
      // Empty scenes are initialized lazily. Apply the queued empty fixture
      // BEFORE the transfer so its staging reset cannot move an arriving actor.
      if (isolated_portal) {
        auto* destination=garden.shared_world()->router->open_admin_world(payload);
        if (!destination || !destination->players().records().empty() || destination->tick()!=0)
          throw std::runtime_error("Expected a new, unpopulated portal destination");
        destination->step(.05);
      }
      replies=session.advance();
    } else if (route && !pyramid_trial && !crystal_trial && (command=="TARGET" || command=="MUMMY") && session.active() && !(in>>trailing)) {
      portal.spawn(garden,command=="MUMMY");
      replies=session.advance();
    } else if (lifecycle && !route && command=="MANA-ENCOUNTER" && !encountered && !(in>>trailing)) {
      const auto actor=garden.player();
      if (!session.active() || !actor || !actor->alive) throw std::invalid_argument("Missing fixture player");
      encountered=true;
      world::Loadout loadout{};
      loadout[0]={world::Petal::magic_leaf,world::Rarity::common};
      garden.world().enqueue_loadout(actor->owner,loadout);
      replies=session.advance();
    } else if (lifecycle && !route && command=="ENCOUNTER" && !encountered && !(in>>trailing)) {
      // Private fixed-clock test pipe only. These are physical entities;
      // no profile, equipment, Gallery or client data are written here.
      const auto actor=garden.player();
      if (!session.active() || !actor || !actor->alive) throw std::invalid_argument("Missing fixture player");
      encountered=true;
      garden.world().spawn_drop(world::Petal::iris,world::Rarity::rare,actor->position,actor->life);
      garden.world().spawn_mob(world::Mob::ladybug,actor->position+core::Vec2{62,0},23,1);
      replies=session.advance();
    } else if (lifecycle && command=="KILL" && !(in>>trailing)) {
      // Controlled death only on this private test pipe. Never a network input.
      const auto actor=garden.player();
      if (!session.active() || !actor || !actor->alive) throw std::invalid_argument("No active fixture life to end");
      garden.world().enqueue_kill(actor->life);
      replies=session.advance();
    } else if (lifecycle && command=="TICK" && !(in>>trailing)) {
      replies=session.advance();
    } else {
      throw std::invalid_argument("Unknown fixture action");
    }
    if (route && !replies.empty() && session.active()) portal.inspect(garden);
    std::cout << std::setprecision(12) << "{\"active\":" << (session.active()?"true":"false") << ",\"frames\":[";
    for (std::size_t i=0;i<replies.size();++i) {
      if (i) std::cout << ',';
      std::cout << '"' << hex(replies[i]) << '"';
    }
    std::cout << ']';
    if (session.active()) {
      const auto actor=garden.player().value();
      std::cout << ",\"position\":[" << actor.position.x << ',' << actor.position.y
                << "],\"life\":" << actor.life.value();
      if (route) {
        portal.dump(garden,std::cout);
        if (pyramid_trial || crystal_trial) {
          const auto& m=garden.world().map();
          const auto& ops=garden.shared_world()->router->operations();
          std::cout << ",\"mapSeed\":" << m.region_seed()
                    << ",\"transfers\":" << std::count_if(ops.begin(),ops.end(),
                         [](const auto& x){return x.second.phase==app::TransferPhase::completed;});
          if ((m.map_id()=="pyramid" || m.map_id()=="crystal_room") && !m.warps().empty()) {
            const auto it=std::ranges::find_if(m.warps(),[](const auto& warp){return warp.kind=="warp";});
            if (it==m.warps().end()) throw std::runtime_error("No compiled return warp");
            const auto& gate=*it;
            std::cout << ",\"returnGate\":[" << gate.position.x << ',' << gate.position.y << ']';
            if (gate.contains(actor.position) ||
                (crystal_trial && (actor.position-core::Vec2{1536,2304}).length()<60)) {
              // Find a traversable approach to a real internal wall (not a world bound).
              for (const auto d:std::array<core::Vec2,3>{{{1,0},{-1,0},{0,-1}}}) {
                const auto stop=m.resolve_move(actor.position,d*1024,actor.collision_radius);
                const auto dist=(stop-actor.position).length();
                if (dist>155 && dist<990 && !gate.contains(stop) &&
                    !m.blocked(stop,actor.collision_radius) &&
                    m.blocked(stop+d*2,actor.collision_radius)) {
                  std::cout << ",\"wall\":[" << d.x << ',' << d.y << ',' << stop.x << ',' << stop.y << ']';
                  break;
                }
              }
            }
          }
        }
        if (const auto handle=session.projected_handle(portal.target))
          std::cout << ",\"targetHandle\":" << *handle;
      }
      if (lifecycle) {
        const auto* profile=garden.world().profile(actor.id);
        // The HUD bit can also mean Second Chance. Check both actual
        // protection deadlines, not just the native bar's appearance.
        const auto now=garden.world().elapsed();
        const auto has_five_seconds=[now](double until) { return until-now>=4.9 && until-now<=5.1; };
        const bool protection=actor.alive && actor.invulnerable && profile &&
            has_five_seconds(profile->status.invulnerable_until) &&
            has_five_seconds(profile->status.spawn_protected_until);
        std::cout << ",\"alive\":" << (actor.alive ? "true" : "false")
                  << ",\"health\":" << actor.health << ",\"protected\":" << (protection ? "true" : "false");
      }
    }
    std::cout << "}" << std::endl;
  }
}

void check_stateful(candidate_test::GardenAuthority& garden,bool fixed=false) {
  LocalProofSession session(garden,fixed);
  const auto require=[](bool ok,const char* what){if (!ok) throw std::runtime_error(what);};
  const auto hello=[](std::string_view guest){
    return Writer{}.u8(48).cstring(protocol_version).cstring(guest).cstring(resource_build).bytes;
  };
  Codec wire;
  const auto send=[&wire,&session](core::ConnectionId id,Writer payload){
    transform_reliable_payload(payload.bytes);
    return session.receive(id,wire.encode_client(Writer{}.u8(1).varuint(1).append(payload.bytes).bytes));
  };
  const auto enter=[&](core::ConnectionId id,std::string_view guest){
    wire.reset();
    require(session.open(id,hello(guest)).size()==2,"Identity and profile not sent");
    require(send(id,Writer{}.varuint(1).varuint(30)).size()==1,"Missing empty bootstrap");
    require(send(id,Writer{}.varuint(2).varuint(83).u8(1).u8(1).cstring("fixture").cstring("").cstring("en")).size()==1,"Missing lobby");
    require(send(id,Writer{}.varuint(7).varuint(104).u8(1)).size()==1,"Missing Ready transition");
  };
  enter(core::ConnectionId(10),"");
  const auto first=garden.player().value();
  const auto moved_reply=send(core::ConnectionId(10),Writer{}.varuint(8).varuint(7).varuint(4).f32(0).f32(80).u8(255).f32(1));
  if (fixed) {
    require(moved_reply.empty() && garden.player()->position==first.position,
            "Receiving input advanced the simulation clock");
    require(session.advance().size()==1,"Clock edge did not publish authoritative movement");
  } else require(moved_reply.size()==1,"No authoritative movement projection");
  const auto moved=garden.player().value();
  require(moved.position.x>first.position.x,"Stateful world did not move");
  require(send(core::ConnectionId(10),Writer{}.varuint(8).varuint(7).varuint(4).f32(0).f32(80).u8(255).f32(1)).empty(),
          "Retransmit produced another movement projection");
  session.close(core::ConnectionId(10));
  require(session.receive(core::ConnectionId(10),{}).empty(),"Closed session produced a projection");
  enter(core::ConnectionId(11),"cf-test-guest");
  const auto rejoined=garden.player().value();
  require(rejoined.life==first.life && rejoined.id==first.id && rejoined.position.x>=moved.position.x,
          "Reconnect lost the authoritative actor");
  std::cout << "Candidate stateful simulation: Ready, movement, retransmit guard, and rebind passed\n";
}

void report_move(candidate_test::GardenAuthority& garden,std::istream& frames,unsigned after_frame_count=0) {
  const auto move=read_motion(frames,after_frame_count);
  Codec codec;
  const auto before = garden.join(fixture_connection);
  (void)initial_frames(codec,before,move.ready_sequence);  // Advance exactly the outgoing wire state already shown.
  const auto flags=static_cast<std::uint8_t>(move.control.buttons);
  if (!garden.accept(fixture_connection, {move.sequence,flags,move.control.angle,move.control.distance,
                                          move.control.mode,move.control.zoom}))
    throw std::runtime_error("Garden authority rejected the native motion");
  const auto after=garden.player().value();
  if ((after.position-before.position).squared_length() <= 0.00001)
    throw std::runtime_error("Native motion did not move the authoritative player");
  std::cout << std::setprecision(12) << "{\"sequence\":" << move.sequence
            << ",\"before\":[" << before.position.x << ',' << before.position.y
            << "],\"after\":[" << after.position.x << ',' << after.position.y
            << "],\"frame\":\"" << hex(codec.encode_server(authority_projection(after,4,move.sequence,false)))
            << "\"}\n";
}
}

int main(int argc,char** argv) {
  try {
    if (argc < 3 || argc > 4) throw std::invalid_argument("Usage: cf-authority-replay source_root --start|--move [afterFrameCount]|--check|--session-check|--clock-check|--stdio|--lifecycle-stdio|--portal-stdio|--portal-isolated-stdio|--portal-experienced-stdio");
    const std::string_view mode(argv[2]);
    unsigned after_frame_count=0;
    unsigned ready_sequence=5;
    const bool pyramid_trial=mode=="--pyramid-stdio";
    const bool crystal_trial=mode=="--crystal-room-stdio";
    if (pyramid_trial && argc!=4) throw std::invalid_argument("Missing disposable seed fixture");
    if (argc==4 && !pyramid_trial) {
      unsigned arg{};
      const std::string_view after(argv[3]);
      const auto [end,ec]=std::from_chars(after.data(),after.data()+after.size(),arg);
      if (ec!=std::errc{} || end!=after.data()+after.size())
        throw std::invalid_argument("Invalid native replay sequence parameter");
      if (mode=="--move" && arg<48) after_frame_count=arg;
      else if (mode=="--start" && arg>=5 && arg<=1024) ready_sequence=arg;
      else throw std::invalid_argument("Invalid native replay frame boundary");
    }
    const bool experienced=mode=="--portal-experienced-stdio";
    const bool wild_portal=mode=="--portal-stdio" || experienced;
    const bool isolated_portal=mode=="--portal-isolated-stdio" || pyramid_trial || crystal_trial;
    candidate_test::GardenAuthority garden(argv[1],mode=="--clock-check" || wild_portal,
                                         wild_portal || isolated_portal);
    if (crystal_trial) {
      // The authored route remains disabled in the normal map index and is
      // only registered in this single-guest test pipe. No eligibility,
      // instancing, PvP or Crystal-boss rule is modeled by this fixture.
      auto& router=*garden.shared_world()->router;
      if (router.maps().contains("crystal_room") || router.find_world("crystal_room"))
        throw std::logic_error("Crystal Room must remain disabled in ordinary play");
      auto room=std::make_shared<const world::GardenMap>(world::GardenMap::load(
          std::filesystem::path(argv[1])/"data/maps/world/crystal_room.compiled.json",
          "58c0052a4a79c78cff4c09f042f9c3f0874bd030690dfd0e392ff55e25eb2e72"));
      if (room->map_id()!="crystal_room" || room->collision_shapes().size()!=20 ||
          room->warps().size()!=2)
        throw std::invalid_argument("Unexpected authored Crystal Room fixture");
      router.register_map(std::move(room));
    }
    if (pyramid_trial) {
      // Test executable only: no production initialization, static route, or public API.
      const auto text=core::read_text_file(argv[3],1024*1024);
      auto maze=std::make_shared<const world::GardenMap>(world::GardenMap::load_from_text(text));
      if (maze->map_id()!="pyramid" || maze->collision_shapes().size()!=3066 || maze->warps().size()!=1 ||
          !maze->spawn_areas().empty() || maze->region_seed()==1)
        throw std::invalid_argument("Wrong disposable seeded map");
      auto& router=*garden.shared_world()->router;
      if (router.maps().contains("pyramid") || router.find_world("pyramid"))
        throw std::logic_error("Pyramid must remain unavailable in the ordinary candidate");
      router.register_map(std::move(maze));
      // Normal browser Ready enters Desert. The sole later stage is just outside its authored gate.
      garden.start_selected(fixture_connection,1);
      garden.tick();
    }
    if (experienced) {
      // This private test process has one synthetic guest. Exercise ordinary
      // level-derived health in hostile high-tier regions; no damage immunity.
      garden.world().enqueue_level(core::AccountId(1),200);
      garden.world().step(.05);
      if (garden.profile_level()!=200) throw std::runtime_error("Expected level-200 synthetic guest");
    }
    if (mode == "--start") {
      Codec codec;
      for (const auto& frame : initial_frames(codec,garden.join(fixture_connection),ready_sequence))
        std::cout << hex(frame) << '\n';
    } else if (mode == "--move") {
      report_move(garden,std::cin,after_frame_count);
    } else if (wild_portal || isolated_portal) {
      stdio_session(garden,true,true,isolated_portal,pyramid_trial,crystal_trial);
    } else if (mode == "--stdio" || mode == "--lifecycle-stdio") {
      stdio_session(garden,mode=="--lifecycle-stdio");
    } else if (mode == "--session-check" || mode=="--clock-check") {
      check_stateful(garden,mode=="--clock-check");
    } else if (mode == "--check") {
      check_gate();
      std::istringstream ordered(local_analogue(true));
      report_move(garden,ordered);
    } else {
      throw std::invalid_argument("Unknown local replay mode");
    }
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
