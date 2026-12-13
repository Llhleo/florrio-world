#include "world/world_instance.hpp"

#include "world/combat_math.hpp"
#include "world/rarity_radius.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace florr::world {
namespace {
bool solid(const EntityProfile& value) {
  return value.kind == EntityKind::player ||
         (value.kind == EntityKind::mob && value.mob != Mob::fire_ant_burrow);
}
bool blocks_body_overlap(const EntityProfile& value) {
  return solid(value) && value.mob != Mob::ant_hole;
}
}  // namespace

bool WorldInstance::mob_underground(core::EntityId entity) const {
  const auto brain = mob_brains_.find(entity);
  if (brain != mob_brains_.end()) return brain->second.underground;
  const auto* value = profile(entity);
  return value && value->mob == Mob::worm;
}

core::QuadTree* WorldInstance::prepare_mob_placement(MobPlacementIndex* placement) {
  if (!placement) {
    return nullptr;
  }
  if (!placement->ready) {
    entity_index_.clear();
    store_.for_each([&](const sim::Body& body) {
      if (const auto* value = profile(body.id);
          body.alive && value && blocks_body_overlap(*value)) {
        entity_index_.insert(body.id.slot, core::aabb_around(body.position, value->radius));
      }
    });
    placement->ready = true;
  }
  return &entity_index_;
}

bool WorldInstance::position_available(core::Vec2 position, double radius, core::EntityId ignore,
                                       const core::QuadTree* index, bool underground_worm) const {
  if (!map_->reachable(position, radius) || map_->mob_blocked(position, radius)) {
    return false;
  }
  const auto overlaps_body = [&](const sim::Body& body) {
    if (body.id == ignore || !body.alive) {
      return false;
    }
    const auto* other = profile(body.id);
    return other && blocks_body_overlap(*other) && mob_underground(body.id) == underground_worm &&
           (!underground_worm || other->mob == Mob::worm) &&
           core::overlaps(position, radius + 0.01, body.position, other->radius);
  };
  if (index) {
    return !index->any(core::aabb_around(position, radius + 0.01), [&](std::size_t slot) {
      const auto* body = store_.find_slot(slot);
      return body && overlaps_body(*body);
    });
  }
  bool available = true;
  store_.for_each([&](const sim::Body& body) { available = available && !overlaps_body(body); });
  return available;
}

// Birth-only buffer measured from the actual body edges, not from two centres.
// Worms use a different collision layer; this independent rule still covers them.
// Disconnected actors retain their usual solid body but not an extra exclusion ring.
bool WorldInstance::clear_of_players_for_birth(core::Vec2 position, double radius) const {
  constexpr double clear_gap = 200;
  for (const auto& [account, player] : players_.records()) {
    (void)account;
    if (!player.controller.valid() || player.phase != sim::PlayerPhase::alive) continue;
    const auto* body = store_.find(player.body);
    if (!body || !body->alive) continue;
    const auto* flower = profile(player.body);
    const double clearance = radius + (flower ? flower->radius : player_radius) + clear_gap;
    if ((body->position - position).squared_length() < clearance * clearance) return false;
  }
  return true;
}

