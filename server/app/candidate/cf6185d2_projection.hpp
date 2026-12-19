#pragma once

#include "core/math.hpp"
#include "wire/candidate/cf6185d2_snapshot.hpp"
#include "wire/writer.hpp"
#include "world/world_instance.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string_view>

namespace florr::wire::candidate::cf6185d2 {

// Projection only: callers own connection bindings, generation allocation,
// visibility, input acceptance and simulation ticks. The live host does not
// select this adapter. It uses public WorldEntityView values, never tokens.
class WorldProjection {
 public:
  WorldProjection(std::uint32_t epoch, std::uint32_t tick, std::uint32_t request_ack)
      : epoch_(epoch), tick_(tick), ack_(request_ack) {
    if (!epoch || !tick) throw std::invalid_argument("Invalid cf6185d2 world clock");
  }

  // New region only. Map IDs are verified against the cf6185d2 name table at
  // 4524880, not against the alphabetical embedded-file table. Encoding a
  // supported visual region does not enable a route in the world router.
  WorldProjection& region(std::uint32_t handle, std::string_view map_id, std::uint32_t seed = 1) {
    constexpr std::array<std::pair<std::string_view, unsigned>, 11> kinds{{
        {"training_grounds", 0}, {"garden", 1}, {"desert", 2}, {"ocean", 3},
        {"jungle", 4}, {"ant_hell", 7}, {"hel", 16}, {"sewers", 17}, {"factory", 19},
        {"pyramid", 20}, {"crystal_room", 21}}};
    const auto match = std::find_if(kinds.begin(), kinds.end(),
                                    [&](const auto& item) { return item.first == map_id; });
    if (match == kinds.end()) throw std::invalid_argument("Unknown candidate map");
    Sparse fields(handle);
    fields.tag(50).varuint(match->second).varuint(seed);
    geometry(handle, 0, {}, 0, 25, false);
    return append(fields);
  }

  // f1460 fields 64/67 share the time singleton; f2127 requires it
  // as well as the visited-map bits before it draws the home selector.
  WorldProjection& world_clock(std::uint32_t handle,double seconds,double milliseconds) {
    if (!std::isfinite(seconds) || seconds<0 || !std::isfinite(milliseconds) || milliseconds<0)
      throw std::invalid_argument("Invalid candidate world time");
    Sparse fields(handle);
    fields.tag(64).f64(seconds);
    fields.tag(67).f64(milliseconds);
    return append(fields);
  }

  WorldProjection& view(std::uint32_t handle, std::uint32_t followed, core::Vec2 center,
                        float zoom = 1, bool lobby = false,
                        std::optional<world::EntityProfile::TrainingDummyControls> dummy = {}) {
    if ((lobby && followed) || followed == handle || !std::isfinite(zoom) || !(zoom > 0))
      throw std::invalid_argument("Invalid candidate view");
    if (followed) check_handle(followed);
    Sparse fields(handle);
    fields.tag(72).u8(lobby ? 4 : 0);
    fields.tag(73).f32(scalar(center.y));
    if (dummy && !lobby) {
      fields.tag(74).varuint(dummy->attack);
      fields.tag(75).u8(dummy->base_damage);
      fields.tag(77).varuint(dummy->body);
      fields.tag(79).u8(dummy->base_armor);
    }
    fields.tag(80).u32(followed);
    fields.tag(81).f32(scalar(center.x));
    fields.tag(82).f32(zoom);
    return append(fields);
  }

  // The pinned CF view reads field 83 as a tagged death-source descriptor.
  // A mob uses its native kind/rank, not a living or retained entity handle.
  WorldProjection& death_source(
      std::uint32_t view_handle, std::optional<std::pair<world::Mob,world::Rarity>> source) {
    Sparse fields(view_handle);
    if (source) {
      const auto kind=world::client_mob(source->first);
      const auto rarity=world::client_rarity(source->second);
      if (!kind || kind>84 || rarity>=10) throw std::invalid_argument("Invalid candidate death source");
      fields.tag(83).varuint(1).varuint(kind).u8(static_cast<std::uint8_t>(rarity));
    } else {
      fields.tag(83).varuint(0).cstring("");
    }
    return append(fields);
  }

