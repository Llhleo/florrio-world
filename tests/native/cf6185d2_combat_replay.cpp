// Test-only. Consume a bounded, in-memory transcript of an isolated synthetic
// guest. The second replay must regenerate the identical pre-click frame.
#include "candidate_garden_interest.hpp"
#include "app/candidate/cf6185d2_projection.hpp"
#include "wire/candidate/cf6185d2_scene.hpp"

#include <charconv>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

namespace {
using namespace florr;
using namespace wire::candidate::cf6185d2;
using Input = sim::PlayerInput;
using Kind = BootstrapObservation::Kind;
constexpr core::ConnectionId connection{10};

void check(bool ok, const char* message) {
  if (!ok) throw std::runtime_error(message);
}
unsigned boundary(std::string_view s) {
  unsigned n{};
  const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), n);
  check(ec == std::errc{} && end == s.data() + s.size() && n <= 48, "Bad replay boundary");
  return n;
}
Codec::Bytes read_frame(const std::string& line) {
  check(!line.empty() && line.size() <= 16384 && !(line.size() % 2), "Invalid fixture frame size");
  Codec::Bytes bytes;
  for (std::size_t i = 0; i < line.size(); i += 2) {
    std::uint8_t b{};
    const auto* end = line.data() + i + 2;
    const auto [p, ec] = std::from_chars(end - 2, end, b, 16);
    check(ec == std::errc{} && p == end, "Invalid fixture hex");
    bytes.push_back(b);
  }
  return bytes;
}
std::string hex(const Codec::Bytes& data) {
  std::string result;
  constexpr char digits[] = "0123456789abcdef";
  for (const auto b : data) {
    result += digits[b >> 4];
    result += digits[b & 15];
  }
  return result;
}

// The client repeats unacknowledged controls before a new button state.
// Use the shared decoder and the last input in the same 50 ms tick, just
// as the simulation queue does. Never scan an unknown record for flags.
std::optional<Input> control_from_batch(const Codec::Bytes& logical, std::uint32_t acknowledged,
                                        bool press) {
  const auto batch = decode_candidate_observations(logical);
  if (!batch.complete || batch.records.empty()) return {};
  for (const auto& record : batch.records) {
    if (record.epoch != 1 || !record.control || record.control->buttons > 7 ||
        acknowledged == std::numeric_limits<std::uint32_t>::max() ||
        record.tick_or_sequence != acknowledged + 1) return {};
    acknowledged = record.tick_or_sequence;
  }
  const auto& c = *batch.records.back().control;
  Input sample{acknowledged, static_cast<std::uint8_t>(c.buttons), c.angle, c.distance, c.mode, c.zoom};
  if (sample.defend() || sample.attack() != press || (!press && sample.distance != 0)) return {};
  return sample;
}

