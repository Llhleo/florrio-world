#pragma once

#include "cf6185d2_reliable.hpp"
#include "wire/reader.hpp"

#include <array>
#include <cmath>
#include <optional>

namespace florr::wire::candidate::cf6185d2 {

// Empty projection only. f3706 queues epoch-stripped snapshots into f1460:
// tick, input ACK, blockBytes, deletion count and two skip bytes, entity
// prefix and terminator, two more skip bytes, then command/footer terminators.
// This type cannot provide a map, player or authoritative session.
inline Codec::Bytes empty_snapshot_packet(std::uint32_t epoch, std::uint32_t tick,
                                          std::uint32_t initial_request_ack) {
  if (!epoch || !tick || initial_request_ack > 1)
    throw std::invalid_argument("Invalid cf6185d2 empty bootstrap snapshot");
  Writer projection;
  projection.varuint(0).u16(0).u8(0).u32(0);
  return Writer{}.u8(1).varuint(epoch).varuint(tick).varuint(initial_request_ack)
      .varuint(static_cast<std::uint32_t>(projection.bytes.size()))
      .append(projection.bytes).u16(0).varuint(0).u16(0).varuint(0).bytes;
}

struct CandidateControl {
  std::uint32_t buttons;
  float angle;
  float distance;
  std::uint8_t mode;
  float zoom;
};

inline constexpr std::uint32_t candidate_last_petal = 119;
struct CandidateEquipObservation {
  std::uint8_t slot;
  std::uint32_t type;
  std::uint8_t rarity;
};

struct CandidateSwapObservation {
  CandidateEquipObservation first, second;
};

struct CandidateTalentObservation {
  enum class Action { purchase, refund, reset, replace };
  Action action;
  std::uint32_t id;
  CandidateTalentBits bits{};
};

struct CandidatePresetSelection {
  std::uint8_t index{};
  Equipment items{};
  std::optional<CandidateTalentBits> linked_tree{};
};
struct CandidateDummyObservation {
  std::optional<std::uint8_t> damage, armor, attack, body;
};

struct CandidateChat {
  std::string text;
  std::uint32_t channel{};
  std::string target;
};

struct BootstrapObservation {
  enum class Kind { receipt, initial_request, following_request, ready_request, stationary_input, moved_input, replace_source, equip_request, death_continue, exit_status, leave_run, stale_camera, home_map, home_metadata, nickname, renderer_report, ready_cancel, talent_request, dummy_request, swap_request, settings_request };
  Kind kind;
  std::uint32_t epoch;
  std::uint32_t tick_or_sequence;
  std::optional<CandidateControl> control{};
  std::optional<CandidateEquipObservation> equipment{};
  std::uint8_t status{};
  std::string name{};
  std::optional<CandidateTalentObservation> talent{};
  std::optional<CandidateDummyObservation> dummy{};
  std::optional<CandidateSwapObservation> swap{};
  std::optional<SettingsPreferences> settings{};
  TalentPresetSettings talent_presets{};
  EquipmentPresets equipment_presets{};
  std::optional<CandidatePresetSelection> preset_selection{};
  std::optional<CandidateChat> chat{};
};

struct CandidateObservations {
  std::vector<BootstrapObservation> records;
  bool complete{};
  unsigned command_count{};
  bool contains_stale_camera{};
};

// Supplied exclusively by a clocked session after an authoritative map
// change. The native pointer may briefly aim back at the source camera.
// This case is never decoded as a usable movement or attack.
struct TransferCameraShift {
  double x{}, y{};
  [[nodiscard]] bool matches(const CandidateControl& control) const {
    const double length=std::hypot(x,y);
    if (!(length>8192) || control.buttons!=4 || control.distance>length+1024) return false;
    const double px=std::cos(control.angle)*control.distance;
    const double py=std::sin(control.angle)*control.distance;
    return px*x+py*y>0 && std::abs(px*y-py*x)<=1024*length;
  }
};

// Decode only the bounded known prefix. No length prefix permits resync
// after an unknown command; fixture diagnostics may use the prefix, while
// a stateful simulation can demand completion before applying the batch.
inline CandidateObservations decode_candidate_observations(std::span<const std::uint8_t> logical,
                                                            bool observe_equipment = false,
                                                            bool observe_lifecycle = false,
                                                            TransferCameraShift camera = {},
                                                            bool observe_home = false) {
  CandidateObservations result;
  if (logical.empty() || logical.size() > 8192) return result;
  try {
    Reader frame(logical);
    const auto opcode = frame.u8();
    if (opcode != 1 && opcode != 2) return result;
    const auto epoch = frame.varuint();
    if (!epoch) return result;
    if (opcode == 2) {
      const auto tick = frame.varuint();
      if (tick && frame.empty()) {
        result.records.push_back({BootstrapObservation::Kind::receipt,epoch,tick});
        result.complete=true;
      }
      return result;
    }
    const auto tail = frame.take(frame.remaining());
    Codec::Bytes body(tail.begin(),tail.end());
    transform_reliable_payload(body);
    Reader command(body);
    using Kind=BootstrapObservation::Kind;
    std::uint32_t previous{};
    for (unsigned count=0;count<32 && !command.empty();++count) {
      const auto sequence=command.varuint();
      const auto id=command.varuint();
      ++result.command_count;
      if (!sequence || sequence<=previous) return result;
      previous=sequence;
      switch (id) {
        case 1: { // f4215: flags are packed until the next value, then byte-aligned.
          if (!observe_equipment) return result;
          std::array<std::optional<std::uint8_t>,4> values;
          std::uint8_t flags=command.u8();
          bool any=false;
          for (std::size_t i=0;i<values.size();++i) {
            if (!(flags&1u)) { flags>>=1; continue; }
            if (flags!=1) return result;
            const auto value=i<2 ? command.u8() : command.varuint();
            constexpr std::array limits{50u,50u,5u,3u};
            if (value>limits[i] || (!i && !value)) return result;
            values[i]=static_cast<std::uint8_t>(value);
            any=true;
            flags=i+1<values.size() ? command.u8() : 0;
          }
          if (flags || !any) return result;
          BootstrapObservation event{Kind::dummy_request,epoch,sequence};
          event.dummy=CandidateDummyObservation{values[0],values[1],values[2],values[3]};
          result.records.push_back(std::move(event));
          break;
        }
        case 30:
          if (sequence==1) result.records.push_back({Kind::initial_request,epoch,sequence});
          break;
        case 83:
          (void)command.take(2);
          for (unsigned i=0;i<3;++i) (void)command.cstring(1024);
          if (sequence==2) result.records.push_back({Kind::following_request,epoch,sequence});
          break;
        case 10: {
          const auto blob_size=command.varuint();
          if (blob_size>4096) return result;
          (void)command.take(blob_size);
          if (command.u8()>1 || command.varuint()>65535) return result;
          (void)command.take(8);
          if (observe_home) result.records.push_back({Kind::home_metadata,epoch,sequence});
          break;
        }
        // f2013 periodically queues these in the same reliable stream as
        // names, Ready, movement and equipment. Neither controls the world.
        case 15: { // Every 3282 frames: two packed bits and a u32 region handle.
          if ((!observe_home && !observe_lifecycle) || command.u8()>3) return result;
          (void)command.u32();
          result.records.push_back({Kind::renderer_report,epoch,sequence});
          break;
        }
        case 97: { // Every 1231 frames: the current viewport scale.
          if (!observe_home && !observe_lifecycle) return result;
          const auto zoom=command.f32();
          if (!std::isfinite(zoom) || zoom<=0 || zoom>16) return result;
          result.records.push_back({Kind::renderer_report,epoch,sequence});
          break;
        }
        case settings_delta_command: { // f2013: tagged RemoteSettings updates.
          if (!observe_home && !observe_lifecycle) return result;
          BootstrapObservation event{Kind::settings_request,epoch,sequence};
          event.settings=read_settings_preferences(command,&event.talent_presets,&event.equipment_presets);
          result.records.push_back(event);
          break;
        }
        case 82: { // Native chat: text, channel selector and target.
          if (!observe_home && !observe_lifecycle) return result;
          BootstrapObservation event{Kind::renderer_report,epoch,sequence};
          event.chat=CandidateChat{command.cstring(1024),command.varuint(),command.cstring(128)};
          result.records.push_back(std::move(event));
          break;
        }
        case 91: { // Native permanent nickname: a single NUL-terminated string.
          if (!observe_home) return result;
          result.records.push_back({Kind::nickname,epoch,sequence,{},{},0,command.cstring(13)});
          break;
        }
        case 45: { // Native home selector, not resource kind or a player ID.
          if (!observe_home) return result;
          const auto row=command.varuint();
          if (row>4) return result;
          result.records.push_back({Kind::home_map,epoch,sequence,{},{},static_cast<std::uint8_t>(row)});
          break;
        }
        case 7: {
          const CandidateControl control{command.varuint(),command.f32(),command.f32(),command.u8(),command.f32()};
          if (!std::isfinite(control.angle) || !std::isfinite(control.distance) ||
              !std::isfinite(control.zoom) || std::abs(control.angle)>7.0f ||
              control.distance<0 ||
              control.zoom<=0 || control.zoom>16.0f || control.buttons>255) return result;
          if (control.distance>8192.0f) {
            if (!camera.matches(control)) return result;
            result.records.push_back({Kind::stale_camera,epoch,sequence});
            result.contains_stale_camera=true;
            break;
          }
          const auto kind=control.distance>0 ? Kind::moved_input : Kind::stationary_input;
          result.records.push_back({kind,epoch,sequence,control});
          break;
        }
        case 68: { // Apply the complete 112-bit talent preset.
          if (!observe_equipment) return result;
          const auto mask=command.take(CandidateTalentBits{}.size());
          BootstrapObservation event{Kind::talent_request,epoch,sequence};
          auto& edit=event.talent.emplace(CandidateTalentObservation{CandidateTalentObservation::Action::replace,0});
          std::ranges::copy(mask,edit.bits.begin());
          result.records.push_back(std::move(event));
          break;
        }
        case 71: // f2289: purchase, prerequisites first
        case 8:  // f2288: refund, descendants first
        case 20: { // f2438: reset, empty
          if (!observe_equipment) return result;
          using Action=CandidateTalentObservation::Action;
          const auto action=id==71 ? Action::purchase : id==8 ? Action::refund : Action::reset;
          BootstrapObservation event{Kind::talent_request,epoch,sequence};
          event.talent=CandidateTalentObservation{action,id==20 ? 0u : command.varuint()};
          result.records.push_back(std::move(event));
          break;
        }
        case 69: { // Native page, 20 descriptors, boolean and optional linked tree.
          if (!observe_equipment) return result;
          CandidatePresetSelection selection;
          selection.index=command.u8();
          if (selection.index>=EquipmentPresets::count) return result;
          for (auto& item:selection.items) {
            item.type=command.varuint();
            if (item.type>candidate_last_petal || (item.type && (item.rarity=command.u8())>=10)) return result;
          }
          const auto has_tree=command.u8();
          if (has_tree>1) return result;
          if (has_tree)
            std::ranges::copy(command.take(CandidateTalentBits{}.size()),selection.linked_tree.emplace().begin());
          BootstrapObservation event{Kind::swap_request,epoch,sequence};
          event.preset_selection=selection;
          result.records.push_back(std::move(event));
          break;
        }
        case 59: { // Native drag between worn slots: both original descriptors.
          if (!observe_equipment) return result;
          const auto read_slot=[&]() -> std::optional<CandidateEquipObservation> {
            const auto slot=command.u8();
            const auto type=command.varuint();
            const auto rarity=type ? command.u8() : std::uint8_t{};
            if (slot>=20 || type>candidate_last_petal || rarity>=10) return {};
            return CandidateEquipObservation{slot,type,rarity};
          };
          const auto first=read_slot(), second=read_slot();
          if (!first || !second) return result;
          BootstrapObservation event{Kind::swap_request,epoch,sequence};
          event.swap=CandidateSwapObservation{*first,*second};
          result.records.push_back(std::move(event));
          break;
        }
        case 61:    // Unequip, or old descriptor before a same-slot replacement.
        case 36: {  // Native inventory-to-slot drag.
          // The gameplay gateway cannot ACK a mutation it does not handle.
          // Callers opt in only if they validate and apply this action.
          if (!observe_equipment) return result;
          const auto slot = command.u8();
          const auto type = command.varuint();
          const auto rarity = command.u8();
          if (slot >= 20 || !type || type > candidate_last_petal || rarity >= 10) return result;
          result.records.push_back({id==61 ? Kind::replace_source : Kind::equip_request, epoch, sequence, {},
                                    CandidateEquipObservation{slot, type, rarity}});
          break;
        }
        case 76: // cf6185d2 native Continue, empty
        case 56: // exit status, one byte
        case 62: { // leave run, empty
          if (!observe_lifecycle) return result;
          const auto status=id==56 ? command.u8() : std::uint8_t{};
          const auto kind=id==76 ? Kind::death_continue :
              id==56 ? Kind::exit_status : Kind::leave_run;
          result.records.push_back({kind,epoch,sequence,{}, {}, status});
          break;
        }
        case 104: {
          const auto ready=command.u8();
          if (ready>1) return result;
          if (ready==1) result.records.push_back({Kind::ready_request,epoch,sequence});
          else if (observe_home) result.records.push_back({Kind::ready_cancel,epoch,sequence});
          break;
        }
        default: return result;
      }
    }
    result.complete=command.empty();
  } catch (const core::ByteError&) {
  }
  return result;
}

inline std::optional<BootstrapObservation> observe_bootstrap_frame(std::span<const std::uint8_t> logical) {
  const auto batch=decode_candidate_observations(logical);
  std::optional<BootstrapObservation> first;
  using Kind=BootstrapObservation::Kind;
  for (const auto& record:batch.records) {
    if (record.kind==Kind::ready_request) return record;
    if (!first && record.kind!=Kind::stationary_input) first=record;
  }
  return first;
}

}  // namespace florr::wire::candidate::cf6185d2