  // Full geometry is valid only when introducing a new handle. A second
  // full record after appearance would consume *all* installed components.
  WorldProjection& entity(std::uint32_t handle, std::uint32_t parent,
                          const world::WorldEntityView& actor, std::uint32_t owner_handle = 0,
                          std::uint32_t leader_handle = 0) {
    using enum world::EntityKind;
    check_handle(parent);
    if (owner_handle) check_handle(owner_handle);
    if (leader_handle) check_handle(leader_handle);
    if (handle == parent || handle == owner_handle || handle == leader_handle ||
        (!owner_handle && actor.projectile_attached) || (leader_handle && !actor.segmented))
      throw std::invalid_argument("Invalid candidate entity links");
    const auto radius = scalar(actor.radius);
    if (!(radius > 0)) throw std::invalid_argument("Invalid candidate radius");
    const auto type = world::client_entity_type(actor.kind, actor.petal, actor.mob, actor.map_object);
    const auto rarity = static_cast<std::uint8_t>(world::client_rarity(actor.rarity));
    const bool dummy = actor.map_object == world::MapObjectKind::target_dummy;
    const bool native = actor.native_web || actor.native_projectile_type;
    const bool is_petal = !native && (actor.kind == petal || actor.kind == projectile);
    if ((!native && actor.kind != player && !type) || (actor.kind == drop && !actor.drop_count))
      throw std::invalid_argument("Missing candidate entity descriptor");

    Sparse fields(handle);
    fields.tag(1).u8(layer(actor));
    fields.tag(2).u8(actor.native_web ? 8 : 0);
    if (is_petal) {
      fields.tag(7).varuint(type).u8(rarity);
      fields.tag(8).u8(actor.petal_flags);
    }
    if (actor.kind == player) {
      face(fields, actor);
      mana_bar(fields, actor);
      orbit_speed(fields, actor);
    } else if (actor.kind == mob && (dummy || type == 63 || type == 66 || type == 70 || type == 83)) {
      // These NPCs need a flower pose, never a player name component.
      fields.tag(11).varuint(0);
    }
    vitality(fields, actor);
    if (actor.kind == drop) {
      fields.tag(33).u8(0);
      fields.tag(34).varuint(actor.drop_count);
      fields.tag(35).varuint(0).varuint(type).u8(rarity);
    }
    if (actor.effect_flags) fields.tag(51).u16(actor.effect_flags);
    if (actor.projectile_attached) fields.tag(68).u32(owner_handle);
    if ((is_petal || native) && owner_handle) fields.tag(69).u32(owner_handle);
    if (actor.kind == player) {
      if (actor.name.size() > 96 || actor.name.find('\0') != std::string::npos)
        throw std::invalid_argument("Invalid candidate display name");
      fields.tag(71).cstring(actor.name);
    }
    if (actor.kind == mob) {
      fields.tag(85).u8(actor.owner.valid() ? 1 : 0);
      fields.tag(86).varuint(type).u8(rarity);
    }
    if (actor.native_projectile_type) {
      fields.tag(87).u8(0);
      fields.tag(88).varuint(actor.native_projectile_type);
    }
    if (actor.kind == mob && !dummy && actor.mob != world::Mob::leech_body)
      fields.tag(90).u8(actor.mob_state);
    if (actor.segmented) fields.tag(103).u32(leader_handle);
    if (actor.native_web)
      fields.tag(106).u8(actor.petal == world::Petal::electric_web ? 3 :
                         actor.owner_life.valid() ? 1 : 0);
    geometry(handle, parent, position(actor), angle(actor), radius,
             actor.kind == drop || actor.native_web,dummy);
    return append(fields);
  }

  // Candidate item appearance only. This writes no loot rule and does not
  // mint an item, set its radius, or insert it into an inventory.
  WorldProjection& item_drop(std::uint32_t handle, std::uint32_t parent,
                             const world::WorldEntityView& drop, std::uint32_t type,
                             std::uint8_t rarity) {
    check_handle(parent);
    check_item(type, rarity);
    const auto radius = scalar(drop.radius);
    if (handle == parent || !type || drop.kind != world::EntityKind::drop ||
        !drop.drop_count || !(radius > 0)) throw std::invalid_argument("Invalid candidate item drop");
    Sparse fields(handle);
    fields.tag(1).u8(10);
    fields.tag(2).u8(0);
    fields.tag(33).u8(0);
    fields.tag(34).varuint(drop.drop_count);
    fields.tag(35).varuint(0).varuint(type).u8(rarity);
    geometry(handle, parent, drop.position, 0, radius, true);
    return append(fields);
  }