struct Signals {
  Input movement;
  std::optional<Input> press, stop;
};
Signals receive(Codec& codec, unsigned move_at, unsigned trigger, unsigned release) {
  check(move_at && (!trigger || trigger > move_at) && (!release || (trigger && release > trigger)),
        "Invalid click ordering");
  std::string line;
  // Advance the server stream using the exact five synthetic replies shown
  // by the existing authority's --start path (including observed Ready ACK).
  std::uint32_t server_ready{};
  for (unsigned n = 0; n < 5; ++n) {
    check(bool(std::getline(std::cin, line)), "Missing bootstrap");
    const auto message = codec.decode_server(read_frame(line));
    wire::Reader in(message);
    check(in.u8() == (n < 2 ? 5 : 1) && in.varuint() == 1, "Wrong fixture reply");
    if (n >= 2) check(in.varuint() == n - 1, "Bootstrap out of order");
    if (n == 4) server_ready = in.varuint();
  }
  Signals result{};
  std::uint32_t ready{};
  bool scene = false, receipt = false, hit = false;
  unsigned n = 0;
  while (std::getline(std::cin, line)) {
    check(++n <= 48, "Too many synthetic input frames");
    const auto logical = codec.decode_client(read_frame(line));
    const auto marker = observe_bootstrap_frame(logical);
    if (marker && marker->epoch == 1 && marker->kind == Kind::ready_request && n < move_at)
      ready = marker->tick_or_sequence;
    if (n < move_at && ready && marker && marker->kind == Kind::receipt &&
        marker->epoch == 1 && marker->tick_or_sequence == 3) scene = true;
    if (n == move_at) {
      check(scene && ready == server_ready && ready >= 5 && marker && marker->epoch == 1 &&
            marker->kind == Kind::moved_input && marker->tick_or_sequence > ready && marker->control,
            "No native movement after Ready");
      const auto& c = *marker->control;
      result.movement = {marker->tick_or_sequence, static_cast<std::uint8_t>(c.buttons),
                         c.angle, c.distance, c.mode, c.zoom};
      check(!result.movement.attack() && !result.movement.defend(), "Movement already attacking");
    }
    if (n > move_at && n <= trigger && marker && marker->epoch == 1 &&
        marker->kind == Kind::receipt && marker->tick_or_sequence == 4) receipt = true;
    if (n > move_at && !result.press) {
      result.press = control_from_batch(logical, result.movement.sequence, true);
      check(!result.press || (trigger && n > trigger && receipt), "Attack predates the click");
    } else if (result.press && release && !result.stop) {
      if (n <= release && marker && marker->epoch == 1 &&
          marker->kind == Kind::receipt && marker->tick_or_sequence == 5) hit = true;
      result.stop = control_from_batch(logical, result.press->sequence, false);
      check(!result.stop || (n > release && hit), "Stop predates the release");
    }
  }
  check(!release || (n > release && hit), "Missing hit receipt before release");
  check(n >= move_at && (!trigger || (n > trigger && receipt)), "Missing pre-click receipt");
  return result;
}

struct Trial {
  explicit Trial(const char* root, const Input& move) : garden(root), start(garden.join(connection)) {
    check(garden.accept(connection, move), "Garden rejected native movement");
    const auto first = garden.world().petal_states().at(0);
    check(first.kind == world::Petal::basic && first.owner_life == start.life, "Missing owned Basic");
    petal = first.entity;
    // Fixed before the click. On this seed and rightward movement it is
    // outside neutral reach and inside the extended first Basic's path.
    target = garden.world().spawn_mob(world::Mob::ladybug, start.position + core::Vec2{158, 30}, 18, 100);
  }
  world::WorldEntityView enemy() { return garden.world().view(target).value(); }
  Codec::Bytes project(std::uint32_t tick, std::uint32_t ack) {
    const auto actor = garden.player().value();
    WorldProjection out(1, tick, ack);
    out.move(fixture_player, actor).status(fixture_player, actor);
    interest.append(out, garden.world(), actor);
    return out.view(fixture_view, fixture_player, actor.position).packet();
  }
  candidate_test::GardenInterest interest;
  candidate_test::GardenAuthority garden;
  world::WorldEntityView start;
  core::EntityId target, petal;
};

