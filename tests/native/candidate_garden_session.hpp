#pragma once

#include "candidate_garden_authority.hpp"
#include "candidate_garden_interest.hpp"
#include "app/candidate/cf6185d2_projection.hpp"
#include "app/candidate/cf6185d2_progress.hpp"
#include "app/candidate/cf6185d2_gallery.hpp"
#include "app/candidate/cf6185d2_talents.hpp"
#include "wire/candidate/cf6185d2_hello.hpp"
#include "wire/candidate/cf6185d2_open_order.hpp"
#include "wire/candidate/cf6185d2_scene.hpp"

#include "core/level_stats.hpp"

#include <chrono>
#include <functional>
#include <deque>
#include <iterator>
#include <utility>

namespace florr::candidate_test {

using namespace wire;
using namespace wire::candidate::cf6185d2;

inline Codec::Bytes authority_projection(const world::WorldEntityView& actor,
                                  std::uint32_t tick, std::uint32_t acknowledged,
                                  bool emit_player_identity,float zoom=1) {
  if (tick < 3 || acknowledged < 5 || actor.kind != world::EntityKind::player)
    throw std::invalid_argument("Unauthorized fixture actor for projection");
  WorldProjection projection(1,tick,acknowledged);
  if (emit_player_identity) projection.entity(fixture_player,fixture_region,actor);
  else projection.move(fixture_player,actor);
  return projection.view(fixture_view,fixture_player,actor.position,zoom).packet();
}

inline Codec::Bytes authority_lobby(core::Vec2 center) {
  return WorldProjection(1,2,2).region(fixture_region,"garden").view(fixture_view,0,center,1,true).packet();
}

inline std::vector<Codec::Bytes> initial_frames(Codec& codec, const world::WorldEntityView& actor, std::uint32_t ready_sequence=5) {
  FreshProfile profile{"cf-test-guest","CfFixture"};
  profile.inventory.at(1190) = 7;
  profile.progress.at(141) = 37;
  return {codec.encode_server(guest_identity_packet(1,1,"cf-test-guest")),
          codec.encode_server(fresh_guest_profile_packet(1,2,profile)),
          codec.encode_server(empty_snapshot_packet(1,1,1)),
          codec.encode_server(authority_lobby(actor.position)),
          codec.encode_server(authority_projection(actor,3,ready_sequence,true))};
}

// Stateful proof harness only. No public socket, persistent identity, or
// reset of the old server is involved. Tracks one disposable guest.
class LocalProofSession {
 public:
  using Progress=app::candidate::PreviewProgress;
  using Journal=app::candidate::PreviewJournal;
  struct GuestProfile {
    std::string token, public_id, display_name;
    std::optional<Progress> progress{};
    bool needs_nickname{},full_owner_unlock{};
    SettingsPreferences preferences{};
    TalentPresetSettings talent_presets{};
    bool bulk_tp_unlocked{};
    EquipmentPresets equipment_presets{};
  };
  using ChooseName=std::function<bool(const std::string&)>;
  using AdmitGuest=std::function<GuestProfile(std::string_view)>;
  using SaveActor=std::function<void(const world::WorldInstance&,const world::TransferPlayer&)>;
  using SaveSettings=std::function<void(const SettingsPreferences&)>;
  using SaveTalentPresets=std::function<void(const TalentPresetSettings&)>;
  using SaveEquipmentPresets=std::function<void(const EquipmentPresets&)>;
  explicit LocalProofSession(candidate_test::GardenAuthority& garden,bool fixed_clock_updates=false,
                             AdmitGuest admit={}, SaveActor save={}, Journal::Commit persist={},
                             ChooseName choose_name={}, SaveActor save_death={},
                             bool remote_settings=false, SaveSettings save_settings={}, SaveTalentPresets save_talent_presets={},
                             SaveEquipmentPresets save_equipment_presets={})
      : garden_(garden), fixed_clock_updates_(fixed_clock_updates),
        admit_(std::move(admit)), save_(std::move(save)), choose_name_(std::move(choose_name)),
        save_death_(std::move(save_death)), remote_settings_(remote_settings),
        save_settings_(std::move(save_settings)),save_talent_presets_(std::move(save_talent_presets)),save_equipment_presets_(std::move(save_equipment_presets)) {
    journal_->commit=std::move(persist);
    if (static_cast<bool>(admit_)!=static_cast<bool>(save_) || ((journal_->commit || save_death_) && !admit_))
      throw std::invalid_argument("Incomplete candidate save configuration");
  }
  using Frames=std::vector<Codec::Bytes>;
  using RelayChat=std::function<void(const CandidateChat&)>;
  void enable_team_play(RelayChat relay) { relay_chat_=std::move(relay); }
  void enable_scheduled_fresh_ready() { schedule_fresh_ready_=true; }
  void refresh_admin_talents() { journal_->dirty=true; }
  static bool valid_notice(std::string_view text) {
    return !text.empty() && text.size()<=240 && text.find_first_not_of(' ')!=text.npos && valid_chat_text(text);
  }
  void inbox_chat(std::string text,std::uint32_t color=0xffffff) {
    if (inbox_.size()>=16) inbox_.pop_front();
    inbox_.emplace_back(std::move(text),color);
  }
  [[nodiscard]] std::string public_chat_tag() const {
    return public_id_.substr(public_id_.size()-std::min<std::size_t>(8,public_id_.size()));
  }
  [[nodiscard]] bool receives_room_chat() const {
    constexpr auto bit=std::uint32_t{1}<<14;
    return !(preferences_.present&bit) || preferences_.enabled&bit;
  }
  Frames open(core::ConnectionId connection,std::span<const std::uint8_t> hello) {
    if (!connection.valid() || connection_.valid()) throw std::invalid_argument("Occupied fixture connection");
    const auto guest=parse_guest_hello(hello).player_id;
    GuestProfile admitted;
    if (admit_) admitted=admit_(guest);  // Authenticate before any profile or map is sent.
    else {
      if (continued_ ? guest!="cf-test-guest" : !guest.empty())
        throw std::invalid_argument("Wrong disposable identity");
      admitted={"cf-test-guest","cf-test-guest","CfFixture"};
    }
    needs_nickname_=admitted.needs_nickname;
    full_owner_unlock_=admitted.full_owner_unlock || admitted.bulk_tp_unlocked;
    owner_gallery_unlocked_=admitted.full_owner_unlock;
    preferences_=admitted.preferences;
    talent_presets_=admitted.talent_presets;
    equipment_presets_=admitted.equipment_presets;
    if (needs_nickname_ && (!choose_name_ || !admit_ || !fixed_clock_updates_ || !garden_.home_map_mask()))
      throw std::logic_error("Incomplete candidate title setup");
    connection_=connection;
    phase_=Phase::profile;
    codec_.reset();
    tick_=0;
    ready_sequence_=0;
    latest_accepted_=0;
    scene_generation_=1;
    player_generation_=1;
    destination_tick_=0;
    projected_world_=nullptr;
    camera_tick_=0;
    camera_shift_={};
    death_published_=false;
    projected_death_source_.reset();
    dead_controls_pending_=false;
    reordered_open_=false;
    home_choice_.reset();
    inbox_.clear();
    interest_=GardenInterest{};
    native_slots_={};
    native_slot_generation_={};
    projected_talents_=garden_.profile_talents();
    pending_talents_.reset();
    projected_loadout_.reset();
    pending_loadout_.reset();
    pending_equipment_page_.reset();
    public_id_=std::move(admitted.public_id);
    nickname_=std::move(admitted.display_name);
    if (admitted.progress) journal_->progress=*admitted.progress;
    else if (!continued_) journal_->progress=Progress::initial(*garden_.world().catalog());
    journal_->dirty=false;
    profile_sequence_=2;
    return {codec_.encode_server(guest_identity_packet(1,1,admitted.token)),
            profile_packet()};
  }
  Frames receive(core::ConnectionId connection,std::span<const std::uint8_t> incoming) {
    if (!connection_.valid() || connection_!=connection || incoming.empty() || incoming.size()>8192) return {};
    const auto logical=codec_.decode_client(incoming);
    // The shared clock may already have assigned the body. Wait for
    // the first native projection before processing later input for it.
    if (fresh_ready_deferred_ && !garden_.fresh_ready_waiting(connection_)) return {};
    using Kind=BootstrapObservation::Kind;
    if (fixed_clock_updates_ && (phase_==Phase::lobby || phase_==Phase::respawn_lobby) &&
        garden_.home_map_mask()) return home_input(logical);
    if (phase_==Phase::active || phase_==Phase::respawn_lobby || phase_==Phase::respawn_pending) {
      const bool camera_window=phase_==Phase::active && !death_published_ &&
          camera_tick_ && tick_-camera_tick_<12;
      // Decode bounded edits even on the death tick. A client may include
      // an unconfirmed live edit before its exit triple; decoding is not
      // permission to apply it to an ended run.
      const bool equipment=fixed_clock_updates_ && phase_==Phase::active;
      const auto batch=decode_candidate_observations(logical,equipment,fixed_clock_updates_,
          camera_window ? camera_shift_ : TransferCameraShift{});
      if (!batch.complete) return {};
      if (!remote_settings_ && std::any_of(batch.records.begin(),batch.records.end(),[](const auto& item){return item.settings.has_value();})) return {};
      if (phase_==Phase::respawn_pending) return {};
      if (phase_==Phase::respawn_lobby) {
        for (const auto& observation:batch.records) {
          const auto n=observation.tick_or_sequence;
          if (observation.epoch!=1 || observation.kind!=Kind::ready_request ||
              n<=latest_accepted_) continue;
          const auto actor=garden_.player();
          if (!actor || actor->alive || !garden_.queue_respawn(connection_,actor->life)) return {};
          ready_sequence_=latest_accepted_=n;
          respawn_queued_tick_=garden_.world().tick();
          phase_=Phase::respawn_pending;
          return {};
        }
        return {};
      }
      // A leave can share the reliable stream with pointer input. Drain only
      // fully observed contiguous records around one native exit. Death must
      // use 76, explicit status and 62. The stock client can omit the status
      // when a living player abandons a run from a selected non-Garden start.
      const auto new_leave=std::any_of(batch.records.begin(),batch.records.end(),[&](const auto& item) {
        return item.tick_or_sequence>latest_accepted_ && item.kind==Kind::death_continue;
      });
      if ((death_published_ || new_leave) && phase_==Phase::active && fixed_clock_updates_) {
        if (batch.command_count!=batch.records.size()) return {};
        const auto actor=garden_.player();
        if (!actor || actor->alive==death_published_) return {};
        const bool compact_abandon=actor->alive && home_choice_ && *home_choice_!=0;
        enum class Step { before, status, leave, done } step=Step::before;
        bool abandon=false;
        auto cursor=latest_accepted_;
        auto preferences=preferences_;
        for (const auto& observation:batch.records) {
          if (observation.epoch!=1) return {};
          const auto n=observation.tick_or_sequence;
          // A prior valid edit may still be in the client's retransmit
          // window even though the server already processed its sequence.
          if (n<=cursor) continue;
          if (n-cursor!=1) return {};
          const bool passive=observation.control || observation.settings || observation.kind==Kind::renderer_report;
          const bool edit=observation.equipment || observation.swap || observation.preset_selection || observation.talent || observation.dummy;
          if (step==Step::status && compact_abandon && observation.kind==Kind::leave_run) {
            abandon=true;
            step=Step::done;
          } else if (step==Step::status) {
            if (observation.kind!=Kind::exit_status) return {};
            // Native Desktop uses 3 and portrait touch clients use 4.
            abandon=observation.status==3 || observation.status==4;
            // A red-X click can race a combat tick. The client still
            // sends a voluntary status even if the server has already published
            // the death. Status 2 still requires an actual death.
            if (!abandon && !(death_published_ && observation.status==2)) return {};
            step=Step::leave;
          } else if (step==Step::leave) {
            if (observation.kind!=Kind::leave_run) return {};
            step=Step::done;
          } else if (step==Step::before && observation.kind==Kind::death_continue) {
            step=Step::status;
          } else if (!passive && !(step==Step::before && edit)) return {};
          if (observation.settings) preferences.apply(*observation.settings);
          cursor=n;
        }
        if (cursor==latest_accepted_ || step==Step::status || step==Step::leave) return {};
        update_preferences(preferences);
        if (step==Step::done && abandon) return quit_to_lobby(cursor);
        if (!death_published_) return {};
        latest_accepted_=cursor;
        if (step==Step::before) {
          dead_controls_pending_=true;
          return {};
        }
        phase_=Phase::respawn_lobby;
        home_choice_.reset();
        dead_controls_pending_=false;
        WorldProjection wait(1,++tick_,latest_accepted_);
        interest_.clear(wait);
        clear_native_slots(wait);
        wait.erase(player_handle());
        clear_death_source(wait);
        return {codec_.encode_server(wait.view(fixture_view,0,actor->position,1,true).packet())};
      }
      if (batch.contains_stale_camera) {
        // No side effects on partial, gapped or mixed-command batches.
        if (!camera_window || batch.command_count!=batch.records.size()) return {};
        auto cursor=latest_accepted_;
        for (const auto& item:batch.records) {
          if (item.epoch!=1 || (!item.control && item.kind!=Kind::stale_camera &&
              item.kind!=Kind::renderer_report && !item.settings)) return {};
          if (item.tick_or_sequence<=cursor) continue;
          if (item.tick_or_sequence-cursor!=1) return {};
          cursor=item.tick_or_sequence;
        }
      }
      // Inventory and tree edits can share the reliable stream with movement.
      // No lifecycle commands, gaps, partial replacements or partial purchases.
      if (std::any_of(batch.records.begin(),batch.records.end(),[](const auto& r){return r.equipment || r.swap || r.preset_selection || r.talent || r.dummy || r.settings;})) {
        if (batch.command_count!=batch.records.size()) return {};
        auto cursor=latest_accepted_;
        std::optional<std::uint8_t> source_slot;
        std::optional<core::TalentSet> edits;
        bool valid=true;
        for (const auto& item:batch.records) {
          if (item.epoch!=1 || (!item.control && !item.equipment && !item.swap && !item.preset_selection && !item.talent &&
              !item.dummy && !item.settings && item.kind!=Kind::renderer_report &&
              item.kind!=Kind::stale_camera)) return {};
          if (item.tick_or_sequence<=cursor) continue;
          if (item.tick_or_sequence-cursor!=1) return {};
          // A remove followed immediately by an equip of the same slot
          // is a replacement; validate both before changing either.
          if (source_slot && item.kind==Kind::equip_request && item.equipment->slot!=*source_slot)
            return {};
          if (item.kind==Kind::replace_source) source_slot=item.equipment->slot;
          else source_slot.reset();
          if (item.dummy && cursor<ready_sequence_) return {};
          if (item.talent && valid) {
            if (!edits) edits=pending_talents_.value_or(garden_.profile_talents());
            valid=app::candidate::cf6185d2::edit_talent(
                *edits,*item.talent,garden_.profile_level(),full_owner_unlock_,garden_.shared_world()->max_level_tp);
          }
          cursor=item.tick_or_sequence;
        }
        // A known but unaffordable/invalid chain is a processed no-op.
        // Do not let an old failed tap retry itself after a later refund.
        if (valid && edits) pending_talents_=std::move(edits);
      }
      const CandidateEquipObservation* source=nullptr;
      auto preferences=preferences_;
      auto presets=talent_presets_;
      auto gear_presets=equipment_presets_;
      const bool explicit_tree=std::ranges::any_of(batch.records,[&](const auto& item) {
        return item.talent && item.tick_or_sequence>latest_accepted_;
      });
      std::uint32_t ack=0;
      for (auto it=batch.records.begin();it!=batch.records.end();++it) {
        const auto& observation=*it;
        const auto n=observation.tick_or_sequence;
        if (observation.epoch==1 && observation.kind==Kind::receipt &&
            destination_tick_ && n>=destination_tick_ && n<=tick_) {
          garden_.acknowledge_destination();
          destination_tick_=0;
        }
        if (n<=latest_accepted_) continue;
        if (observation.kind==Kind::replace_source) {
          const auto next=std::next(it);
          if (next!=batch.records.end() && next->kind==Kind::equip_request)
            source=&*observation.equipment;
          else {
            // Native dragging a worn petal off its slot sends 61 alone.
            // ACK also when stale, so it cannot block all later reliable input.
            unequip(*observation.equipment);
            ack=n;
          }
          continue;
        }
        if (observation.equipment) {
          // Reject invalid ownership/locked slots as a processed no-op;
          // a replay must not equip the item after a future pickup.
          equip(*observation.equipment,source);
          source=nullptr;
          ack=n;
          continue;
        }
        if (observation.preset_selection) {
          // A joined gear/tree change must not overwrite an independent
          // edit that the pre-pass already validated for this tick.
          if (!explicit_tree && !pending_talents_ && !pending_loadout_)
            (void)select_equipment(*observation.preset_selection,gear_presets,presets);
          ack=n;
          continue;
        }
        if (observation.swap) {
          swap_equipment(*observation.swap);
          ack=n;
          continue;
        }
        if (observation.dummy) {
          if (phase_==Phase::active && !death_published_ && n>ready_sequence_)
            configure_dummy(*observation.dummy);
          ack=n;
          continue;
        }
        if (observation.settings) {
          preferences.apply(*observation.settings);
          gear_presets.apply(observation.equipment_presets);
          // Native tag 26 only saves a build; it does not apply one.
          // Tag 27 follows the client's acknowledgement of the selected
          // profile. Neither route confers points or changes the live actor.
          if (observation.talent_presets.present() &&
              std::ranges::all_of(observation.talent_presets.saved,[&](const auto& saved) {
                return !saved || app::candidate::cf6185d2::validated_talent_bits(
                    *saved,garden_.profile_level(),full_owner_unlock_,garden_.shared_world()->max_level_tp).has_value();
              })) presets.apply(observation.talent_presets);
          ack=n;
          continue;
        }
        if (observation.talent) {
          ack=n;
          continue;
        }
        if (relay_chat_ && observation.chat && observation.epoch==1 && phase_==Phase::active &&
            !death_published_ && n>ready_sequence_) {
          submit_chat(*observation.chat);
        }
        if (observation.kind==Kind::stale_camera || observation.kind==Kind::renderer_report) {
          if (observation.epoch==1) ack=n;
          continue; // discard telemetry or stale pointers without calling the simulation
        }
        if (observation.epoch!=1 || death_published_ || n<=ready_sequence_ || !observation.control ||
            observation.control->buttons>255) continue;
        const auto& m=*observation.control;
        if (garden_.queue(connection_,{n,static_cast<std::uint8_t>(m.buttons),m.angle,m.distance,m.mode,m.zoom})) ack=n;
      }
      if (!ack) return {};
      if (gear_presets!=equipment_presets_) {
        if (save_equipment_presets_) save_equipment_presets_(gear_presets);
        equipment_presets_=std::move(gear_presets);
      }
      if (presets!=talent_presets_) {
        if (save_talent_presets_) save_talent_presets_(presets);
        talent_presets_=std::move(presets);
      }
      update_preferences(preferences);
      latest_accepted_=ack;
      return fixed_clock_updates_ ? Frames{} : advance();
    }
    if (phase_==Phase::profile && reordered_guest_opening(logical)) {
      reordered_open_=true;
      phase_=Phase::empty;
      tick_=1;
      return {codec_.encode_server(WorldProjection(1,1,3).packet())};
    }
    const auto observation=observe_bootstrap_frame(logical);
    if (!observation || observation->epoch!=1) return {};
    const auto n=observation->tick_or_sequence;
    if (phase_==Phase::profile && observation->kind==Kind::initial_request && n==1) {
      phase_=Phase::empty;
      tick_=1;
      return {codec_.encode_server(empty_snapshot_packet(1,1,1))};
    }
    const bool lobby_request=reordered_open_ ?
        (observation->kind==Kind::receipt && n==1) :
        (observation->kind==Kind::following_request && n==2);
    if (phase_==Phase::empty && lobby_request) {
      phase_=Phase::lobby;
      tick_=2;
      const auto& current=garden_.world();
      projected_world_=&current;
      const auto existing=garden_.player();
      const auto center=existing ? existing->position : current.map().spawn_point();
      latest_accepted_=reordered_open_?3:2;
      WorldProjection lobby(1,2,latest_accepted_);
      lobby.region(fixture_region,current.map().map_id(),current.map().region_seed());
      clock(lobby);
      Frames packets{codec_.encode_server(lobby.view(fixture_view,0,center,1,true).packet())};
      if (remote_settings_) {
        // The full frame synchronizes native defaults and immediately causes
        // a native Settings revision reply. Send it only after the opening
        // handshake, when the lobby can accept that reply without deadlock.
        packets.push_back(codec_.encode_server(reliable_packet(1,++profile_sequence_,
            full_settings_command,Writer{}.varuint(1).varuint(1).bytes)));
        if (preferences_.present || talent_presets_.present() || equipment_presets_.present()) packets.push_back(codec_.encode_server(reliable_packet(1,++profile_sequence_,
            settings_delta_command,settings_preferences_delta(preferences_,talent_presets_,equipment_presets_).bytes)));
      }
      return packets;
    }
    if (phase_==Phase::lobby && observation->kind==Kind::ready_request && n>=5) {
      const auto actor=garden_.join(connection_);
      phase_=Phase::active;
      tick_=3;
      ready_sequence_=n;
      latest_accepted_=n;
      continued_=true;
      death_published_=!actor.alive;
      // Receipt may be delayed across a socket replacement during transfer.
      destination_tick_=tick_;
      return publish(actor,true);
    }
    return {};
  }
  // Read-only for the private browser fixture: tie health observations to
  // the exact generation-bearing target handle, never just a matching value.
  [[nodiscard]] std::optional<std::uint32_t> projected_handle(core::EntityId id) const {
    return interest_.handle(id);
  }
  void close(core::ConnectionId connection) {
    if (connection_!=connection || !connection.valid()) return;
    if (fresh_ready_deferred_) {
      garden_.cancel_scheduled_fresh_ready(connection);
      fresh_ready_deferred_=false;
    }
    auto snapshot=current_saved_actor();
    const bool check_death=active() && save_death_ && !death_published_;
    garden_.leave(connection);
    connection_={};
    // A shared tick can settle death before this socket's next publication
    // (no living snapshot), or on the leave step itself (stale living HP).
    if (check_death) {
      if (const auto death=garden_.death_snapshot()) {
        save_death_(garden_.world(),*death);
        return;
      }
    }
    if (snapshot) save_(garden_.world(),*snapshot);
  }
  [[nodiscard]] bool active() const {return connection_.valid() && (phase_==Phase::active ||
      phase_==Phase::respawn_lobby || phase_==Phase::respawn_pending);}

