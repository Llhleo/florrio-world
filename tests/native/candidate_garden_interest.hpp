#pragma once

#include "candidate_garden_authority.hpp"
#include "app/candidate/cf6185d2_projection.hpp"
#include "wire/candidate/cf6185d2_scene.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace florr::candidate_test {

// Fixture-only vicinity publication for a single observed Garden player. The
// authoritative world owns the entity. Native handles are per connection.
class GardenInterest {
 public:
  void append(wire::candidate::cf6185d2::WorldProjection& out,
              const world::WorldInstance& world,const world::WorldEntityView& viewer,
              std::uint32_t region=wire::candidate::cf6185d2::fixture_region,
              std::uint32_t viewer_handle=wire::candidate::cf6185d2::fixture_player) {
    using enum world::EntityKind;
    auto visible=world.entities_in_interest(viewer.position,1200);
    std::sort(visible.begin(),visible.end(),[&](const auto& a,const auto& b){
      const auto da=(a.position-viewer.position).squared_length();
      const auto db=(b.position-viewer.position).squared_length();
      return da==db ? a.id<b.id : da<db;
    });

    std::set<core::EntityId> now;
    for (const auto& actor:visible) {
      if (now.size()>=96) break;
      if (!actor.id.valid() || !actor.alive || actor.kind==world::EntityKind::player ||
          actor.map_object!=world::MapObjectKind::none || actor.segmented ||
          actor.projectile_attached || !actor.position.finite() || !(actor.radius>0)) continue;
      if (actor.kind!=petal && actor.kind!=mob && actor.kind!=drop && actor.kind!=projectile) continue;
      const auto native=actor.native_projectile_type;
      // Detached threats can use a native stinger/seed descriptor instead
      // of a petal ID. Unrecognized kinds still stay outside the snapshot.
      if (actor.kind==projectile && native && native!=1 && native!=2 && native!=3 &&
          native!=5 && native!=6 && native!=7 && native!=8) continue;
      if (!(actor.kind==projectile && native) &&
          !world::client_entity_type(actor.kind,actor.petal,actor.mob,actor.map_object)) continue;
      const auto previous=handles_.find(actor.id);
      if (previous!=handles_.end()) {
        out.move(previous->second,actor).status(previous->second,actor);
      } else {
        if (next_slot_>core::WireHandle::slot_mask) continue;
        const auto slot=core::WireHandle::from_parts(next_slot_,1).value();
        const auto owner=actor.owner_life.valid() && actor.owner_life==viewer.life ? viewer_handle : 0;
        out.entity(slot,region,actor,owner);
        ++next_slot_;
        handles_.emplace(actor.id,slot);
      }
      now.insert(actor.id);
    }
    for (auto it=handles_.cbegin();it!=handles_.cend();) {
      if (now.contains(it->first)) {++it; continue;}
      out.erase(it->second);
      it=handles_.erase(it);
    }
  }

  void clear(wire::candidate::cf6185d2::WorldProjection& out) {
    for (const auto& entry:handles_) out.erase(entry.second);
    handles_.clear();
    // Do not recycle slots within the same open socket.
  }

  [[nodiscard]] std::optional<std::uint32_t> handle(core::EntityId id) const {
    const auto it=handles_.find(id);
    return it==handles_.end()?std::nullopt:std::optional(it->second);
  }

 private:
  std::map<core::EntityId,std::uint32_t> handles_;
  std::uint32_t next_slot_{16};
};

}  // namespace florr::candidate_test