  // f1460: the flower reads a fixed, unprefixed mask (component +146).
  // Profile extension 1 alone does not change the active loadout slots.
  WorldProjection& talents(std::uint32_t handle, const CandidateTalentBits& bits) {
    Sparse fields(handle);
    fields.tag(17).append(bits);
    return append(fields);
  }

  // Native f1460 field 19 writes the flower byte at +164. On entry f4586
  // initializes its O/L/K page from this value so auto-save knows its source.
  WorldProjection& equipment_page(std::uint32_t handle, std::uint8_t index) {
    if (index>=EquipmentPresets::count) throw std::invalid_argument("Invalid native equipment page");
    Sparse fields(handle);
    fields.tag(19).u8(index);
    return append(fields);
  }

  // Field 14 is an independently terminated sparse array of one-based
  // descriptors. This only reflects equipment already accepted by the caller.
  WorldProjection& equipped(std::uint32_t handle, std::size_t slot, std::uint32_t type,
                            std::uint8_t rarity) {
    check_item(type, rarity);
    if (slot >= 20) throw std::invalid_argument("Invalid candidate equipment slot");
    Sparse fields(handle);
    auto& loadout = fields.tag(14).varuint(static_cast<std::uint32_t>(slot + 1) ^ 1u).varuint(type);
    if (type) loadout.u8(rarity);
    loadout.varuint(1);
    return append(fields);
  }

  // Pinned f1460 tags 28–32 install f837's HUD component. Its counter is
  // zero for no label; otherwise the native renderer displays value minus one.
  WorldProjection& active_petal_slot(std::uint32_t handle, std::uint8_t slot,
                                     std::uint8_t health, std::uint16_t recharge,
                                     bool disabled, std::optional<std::uint32_t> counter) {
    if (slot >= world::active_loadout_slots ||
        counter == std::numeric_limits<std::uint32_t>::max())
      throw std::invalid_argument("Invalid candidate active petal slot");
    Sparse fields(handle);
    fields.tag(28).varuint(counter ? *counter + 1 : 0);
    fields.tag(29).varuint(recharge);
    fields.tag(30).u8(disabled ? 2 : 0);
    fields.tag(31).u8(slot);
    fields.tag(32).u8(health);
    return append(fields);
  }

  WorldProjection& move(std::uint32_t handle, const world::WorldEntityView& actor) {
    Sparse fields(handle);
    const auto point = position(actor);
    fields.tag(3).u16(angle(actor));
    fields.tag(5).f32(scalar(point.y));
    fields.tag(6).f32(scalar(point.x));
    if (actor.kind == world::EntityKind::player) {
      face(fields, actor);
      orbit_speed(fields, actor);
    }
    return append(fields);
  }

  // Same native projectile after launch. The transform's map parent never
  // changes: the attachment link, not the map parent, selects local space.
  // Clear the former source owner as well to avoid a lingering viewer link
  // after the mother leaves interest, then publish the usual world move.
  WorldProjection& release_mob_projectile(std::uint32_t handle) {
    Sparse fields(handle);
    fields.tag(68).u32(0);
    fields.tag(69).u32(0);
    return append(fields);
  }

  WorldProjection& status(std::uint32_t handle, const world::WorldEntityView& actor,
                          std::uint32_t leader_handle = 0) {
    if (leader_handle) check_handle(leader_handle);
    if (leader_handle == handle || (leader_handle && !actor.segmented))
      throw std::invalid_argument("Invalid candidate segment link");
    Sparse fields(handle);
    fields.tag(1).u8(layer(actor));
    if (actor.kind == world::EntityKind::player) mana_bar(fields, actor);
    vitality(fields, actor);
    fields.tag(51).u16(actor.effect_flags);
    if (actor.kind == world::EntityKind::mob && actor.map_object == world::MapObjectKind::none &&
        actor.mob != world::Mob::leech_body)
      fields.tag(90).u8(actor.mob_state);
    // A cut promotes the next Centipede body. Explicitly clear its old link.
    if (actor.segmented) fields.tag(103).u32(leader_handle);
    return append(fields);
  }