  // The gateway supplies one call per fixed 50 ms clock edge, never one
  // per received browser package in clocked mode.
  Frames advance(bool step=true) {
    if (fresh_ready_deferred_) {
      if (step) garden_.tick(true);
      if (garden_.fresh_ready_waiting(connection_)) return {};
      const auto actor=garden_.player();
      if (!actor || !garden_.world().players().find_connection(connection_))
        throw std::runtime_error("Scheduled Ready did not assign a player");
      fresh_ready_deferred_=false;
      return activate_home_ready(*actor);
    }
    if (!active()) {
      if (step && relay_chat_) garden_.tick(true);
      return {};
    }
    // Never apply an unacknowledged edit on a disconnect/leave tick.
    if (pending_loadout_ || pending_talents_) {
      if (const auto actor=garden_.persistent_snapshot(); actor && actor->connection==connection_) {
        auto& map=garden_.world();
        if (pending_talents_) {
          // Never let a talent reset hide a locked slot. Requests have
          // already been acknowledged; rejected edits remain no-ops.
          const auto active=map.talent_stats(actor->account).slots;
          for (std::size_t i=0;i<active;++i) {
            if (actor->loadout[i].kind==world::Petal::corruption ||
                (pending_loadout_ && (*pending_loadout_)[i].kind==world::Petal::corruption)) {
              pending_talents_.reset();
              break;
            }
          }
        }
        if (pending_talents_) {
          map.enqueue_talents(actor->account,*pending_talents_);
          const auto slots=core::talent_effects(*pending_talents_).slots;
          if (pending_loadout_ || slots<map.talent_stats(actor->account).slots) {
            // Ownership includes worn copies. Only unequip newly locked
            // primary and reserve slots; never remove or duplicate stock.
            if (!pending_loadout_) pending_loadout_=actor->loadout;
            for (std::size_t i=0;i<pending_loadout_->size();++i)
              if (i%world::active_loadout_slots>=slots) (*pending_loadout_)[i]={};
          }
        }
        if (pending_loadout_) map.enqueue_loadout(actor->account,*pending_loadout_);
      }
      pending_loadout_.reset();
      pending_talents_.reset();
    }
    if (step) garden_.tick(true);
    ++tick_;
    const auto actor=garden_.player();
    if (!actor) return {};
    if (phase_==Phase::respawn_lobby && !actor->alive) return {};
    if (phase_==Phase::respawn_pending || (death_published_ && actor->alive)) {
      // A non-clock-owning socket can publish before the shared map has
      // processed Ready. Do not mistake that old corpse for a failed spawn.
      if (phase_==Phase::respawn_pending && garden_.world().tick()==respawn_queued_tick_) return {};
      if (!actor->alive) {
        phase_=Phase::respawn_lobby;
        return {codec_.encode_server(WorldProjection(1,tick_,latest_accepted_)
          .view(fixture_view,0,actor->position,1,true).packet())};
      }
      // A teammate can rescue this life before Continue or while picking
      // a map. Project replacement against the previous native scene first.
      destination_tick_=tick_;
      auto frames=publish(*actor,true);
      death_published_=dead_controls_pending_=false;
      home_choice_.reset();
      phase_=Phase::active;
      return frames;
    }
    if (!actor->alive) {
      if (!fixed_clock_updates_) return {};
      if (death_published_) {
        if (!dead_controls_pending_) return {};
        dead_controls_pending_=false;
        return {codec_.encode_server(WorldProjection(1,tick_,latest_accepted_).packet())};
      }
      if (save_death_) {
        if (const auto death=garden_.death_snapshot()) save_death_(garden_.world(),*death);
      }
      death_published_=true;
      return publish(*actor,false);
    }
    return publish(*actor,false);
  }
 private:
  static bool valid_chat_text(std::string_view text) {
    for (std::size_t i=0;i<text.size();) {
      const auto first=static_cast<unsigned char>(text[i++]);
      if (first<32 || first==127) return false;
      if (first<128) continue;
      const unsigned count=first<0xc2 ? 0 : first<0xe0 ? 1 : first<0xf0 ? 2 : first<=0xf4 ? 3 : 0;
      if (!count || count>text.size()-i) return false;
      const auto trail=static_cast<unsigned char>(text[i]);
      if ((first==0xe0 && trail<0xa0) || (first==0xed && trail>=0xa0) ||
          (first==0xf0 && trail<0x90) || (first==0xf4 && trail>=0x90) ||
          (first==0xc2 && trail<0xa0) ||
          (first==0xe2 && ((trail==0x80 && static_cast<unsigned char>(text[i+1])>=0xa8) ||
                         (trail==0x81 && static_cast<unsigned char>(text[i+1])>=0xa6)))) return false;
      for (unsigned j=0;j<count;++j) if ((static_cast<unsigned char>(text[i++])&0xc0)!=0x80) return false;
    }
    return true;
  }
  void submit_chat(CandidateChat chat) {
    auto& text=chat.text;
    const auto start=text.find_first_not_of(' ');
    if (start==text.npos || text.size()>240 || !valid_chat_text(text)) return;
    text=text.substr(start,text.find_last_not_of(' ')-start+1);
    const auto now=std::chrono::steady_clock::now();
    if (now-last_chat_<std::chrono::milliseconds(900)) return;
    last_chat_=now;
    if (chat.channel==0 && text.starts_with("!map ") && chat.target.empty()) {
      chat.channel=4;
      text.erase(0,5);
    }
    if (text.empty() || text.starts_with('/') || (chat.channel!=0 && chat.channel!=4) || !chat.target.empty()) {
      inbox_chat("Chat: nearby, or !map followed by your message.");
      return;
    }
    std::replace(text.begin(),text.end(),'<','[');
    std::replace(text.begin(),text.end(),'>',']');
    relay_chat_(chat);
  }
  Frames quit_to_lobby(std::uint32_t acknowledged) {
    if (const auto snapshot=current_saved_actor()) save_(garden_.world(),*snapshot);
    garden_.quit(connection_);
    latest_accepted_=acknowledged;
    phase_=Phase::lobby;
    death_published_=dead_controls_pending_=false;
    home_choice_.reset();
    destination_tick_=camera_tick_=0;
    camera_shift_={};
    pending_loadout_.reset();
    pending_equipment_page_.reset();
    pending_talents_.reset();
    projected_loadout_.reset();
    inbox_.clear();
    WorldProjection wait(1,++tick_,acknowledged);
    interest_.clear(wait);
    clear_native_slots(wait);
    wait.erase(player_handle());
    ++player_generation_;
    const auto& current=garden_.world();
    if (projected_world_!=&current) {
      wait.erase(core::WireHandle::from_parts(3,scene_generation_).value());
      ++scene_generation_;
      wait.region(core::WireHandle::from_parts(3,scene_generation_).value(),current.map().map_id(),current.map().region_seed());
      projected_world_=&current;
    }
    clock(wait);
    clear_death_source(wait);
    return {codec_.encode_server(wait.view(fixture_view,0,current.map().spawn_point(),1,true).packet())};
  }