void run(const char* root, Codec& codec, const Signals& input) {
  Trial current(root, input.movement);
  auto& g = current.garden;
  const auto player = g.player().value();
  const auto target = current.enemy();
  const auto petal = g.world().view(current.petal).value();
  check(player.position.x > current.start.position.x &&
        (petal.position - target.position).length() > petal.radius + target.radius,
        "No movement or target already overlapping");
  const auto before = current.project(4, input.movement.sequence);
  const auto target_handle = current.interest.handle(current.target).value();
  const auto petal_handle = current.interest.handle(current.petal).value();
  std::cout << std::setprecision(12) << "{\"sequence\":" << input.movement.sequence
            << ",\"before\":[" << current.start.position.x << ',' << current.start.position.y
            << "],\"after\":[" << player.position.x << ',' << player.position.y
            << "],\"hp\":" << target.health << ",\"target\":" << target_handle
            << ",\"petal\":" << petal_handle << ",\"frame\":\"" << hex(codec.encode_server(before)) << '"';
  if (input.press) {
    Trial neutral(root, input.movement);
    Input control = *input.press;
    control.buttons &= static_cast<std::uint8_t>(~sim::input_attack_bit);
    check(neutral.garden.accept(connection, control) && g.accept(connection, *input.press),
          "Authoritative input rejected");
    const auto result = current.enemy();
    const auto activated = g.player().value();
    check(activated.attack && !neutral.garden.player()->attack &&
          activated.position == neutral.garden.player()->position &&
          neutral.enemy().health == target.health && neutral.garden.world().view(neutral.petal) &&
          result.health > 0 && result.health < target.health && !g.world().view(current.petal),
          "The native attack did not produce an isolated Basic hit");
    const auto hit = current.project(5, input.press->sequence);
    // Decode the independently identified native command tail, not a shared
    // writer's expected output. An HP delta alone is invisible as floating text.
    wire::Reader packet(hit);
    check(packet.u8()==1 && packet.varuint()==1 && packet.varuint()==5,"Unexpected combat snapshot");
    (void)packet.varuint(); // input acknowledgement
    (void)packet.take(packet.varuint()); // precisely the entity block
    check(packet.u16()==0 && packet.varuint()==6 && packet.varuint()==66 &&
          packet.u32()==target_handle && packet.u8()==0 && packet.f32()==9,
          "Missing native red floating number for the authoritative Basic hit");
    check(packet.varuint()==6 && packet.varuint()==39 && packet.u32()==target_handle &&
          packet.u8()==22 && packet.varuint()==0 && packet.u16()==0 &&
          packet.varuint()==0 && packet.empty(),"Incorrect hit flash or command footer");
    check(!current.interest.handle(current.petal) && current.interest.handle(current.target) == target_handle,
          "Hit did not remove exactly the spent handle");
    std::cout << ",\"attack\":{\"sequence\":" << input.press->sequence
              << ",\"hp\":" << result.health << ",\"neutralHp\":" << neutral.enemy().health
              << ",\"frame\":\"" << hex(codec.encode_server(hit)) << "\"}";
    if (input.stop) {
      check(g.accept(connection, *input.stop) && !g.player()->attack &&
            g.player()->position == activated.position, "Mouse release did not stop the player");
      const auto stopped = current.project(6, input.stop->sequence);
      auto slot = g.world().petal_states().at(0);
      check(!slot.entity.valid() && slot.reload_remaining > 0, "Basic skipped recharge");
      unsigned ticks = 1; // Release itself advances a tick.
      while (!slot.entity.valid() && ticks < 200) {
        g.tick();
        ++ticks;
        slot = g.world().petal_states().at(0);
      }
      check(slot.entity.valid() && slot.entity != current.petal && slot.kind == world::Petal::basic &&
            slot.owner_life == current.start.life && !g.player()->attack &&
            g.player()->position == activated.position && !g.world().view(current.petal) &&
            current.enemy().health == result.health, "Stopped Garden actor or Basic recharge diverged");
      const auto restored = current.project(7, input.stop->sequence);
      const auto fresh = current.interest.handle(slot.entity).value();
      check(fresh != petal_handle, "Recharged Basic reused a stale native handle");
      std::cout << ",\"stop\":{\"sequence\":" << input.stop->sequence << ",\"reloadTicks\":" << ticks
                << ",\"petal\":" << fresh << ",\"frame\":\"" << hex(codec.encode_server(stopped))
                << "\",\"recharged\":\"" << hex(codec.encode_server(restored)) << "\"}";
      // Complete the replay with an actual lethal contact and the later
      // deletion of its retained renderer handle.
      const auto shot=g.world().spawn_entity(world::EntityKind::projectile,"Terminal hit fixture",
          current.enemy().position,1,100,player.owner,player.life);
      auto* projectile=g.world().profile(shot);
      projectile->petal=world::Petal::missile;
      projectile->damage=138;
      projectile->lifetime=.2;
      const auto before_terminal=g.world().event_cursor();
      g.tick();
      check(!g.world().view(current.target),"Lethal browser fixture did not kill the mob");
      const auto settled=std::find_if(g.world().events_after(before_terminal),g.world().events().end(),
        [&](const auto& event){return event.type=="health-change" && event.entity==current.target;});
      check(settled!=g.world().events().end() && settled->hit_damage>result.health &&
            settled->health_after==0,"Missing uncapped, post-armor damage for lethal test");
      const auto terminal_damage=settled->hit_damage;
      const auto dying=current.project(8,input.stop->sequence);
      check(current.interest.handle(current.target)==target_handle,"Terminal snapshot removed its text anchor early");
      for (unsigned i=0;i<8;++i) g.tick();
      const auto gone=current.project(9,input.stop->sequence);
      check(!current.interest.handle(current.target),"Terminal pointer outlived its snapshot");
      std::cout << ",\"terminal\":{\"amount\":" << terminal_damage
                << ",\"frame\":\"" << hex(codec.encode_server(dying))
                << "\",\"next\":\"" << hex(codec.encode_server(gone)) << "\"}";

    }
  }
  std::cout << "}\n";
}

