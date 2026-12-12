// Conformance only: private ephemeral ledger, deterministic tagged pickup,
// one confirmed native equip operation. Not a Fossil simulation/content package.
#include "candidate_garden_session.hpp"
#include "store/guests.hpp"

#include <charconv>
#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>

namespace {
using namespace florr;
using namespace wire;
using namespace wire::candidate::cf6185d2;
constexpr std::uint32_t fossil = 119, drop_handle = 32776, slot = 0;
constexpr core::ConnectionId connection(10);
constexpr std::string_view public_guest = "cf-test-guest";
using Kind = BootstrapObservation::Kind;
using Bytes = Codec::Bytes;

void require(bool value, const char* reason) {
  if (!value) throw std::runtime_error(reason);
}
unsigned number(std::string_view text, unsigned max) {
  unsigned n{};
  const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), n);
  require(ec == std::errc{} && end == text.data() + text.size() && n <= max, "Invalid replay bound");
  return n;
}
std::string hex(const Bytes& bytes) {
  std::string result;
  result.reserve(bytes.size() * 2);
  for (auto b : bytes) {
    constexpr char digits[] = "0123456789abcdef";
    result += digits[b >> 4];
    result += digits[b & 15];
  }
  return result;
}
Bytes unhex(const std::string& line) {
  require(!line.empty() && line.size() <= 16384 && !(line.size() % 2), "Invalid local frame length");
  Bytes data;
  for (std::size_t i = 0; i < line.size(); i += 2) {
    std::uint8_t b{};
    const auto* end = line.data() + i + 2;
    const auto [p, ec] = std::from_chars(end - 2, end, b, 16);
    require(ec == std::errc{} && p == end, "Invalid local frame hex");
    data.push_back(b);
  }
  return data;
}

struct Controls {
  std::uint32_t ready{};
  sim::PlayerInput motion{};
  std::optional<std::uint32_t> equip;
};
Controls read_controls(unsigned movement_frame, unsigned before_drag) {
  require(movement_frame > 0 && (!before_drag || before_drag > movement_frame), "Misordered local frame bounds");
  Codec incoming;
  bool received_pickup = false;
  Controls controls;
  unsigned ordinal{};
  std::string line;
  while (std::getline(std::cin, line)) {
    require(++ordinal <= 80, "Captured too many synthetic frames");
    const auto logical = incoming.decode_client(unhex(line));
    const auto marker = observe_bootstrap_frame(logical);
    if (ordinal < movement_frame && marker && marker->epoch == 1 && marker->kind == Kind::ready_request)
      controls.ready = marker->tick_or_sequence;
    if (ordinal == movement_frame) {
      require(controls.ready >= 5 && marker && marker->epoch == 1 && marker->kind == Kind::moved_input &&
              marker->tick_or_sequence > controls.ready && marker->control, "Missing received native movement");
      const auto& c = *marker->control;
      controls.motion = {marker->tick_or_sequence, static_cast<std::uint8_t>(c.buttons), c.angle,
                         c.distance, c.mode, c.zoom};
    }
    if (ordinal <= before_drag && marker && marker->epoch == 1 && marker->kind == Kind::receipt &&
        marker->tick_or_sequence == 5) received_pickup = true;
    if (ordinal > movement_frame) {
      const auto batch = decode_candidate_observations(logical, true);
      if (!batch.complete) continue;
      for (const auto& r : batch.records) {
        if (r.epoch != 1 || r.kind != Kind::equip_request || !r.equipment || controls.equip) continue;
        const auto& p = *r.equipment;
        require(received_pickup && ordinal > before_drag && r.tick_or_sequence > controls.motion.sequence &&
                p.slot == slot && p.type == fossil && p.rarity == 0, "Unexpected or premature Fossil drag");
        controls.equip = r.tick_or_sequence;
      }
    }
  }
  require(ordinal >= movement_frame && (!before_drag || (ordinal > before_drag && received_pickup)),
          "Missing native pickup acknowledgement before drag");
  return controls;
}

class Rehearsal {
 public:
  explicit Rehearsal(std::string_view root)
      : garden_(std::string(root)), token_(ledger_.identify("").token), initial_(garden_.join(connection)) {
    require(balance() == 0 && !world().catalog()->find_petal(static_cast<world::Petal>(fossil)),
            "Legacy catalog or fresh Fossil balance unexpectedly changed");
  }