  Frames home_input(std::span<const std::uint8_t> logical) {
    using Kind=BootstrapObservation::Kind;
    // The first picker request may replay already ACKed exit or gear
    // records. Parse their known layouts only to skip these stale copies:
    // neither an edit nor an exit with a fresh sequence is allowed here.
    const auto batch=decode_candidate_observations(logical,true,true,{},true);
    if (!batch.complete || batch.command_count!=batch.records.size()) return {};
    auto cursor=latest_accepted_;
    auto next=home_choice_;
    auto preferences=preferences_;
    const std::string* requested_name=nullptr;
    bool ready=false, cancel_fresh_ready=false;
    for (const auto& item:batch.records) {
      if (item.epoch!=1) return {};
      const auto n=item.tick_or_sequence;
      if (n<=cursor) continue;
      if (item.kind==Kind::nickname) {
        if (!needs_nickname_ || requested_name || ready || phase_!=Phase::lobby) return {};
        requested_name=&item.name;
      } else if (item.kind==Kind::home_map) {
        if (ready || needs_nickname_) return {};
        if (!garden_.home_map(item.status)) return {};
        next=item.status;
      } else if (item.kind==Kind::ready_cancel) {
        // The native title may send 104/0 just after a nickname or return
        // to lobby. ACK the cancellation; never treat it as permission to
        // enter, and never let it block a later deliberate 104/1.
        ready=false;
        cancel_fresh_ready=true;
      } else if (item.kind==Kind::ready_request) {
        if (ready || n<5) return {};
        ready=true;
      } else if (item.settings) {
        if (!remote_settings_) return {};
        preferences.apply(*item.settings);
      } else if (!item.control && item.kind!=Kind::home_metadata && item.kind!=Kind::renderer_report) return {};
      cursor=n;
    }
    if (cursor==latest_accepted_) return {};
    if (needs_nickname_) {
      if (requested_name) {
        // Validate the whole batch before committing. The title emits
        // 91(name)+104(1) together. ACK both but wait for a second explicit
        // Ready at the real map picker, just like the old quick-start flow.
        if (!choose_name_(*requested_name)) return {};
        update_preferences(preferences);
        nickname_=*requested_name;
        garden_.prepare_persistent_name(nickname_);
        needs_nickname_=false;
        ++profile_sequence_;
        latest_accepted_=cursor;
        WorldProjection title(1,++tick_,cursor);
        clock(title);
        return {profile_packet(),codec_.encode_server(title.packet())};
      }
      if (ready) return {};
    }
    // A click is a projection-only change until Ready. A disconnect or
    // malformed retry must not overwrite a previous map, position or gear.
    Frames responses;
    const auto* target=next ? garden_.home_map(*next) : nullptr;
    if (fresh_ready_deferred_ && (cancel_fresh_ready || (target && target->map_id()!="garden"))) {
      garden_.cancel_scheduled_fresh_ready(connection_);
      fresh_ready_deferred_=false;
    }
    const auto& before=home_choice_ ? *garden_.home_map(*home_choice_) : garden_.world().map();
    if (!ready || (target && before.map_id()!=target->map_id())) {
      WorldProjection lobby(1,++tick_,ready ? latest_accepted_ : cursor);
      if (target && before.map_id()!=target->map_id()) {
        lobby.erase(core::WireHandle::from_parts(3,scene_generation_).value());
        ++scene_generation_;
        lobby.region(core::WireHandle::from_parts(3,scene_generation_).value(),target->map_id(),target->region_seed())
            .view(fixture_view,0,target->spawn_point(),1,true);
      }
      clock(lobby);
      responses.push_back(codec_.encode_server(lobby.packet()));
    }
    update_preferences(preferences);
    latest_accepted_=cursor;
    home_choice_=next;
    if (!ready) return responses;
    ready_sequence_=cursor;
    if (fresh_ready_deferred_) return responses; // another Ready for the same pending body
    const auto dead=phase_==Phase::respawn_lobby ? garden_.player() : std::nullopt;
    if (phase_==Phase::respawn_lobby && (!dead || dead->alive)) return {};
    if (next) garden_.start_selected(connection_,*next);
    projected_world_=&garden_.world();
    if (dead) {
      if (!garden_.queue_respawn(connection_,dead->life)) return {};
      respawn_queued_tick_=garden_.world().tick();
      phase_=Phase::respawn_pending;
      return responses;
    }
    if (schedule_fresh_ready_ && !continued_ && phase_==Phase::lobby &&
        garden_.queue_scheduled_fresh_ready(connection_)) {
      fresh_ready_deferred_=true;
      return responses;
    }
    auto packets=activate_home_ready(garden_.join(connection_));
    for (auto& p:packets) responses.push_back(std::move(p));
    return responses;
  }
  Frames activate_home_ready(const world::WorldEntityView& actor) {
    phase_=Phase::active;
    continued_=true;
    death_published_=!actor.alive;
    destination_tick_=++tick_;
    return publish(actor,true);
  }
  void update_preferences(const SettingsPreferences& value) {
    if (preferences_==value) return;
    if (save_settings_) save_settings_(value);
    preferences_=value;
  }
  void clock(WorldProjection& out) const {
    if (!fixed_clock_updates_ || !garden_.home_map_mask()) return;
    using namespace std::chrono;
    out.world_clock(fixture_view,
      static_cast<double>(duration_cast<seconds>(system_clock::now().time_since_epoch()).count()),
      duration<double,std::milli>(steady_clock::now().time_since_epoch()).count());
  }
  Codec::Bytes profile_packet() {
    FreshProfile profile{public_id_,needs_nickname_ ? std::string_view{} : std::string_view{nickname_}};
    if (choose_name_) {
      // cf6185d2 checks level >= 11 on the unnamed title only. Supply
      // eligibility in that projection, never to WorldInstance or storage.
      // Reissue the real level immediately on confirmation, before Ready.
      auto level=garden_.profile_level();
      if (needs_nickname_) level=std::max(level,11u);
      profile.experience=core::level_experience_thresholds.at(level-1);
    }
    const auto& selected=garden_.profile_talents();
    if (!selected.empty() || !projected_talents_.empty())
      profile.talents=app::candidate::cf6185d2::talent_bits(selected);
    profile.inventory=journal_->progress.inventory;
    profile.mob_defeats=journal_->progress.mob_defeats;
    profile.owner_bonus_tp=static_cast<std::uint16_t>(
        app::candidate::cf6185d2::owner_bonus_tp(garden_.profile_level(),full_owner_unlock_,garden_.shared_world()->max_level_tp));
    if (owner_gallery_unlocked_) profile.gallery_unlock_masks=app::candidate::cf6185d2::owner_gallery_masks;
    if (fixed_clock_updates_) profile.visited_main_maps=garden_.home_map_mask();
    return codec_.encode_server(fresh_guest_profile_packet(1,profile_sequence_,profile));
  }
  Frames publish(const world::WorldEntityView& actor,bool spawn) {
    Frames packets;
    if (journal_->dirty || garden_.profile_talents()!=projected_talents_) {
      ++profile_sequence_;
      packets.push_back(profile_packet());
      journal_->dirty=false;
    }
    packets.push_back(project(actor,spawn));
    for (unsigned i=0;i<4 && !inbox_.empty();++i) {
      const auto [text,color]=std::move(inbox_.front());
      inbox_.pop_front();
      packets.push_back(codec_.encode_server(reliable_packet(1,++profile_sequence_,native_notice_command,
          Writer{}.cstring(text).u8(static_cast<std::uint8_t>(color>>16))
            .u8(static_cast<std::uint8_t>(color>>8)).u8(static_cast<std::uint8_t>(color)).bytes)));
    }
    return packets;
  }
  // CF packs its two native rows using the *current* unlocked width.
  // Simulation/save storage instead always uses a stride of ten.
  static std::optional<std::size_t> storage_slot(std::size_t native,std::size_t slots) {
    if (!slots || slots>world::active_loadout_slots || native>=2*slots) return {};
    return native<slots ? native : world::active_loadout_slots+(native-slots);
  }
  static world::Loadout native_loadout(const world::Loadout& stored,std::size_t slots) {
    world::Loadout native{};
    for (std::size_t i=0;i<native.size();++i)
      if (const auto slot=storage_slot(i,slots)) native[i]=stored[*slot];
    return native;
  }
  bool select_equipment(const CandidatePresetSelection& request, const EquipmentPresets& gear,
                        TalentPresetSettings& talents) {
    const auto actor=garden_.persistent_snapshot();
    auto& map=garden_.world();
    if (!actor || actor->connection!=connection_ || phase_!=Phase::active ||
        death_published_ || !map.catalog()) return false;
    const auto& saved=gear.saved[request.index];
    const auto current=talents.active.value_or(0), selected=saved ? saved->talent : current;
    const auto& actual=garden_.profile_talents();
    const auto current_bits=app::candidate::cf6185d2::talent_bits(actual);
    const auto wanted=selected==current ? current_bits : talents.saved[selected].value_or(CandidateTalentBits{});
    if (request.linked_tree ? *request.linked_tree!=wanted : wanted!=current_bits) return false;
    auto validated=app::candidate::cf6185d2::validated_talent_bits(
        wanted,garden_.profile_level(),full_owner_unlock_,garden_.shared_world()->max_level_tp);
    if (!validated) return false;
    const auto slots=core::talent_effects(*validated).slots;
    const auto old_slots=map.talent_stats(actor->account).slots;
    const auto old=pending_loadout_.value_or(actor->loadout);
    world::Loadout next{};
    for (std::size_t i=0;i<request.items.size();++i) {
      const auto& item=request.items[i];
      if (!item.type) continue;
      const auto slot=storage_slot(i,slots);
      if (!slot) return false;
      const auto kind=app::candidate::cf6185d2::preview_petal_from_client(item.type,item.rarity);
      const auto rank=world::rarity_from_client(item.rarity);
      if (!kind || !rank) return false;
      const auto* definition=map.catalog()->find_petal(*kind);
      if (!definition || !definition->rarities[*rank]) return false;
      const world::LoadoutPetal wearable{*kind,*rank};
      next[*slot]=wearable;
      if (std::count(next.begin(),next.end(),wearable)>
          journal_->progress.inventory.at(Progress::index(*kind,*rank))) return false;
    }
    for (std::size_t i=0;i<old_slots;++i)
      if (old[i].kind==world::Petal::corruption && (old[i]!=next[i] || *validated!=actual)) return false;
    if (*validated!=actual)
      for (std::size_t i=0;i<slots;++i) if (next[i].kind==world::Petal::corruption) return false;
    if (selected!=current) {
      talents.saved[current]=current_bits;
      talents.active=selected;
      pending_talents_=*validated;
    }
    pending_equipment_page_=AppliedEquipmentPage{request.index,next,std::move(*validated)};
    pending_loadout_=next;
    return true;
  }