void self_test(const char* root) {
  const auto batch = [](std::uint32_t seq, std::uint32_t id, unsigned flags,
                        float distance = 343, unsigned prior = 4) {
    wire::Writer controls;
    controls.varuint(11).varuint(7).varuint(prior).f32(0).f32(343).u8(255).f32(1)
        .varuint(seq).varuint(id).varuint(flags).f32(0).f32(distance).u8(255).f32(1);
    transform_reliable_payload(controls.bytes);
    return wire::Writer{}.u8(1).varuint(1).append(controls.bytes).bytes;
  };
  const auto attack_from_batch = [](const Codec::Bytes& bytes, std::uint32_t ack) {
    return control_from_batch(bytes, ack, true);
  };
  const auto attack = attack_from_batch(batch(12, 7, 5), 10);
  check(attack && attack->attack() && attack->sequence == 12, "Missed batched mouse press");
  check(!attack_from_batch(batch(12, 7, 4), 10) && !attack_from_batch(batch(12, 7, 6), 10) &&
        !attack_from_batch(batch(12, 83, 5), 10) && !attack_from_batch(batch(13, 7, 5), 10) &&
        !attack_from_batch(batch(12, 7, 5), 11) && !attack_from_batch(batch(12, 7, 257), 10),
        "Unrelated, stale, or invalid control reported an attack");
  auto bad = batch(12, 7, 5);
  bad.pop_back();
  check(!attack_from_batch(bad, 10), "Truncated attack accepted");
  const auto stop = control_from_batch(batch(12, 7, 4, 0, 5), 10, false);
  check(stop && !control_from_batch(batch(12, 7, 4, 0, 5), 10, true) &&
        !control_from_batch(batch(12, 7, 4), 10, false) &&
        !control_from_batch(batch(12, 7, 5, 0), 10, false), "Incorrect stationary release");
  auto released = *stop;
  released.sequence = 13;
  Codec codec;
  run(root, codec, {{10, 4, 0, 110.2, 255, 1}, attack, released});
}
}  // namespace

int main(int argc, char** argv) {
  try {
    if (argc == 3 && std::string_view(argv[2]) == "--check") {
      self_test(argv[1]);
    } else {
      check(argc == 5, "Usage: combat-replay root moveFrame framesBeforeClick framesBeforeRelease");
      Codec codec;
      const auto signals = receive(codec, boundary(argv[2]), boundary(argv[3]), boundary(argv[4]));
      run(argv[1], codec, signals);
    }
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
