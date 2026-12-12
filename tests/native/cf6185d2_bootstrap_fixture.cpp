#include "wire/candidate/cf6185d2_scene.hpp"
#include "wire/reader.hpp"

#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>

using florr::wire::candidate::cf6185d2::Codec;

static void bootstrap(std::string_view stage) {
  using namespace florr::wire::candidate::cf6185d2;
  if (stage != "identity" && stage != "profile" && stage != "snapshot" &&
      stage != "lobby" && stage != "scene")
    throw std::runtime_error("Unknown fixture stage");
  Codec codec;
  const auto print_frame = [](const Codec::Bytes& frame) {
    for (const auto byte : frame) std::cout << std::hex << std::setfill('0') << std::setw(2) << unsigned(byte);
    std::cout << '\n';
  };
  print_frame(codec.encode_server(guest_identity_packet(1, 1, "cf-test-guest")));
  if (stage != "identity") {
    FreshProfile profile{"cf-test-guest","CfFixture"};
    profile.inventory.at(1190) = 7;
    profile.progress.at(141) = 37;
    print_frame(codec.encode_server(fresh_guest_profile_packet(1, 2, profile)));
  }
  if (stage != "identity" && stage != "profile") {
    print_frame(codec.encode_server(empty_snapshot_packet(1, 1, 1)));
  }
  if (stage == "lobby" || stage == "scene") {
    print_frame(codec.encode_server(scene_snapshot(true, 2)));
  }
  if (stage == "scene") {
    print_frame(codec.encode_server(scene_snapshot(false, 5)));
  }
}
static unsigned nibble(char digit) {
  if (digit >= '0' && digit <= '9') return unsigned(digit - '0');
  if (digit >= 'a' && digit <= 'f') return unsigned(digit - 'a' + 10);
  throw std::runtime_error("Invalid local fixture hex");
}
static void observe_frames() {
  using namespace florr::wire::candidate::cf6185d2;
  Codec codec;
  std::string row;
  for (unsigned packet = 0; packet < 48 && std::getline(std::cin, row); ++packet) {
    if (row.empty() || row.size() > 16384 || row.size() % 2)
      throw std::runtime_error("Invalid local fixture frame");
    Codec::Bytes bytes;
    for (std::size_t i = 0; i < row.size(); i += 2)
      bytes.push_back(static_cast<std::uint8_t>(nibble(row[i]) * 16 + nibble(row[i + 1])));
    const auto observation = observe_bootstrap_frame(codec.decode_client(bytes));
    if (!observation) {
      std::cout << "unknown\n";
      continue;
    }
    const char* kind = "receipt";
    if (observation->kind == BootstrapObservation::Kind::initial_request) kind = "initial-request";
    if (observation->kind == BootstrapObservation::Kind::following_request) kind = "following-request";
    if (observation->kind == BootstrapObservation::Kind::ready_request) kind = "ready-request";
    if (observation->kind == BootstrapObservation::Kind::moved_input) kind = "moved-input";
    std::cout << kind << ' ' << observation->epoch << ' ' << observation->tick_or_sequence;
    if (const auto& control = observation->control) {
      // Expose the movement vector only, not settings, input flags or raw frames.
      std::cout << ' ' << std::setprecision(std::numeric_limits<float>::max_digits10)
                << control->angle << ' ' << control->distance;
    }
    std::cout << '\n';
  }
}
static void check_packet() {
  using namespace florr::wire::candidate::cf6185d2;
  using florr::wire::Reader;
  const auto check = [](bool p, const char* message) {
    if (!p) throw std::runtime_error(message);
  };
  const Codec::Bytes expected_snapshot{1, 1, 1, 1, 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
  check(empty_snapshot_packet(1, 1, 1) == expected_snapshot, "Empty candidate snapshot changed");
  auto world_receipt = observe_bootstrap_frame(Codec::Bytes{2, 1, 1});
  check(world_receipt && world_receipt->kind == BootstrapObservation::Kind::receipt &&
        world_receipt->epoch == 1 && world_receipt->tick_or_sequence == 1, "Invalid world receipt");
  check(!observe_bootstrap_frame(Codec::Bytes{2, 1, 1, 0}), "Receipt accepted trailing bytes");
  check(!observe_bootstrap_frame(Codec::Bytes{1, 1, 255}), "Accepted incomplete initial request");
  florr::wire::Writer client_body;
  client_body.varuint(1).varuint(30).u8(255);
  transform_reliable_payload(client_body.bytes);
  auto initial = observe_bootstrap_frame(florr::wire::Writer{}.u8(1).varuint(1)
      .append(client_body.bytes).bytes);
  check(initial && initial->kind == BootstrapObservation::Kind::initial_request,
        "Invalid candidate initial-request marker");
  const auto observe_reliable = [](florr::wire::Writer data) {
    transform_reliable_payload(data.bytes);
    return observe_bootstrap_frame(florr::wire::Writer{}.u8(1).varuint(1).append(data.bytes).bytes);
  };
  florr::wire::Writer ready_body;
  ready_body.varuint(2).varuint(83).u8(1).u8(1).cstring("fixture UA").cstring("").cstring("en")
            .varuint(3).varuint(10).varuint(2).u16(0).u8(1).varuint(0).f64(0)
            .varuint(4).varuint(7).varuint(4).f32(0).f32(0).u8(255).f32(1)
            .varuint(5).varuint(104).u8(1);
  const auto ready = observe_reliable(ready_body);
  check(ready && ready->kind == BootstrapObservation::Kind::ready_request &&
        ready->tick_or_sequence == 5, "Ready was not parsed through bootstrap records");
  const auto not_ready = observe_reliable(florr::wire::Writer{}.varuint(3).varuint(99)
                                          .varuint(5).varuint(104).u8(1));
  check(!not_ready, "Ready was scanned within an unrecognized record");
  const auto motion = observe_reliable(florr::wire::Writer{}.varuint(6).varuint(7)
                                     .varuint(4).f32(1.5f).f32(125.0f).u8(255).f32(1.0f));
  check(motion && motion->kind == BootstrapObservation::Kind::moved_input &&
        motion->control && motion->control->angle == 1.5f &&
        motion->control->distance == 125.0f, "Native movement vector was dropped");
  const auto unsafe = observe_reliable(florr::wire::Writer{}.varuint(6).varuint(7)
                                      .varuint(0).f32(0).f32(9000.0f).u8(255).f32(1));
  check(!unsafe, "Unbounded movement accepted by fixture");
  const auto not_complete = observe_reliable(florr::wire::Writer{}.varuint(5).varuint(104));
  check(!not_complete, "Incomplete Ready was accepted");
  florr::wire::Writer both;
  both.varuint(11).varuint(7).varuint(4).f32(0).f32(0).u8(255).f32(1)
      .varuint(12).varuint(7).varuint(5).f32(.5f).f32(50).u8(255).f32(1);
  transform_reliable_payload(both.bytes);
  const auto batch = decode_candidate_observations(florr::wire::Writer{}.u8(1).varuint(1)
      .append(both.bytes).bytes);
  check(batch.complete && batch.records.size()==2 && batch.records[0].control &&
        batch.records[0].control->distance==0 && batch.records[1].control &&
        batch.records[1].control->buttons==5 && batch.records[1].tick_or_sequence==12,
        "The actual neutral+attack batch dropped or reordered a native control");
  // A native chat submission and its following input share a reliable
  // packet. The private gateway parses the chat but deliberately drops it.
  const auto observe_batch = [](florr::wire::Writer commands, bool observed=true) {
    transform_reliable_payload(commands.bytes);
    return decode_candidate_observations(florr::wire::Writer{}.u8(1).varuint(1)
        .append(commands.bytes).bytes, false, observed);
  };
  florr::wire::Writer chat;
  chat.varuint(13).varuint(82).cstring("Local audit only").varuint(0).cstring("")
      .varuint(14).varuint(7).varuint(4).f32(0).f32(240).u8(255).f32(1);
  const auto after_chat = observe_batch(chat);
  check(after_chat.complete && after_chat.command_count==2 && after_chat.records.size()==2 &&
        !after_chat.records[0].control && after_chat.records[0].name.empty() &&
        after_chat.records[0].tick_or_sequence==13 && after_chat.records[1].control &&
        after_chat.records[1].control->distance==240,
        "A known native chat stalled the following movement or retained message text");
  check(!observe_batch(chat,false).complete,
        "Private gateway chat handling leaked into non-opt-in decoding");
  check(!observe_batch(florr::wire::Writer{}.varuint(15).varuint(82).cstring("message")
                           .varuint(0).u8('t')).complete &&
        !observe_batch(florr::wire::Writer{}.varuint(15).varuint(82)
                           .cstring(std::string(1025,'x')).varuint(0).cstring("")).complete,
        "A truncated or oversized native chat was accepted");
  const auto identity = guest_identity_packet(129, 200, "cf-test-guest");
  Reader envelope(identity);
  check(envelope.u8() == 5 && envelope.varuint() == 129 && envelope.varuint() == 0,
        "Invalid reliable envelope before XOR");
  auto opaque = envelope.take(envelope.remaining());
  Codec::Bytes payload(opaque.begin(), opaque.end());
  transform_reliable_payload(payload);
  Reader command(payload);
  check(command.varuint() == 200 && command.varuint() == 55 &&
            command.cstring() == "cf-test-guest" && command.empty(),
        "Invalid reliable identity record");
  // Settings 17/75 are native and explicitly tested by the durable
  // Settings suite; arbitrary legacy and unknown command IDs stay rejected.
  for (const auto unsupported : {0U, 24U, 92U}) {
    try {
      (void)reliable_packet(1, 1, unsupported, payload);
      throw std::runtime_error("Unsupported reliable command accepted");
    } catch (const std::invalid_argument&) {}
  }
  try {
    (void)guest_identity_packet(1, 1, std::string_view("a\0b", 3));
    throw std::runtime_error("Embedded NUL accepted");
  } catch (const std::invalid_argument&) {}
}
int main(int argc, char** argv) {
  try {
    if (argc == 2 && std::string_view(argv[1]) == "--observe") {
      observe_frames();
      return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--check") {
      check_packet();
      return 0;
    }
    if (argc != 3 || std::string_view(argv[1]) != "--bootstrap")
      throw std::runtime_error("Usage: world_cf6185d2_bootstrap_fixture --bootstrap identity|profile|snapshot");
    bootstrap(argv[2]);
  } catch (const std::exception& err) {
    std::cerr << err.what() << '\n';
    return 1;
  }
}
