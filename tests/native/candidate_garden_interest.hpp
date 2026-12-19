#pragma once

#include "candidate_garden_authority.hpp"
#include "app/candidate/cf6185d2_projection.hpp"
#include "wire/candidate/cf6185d2_scene.hpp"

#include <algorithm>
#include <deque>
#include <map>
#include <set>

namespace florr::candidate_test {

// Fixture-only vicinity publication for a single observed Garden player. The
// authoritative world owns the entity. Native handles are per connection.
[[nodiscard]] inline float authoritative_view_zoom(
    const world::WorldInstance& world, const world::WorldEntityView& viewer) {
  return static_cast<float>(1 / (1 + world.player_stats(viewer.life).vision_delta));
}

class GardenInterest {
 public:
  using SegmentWalk = world::WorldInstance::InterestSegmentWalk;
  explicit GardenInterest(SegmentWalk segment_walk = SegmentWalk::compact_live_slots)
      : segment_walk_(segment_walk) {}

  void append(wire::candidate::cf6185d2::WorldProjection& out,
              const world::WorldInstance& world,const world::WorldEntityView& viewer,
              std::uint32_t region=wire::candidate::cf6185d2::fixture_region,
              std::uint32_t viewer_handle=wire::candidate::cf6185d2::fixture_player, bool multiplayer=false) {
    using enum world::EntityKind;
    // Never replay hits from a previous map, life or document. A health
    // change is transient feedback, not part of the persistable snapshot.
    const bool continuing=world_==&world && life_==viewer.life;
    const auto begin=continuing ? world.events_after(event_cursor_) : world.events().end();
    std::set<core::EntityId> terminal;
    for (auto i=begin;i!=world.events().end();++i) {
      if (i->type!="health-change" || i->value>=0 || i->health_after!=0) continue;
      const auto known=handles_.find(i->entity);
      if (known!=handles_.end() && known->second.kind==mob) terminal.insert(i->entity);
    }
    world_=&world;
    life_=viewer.life;
    event_cursor_=world.event_cursor();
    const double radius=1200 / authoritative_view_zoom(world,viewer);
    auto visible=world.entities_in_interest(viewer.position,radius,segment_walk_);
    std::sort(visible.begin(),visible.end(),[&](const auto& a,const auto& b){
      const auto da=(a.position-viewer.position).squared_length();
      const auto db=(b.position-viewer.position).squared_length();
      return da==db ? a.id<b.id : da<db;
    });

    // entities_in_interest includes offscreen ancestors. Publish those in
    // head-to-tail order even when a tail is closest to the player, without
    // exceeding the frame budget or referring to a stale handle.
    std::map<core::EntityId,const world::WorldEntityView*> segments;
    std::multimap<core::EntityId,const world::WorldEntityView*> stinger_tails;
    for (const auto& actor:visible) {
      if (actor.segmented) segments.emplace(actor.id,&actor);
      const auto native=actor.native_projectile_type;
      if (actor.kind==projectile && actor.projectile_attached && !actor.owner.valid() &&
          ((native==2 && world.combat_rules().calibrated_super_hornet_spin) ||
           (native==7 && world.combat_rules().calibrated_super_wasp_spin)) &&
          (actor.rarity==world::Rarity::super || actor.rarity==world::Rarity::ultra))
        stinger_tails.emplace(actor.projectile_source,&actor);
    }
    std::set<core::EntityId> now;
    constexpr std::size_t limit=96;
    const auto publish=[&](const auto& self,const world::WorldEntityView& actor,std::size_t depth,
                           std::uint32_t carrier=0) -> void {
      if (now.size()>=limit || depth>=limit || now.contains(actor.id)) return;
      if (!actor.id.valid() || !actor.alive || actor.id==viewer.id ||
          (!multiplayer && actor.kind==player) ||
          (multiplayer && actor.kind==drop && actor.owner_life.valid() && actor.owner_life!=viewer.life) ||
          (actor.map_object!=world::MapObjectKind::none &&
           actor.map_object!=world::MapObjectKind::target_dummy) ||
          (actor.projectile_attached != (carrier!=0)) ||
          !actor.position.finite() || !(actor.radius>0)) return;
      if (actor.kind!=player && actor.kind!=petal && actor.kind!=mob && actor.kind!=drop && actor.kind!=projectile) return;
      const auto native=actor.native_projectile_type;
      // Native threats use original stinger/seed descriptors. Only the
      // explicit calibrated mother/child path may carry an attachment link.
      if (actor.kind==projectile && native && native!=1 && native!=2 && native!=3 &&
          native!=5 && native!=6 && native!=7 && native!=8) return;
      if (actor.kind!=player && !(actor.kind==projectile && native) &&
          !world::client_entity_type(actor.kind,actor.petal,actor.mob,actor.map_object)) return;
      std::uint32_t leader=0;
      if (actor.segmented && actor.segment_leader.valid()) {
        const auto parent=segments.find(actor.segment_leader);
        if (parent==segments.end()) return;
        self(self,*parent->second,depth+1);
        if (now.size()>=limit || !now.contains(actor.segment_leader)) return;
        leader=handles_.at(actor.segment_leader).handle;
      }
      const auto previous=handles_.find(actor.id);
      if (previous!=handles_.end()) {
        if (previous->second.attached_mob_stinger && !carrier)
          out.release_mob_projectile(previous->second.handle);
        out.move(previous->second.handle,actor).status(previous->second.handle,actor,leader);
        previous->second.max_health=actor.max_health;
        previous->second.attached_mob_stinger=carrier!=0;
      } else {
        const auto slot=take_handle();
        if (!slot) return;
        std::uint32_t owner=actor.owner_life.valid() && actor.owner_life==viewer.life ? viewer_handle : 0;
        if (!owner && multiplayer && actor.owner_life.valid() && (actor.kind==petal || actor.kind==projectile))
          if (const auto* remote=world.players().find_life(actor.owner_life); remote && now.contains(remote->body))
            owner=handles_.at(remote->body).handle;
        out.entity(*slot,region,actor,carrier ? carrier : owner,leader);
        handles_.emplace(actor.id,TrackedEntity{*slot,actor.kind,actor.max_health,
            actor.map_object==world::MapObjectKind::target_dummy,carrier!=0});
      }
      now.insert(actor.id);
      // Only the current visible calibrated wild Super shooter may publish
      // its real native stingers, after publishing its own map generation.
      const auto stinger=world.combat_rules().calibrated_stinger_type(actor.mob,actor.rarity,actor.owner);
      if (actor.kind==mob && stinger && (actor.position-viewer.position).length()<=radius+actor.radius) {
        const auto [first,last]=stinger_tails.equal_range(actor.id);
        const auto owner=handles_.at(actor.id).handle;
        for (auto it=first;it!=last;++it)
          if (it->second->native_projectile_type==stinger) self(self,*it->second,depth+1,owner);
      }
    };
    if (multiplayer) for (const auto& actor:visible)
      if (actor.kind==player) publish(publish,actor,0);
    for (const auto& actor:visible) {
      if (now.size()>=limit) break;
      if (multiplayer && actor.kind==player) continue;
      publish(publish,actor,0);
    }
    for (auto it=handles_.begin();it!=handles_.end();) {
      if (now.contains(it->first)) {++it; continue;}
      auto& target=it->second;
      if (terminal.contains(it->first) && !target.retiring_until && !world.view(it->first)) {
        out.retire_combat_target(target.handle);
        // As in the working legacy hold, permit the original renderer to
        // paint even if it processes several snapshots before its next RAF.
        target.retiring_until=world.elapsed()+.4;
      }
      if (target.retiring_until > world.elapsed()+1e-9) { ++it; continue; }
      retire(out,it->second.handle);
      it=handles_.erase(it);
    }
    std::set<std::uint32_t> flashed;
    std::size_t emitted=0;
    for (auto event=begin;event!=world.events().end() && emitted<128;++event) {
      const bool heal=event->value>0 && (event->cause=="petal-heal" ||
          event->cause=="fang-heal" || event->cause=="lifesteal");
      if (event->type!="health-change" || (event->value>=0 && !heal)) continue;
      const auto known=handles_.find(event->entity);
      const bool own=event->entity==viewer.id;
      if (!own && (known==handles_.end() || known->second.kind!=mob)) continue;
      const auto handle=own ? viewer_handle : known->second.handle;
      const auto maximum=own ? viewer.max_health : known->second.max_health;
      if (event->value<0) {
        const auto amount=event->hit_damage>0 ? event->hit_damage : -event->value;
        if (!feedback_amount(amount)) continue;
        const std::uint8_t kind=event->damage_kind==world::DamageKind::poison ? 1 :
            event->damage_kind==world::DamageKind::lightning ? 2 : 0;
        // Each recipient's native dummy meter accumulates the numeric commands it
        // sees. Only report this viewer's own dummy hits; the flash remains shared.
        if (own || !known->second.training_dummy || event->owner==viewer.owner) {
          ++emitted;
          out.combat_number(handle,amount,kind);
        }
        if (maximum>0 && std::isfinite(maximum) && flashed.insert(handle).second)
          out.hit_flash(handle,amount,maximum);
      } else if (feedback_amount(event->value)) {
        ++emitted;
        out.combat_number(handle,event->value,3);
      }
    }
  }