std::optional<core::Vec2> WorldInstance::free_near(core::Vec2 position, double radius,
                                                   core::EntityId ignore,
                                                   const core::QuadTree* index,
                                                   bool underground_worm,
                                                   double minimum_search_distance,
                                                   BirthPolicy policy) const {
  if (!position.finite() || !(radius > 0) || !std::isfinite(radius)) {
    return {};
  }
  const auto available = [&](core::Vec2 candidate) {
    return (policy != BirthPolicy::natural || clear_of_players_for_birth(candidate, radius)) &&
           position_available(candidate, radius, ignore, index, underground_worm);
  };
  if (available(position)) {
    return position;
  }
  const auto& bounds = map_->bounds();
  const double clearance = std::max(player_radius, radius);
  if (bounds.max_x - bounds.min_x < clearance * 2 || bounds.max_y - bounds.min_y < clearance * 2) {
    return {};
  }
  position.x = std::clamp(position.x, bounds.min_x + clearance, bounds.max_x - clearance);
  position.y = std::clamp(position.y, bounds.min_y + clearance, bounds.max_y - clearance);
  constexpr unsigned local_rings = 16;
  const unsigned rings = minimum_search_distance > 0 ? 2 * local_rings : local_rings;
  const double extended_step =
      std::max(clearance, (minimum_search_distance - clearance * local_rings) / local_rings);
  for (unsigned ring = 0; ring <= rings; ++ring) {
    const double distance = ring <= local_rings ? clearance * ring :
        clearance * local_rings + extended_step * (ring - local_rings);
    const unsigned count = ring == 0 ? 1 : 16 * ring;
    for (unsigned sample = 0; sample < count; ++sample) {
      const double angle = tau * sample / count;
      const auto candidate =
          position + core::Vec2{std::cos(angle), std::sin(angle)} * distance;
      if (available(candidate)) {
        return candidate;
      }
    }
  }
  return {};
}

core::EntityId WorldInstance::spawn_mob_near(Mob kind, Rarity rarity, core::Vec2 position,
                                            double radius_scale, core::QuadTree* index) {
  const auto& definition = mob_definition(kind);
  if (!definition.rarities[rarity] || store_.size() >= maximum_entities) {
    return {};
  }
  // Sample once: the collision clearance and the resulting body's radius must
  // describe the same Rock or summoned unit.
  const double radius = sample_mob_radius(kind, rarity, radius_scale);
  const auto point = free_near(position, radius, {}, index, kind == Mob::worm);
  return point ? spawn_mob_with_radius(kind, rarity, *point, radius, index) : core::EntityId{};
}