  std::int64_t balance() const {
    for (const auto& entry : ledger_.inventory(token_))
      if (entry.type == fossil && entry.rarity == 0) return entry.count;
    return 0;
  }
  std::vector<Bytes> start(std::uint32_t ready) {
    return {encode(guest_identity_packet(1, 1, public_guest)),
            profile(2),
            encode(empty_snapshot_packet(1, 1, 1)),
            encode(candidate_test::authority_lobby(initial_.position)),
            encode(candidate_test::authority_projection(initial_, 3, ready, true))};
  }

  void move(const Controls& controls) {
    require(garden_.accept(connection, controls.motion), "Authority rejected native movement");
    seq_ = controls.motion.sequence;
    const auto point = garden_.player()->position + core::Vec2{40, 0};
    // The existing world only knows <=118. This identified Basic is a
    // test ticket for the real proximity/commit/removal pipeline. It is
    // neither an injected inventory count nor a natural drop table/rate.
    drop_ = world().spawn_drop(world::Petal::basic, world::Rarity::common, point, initial_.life);
    world().set_pickup_handler([this](core::AccountId owner, const world::DroppedItem& drop) {
      if (owner != initial_.owner || drop.entity != drop_ || drop.kind != world::Petal::basic ||
          drop.rarity != world::Rarity::common || drop.count != 1) return false;
      if (++attempts_ == 1) return false;  // Failed commit must not remove the ticket.
      const auto result = ledger_.pickup(token_, drop.key, fossil, 0, 1, "isolated-cf6185d2-probe/1");
      if (result.committed) key_ = drop.key;
      return result.committed;
    });
  }
  Bytes render_drop() {
    auto out = actor(4, seq_);
    return encode(out.item_drop(drop_handle, fixture_region, world().view(drop_).value(), fossil, 0).packet());
  }
  std::pair<Bytes, Bytes> obtain() {
    require(balance() == 0 && world().view(drop_), "Not a fresh collectible");
    for (unsigned i = 0; i < 32 && world().view(drop_); ++i) {
      garden_.tick();
      if (attempts_ == 1)
        require(world().view(drop_).has_value() && balance() == 0, "Failed commit lost stock or the collectible");
    }
    require(!world().view(drop_) && attempts_ == 2 && balance() == 1 && ledger_.pickup_count() == 1 &&
            !key_.empty(), "Expected one committed pickup before removing the entity");
    const auto duplicate = ledger_.pickup(token_, key_, fossil, 0, 1, "isolated-cf6185d2-probe/1");
    require(duplicate.committed && duplicate.replayed && balance() == 1, "Pickup incremented on replay");
    const auto legacy = ledger_.change_equipment(token_, "proof-only", store::equipment_operation::equip_from_inventory,
                                                 {{slot, fossil, 0}});
    require(!legacy.committed && legacy.error == "invalid-equipment", "Legacy equipment accepted Fossil");
    return {profile(3), encode(actor(5, seq_).erase(drop_handle).packet())};
  }
  Bytes equip(std::uint32_t accepted) {
    require(!equipped_ && accepted > seq_ && balance() == 1 && !world().view(drop_),
            "Fossil request has no committed proof of ownership");
    equipped_ = true;  // One disposable UI slot; not a durable loadout or combat petal.
    return encode(actor(6, accepted).equipped(fixture_player, slot, fossil, 0).packet());
  }
  world::WorldEntityView initial() const { return initial_; }
  world::WorldEntityView current() const { return garden_.player().value(); }

 private:
  world::WorldInstance& world() { return garden_.world(); }
  WorldProjection actor(std::uint32_t tick, std::uint32_t ack) {
    const auto p = current();
    return WorldProjection(1, tick, ack).move(fixture_player, p).view(fixture_view, fixture_player, p.position);
  }
  Bytes encode(Bytes logical) { return codec_.encode_server(logical); }
  Bytes profile(std::uint32_t seq) {
    FreshProfile profile{public_guest, "CfFixture"};
    profile.inventory.at(fossil * 10) = static_cast<std::uint32_t>(balance());
    profile.progress.back() = 37;
    return encode(fresh_guest_profile_packet(1, seq, profile));
  }
  candidate_test::GardenAuthority garden_;
  store::Guests ledger_{":memory:"};
  std::string token_, key_;
  world::WorldEntityView initial_;
  Codec codec_;
  core::EntityId drop_;
  std::uint32_t seq_{}, attempts_{};
  bool equipped_{};
};