  // The pinned client resolves the text position from this exact native
  // handle. These are build-specific snapshot commands, not reliable opcodes.
  WorldProjection& combat_number(std::uint32_t handle, double amount, std::uint8_t kind) {
    check_handle(handle);
    if (kind > 3 || !(amount > 0) || !std::isnormal(scalar(amount)))
      throw std::invalid_argument("Invalid candidate combat text");
    commands_.varuint(command_tick()).varuint(66).u32(handle).u8(kind).f32(scalar(amount));
    return *this;
  }

  WorldProjection& hit_flash(std::uint32_t handle, double amount, double maximum) {
    check_handle(handle);
    if (!(amount > 0) || !(maximum > 0) || !std::isfinite(amount) || !std::isfinite(maximum))
      throw std::invalid_argument("Invalid candidate hit flash");
    const auto relative = std::clamp(std::floor(amount / maximum * 255), 0., 255.);
    commands_.varuint(command_tick()).varuint(39).u32(handle).u8(static_cast<std::uint8_t>(relative));
    return *this;
  }

  WorldProjection& retire_combat_target(std::uint32_t handle) {
    // Entity deletions precede every command. Keep a terminal hit's transform
    // for this snapshot, hide its HP, and start the native renderer's fade.
    Sparse fields(handle);
    fields.tag(2).u8(1);
    fields.tag(24).u8(0);
    fields.tag(25).u8(0);
    fields.tag(26).u8(0);
    return append(fields);
  }

  WorldProjection& erase(std::uint32_t handle) {
    check_handle(handle);
    if (deleted_.size() >= 32767 * 4) throw std::invalid_argument("Too many candidate deletions");
    deleted_.u32(handle);
    return *this;
  }

  [[nodiscard]] Codec::Bytes packet() const {
    // f1460: two bytes after the deletion count; another before the entity
    // list. The two post-list skip bytes do not belong in the block length.
    Writer block;
    block.varuint(static_cast<std::uint32_t>(deleted_.size() / 4)).u16(0)
        .append(deleted_.bytes).u8(0).append(records_.bytes).u32(0);
    if (block.size() > std::numeric_limits<std::uint32_t>::max())
      throw std::length_error("Oversized candidate projection");
    Writer result;
    result.u8(1).varuint(epoch_).varuint(tick_).varuint(ack_)
        .varuint(static_cast<std::uint32_t>(block.size())).append(block.bytes)
        .u16(0).append(commands_.bytes).varuint(0).u16(0).varuint(0);
    return result.take();
  }

 private:
  [[nodiscard]] std::uint32_t command_tick() const {
    if (tick_ == std::numeric_limits<std::uint32_t>::max())
      throw std::length_error("Too many candidate world ticks");
    return tick_ + 1;
  }
  static void check_handle(std::uint32_t handle) {
    if (handle < 32768) throw std::invalid_argument("Missing candidate entity generation");
  }
  static void check_item(std::uint32_t type, std::uint8_t rarity) {
    if (type > candidate_last_petal || rarity >= 10 || (!type && rarity))
      throw std::invalid_argument("Invalid candidate item descriptor");
  }
  static float scalar(double value) {
    if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max())
      throw std::invalid_argument("Invalid candidate projection scalar");
    return static_cast<float>(value);
  }
  struct Sparse {
    Writer data;
    std::uint32_t previous{};
    explicit Sparse(std::uint32_t handle) {
      check_handle(handle);
      data.u32(handle).u8(156).varuint(1);
    }
    Writer& tag(std::uint32_t id) {
      if (id <= previous) throw std::logic_error("Candidate fields must increase");
      data.varuint((id - previous) ^ 1u);
      previous = id;
      return data;
    }
  };
  WorldProjection& append(Sparse& fields) {
    records_.append(fields.data.bytes).varuint(1);
    return *this;
  }

  // Components 2 then 5 in f1991. f1460 reads angle, parent, Y, X before
  // radius and flags. Full radius initializes both interpolation endpoints.
  void geometry(std::uint32_t handle, std::uint32_t parent, core::Vec2 point,
                std::uint16_t rotation, float radius, bool arriving, bool dummy = false) {
    const float x = scalar(point.x), y = scalar(point.y);
    records_.u32(handle).u8(arriving ? 159 : 158).varuint(3).varuint(2);
    if (dummy) records_.varuint(6); // f1973 native dummy marker (no full payload).
    records_.varuint(1).u16(rotation).u32(parent).f32(y).f32(x).f32(radius).u8(0);
  }