void WorldInstance::resolve_body_collisions(double dt) {
  // Positions give average travel, while impacts exchange retained velocity.
  // Invert the same .992/ms, 125ms kernel used by update_knockback. Sewers
  // contact tails support this conversion for the steering component too.
  const double exponent = std::log(.992) * dt * 1000;
  const double retained_per_travel = std::exp(exponent) / (.125 * -std::expm1(exponent));
  // Repair external attachment/teleport writes independently of contact response.
  std::vector<core::EntityId> misplaced;
  for (auto& [id, value] : profiles_) {
    if (!solid(value) || (value.mob == Mob::garbage && value.projectile_attached)) continue;
    const auto* body = store_.find(id);
    if (!body || !body->alive) continue;
    if (value.reachable_radius == value.radius && value.reachable_position == body->position) {
      continue;  // The terrain did not change under this stationary body.
    }
    if (!map_->reachable(body->position, value.radius)) {
      misplaced.push_back(id);
    } else {
      value.reachable_position = body->position;
      value.reachable_radius = value.radius;
    }
  }
  // Only a repair needs an index of all solids, including bodies excluded
  // from the contact pass below.
  if (!misplaced.empty()) {
    entity_index_.clear();
    for (const auto& [id, value] : profiles_) {
      if (!solid(value)) {
        continue;
      }
      if (const auto* body = store_.find(id); body && body->alive) {
        entity_index_.insert(id.slot, core::aabb_around(body->position, value.radius));
      }
    }
  }
  std::optional<core::QuadTree> terrain_only;
  for (const auto id : misplaced) {
    auto* body = store_.find(id);
    auto* value = profile(id);
    if (!body || !value) continue;
    const bool underground = mob_underground(id);
    auto point = free_near(body->position, value->radius, id, &entity_index_, underground);
    const bool crowded_landing = !point;
    if (!point && value->reachable_radius >= 0 &&
        map_->reachable(value->reachable_position, value->radius) &&
        !map_->mob_blocked(value->reachable_position, value->radius)) {
      point = value->reachable_position;
    }
    if (!point) {
      // No vacant disc: keep terrain/shortcut clearance, then let ordinary
      // body contacts separate the overlap. Placement failure isn't a death.
      if (!terrain_only) terrain_only.emplace(map_->bounds());
      point = free_near(body->position, value->radius, id, &*terrain_only, underground);
    }
    if (point) {
      value->knockback_displacement += *point - body->position;
      body->position = *point;
      value->reachable_position = *point;
      value->reachable_radius = value->radius;
      value->separating_crowded_landing = crowded_landing && value->radius < player_radius;
      entity_index_.update(id.slot, core::aabb_around(*point, value->radius));
    }
  }

  struct ContactBody {
    sim::Body* body;
    EntityProfile* profile;
    core::Vec2 velocity;
    bool dynamic;
    bool underground;
    bool allied_mob;
    bool separating_crowded_landing;
  };
  std::vector<ContactBody> bodies;
  std::vector<std::size_t> body_by_slot(
      profiles_.empty() ? 0 : static_cast<std::size_t>(profiles_.rbegin()->first.slot) + 1);
  bodies.reserve(store_.size());
  entity_index_.clear();
  auto brain = mob_brains_.cbegin();
  for (auto& [id, value] : profiles_) {
    // Glass still participates in swept damage contacts, but its shard passes
    // through bodies without receiving impulses or projecting out of them.
    if (value.kind == EntityKind::petal && value.petal == Petal::glass) continue;
    const bool body_solid = solid(value);
    if (!body_solid && !(value.kind == EntityKind::petal && (value.orbit || value.web_flight)) &&
        !(value.kind == EntityKind::projectile && value.lifetime > 0 &&
          !value.native_web && !value.projectile_attached)) continue;
    auto* body = store_.find(id);
    if (!body || !body->alive || value.health <= 0 || value.radius <= 0) {
      continue;
    }
    while (brain != mob_brains_.cend() && brain->first < id) {
      ++brain;
    }
    const auto* state =
        brain != mob_brains_.cend() && brain->first == id ? &brain->second : nullptr;
    if (state && state->hatch_time > 0 && state->hatch_time == elapsed_) {
      continue;
    }
    const bool underground = state ? state->underground : value.mob == Mob::worm;
    if (value.status.burrow_until > elapsed_ ||
        (underground && value.mob != Mob::worm) ||
        (value.kind == EntityKind::player && map_->shortcut(body->position))) continue;
    // Fixed bodies participate in contact response without receiving impulses.
    const bool fixed = (value.mob == Mob::garbage && value.projectile_attached) ||
        body_solid && (value.map_object != MapObjectKind::none || value.mob == Mob::ant_hole ||
                       value.mob == Mob::rock ||
                       value.mob == Mob::cactus || value.mob == Mob::sponge ||
                       (value.kind == EntityKind::mob && catalog_ &&
                        behavior(value.mob).mechanic("immovable", 0) != 0) ||
                       (value.mob == Mob::worm && !underground));
    const auto velocity = body_solid
        ? (body->position - value.previous_position - value.knockback_displacement) *
              retained_per_travel +
              value.knockback
        : value.kind == EntityKind::petal && !value.web_flight
            ? value.orbit_velocity * 1000 : value.velocity;
    body_by_slot[id.slot] = bodies.size() + 1;
    bodies.push_back({body, &value, velocity, !fixed, underground, is_allied_mob_body(value),
                      value.separating_crowded_landing});
    value.separating_crowded_landing = false;  // Renew only while contacts actually push it.
    entity_index_.insert(id.slot, core::aabb_around(body->position, value.radius));
  }

  // Freeze candidate lists before any correction in this contact pass.
  // Sort the retained slots so each pair is resolved once in ascending order.
  std::vector<std::size_t> pool, offsets{0};
  offsets.reserve(bodies.size() + 1);
  for (std::size_t first = 0; first < bodies.size(); ++first) {
    const auto& entry = bodies[first];
    const auto area = core::aabb_around(entry.body->position, entry.profile->radius);
    (void)entity_index_.any(area, [&](std::size_t slot) {
      const auto second = body_by_slot[slot];
      if (second > first + 1) {
        pool.push_back(second - 1);
      }
      return false;
    });
    std::sort(pool.begin() + static_cast<std::ptrdiff_t>(offsets.back()), pool.end());
    offsets.push_back(pool.size());
  }
  const auto maternal_egg = [&](const ContactBody& egg, const ContactBody& queen) {
    if (egg.profile->mob != Mob::ant_egg) {
      return false;
    }
    const auto brain = mob_brains_.find(egg.body->id);
    return brain != mob_brains_.end() && brain->second.summoner == queen.body->id;
  };
  const auto maternal_fly = [&](const ContactBody& fly, const ContactBody& garbage) {
    if (fly.profile->mob != Mob::fly || garbage.profile->mob != Mob::garbage) {
      return false;
    }
    const auto brain = mob_brains_.find(fly.body->id);
    return brain != mob_brains_.end() && brain->second.summoner == garbage.body->id;
  };
  const auto push = [&](ContactBody& entry, core::Vec2 displacement) {
    if (!entry.dynamic) return;
    auto& body = *entry.body;
    auto& value = *entry.profile;
    if (value.kind == EntityKind::mob) {
      // Keep crowded-recovery landings clear while the crowd separates. The
      // normal near-wall reachability check now uses each small mob's radius.
      const double clearance = entry.separating_crowded_landing
          ? std::max(player_radius, value.radius) : value.radius;
      body.position = map_->resolve_mob_move(body.position, displacement, clearance);
      if (entry.separating_crowded_landing) value.separating_crowded_landing = true;
    } else if (value.kind == EntityKind::player) {
      body.position = map_->resolve_move(body.position, displacement, value.radius);
    } else {
      body.position += displacement;
    }
  };
  const auto impulse = [](ContactBody& entry, core::Vec2 delta) {
    if (!entry.dynamic) return;
    entry.velocity += delta;
    auto& value = *entry.profile;
    if (solid(value)) value.knockback += delta;
    else if (value.kind == EntityKind::petal && !value.web_flight)
      value.orbit_velocity += delta / 1000;
    else value.velocity += delta;
  };
  const auto response_scale = [](const ContactBody& flower, const ContactBody& other) {
    // Reduced Leech-body response is stated by the wiki; 0.25 remains local.
    if (flower.profile->health_owner.valid() && other.profile->kind == EntityKind::player)
      return 0.25;
    return 1.0;
  };
  const auto flower_kick = [&](const ContactBody& flower, const ContactBody& other) {
    if (flower.profile->kind != EntityKind::player) return 0.0;
    // Sewers fits the base kick to 200 units/s and the exported Rubber +1.5
    // to an additive 1500 units/s, independently of the reflection term.
    double kick = 200;
    if (other.profile->kind == EntityKind::player ||
        flower.profile->status.undead(elapsed_) || petals_disabled(flower.body->life)) return kick;
    for (const auto& slot : petal_slots_) {
      // Rubber's collision bonus remains active during its reload.
      if (slot.owner_life != flower.body->life || slot.kind != Petal::rubber ||
          !petal_enabled(slot)) continue;
      if (const auto* rules = definition_for_rarity(slot.kind, slot.rarity)) {
        if (const auto attr = rules->attributes.find("flower_knockback");
            attr != rules->attributes.end()) kick += 1000 * attr->second;
      }
    }
    return kick;
  };
  for (std::size_t first = 0; first < bodies.size(); ++first) {
    auto& left = bodies[first];
    for (std::size_t cursor = offsets[first]; cursor < offsets[first + 1]; ++cursor) {
      auto& right = bodies[pool[cursor]];
      auto& a = *left.profile;
      auto& b = *right.profile;
      if (left.underground != right.underground || (!left.dynamic && !right.dynamic)) continue;
      if (a.owner.valid() && a.owner == b.owner) continue;
      // Friendly summons phase through allied and protected bodies. Two
      // ordinary flowers retain their existing non-damaging push.
      if (((left.allied_mob && (right.allied_mob || b.kind == EntityKind::player)) ||
           (right.allied_mob && a.kind == EntityKind::player)) &&
          !opposed(a.owner, b)) continue;
      // Native en_US/changelog.txt, February 6th 2025: Sandstorms phase
      // through non-flower entities while retaining their contact damage.
      if ((a.mob == Mob::sandstorm && b.kind != EntityKind::player) ||
          (b.mob == Mob::sandstorm && a.kind != EntityKind::player)) continue;
      // Garden-3 pins flower contacts to holeRadius + flowerRadius. Wild
      // mobs, including the hole's centre-spawned ants, share its allegiance
      // and can cross it; a summoned enemy mob still meets the solid rim.
      if ((a.mob == Mob::ant_hole || b.mob == Mob::ant_hole) &&
          a.kind == EntityKind::mob && b.kind == EntityKind::mob && a.owner == b.owner) continue;
      const auto family_a = a.health_owner.valid() ? a.health_owner : left.body->id;
      const auto family_b = b.health_owner.valid() ? b.health_owner : right.body->id;
      if (family_a == family_b) continue;
      // Effects use the same PvE target gates as the damage pass. Friendly
      // petals must not push another flower or interfere with healing flights.
      const auto hits = [this](const EntityProfile& effect, const EntityProfile& target) {
        if (solid(effect)) return false;
        if (effect.hostile) {
          return is_friendly_target_body(target) && target.kind != EntityKind::projectile;
        }
        return effect.owner.valid() &&
               (enemy_body(effect.owner, target) ||
                (is_friendly_target_body(target) && opposed(effect.owner, target)));
      };
      if ((!solid(a) || !solid(b)) && !hits(a, b) && !hits(b, a)) continue;
      if (a.projectile_source == right.body->id || b.projectile_source == left.body->id ||
          a.ignore == right.body->id || b.ignore == left.body->id) continue;
      // Player-owned Sandstorms phase through bodies. Their swept overlap
      // still trades damage with enemies in resolve_contacts; walls stay solid.
      if ((a.mob == Mob::sandstorm && a.owner.valid()) ||
          (b.mob == Mob::sandstorm && b.owner.valid())) continue;
      if ((a.mob == Mob::sandstorm && b.kind == EntityKind::petal) ||
          (b.mob == Mob::sandstorm && a.kind == EntityKind::petal)) continue;
      if (maternal_egg(left, right) || maternal_egg(right, left)) continue;

      // Recorded Flies cross their own living Garbage, while siblings and
      // unrelated Garbage still meet at the sum of their collision radii.
      if (maternal_fly(left, right) || maternal_fly(right, left)) continue;

      // Legacy admits contacts with binary32 arithmetic, then responds in f64.
      const float admission_x = static_cast<float>(right.body->position.x) -
                                static_cast<float>(left.body->position.x);
      const float admission_y = static_cast<float>(right.body->position.y) -
                                static_cast<float>(left.body->position.y);
      const float admission_reach = static_cast<float>(a.radius) + static_cast<float>(b.radius);
      if (admission_x * admission_x + admission_y * admission_y >=
          admission_reach * admission_reach) continue;
      const auto delta = right.body->position - left.body->position;
      const double squared = delta.squared_length();
      const double distance = std::sqrt(squared);
      const auto normal = distance >= 2.220446049250313e-16
                              ? delta / distance : core::Vec2{1, 0};
      const double reach = a.radius + b.radius;
      const double overlap = squared < reach * reach ? reach - distance : 0;
      const bool mass_path = left.dynamic && right.dynamic;
      // Radius-squared weighting is consistent with the recorded separation
      // and velocity-change samples (docs/recording/sewers-knockback.md).
      const double effective_a = a.radius * a.radius;
      const double effective_b = b.radius * b.radius;
      const double total = effective_a + effective_b;
      const double weight_a = effective_b / total;
      const double weight_b = effective_a / total;
      // A residual overlap is not an incoming impact. Reflecting a separating
      // pair pulls it back together and repeatedly amplifies Rubber's response
      // as other contacts in a crowd keep the bodies overlapping.
      const double normal_velocity = (left.velocity - right.velocity).dot(normal);
      const double incoming = distance > 0 ? std::max(0.0, normal_velocity) : 0;
      const double response_a = 2 * incoming * (mass_path ? weight_a : 1);
      const double response_b = 2 * incoming * (mass_path ? weight_b : 1);
      const double received_a = response_scale(left, right);
      const double received_b = response_scale(right, left);
      // Both impulses use the pair's velocities before either has been updated.
      // Current-client training targets project petals out without reflecting
      // their spring velocity (petal-attraction-motion recording). These map
      // objects do not exist in legacy's species set.
      const bool training_petal =
          (a.map_object == MapObjectKind::target_dummy && b.kind == EntityKind::petal) ||
          (b.map_object == MapObjectKind::target_dummy && a.kind == EntityKind::petal);
      if (!training_petal) {
        impulse(left, normal * (-response_a * received_a));
        impulse(right, normal * (response_b * received_b));
      }
      const auto before_a = left.body->position;
      const auto before_b = right.body->position;
      if (mass_path) {
        push(left, normal * (-overlap * weight_a));
        push(right, normal * (overlap * weight_b));
      } else {
        push(left, normal * -overlap);
        const auto residual = right.body->position - left.body->position;
        const double residual_distance = residual.length();
        if (residual_distance < reach) {
          push(right, core::normalized_or(residual, normal, 0) * (reach - residual_distance));
        }
      }
      // Resting/incoming flower contacts receive the base outward kick. A
      // separating residual overlap only needs the geometric correction.
      if (distance > 0 && normal_velocity >= 0) {
        impulse(left, normal * -flower_kick(left, right));
        impulse(right, normal * flower_kick(right, left));
      }
      if ((a.kind == EntityKind::player && b.kind == EntityKind::mob) ||
          (b.kind == EntityKind::player && a.kind == EntityKind::mob)) {
        const bool first_player = a.kind == EntityKind::player;
        const auto& flower = first_player ? left : right;
        const auto& mob = first_player ? right : left;
        const auto flower_before = first_player ? before_a : before_b;
        const auto mob_before = first_player ? before_b : before_a;
        record("knockback", flower.body->id, flower.body->life, flower.body->position,
               (flower.body->position - flower_before).length(), "mob-contact", mob.body->id);
        record("knockback", mob.body->id, mob.body->life, mob.body->position,
               (mob.body->position - mob_before).length(), "body-contact", flower.body->id,
               flower.profile->owner, flower.body->life);
      }
    }
  }
}

