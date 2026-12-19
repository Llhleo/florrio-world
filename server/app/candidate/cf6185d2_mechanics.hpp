#pragma once

#include "world/world_instance.hpp"

#include <array>
#include <cstddef>

namespace florr::app::candidate::cf6185d2 {

enum class LocalContactGeometry {
  legacy_circle,
  diagram_preview,
};

// Used by the local candidate gateway and its conformance tests only. The
// coefficients are the observed client tooltip table, not a verified official
// damage formula or mitigation order. The old server does not opt in.
inline world::CombatRules local_mechanic_rules(
    world::CombatRules base,
    LocalContactGeometry contacts = LocalContactGeometry::legacy_circle) {
  using world::AttackType;
  using world::BodyType;
  constexpr std::array attacks{
      AttackType::normal, AttackType::poison, AttackType::lightning,
      AttackType::blunt, AttackType::pierce, AttackType::soft};
  constexpr std::array bodies{BodyType::normal, BodyType::armored, BodyType::tough, BodyType::soft};
  // Native tooltip order is independent of the private server's enum order.
  // Source: tools/candidate/combat-type-evidence.mjs verifies native binary32.
  constexpr float verified_tooltip[attacks.size()][bodies.size()]{
      {1.F, 1.F, 1.F, 1.F},
      {1.F, .7F, .7F, 1.3F},
      {1.F, 1.F, 1.F, 1.3F},
      {1.F, 1.3F, .7F, 1.F},
      {1.F, 1.F, 1.3F, .7F},
      {1.F, .5F, .7F, 1.3F},
  };
  for (std::size_t attack = 0; attack < attacks.size(); ++attack) {
    for (std::size_t body = 0; body < bodies.size(); ++body) {
      base.matchups.set(attacks[attack], bodies[body], verified_tooltip[attack][body]);
    }
  }
  // The experiment is an approximation from diagrams only. Callers must
  // select it separately from the verified tooltip matrix.
  base.experimental_petal_hitboxes = contacts == LocalContactGeometry::diagram_preview;
  base.typed_petal_projectiles = true;
  base.respawn_protection = 5;
  base.full_respawn_guard = true;
  base.bubble_controls = true;
  base.precise_magic_petals = true;
  base.continuous_heal_readiness = true;
  base.preserve_mounted_missile_health = true;
  base.modern_rock_fly_balance = true;
  base.second_chance_enable_warmup = true;
  base.native_missile_durability = true;
  base.calibrated_starfish_recovery = true;
  base.claw_contact_bonus = true;
  base.relic_wearer_healing = true;
  base.wild_beetle_undead = true;
  base.crown_bound_summons = true;
  base.blood_stinger_spawn_cost = true;
  base.calibrated_super_wasp_brood = true;
  base.calibrated_super_hornet_spin = true;
  base.calibrated_super_wasp_spin = true;
  return base;
}

}  // namespace florr::app::candidate::cf6185d2