void replay(std::string_view root, const Controls& commands, bool collect) {
  Rehearsal proof(root);
  (void)proof.start(commands.ready);
  proof.move(commands);
  auto initial = proof.initial().position;
  auto moved = proof.current().position;
  const auto drop = proof.render_drop();
  std::cout << std::setprecision(12) << "{\"before\":[" << initial.x << ',' << initial.y << "],\"after\":["
            << moved.x << ',' << moved.y << "],\"sequence\":" << commands.motion.sequence
            << ",\"handle\":" << drop_handle << ",\"initialCount\":" << proof.balance()
            << ",\"frame\":\"" << hex(drop) << '"';
  if (collect) {
    const auto [profile, remove] = proof.obtain();
    std::cout << ",\"obtainedCount\":" << proof.balance() << ",\"collected\":\"" << hex(remove)
              << "\",\"profileUpdate\":\"" << hex(profile) << '"';
  }
  if (commands.equip)
    std::cout << ",\"equipSequence\":" << *commands.equip << ",\"equipped\":\"" << hex(proof.equip(*commands.equip)) << '"';
  std::cout << "}\n";
}

void self_test(std::string_view root) {
  auto frame = [](unsigned type, unsigned index, unsigned rarity) {
    Writer payload;
    payload.varuint(6).varuint(7).varuint(4).f32(0).f32(100).u8(255).f32(1)
        .varuint(7).varuint(36).u8(static_cast<std::uint8_t>(index))
        .varuint(type).u8(static_cast<std::uint8_t>(rarity));
    transform_reliable_payload(payload.bytes);
    return Writer{}.u8(1).varuint(1).append(payload.bytes).bytes;
  };
  const auto bytes = frame(fossil, slot, 0);
  const auto parsed = decode_candidate_observations(bytes, true);
  require(parsed.complete && parsed.records.size() == 2 && parsed.records.back().equipment &&
          parsed.records.back().equipment->type == fossil &&
          parsed.records.back().equipment->slot == slot &&
          !decode_candidate_observations(bytes).complete, "Candidate equip grammar or gateway isolation changed");
  require(!decode_candidate_observations(frame(120, slot, 0), true).complete &&
          !decode_candidate_observations(frame(fossil, 20, 0), true).complete &&
          !decode_candidate_observations(frame(fossil, slot, 10), true).complete,
          "Invalid native equipment descriptor was accepted");
  auto truncated = bytes;
  truncated.pop_back();
  require(!decode_candidate_observations(truncated, true).complete, "Truncated equip was accepted");
  Rehearsal proof(root);
  (void)proof.start(5);
  proof.move({5, {6, 4, 0, 100, 255, 1}, {}});
  (void)proof.render_drop();
  bool denied{};
  try { (void)proof.equip(7); } catch (const std::runtime_error&) { denied = true; }
  require(denied, "Equip succeeded before pickup");
  (void)proof.obtain();
  require(!proof.equip(7).empty(), "Post-pickup equipment projection failed");
  std::cout << "Fossil fixture: 0->1 committed pickup, duplicate rejected, native equipment descriptor passed\n";
}
}  // namespace

int main(int argc, char** argv) {
  try {
    if (argc == 3 && std::string_view(argv[2]) == "--check") self_test(argv[1]);
    else if (argc == 4 && std::string_view(argv[2]) == "--start") {
      Rehearsal proof(argv[1]);
      for (const auto& frame : proof.start(number(argv[3], 1024))) std::cout << hex(frame) << '\n';
    } else {
      require(argc == 6 && std::string_view(argv[2]) == "--replay",
              "Usage: cf6185d2-fossil root --check|--start seq|--replay movement-frame pickup-01 predrag-frame");
      const bool collect = number(argv[4], 1) == 1;
      const auto boundary = number(argv[5], 80);
      require(collect || !boundary, "Drag cannot precede collection");
      replay(argv[1], read_controls(number(argv[3], 80), boundary), collect);
    }
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