  void swap_equipment(const CandidateSwapObservation& request) {
    const auto actor=garden_.persistent_snapshot();
    if (!actor || actor->connection!=connection_) return;
    const auto slots=pending_talents_ ? core::talent_effects(*pending_talents_).slots :
                                      garden_.world().talent_stats(actor->account).slots;
    const auto& a=request.first;
    const auto& b=request.second;
    const auto first=storage_slot(a.slot,slots),second=storage_slot(b.slot,slots);
    if (!first || !second || first==second) return;
    auto next=pending_loadout_.value_or(actor->loadout);
    const auto matches=[](const auto& wanted,const auto& current) {
      return wanted.type==world::client_petal(current.kind) &&
             wanted.rarity==world::client_rarity(current.rarity);
    };
    if ((*first<slots && next[*first].kind==world::Petal::corruption) ||
        (*second<slots && next[*second].kind==world::Petal::corruption)) return;
    if (!matches(a,next[*first]) || !matches(b,next[*second]) || next[*first]==next[*second]) return;
    // This only permutes already owned copies; neither slot can be lost
    // or published before the other is updated.
    std::swap(next[*first],next[*second]);
    pending_loadout_=next;
  }
  void unequip(const CandidateEquipObservation& request) {
    const auto actor=garden_.persistent_snapshot();
    if (!actor || actor->connection!=connection_) return;
    const auto slots=pending_talents_ ? core::talent_effects(*pending_talents_).slots :
                                      garden_.world().talent_stats(actor->account).slots;
    const auto slot=storage_slot(request.slot,slots);
    if (!slot) return;
    auto next=pending_loadout_.value_or(actor->loadout);
    const auto& original=next[*slot];
    if (*slot<slots && original.kind==world::Petal::corruption) return;
    if (request.type!=world::client_petal(original.kind) ||
        request.rarity!=world::client_rarity(original.rarity)) return;
    next[*slot]={};
    pending_loadout_=next;
  }
  void equip(const CandidateEquipObservation& request,const CandidateEquipObservation* source) {
    const auto actor=garden_.persistent_snapshot();
    auto& map=garden_.world();
    if (!actor || actor->connection!=connection_) return;
    const auto slots=pending_talents_ ? core::talent_effects(*pending_talents_).slots :
                                      map.talent_stats(actor->account).slots;
    const auto slot=storage_slot(request.slot,slots);
    if (!slot) return;
    const auto kind=app::candidate::cf6185d2::preview_petal_from_client(request.type,request.rarity);
    const auto rank=world::rarity_from_client(request.rarity);
    if (!kind || !rank) return;
    const auto* definition=map.catalog()->find_petal(*kind);
    if (!definition || !definition->rarities[*rank]) return;
    const world::LoadoutPetal item{*kind,*rank};
    auto next=pending_loadout_.value_or(actor->loadout);
    const auto& original=next[*slot];
    if (*slot<slots && original.kind==world::Petal::corruption) return;
    // Native drag onto an occupied slot sends 61(old) + 36(new). Check
    // both descriptors against the same state and never expose a gap.
    if (source ? (source->type!=world::client_petal(original.kind) ||
                  source->rarity!=world::client_rarity(original.rarity)) :
                 original.kind!=world::Petal::none) return;
    if (original==item) return;
    next[*slot]=item;
    const auto owned=journal_->progress.inventory.at(Progress::index(*kind,*rank));
    if (std::count(next.begin(),next.end(),item)>owned) return;
    pending_loadout_=next;
  }
  std::uint32_t player_handle() const {
    return core::WireHandle::from_parts(1,player_generation_).value();
  }
  [[nodiscard]] std::optional<world::TransferPlayer> current_saved_actor() const {
    return save_ ? garden_.persistent_snapshot() : std::nullopt;
  }
  core::EntityId nearest_dummy(const world::WorldEntityView& actor) const {
    if (!actor.alive || garden_.world().map().map_id()!="jungle") return {};
    core::EntityId id;
    double nearest=201;
    for (const auto& other:garden_.world().entities_in_interest(actor.position,650)) {
      if (other.map_object!=world::MapObjectKind::target_dummy || !other.alive ||
          !interest_.handle(other.id)) continue;
      const auto edge=std::max(0.,(actor.position-other.position).length()-
                                   actor.collision_radius-other.collision_radius);
      if (edge<=200 && (edge<nearest || (edge==nearest && other.id<id))) {
        nearest=edge;
        id=other.id;
      }
    }
    return id;
  }