  static core::Vec2 position(const world::WorldEntityView& actor) {
    return actor.projectile_attached ? actor.projectile_offset : actor.position;
  }
  static double turns(core::Vec2 facing) {
    if (!facing.finite()) throw std::invalid_argument("Invalid candidate facing");
    const auto value = std::atan2(facing.y, facing.x) / (2 * std::numbers::pi);
    return value - std::floor(value);
  }
  static std::uint16_t angle(const world::WorldEntityView& actor) {
    if (actor.kind == world::EntityKind::player) return 0;
    return static_cast<std::uint16_t>(std::min(65535.0, turns(actor.facing) * 65536));
  }
  static void face(Sparse& fields, const world::WorldEntityView& actor) {
    fields.tag(11).varuint((actor.appearance_flags & ~3u) | (actor.attack ? 1u : 0u) |
                           (actor.defend ? 2u : 0u));
    fields.tag(12).u8(static_cast<std::uint8_t>(std::round(turns(actor.facing) * 255)));
  }
  static void mana_bar(Sparse& fields, const world::WorldEntityView& actor) {
    if (!std::isfinite(actor.mana) || !std::isfinite(actor.max_mana) ||
        actor.mana < 0 || actor.max_mana < 0)
      throw std::invalid_argument("Invalid candidate mana");
    // cf6185d2 f1460 field 15 writes flower +144. f1274 divides it
    // by 255 and writes health appearance +28 for the original bar.
    const auto fraction = actor.alive && actor.max_mana > 0
        ? std::max(1., std::round(std::min(actor.mana, actor.max_mana) / actor.max_mana * 255))
        : 0.;
    fields.tag(15).u8(static_cast<std::uint8_t>(fraction));
  }
  static void orbit_speed(Sparse& fields, const world::WorldEntityView& actor) {
    // f1460 field 21 writes flower +192; the native f4586 dial smooths it.
    fields.tag(21).f32(scalar(actor.orbit_speed));
  }
  static void vitality(Sparse& fields, const world::WorldEntityView& actor) {
    if (!std::isfinite(actor.health) || !std::isfinite(actor.max_health) ||
        !std::isfinite(actor.shield) || actor.max_health <= 0 || actor.health < 0 ||
        actor.health > actor.max_health || actor.shield < 0)
      throw std::invalid_argument("Invalid candidate health");
    const auto hp = std::round(actor.health / actor.max_health * 255);
    const auto shield = std::round(std::min(1., actor.shield / actor.max_health) * 255);
    fields.tag(24).u8(static_cast<std::uint8_t>(actor.health > 0 ? std::max(1., hp) : 0));
    fields.tag(25).u8(static_cast<std::uint8_t>(shield));
    // Leech bodies still receive the head's shared HP; mask 2 draws a
    // separate health bar and label. Only the head should have those.
    const auto flags = actor.kind != world::EntityKind::mob ? 0 :
                       (actor.mob == world::Mob::leech_body ||
                        actor.map_object == world::MapObjectKind::target_dummy) ? 4 : 2;
    fields.tag(26).u8(flags | (actor.invulnerable ? 1 : 0));
  }
  static std::uint8_t layer(const world::WorldEntityView& actor) {
    using enum world::EntityKind;
    if (actor.native_web) return 2;
    if (actor.native_projectile_type) return actor.native_projectile_type == 5 ? 11 : 14;
    switch (actor.kind) {
      case player: return actor.alive ? 16 : 6;
      case petal: return 15;
      case projectile: return 14;
      case drop: return 10;
      case mob:
        switch (actor.mob) {
          case world::Mob::ant_hole: return 4;
          case world::Mob::garbage:
          case world::Mob::rock:
          case world::Mob::dandelion: return 9;
          default: return 12;
        }
    }
    throw std::invalid_argument("Unknown candidate entity kind");
  }

  std::uint32_t epoch_, tick_, ack_;
  Writer deleted_, records_, commands_;
};

}  // namespace florr::wire::candidate::cf6185d2