  void clear(wire::candidate::cf6185d2::WorldProjection& out) {
    for (const auto& entry:handles_) retire(out,entry.second.handle);
    handles_.clear();
    world_=nullptr;
  }

  [[nodiscard]] std::optional<std::uint32_t> handle(core::EntityId id) const {
    const auto it=handles_.find(id);
    return it==handles_.end()?std::nullopt:std::optional(it->second.handle);
  }

 private:
  SegmentWalk segment_walk_;
  // Preserve the original numbering for the first 32,752 objects, then
  // use only explicitly erased slots, oldest first. Slots 1–15 are reserved.
  std::optional<std::uint32_t> take_handle() {
    if (next_slot_<=core::WireHandle::slot_mask)
      return core::WireHandle::from_parts(next_slot_++,1).value();
    if (released_.empty()) return std::nullopt;
    const auto next=released_.front();
    released_.pop_front();
    return next;
  }

  void retire(wire::candidate::cf6185d2::WorldProjection& out,std::uint32_t handle) {
    // Deletions precede all new entities on the wire, including map changes.
    // A fading or visible object never enters this queue. Never wrap a
    // generation to an old value even after a very long session.
    out.erase(handle);
    const core::WireHandle old(handle);
    if (old.generation()<core::WireHandle::max_generation)
      released_.push_back(core::WireHandle::from_parts(old.slot(),old.generation()+1).value());
  }

  static bool feedback_amount(double amount) {
    return amount>=std::numeric_limits<float>::min() && amount<=std::numeric_limits<float>::max();
  }
  struct TrackedEntity {
    std::uint32_t handle;
    world::EntityKind kind;
    double max_health;
    bool training_dummy{};
    bool attached_mob_stinger{};
    double retiring_until{};
  };
  std::map<core::EntityId,TrackedEntity> handles_;
  const world::WorldInstance* world_{};
  core::LifeId life_;
  std::uint64_t event_cursor_{};
  std::uint32_t next_slot_{16};
  std::deque<std::uint32_t> released_;
};

}  // namespace florr::candidate_test