  void configure_dummy(const CandidateDummyObservation& edit) {
    const auto actor=garden_.player();
    if (!actor) return;
    auto* target=garden_.world().profile(nearest_dummy(*actor));
    if (!target) return;
    auto settings=target->training_controls.value_or(world::EntityProfile::TrainingDummyControls{});
    if (edit.attack) settings.attack=*edit.attack;
    if (edit.body) settings.body=*edit.body;
    const auto tier=world::client_rarity(target->rarity);
    if (edit.damage) {
      settings.base_damage=*edit.damage;
      target->damage=settings.base_damage*std::pow(3.,std::min(8u,tier));
    }
    if (edit.armor) {
      settings.base_armor=*edit.armor;
      target->armor=settings.base_armor*world::target_dummy_armor.at(tier);
    }
    target->training_controls=settings;
  }

  struct NativeSlot {
    std::uint32_t handle{};
    std::uint8_t health{};
    std::uint16_t recharge{};
    bool disabled{};
    std::optional<std::uint32_t> counter;
    bool operator==(const NativeSlot&) const = default;
  };
  void clear_native_slots(WorldProjection& out) {
    for (auto& previous:native_slots_) {
      if (previous.handle) out.erase(previous.handle);
      previous={};
    }
  }
  void append_native_slots(WorldProjection& out,const world::WorldInstance& current,
                           const world::WorldEntityView& actor,const world::Loadout* worn) {
    if (!actor.alive) {
      clear_native_slots(out);
      return;
    }
    const auto count=current.talent_stats(actor.owner).slots;
    const auto status=current.petal_slot_status(actor.life);
    for (std::size_t slot=0;slot<status.size();++slot) {
      auto& previous=native_slots_[slot];
      if (!worn || slot>=count || (*worn)[slot].kind==world::Petal::none) {
        if (previous.handle) out.erase(previous.handle);
        previous={};
        continue;
      }
      auto handle=previous.handle;
      if (!handle) {
        auto& generation=native_slot_generation_[slot];
        // Fixed slots 4..13 are disjoint from player/view/region and interest
        // handles. Reuse the index only with a new generation after deletion.
        if (generation==core::WireHandle::max_generation) continue;
        handle=core::WireHandle::from_parts(static_cast<std::uint32_t>(slot+4),++generation).value();
      }
      const auto& state=status[slot];
      const NativeSlot value{
        handle,
        static_cast<std::uint8_t>(std::clamp(std::lround(state.health_fraction*255),1L,255L)),
        static_cast<std::uint16_t>(std::clamp(state.recharge_progress,0.,1.)*65535),
        state.disabled,state.counter,
      };
      if (value==previous) continue;
      out.active_petal_slot(handle,static_cast<std::uint8_t>(slot),value.health,value.recharge,
                            value.disabled,value.counter);
      previous=value;
    }
  }