std::uint32_t WorldInstance::flower_appearance(core::LifeId life) const {
  // Frozen f874 -> f633 uses component 1 +12, independently of the loadout
  // descriptors. f633's factories identify these masks (e.g. 4 -> type 17,
  // 16 -> type 43, 16384 -> type 100). See combat-projection.md.
  const auto* player = players_.find_life(life);
  std::uint32_t flags = player && corrupted_.contains(player->account) ? 512u : 0u;
  if (petals_disabled(life)) return flags;
  for (const auto& slot : petal_slots_) {
    if (slot.owner_life != life || !petal_enabled(slot)) {
      continue;
    }
    switch (slot.kind) {
      case Petal::antennae:
        flags |= 4;
        break;
      case Petal::cutter:
        flags |= 8;
        break;
      case Petal::third_eye:
        flags |= 16;
        break;
      case Petal::magic_eye:
        flags |= 128;
        break;
      case Petal::disc:
        flags |= 256;
        break;
      case Petal::corruption:
        flags |= 512;
        break;
      case Petal::mecha_antennae:
        flags |= 16384;
        break;
      case Petal::bandage:
        flags |= 32768;
        break;
      case Petal::pharaoh_crown:
        flags |= 65536;
        break;
      case Petal::goggles:
        flags |= 131072;
        break;
      case Petal::champion_crown:
        flags |= 262144;
        break;
      default:
        break;
    }
  }
  return flags;
}

}  // namespace florr::world