  void clear_death_source(WorldProjection& out) {
    if (!projected_death_source_) return;
    out.death_source(fixture_view,{});
    projected_death_source_.reset();
  }

  Codec::Bytes project(const world::WorldEntityView& actor,bool spawn) {
    // Bound disk syncs to 4 Hz, plus the first Ready and a committed map
    // transition. The snapshot always reflects the server, never coordinates
    // submitted by a browser. Live combat/death durability is not asserted.
    const auto snapshot=garden_.persistent_snapshot();
    const auto& current=garden_.world();
    const auto slots=current.talent_stats(actor.owner).slots;
    const auto packed=snapshot ? std::optional{native_loadout(snapshot->loadout,slots)} : std::nullopt;
    const bool changed=packed && projected_loadout_!=packed;
    const auto& selected=garden_.profile_talents();
    const bool talent_change=selected!=projected_talents_;
    if (save_ && snapshot && (spawn || changed || talent_change || tick_%5==0 || projected_world_!=&garden_.world()))
      save_(garden_.world(),*snapshot);
    if (!fixed_clock_updates_)
      return codec_.encode_server(authority_projection(actor,tick_,latest_accepted_,spawn,
          authoritative_view_zoom(garden_.world(),actor)));
    WorldProjection out(1,tick_,latest_accepted_);
    const auto handle=[&](unsigned slot) {
      return core::WireHandle::from_parts(slot,scene_generation_).value();
    };
    if (spawn && actor.alive && death_published_) {
      if (phase_==Phase::active) {
        // Continue normally removes these. A rescue can precede it.
        interest_.clear(out);
        clear_native_slots(out);
        out.erase(player_handle());
      } else if (phase_==Phase::respawn_lobby && home_choice_) {
        const auto* preview=garden_.home_map(*home_choice_);
        if (preview && preview->map_id()!=current.map().map_id()) {
          out.erase(handle(3));
          ++scene_generation_;
          out.region(handle(3),current.map().map_id(),current.map().region_seed());
        }
      }
      ++player_generation_;
    }
    if (projected_world_!=&current) {
      camera_tick_=tick_;
      camera_shift_={previous_position_.x-actor.position.x,previous_position_.y-actor.position.y};
      interest_.clear(out);
      clear_native_slots(out);
      out.erase(player_handle()).erase(handle(3));
      ++player_generation_;
      ++scene_generation_;
      out.region(handle(3),current.map().map_id(),current.map().region_seed());
      projected_world_=&current;
      destination_tick_=tick_;
      spawn=true;
    }
    previous_position_=actor.position;
    const auto player=player_handle();
    const auto region=handle(3);
    const auto applied_page=pending_equipment_page_ && snapshot &&
        snapshot->loadout==pending_equipment_page_->items && snapshot->talents==pending_equipment_page_->tree;
    if (applied_page) {
      equipment_presets_.active=pending_equipment_page_->index;
      pending_equipment_page_.reset();
      if (save_equipment_presets_) save_equipment_presets_(equipment_presets_);
    }
    if (spawn) out.entity(player,region,actor);
    else if (!actor.alive) out.status(player,actor);
    else out.move(player,actor).status(player,actor);
    if (actor.alive) {
      clear_death_source(out);
    } else if (const auto* profile=current.profile(actor.id);
               profile && profile->killer_mob!=projected_death_source_) {
      out.death_source(fixture_view,profile->killer_mob);
      projected_death_source_=profile->killer_mob;
    }
    if (spawn) garden_.bind_journal(journal_);
    if ((spawn || applied_page) && equipment_presets_.active)
      out.equipment_page(player,*equipment_presets_.active);
    if (talent_change || (spawn && !selected.empty())) {
      out.talents(player,app::candidate::cf6185d2::talent_bits(selected));
      projected_talents_=selected;
    }
    // Field 14 and the orbiting entities must come from the same applied
    // simulation tick, never from a pending drag or an inventory fixture.
    if (packed && (spawn || changed)) {
      const auto& worn=*packed;
      for (std::size_t i=0;i<worn.size();++i) {
        if (spawn ? worn[i].kind==world::Petal::none :
            projected_loadout_ && worn[i]==(*projected_loadout_)[i]) continue;
        out.equipped(player,i,world::client_petal(worn[i].kind),
                     static_cast<std::uint8_t>(world::client_rarity(worn[i].rarity)));
      }
      projected_loadout_=worn;
    }
    append_native_slots(out,current,actor,snapshot ? &snapshot->loadout : nullptr);
    interest_.append(out,current,actor,region,player,static_cast<bool>(relay_chat_));
    clock(out);
    const auto* dummy=current.profile(nearest_dummy(actor));
    const auto settings=dummy ? std::optional(dummy->training_controls.value_or(
                     world::EntityProfile::TrainingDummyControls{})) : std::nullopt;
    return codec_.encode_server(out.view(fixture_view,player,actor.position,authoritative_view_zoom(current,actor),
                                        false,settings).packet());
  }
  enum class Phase{profile,empty,lobby,active,respawn_lobby,respawn_pending};
  candidate_test::GardenAuthority& garden_;
  const bool fixed_clock_updates_;
  AdmitGuest admit_;
  SaveActor save_;
  ChooseName choose_name_;
  SaveActor save_death_;
  bool remote_settings_{};
  SaveSettings save_settings_;
  SaveTalentPresets save_talent_presets_;
  SaveEquipmentPresets save_equipment_presets_;
  EquipmentPresets equipment_presets_{};
  struct AppliedEquipmentPage {
    std::uint8_t index;
    world::Loadout items;
    core::TalentSet tree;
  };
  std::optional<AppliedEquipmentPage> pending_equipment_page_;
  TalentPresetSettings talent_presets_{};
  SettingsPreferences preferences_{};

  bool needs_nickname_{},full_owner_unlock_{},owner_gallery_unlocked_{};
  GardenInterest interest_;
  RelayChat relay_chat_;
  std::deque<std::pair<std::string,std::uint32_t>> inbox_;
  std::chrono::steady_clock::time_point last_chat_{};
  std::array<NativeSlot,world::active_loadout_slots> native_slots_{};
  std::array<std::uint32_t,world::active_loadout_slots> native_slot_generation_{};
  std::shared_ptr<Journal> journal_{std::make_shared<Journal>()};
  core::TalentSet projected_talents_;
  std::optional<core::TalentSet> pending_talents_;
  std::optional<world::Loadout> projected_loadout_,pending_loadout_;
  std::string public_id_,nickname_;
  std::uint32_t profile_sequence_{};
  core::ConnectionId connection_;
  bool continued_{};
  bool death_published_{};
  std::optional<std::pair<world::Mob,world::Rarity>> projected_death_source_;
  bool dead_controls_pending_{};
  bool reordered_open_{};
  std::optional<unsigned> home_choice_;
  bool schedule_fresh_ready_{};
  bool fresh_ready_deferred_{};
  Phase phase_{Phase::profile};
  Codec codec_;
  std::uint32_t tick_{};
  std::uint32_t ready_sequence_{};
  std::uint64_t respawn_queued_tick_{};
  std::uint32_t scene_generation_{1};
  std::uint32_t player_generation_{1};
  std::uint32_t destination_tick_{};
  std::uint32_t camera_tick_{};
  TransferCameraShift camera_shift_{};
  core::Vec2 previous_position_{};
  const world::WorldInstance* projected_world_{};
  std::uint32_t latest_accepted_{};
};

}  // namespace florr::candidate_test
