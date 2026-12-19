#include "world/world_instance.hpp"

#include "world/combat_math.hpp"
#include "world/drop_rolls.hpp"
#include "world/petal_hitboxes.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace florr::world {
namespace {

constexpr double poison_tick_floor = 1e-6;
constexpr double aggro_memory_seconds = 6;
constexpr double local_soil_speed_multiplier = 0.9;

CombatTypes primary_combat_types(const EntityProfile* entity) {
  if (!entity) return {};
  if (entity->map_object == MapObjectKind::target_dummy && entity->training_controls)
    return entity->training_controls->combat_types();
  if (entity->map_object != MapObjectKind::none) return {};
  if (entity->kind == EntityKind::mob) return catalog_combat_types(entity->mob, entity->rarity);
  if (entity->kind == EntityKind::petal)
    return catalog_combat_types(entity->petal, entity->rarity);
  // The primary body label is not the player's or projectile's type.
  return {};
}

std::optional<AttackType> hit_attack_type(const DamageEvent& change,
                                         const EntityProfile* source,
                                         const CombatRules& rules) {
  if (change.kind == DamageKind::poison && change.cause == "poison")
    return AttackType::poison;
  if (change.kind == DamageKind::lightning && change.cause == "lightning")
    return AttackType::lightning;
  if (change.cause == "projectile-contact") return change.projectile_attack;
  if (change.cause != "petal-contact" && change.cause != "mob-contact" &&
      change.cause != "body-contact") return std::nullopt;
  if (change.kind == DamageKind::physical) {
    const auto attack = primary_combat_types(source).attack;
    // Only the Rock mob's existing contact classification changed in the
    // new display evidence. Leave its own armored body and the Rock petal alone.
    if (rules.modern_rock_fly_balance && attack == AttackType::blunt && source &&
        source->kind == EntityKind::mob && source->mob == Mob::rock &&
        source->map_object == MapObjectKind::none && source->rarity <= Rarity::eternal)
      return AttackType::normal;
    if (attack != AttackType::lightning ||
        (source && source->map_object == MapObjectKind::target_dummy)) return attack;
  }
  if (change.kind == DamageKind::lightning &&
      primary_combat_types(source).attack == AttackType::lightning) return AttackType::lightning;
  return std::nullopt;
}

double contact_damage(const EntityProfile& source, double damage) {
  if (source.kind != EntityKind::petal && source.kind != EntityKind::projectile) {
    return damage;
  }
  return source.max_health > 0
             ? damage * std::clamp(source.health / source.max_health, 0.0, 1.0)
             : 0;
}

int rarity_gap(Rarity stronger, Rarity weaker) {
  return static_cast<int>(client_rarity(stronger)) - static_cast<int>(client_rarity(weaker));
}

double web_slow_factor(Rarity web, Rarity target, bool electric, bool hostile) {
  // Spider-Web records both Legendary and Mythic trails holding a flower at
  // about 93.75 / 312.5 = 30% speed. Other hostile ordinary webs share this fit.
  if (hostile && !electric) return 0.3;
  const int gap = rarity_gap(web, target);
  if (electric) {
    // Only gaps one and two are stated in the wiki. This linear continuation
    // for the other gaps is a local fit, not a recovered server formula.
    return std::clamp(0.825 - 0.025 * gap, 0.10, 1.0);
  }
  // Garden-3 isolates Ultra petal Web against C/U/R targets. This exponential
  // curve reproduces their steady speeds; other gaps remain an empirical fit.
  return std::pow(0.7, std::pow(1.5, gap));
}

}  // namespace

const MobBehavior& WorldInstance::behavior(Mob kind) const {
  return catalog_->mob_behavior(kind);
}
const PetalBehavior& WorldInstance::petal_behavior(Petal kind) const {
  return catalog_->petal_behavior(kind);
}

PlayerStats& WorldInstance::stats(core::LifeId life) {
  return stats_[life];
}

double WorldInstance::mana_cost(const PetalSlot& slot) const {
  const auto* rules = definition_for_rarity(slot.kind, slot.rarity);
  if (!rules) return 0;
  double cost = rules->spawn_mana_cost.value_or(0);
  if (petal_behavior(slot.kind).ability == PetalAbility::multi_projectile)
    cost *= petal_copies(slot.owner_life, slot.kind, slot.rarity, slot.loadout_slot);
  return cost;
}

bool WorldInstance::spend_mana(const PetalSlot& slot, double cost, std::string_view cause) {
  if (cost <= 0) return true;
  const auto* player = players_.find_life(slot.owner_life);
  const auto* body = player ? store_.find(player->body) : nullptr;
  auto& mana = mana_[slot.owner_life];
  if (mana + 1e-9 < cost) {
    record("mana-blocked", slot.entity, slot.owner_life, body ? body->position : core::Vec2{},
           cost, std::string(cause));
    return false;
  }
  mana = std::max(0.0, mana - cost);
  record("mana-spent", slot.entity, slot.owner_life, body ? body->position : core::Vec2{},
         cost, std::string(cause));
  return true;
}

void WorldInstance::update_mana(double dt) {
  for (const auto& [account, player] : players_.records()) {
    (void)account;
    if (player.phase != sim::PlayerPhase::alive) {
      continue;
    }
    recompute_player_stats(player.life);
    const auto found = stats_.find(player.life);
    const double maximum = found == stats_.end() ? 0.0 : found->second.max_mana;
    auto& mana = mana_[player.life];
    if (maximum <= 0) {
      mana = 0;
      continue;
    }
    mana = std::clamp(mana + found->second.mana_regen * dt, 0.0, maximum);
  }
}

int WorldInstance::absorb_charges(core::LifeId life) const {
  if (petals_disabled(life)) return 0;
  int total = 0;
  for (const auto& slot : petal_slots_) {
    if (slot.owner_life == life && slot.kind == Petal::nazar && store_.find(slot.entity) && petal_enabled(slot)) {
      total += slot.charges;
    }
  }
  return total;
}

PlayerStats WorldInstance::player_stats(core::LifeId life) const {
  const auto found = stats_.find(life);
  return found == stats_.end() ? PlayerStats{} : found->second;
}

WorldInstance::PetalSlot* WorldInstance::active_root(core::LifeId life) {
  return const_cast<PetalSlot*>(static_cast<const WorldInstance&>(*this).active_root(life));
}

const WorldInstance::PetalSlot* WorldInstance::active_root(core::LifeId life) const {
  if (petals_disabled(life)) return nullptr;
  const PetalSlot* result = nullptr;
  for (const auto& slot : petal_slots_) {
    if (slot.owner_life != life || slot.kind != Petal::root || slot.copy_index != 0 ||
        !petal_enabled(slot)) continue;
    if (!result || client_rarity(slot.rarity) > client_rarity(result->rarity) ||
        (slot.rarity == result->rarity && slot.loadout_slot < result->loadout_slot)) {
      result = &slot;
    }
  }
  return result;
}

void WorldInstance::recompute_player_stats(core::LifeId life) {
  PlayerStats result;
  const auto* owner = players_.find_life(life);
  const auto talent = owner ? talent_stats(owner->account) : TalentEffects{};
  result.luck = talent.luck;
  result.rotation_talent_bonus = talent.rotation - 2.5;
  result.vision_delta = 0;
  double petal_vision = 0;
  double powder_speed = 0;
  double clover_luck = 0;
  double poo_reduction = 0;
  double health_multiplier = 1;
  result.heal_multiplier = talent.medic;
  result.reload_multiplier = talent.reload;
  const auto* root = active_root(life);
  for (auto& slot : petal_slots_) {
    if (slot.owner_life != life || slot.kind == Petal::none || slot.copy_index > 0 ||
        !petal_enabled(slot) || petals_disabled(life)) {
      continue;
    }
    if (slot.kind == Petal::yin_yang) result.reverse_orbit = !result.reverse_orbit;
    const auto& behavior_value = petal_behavior(slot.kind);
    if (behavior_value.defined) {
      const auto& buff = behavior_value.buff;
      if (slot.kind != Petal::powder) result.speed_multiplier *= buff.speed_multiplier;
      if (slot.kind != Petal::soil && slot.kind != Petal::air) result.size_delta += buff.size_delta;
      if (slot.kind != Petal::antennae && slot.kind != Petal::mecha_antennae)
        result.vision_delta += buff.vision_delta;
      result.pickup_multiplier *= buff.pickup_multiplier;
      if (slot.kind != Petal::clover) result.luck += buff.luck;
      result.heal_multiplier *= buff.heal_multiplier;
      result.aggro_multiplier *= buff.aggro_multiplier;
      result.body_damage += buff.body_damage;
      result.damage_multiplier *= buff.damage_multiplier;
      if (slot.kind != Petal::golden_leaf) result.reload_multiplier *= buff.reload_multiplier;
      result.armor += buff.armor;
      result.shield_conversion += buff.shield_conversion;
      result.poison_resistance += buff.poison_resistance;
      result.extra_drop_chance += buff.extra_drop_chance;
      result.mana += buff.mana;
    }
    // Numbers that the catalogue states as tooltip attributes drive the
    // remaining derived stats so the data stays in one place.
    const auto* rules = definition_for_rarity(slot.kind, slot.rarity);
    const auto attribute = [&](std::string_view key, double fallback) {
      if (rules == nullptr) {
        return fallback;
      }
      const auto found = rules->attributes.find(std::string(key));
      return found == rules->attributes.end() ? fallback : found->second;
    };
    switch (slot.kind) {
      case Petal::air:
        result.size_delta += attribute("flower_radius", 0);
        break;
      case Petal::soil:
        result.size_delta += attribute("flower_radius", 0);
        result.max_health_bonus += attribute("flower_health", 0);
        // LOCAL: the current wiki confirms a stacking movement penalty, but
        // neither the exported tooltip nor these recordings recover its value.
        result.speed_multiplier *= local_soil_speed_multiplier;
        break;
      case Petal::cactus:
        result.max_health_bonus += attribute("flower_health", 0);
        break;
      case Petal::relic:
        health_multiplier *= 1 + attribute("flower_health_perc", 0);
        break;
      case Petal::faster:
        result.orbit_speed_multiplier += attribute("rotation_speed", 0);
        break;
      case Petal::third_eye:
        // Client AttackRange is an additive distance, shared with Reach only
        // by extending offensive petals. petal_enabled selects the best tier.
        result.attack_range_bonus = std::max(result.attack_range_bonus, attribute("attack_range", 0));
        break;
      case Petal::powder:
        if (const auto* active = profile(slot.entity); active && active->health > 0) {
          powder_speed = std::max(powder_speed, attribute("movement_speed", 0));
        }
        break;
      case Petal::antennae:
      case Petal::mecha_antennae:
        petal_vision = std::max(petal_vision, attribute("extra_vision", 0));
        break;
      case Petal::goggles:
        result.vision_delta -= attribute("vision_reduction", 0);
        break;
      case Petal::clover:
        clover_luck = std::max(clover_luck, attribute("luck", 0));
        result.extra_drop_chance += attribute("extra_drop_chance", 0);
        break;
      case Petal::basil:
        if (const auto* active = profile(slot.entity); active && active->health > 0 &&
            (!owner || !profile(owner->body) ||
             profile(owner->body)->status.burrow_until <= elapsed_)) {
          result.heal_multiplier += attribute("heal_bonus", 0);
        }
        break;
      case Petal::amulet:
        result.shield_conversion += attribute("overheal_conversion", 0);
        break;
      case Petal::talisman:
        result.evasion = 1 - (1 - result.evasion) * (1 - attribute("flower_evasion", 0));
        break;
      case Petal::sponge:
        health_multiplier *= 1 - attribute("flower_health_perc_neg", 0.5);
        break;
      case Petal::lotus:
        result.poison_negation_per_second += attribute("poison_resistance", 0);
        break;
      case Petal::root:
        // Root is unstackable; only the highest rarity equipped Root applies.
        if (&slot == root) result.armor += attribute("flower_armor", 0) * slot.charges;
        break;
      case Petal::golden_leaf:
        result.reload_multiplier *= std::max(0.0, 1.0 - attribute("reload_perc", 0));
        break;
      case Petal::dead_leaf:
        result.petal_health_bonus += attribute("petal_health_bonus", 0);
        result.reload_multiplier *= 1.0 + attribute("reload_perc_inc", 0);
        break;
      case Petal::cutter:
        result.body_damage += attribute("body_damage", 0);
        break;
      case Petal::orb:
        result.mana += attribute("mana", 0);
        result.max_mana += attribute("base_max_mana", 0);
        break;
      case Petal::magic_leaf:
        result.max_mana += attribute("base_max_mana", 0);
        if (const auto* active = profile(slot.entity); active && active->health > 0)
          result.mana_regen += attribute("mana_per_second", 0);
        break;
      case Petal::magic_cactus:
        result.max_mana += attribute("max_mana", 0);
        break;
      case Petal::magnet:
        if (const auto* active = profile(slot.entity); active && active->health > 0 &&
            (!owner || !profile(owner->body) ||
             profile(owner->body)->status.burrow_until <= elapsed_)) {
          result.pickup_bonus = std::max(result.pickup_bonus, attribute("pick_up_range", 0));
        }
        break;
      case Petal::poo:
        if (const auto* active = profile(slot.entity); active && active->health > 0) {
          poo_reduction = std::max(poo_reduction, attribute("mob_aggro_range", 0));
        }
        break;
      case Petal::disc:
        result.collision_resistance += attribute("collision_damage_resistance", 0);
        break;
      case Petal::lentil:
        result.petal_attraction += attribute("petal_attraction_range", 0);
        break;
      default:
        break;
    }
  }
  result.speed_multiplier *= 1 + powder_speed;
  result.luck += clover_luck;
  result.aggro_multiplier *= std::max(0.0, 1.0 - poo_reduction);
  result.vision_delta = std::max(-0.9, result.vision_delta + std::max(talent.vision, petal_vision));
  result.evasion = std::clamp(result.evasion, 0.0, std::nextafter(1.0, 0.0));
  result.collision_resistance = std::clamp(result.collision_resistance, 0.0, 0.95);
  result.poison_resistance = std::clamp(result.poison_resistance, 0.0, 1.0);
  if (result.petal_health_bonus != player_stats(life).petal_health_bonus) {
    for (const auto& slot:petal_slots_) {
      if (slot.owner_life!=life) continue;
      if (auto* petal=profile(slot.entity); petal && petal->kind==EntityKind::petal &&
          petal->max_health>0) {
        // An ally summoned by the slot is not an equipped petal; changing
        // passive equipment must not create health or alter a damaged fraction.
        const double fraction=petal->health/petal->max_health;
        petal->max_health=slot.health*(talent.petal_health+result.petal_health_bonus);
        petal->health=petal->max_health*fraction;
      }
    }
  }
  stats_[life] = result;
  if (const auto* player = players_.find_life(life)) {
    if (auto* value = profile(player->body)) {
      value->armor = result.armor;
      const auto base = level_base_stats(player_level(player->account));
      value->damage = base.body_damage * talent.body_damage + result.body_damage;
      const double radius = player_radius + result.size_delta;
      const auto* body = store_.find(player->body);
      // Air/Soil growth waits until the larger disc fits, as described by the
      // original petal rules. Never strand an enlarged flower inside a wall.
      if (radius <= value->radius ||
          (body && position_available(body->position, radius, body->id))) {
        value->radius = radius;
      }
      value->display_radius = value->radius;
      value->evasion = result.evasion;
      const double maximum =
          (level_health(player_level(player->account), talent.health) + result.max_health_bonus) *
          health_multiplier;
      const double previous_maximum = value->max_health;
      value->max_health = maximum;
      // Changes to maximum health preserve the living flower's health percentage.
      if (previous_maximum > 0 && maximum != previous_maximum && value->health > 0) {
        value->health *= maximum / previous_maximum;
      }
      value->health = std::clamp(value->health, 0.0, maximum);
      if (result.shield > 0) {
        value->status.shield = std::max(value->status.shield, result.shield);
        value->status.shield_max = std::max(value->status.shield_max, result.shield);
      }
    }
  }
}

void WorldInstance::provoke_mobs(core::EntityId source, core::AccountId owner, core::LifeId life,
                                 core::Vec2 position, double radius, bool force) {
  if (const auto* player = players_.find_life(life)) {
    const auto* value = profile(player->body);
    if (value && elapsed_ + 1e-9 < value->status.spawn_protected_until) return;
  }
  for (auto& [entity, brain] : mob_brains_) {
    (void)source;
    const auto* body = store_.find(entity);
    auto* mob = profile(entity);
    if (!body || !mob || mob->kind != EntityKind::mob || !body->alive) {
      continue;
    }
    if ((body->position - position).length() > radius) {
      continue;
    }
    if (!brain.behavior || !is_hostile_mob_body(*mob)) {
      continue;
    }
    const bool gated =
        brain.behavior->aggro_min_rarity &&
        client_rarity(mob->rarity) < client_rarity(*brain.behavior->aggro_min_rarity);
    const auto kind = brain.behavior->aggro;
    if (brain.behavior->mechanic("neverLeavesPassive", 0) != 0) continue;
    if (kind == MobAggro::ally || kind == MobAggro::npc || kind == MobAggro::object) {
      continue;
    }
    if (kind == MobAggro::passive && !force) {
      continue;
    }
    if (gated && !force) {
      continue;
    }
    brain.aggro = true;
    brain.provoked = true;
    brain.memory_until = elapsed_ + aggro_memory_seconds;
    if (!brain.target.valid()) {
      for (const auto& [account, player] : players_.records()) {
        (void)account;
        if (player.phase == sim::PlayerPhase::alive && player.life == life) {
          brain.target = player.body;
          break;
        }
      }
    }
    (void)owner;
    record("provoked", entity, body->life, body->position, radius, force ? "forced" : "aura",
           source, owner, life);
  }
}

void WorldInstance::apply_damage(const DamageEvent& event) {
  if (!event.target.valid()) {
    return;
  }
  pending_health_.push_back(event);
}

void WorldInstance::apply_contact_damage(core::EntityId attacker, core::EntityId target,
                                         EntityProfile& source, EntityProfile& victim,
                                         std::string cause) {
  DamageEvent event;
  event.target = target;
  event.attacker = attacker;
  event.owner = source.owner;
  event.attacker_life = source.owner_life;
  event.amount = -contact_damage(source, source.damage);
  if (source.petal == Petal::dice && source.owner_life.valid()) {
    const double chance = std::clamp(0.05 + 0.04 * player_stats(source.owner_life).luck, 0.0, 1.0);
    if (rng_.unit(core::RngStream::effects) < chance) {
      event.amount *= 35;
      record("dice-critical", attacker, source.owner_life, store_.find(attacker)->position,
             -event.amount, "luck");
    }
  }
  event.kind = source.petal == Petal::blueberries ? DamageKind::lightning : DamageKind::physical;
  event.cause = std::move(cause);
  event.slow_factor = source.slow_on_hit;
  event.slow_seconds = source.slow_seconds;
  event.slow_electric = source.slow_electric;
  event.slow_rarity = source.rarity;
  event.armor_debuff = source.armor_debuff_on_hit;
  event.armor_debuff_seconds = source.armor_debuff_seconds;
  event.armor_debuff_stacks = source.armor_debuff_stacks;
  event.heal_reduction = source.heal_reduction_on_hit;
  event.heal_reduction_seconds = source.heal_reduction_seconds;
  event.poison_dps = source.poison_on_hit;
  event.poison_seconds = source.poison_seconds;
  event.poison_mob = source.mob;
  if (source.kind == EntityKind::player) {
    const auto talents = talent_stats(source.owner);
    event.poison_dps = std::max(event.poison_dps, source.damage * talents.body_poison);
    event.poison_seconds = talents.body_poison > 0 ? talents.body_poison_seconds : event.poison_seconds;
  }
  event.chain = source.chain_bounces;
  event.chain_damage = source.chain_damage;
  (void)victim;
  apply_damage(event);
}

void WorldInstance::update_statuses(double dt) {
  for (auto& [entity, value] : profiles_) {
    auto* body = store_.find(entity);
    if (!body || !body->alive) {
      continue;
    }
    if (combat_rules_.wild_beetle_undead && value.kind == EntityKind::mob &&
        value.status.undead_until > 0 && elapsed_ + 1e-9 >= value.status.undead_until) {
      // Stop before movement/contacts and let the normal single death/reward path run.
      value.health = 0;
      if (auto it = mob_brains_.find(entity); it != mob_brains_.end())
        it->second.undead_until = elapsed_;
      continue;
    }
    // The head alone integrates poison; segment status is a mirrored view.
    if (value.health_owner.valid()) continue;
    if (value.kind == EntityKind::petal && value.petal == Petal::sponge) {
      // Each incoming hit has its own constant-rate repayment window. New
      // damage does not restart the timer of damage already stored in Sponge.
      const auto* owner = players_.find_life(value.owner_life);
      value.petal_counter = 0;
      for (auto& debt : value.sponge_damage) {
        const double repayment = std::min(debt.remaining, debt.per_second * dt);
        debt.remaining = std::max(0.0, debt.remaining - repayment);
        value.petal_counter += debt.remaining;
        if (owner && owner->phase == sim::PlayerPhase::alive && repayment > 0) {
          DamageEvent event;
          event.target = owner->body;
          event.attacker = entity;
          event.amount = -repayment;
          // Retain electricity so Rubber can absorb delayed lightning. Other
          // repayments bypass armor/evasion and cannot charge another Sponge.
          event.kind = debt.lightning ? DamageKind::lightning : DamageKind::true_damage;
          event.cause = "sponge-repayment";
          event.nonlethal_self_cost = debt.nonlethal_self_cost;
          apply_damage(event);
        }
      }
      std::erase_if(value.sponge_damage,
                    [](const auto& debt) { return debt.remaining <= 1e-9; });
    }
    // Integrate the last partial poison interval before expiring it. Select
    // the strongest effect per source group on each expiry boundary, while
    // preserving independent players/species and their damage attribution.
    const double start = elapsed_ - dt;
    if (!value.status.poison_effects.empty()) {
      std::vector<double> boundaries{start, elapsed_};
      for (const auto& effect : value.status.poison_effects) {
        if (effect.until > start && effect.until < elapsed_) boundaries.push_back(effect.until);
      }
      std::sort(boundaries.begin(), boundaries.end());
      boundaries.erase(std::unique(boundaries.begin(), boundaries.end()), boundaries.end());
      for (std::size_t i = 1; i < boundaries.size(); ++i) {
        const double interval_start = boundaries[i - 1];
        const double width = boundaries[i] - interval_start;
        std::map<decltype(PoisonEffect{}.group()), const PoisonEffect*> groups;
        for (const auto& effect : value.status.poison_effects) {
          if (effect.until <= interval_start || effect.dps <= poison_tick_floor) continue;
          auto& best = groups[effect.group()];
          if (!best || effect.dps > best->dps) best = &effect;
        }
        for (const auto& [key, effect] : groups) {
          (void)key;
          DamageEvent event;
          event.target = entity;
          event.attacker = effect->source;
          event.attacker_life = effect->life;
          event.owner = effect->owner;
          event.amount = -effect->dps * width;
          event.kind = DamageKind::poison;
          event.interval_seconds = width;
          event.interval_start = interval_start;
          event.cause = "poison";
          apply_damage(event);
        }
      }
    }
    // Scalar status values are also used by synthetic fixtures and transfers.
    if (value.status.poison_effects.empty() && value.status.poison_dps > poison_tick_floor &&
        value.status.poison_until > start) {
      const double width = std::min(elapsed_, value.status.poison_until) - start;
      DamageEvent event;
      event.target = entity;
      event.attacker = value.status.poison_source;
      event.attacker_life = value.status.poison_life;
      if (const auto* owner = players_.find_life(event.attacker_life)) event.owner = owner->account;
      event.amount = -value.status.poison_dps * width;
      event.kind = DamageKind::poison;
      event.interval_seconds = width;
      event.interval_start = start;
      event.cause = "poison";
      apply_damage(event);
    }
    value.status.expire(elapsed_);
    if (value.kind == EntityKind::player && value.status.shield > 0) {
      // LOCAL-CHOICE: Shell establishes proportional shield decay, but the
      // recording/wiki do not identify its constant. Use a 0.1/s decay rate.
      value.status.shield *= std::exp(-0.1 * dt);
      if (value.status.shield < 1e-6) value.status.shield = 0;
    }
    if (value.map_object == MapObjectKind::target_dummy) {
      value.health = value.max_health;
      value.knockback = {};
    }
    if (value.kind == EntityKind::mob) {
      if (value.invisible && value.status.poisoned(elapsed_)) {
        value.invisible = false;
      }
    }
  }
}

void WorldInstance::release_petal_effects(core::EntityId entity) {
  auto* petal = profile(entity);
  if (!petal || petal->petal != Petal::sponge || petal->sponge_damage.empty()) return;
  const auto* owner = players_.find_life(petal->owner_life);
  const auto* flower = owner ? profile(owner->body) : nullptr;
  for (const auto& debt : petal->sponge_damage) {
    if (!owner || owner->phase != sim::PlayerPhase::alive || !flower || flower->health <= 0 ||
        debt.remaining <= 0) continue;
    DamageEvent event;
    event.target = owner->body;
    event.attacker = entity;
    event.amount = -debt.remaining;
    event.kind = debt.lightning ? DamageKind::lightning : DamageKind::true_damage;
    event.cause = "sponge-destroyed";
    event.nonlethal_self_cost = debt.nonlethal_self_cost;
    apply_damage(event);
  }
  // Clearing before erasure also makes nested cleanup idempotent.
  petal->sponge_damage.clear();
  petal->petal_counter = 0;
}

void WorldInstance::update_projectiles(double dt) {
  std::vector<core::EntityId> expired;
  std::vector<core::EntityId> landed_webs;
  for (auto& [entity, value] : profiles_) {
    auto* body = store_.find(entity);
    if (value.web_flight && body && body->alive) {
      const double decay = std::pow(0.992, dt * 1000);
      const auto next_velocity = value.velocity * decay;
      // LOCAL-FIT: the recording brackets a near-10 terminal speed, but one
      // flight survives an extra tick; its exact landing phase is unresolved.
      if (next_velocity.length() <= petal_behavior(value.petal).param("settleSpeed", 10)) {
        // The ground descriptor uses the previous flying-petal position.
        landed_webs.push_back(entity);
      } else {
        value.previous_position = body->position;
        body->position += value.velocity * (0.125 * (1 - decay));
        value.velocity = next_velocity;
      }
      continue;
    }
    if (value.kind != EntityKind::projectile || !body || !body->alive) {
      continue;
    }
    if (value.projectile_attached) {
      const auto* source = store_.find(value.projectile_source);
      if (!source || !source->alive) {
        expired.push_back(entity);
        continue;
      }
      if (const auto* owner = profile(value.projectile_source);
          owner && (owner->mob == Mob::hornet || owner->mob == Mob::wasp)) {
        if (value.projectile_age > 0) {
          value.projectile_offset = {-owner->radius * 47.0 / 30.0, 0};
        }
        value.projectile_age += dt;
      } else if (value.native_projectile_type == 7) {
        value.projectile_age += dt;
      }
      const double angle = std::atan2(source->facing.y, source->facing.x);
      const double cosine = std::cos(angle), sine = std::sin(angle);
      const auto offset = value.projectile_offset;
      value.previous_position = body->position;
      body->position = source->position + core::Vec2{offset.x * cosine - offset.y * sine,
                                                   offset.x * sine + offset.y * cosine};
      body->facing = core::normalized_or(body->position - source->position, {1, 0}, 1e-9);
      continue;  // The finite attached seeds start their TTL only on release.
    }
    if (!value.owner_life.valid() && !value.hostile) {
      continue;  // display fixture
    }
    const double flight_age = value.projectile_age;
    const bool native_launch_clock = value.native_projectile_type == 2 ||
        value.native_projectile_type == 3 || value.native_projectile_type == 6 ||
        value.native_projectile_type == 7;
    if (native_launch_clock) {
      // Release is observed at this step's time; the three-second TTL starts
      // there even though the launch interval already advances its position.
      if (value.projectile_age > 0) value.lifetime -= dt;
      value.projectile_age += dt;
    } else {
      value.lifetime -= dt;
    }
    if (value.petal == Petal::mecha_missile && value.owner_life.valid()) {
      value.homing = !petals_disabled(value.owner_life) &&
          std::ranges::any_of(petal_slots_, [&](const auto& slot) {
            return slot.owner_life == value.owner_life &&
                   slot.loadout_slot < active_loadout_slots &&
                   slot.kind == Petal::mecha_antennae && petal_enabled(slot) &&
                   client_rarity(slot.rarity) >= client_rarity(value.rarity);
          });
    }
    if (value.homing) {
      const sim::Body* best{};
      double best_distance = value.effect_radius > 0 ? value.effect_radius : 500;
      for (const auto& other : store_.snapshot()) {
        const auto* other_profile = profile(other.id);
        if (!other_profile || other.id == entity || !other.alive || other_profile->health <= 0 ||
            mob_underground(other.id)) {
          continue;
        }
        const bool candidate = value.hostile
            ? is_friendly_target_body(*other_profile) && !respawn_guarded(*other_profile)
            : enemy_body(value.owner, *other_profile);
        if (!candidate) {
          continue;
        }
        const double distance = (other.position - body->position).length();
        if (distance < best_distance) {
          best = store_.find(other.id);
          best_distance = distance;
        }
      }
      if (best) {
        const auto desired = core::normalized_or(best->position - body->position,
                                                 {value.velocity.x, value.velocity.y}, 1e-9);
        const double speed = value.velocity.length();
        value.velocity = desired * speed;
      }
    }
    body->facing = core::normalized_or(value.velocity, body->facing, 1e-9);
    value.previous_position = body->position;
    const bool wasp_flight = value.native_projectile_type == 7 &&
        value.projectile_curve_amplitude > 0 && value.projectile_cruise_speed > 0;
    if (!wasp_flight && value.projectile_curve_amplitude > 0 &&
        value.projectile_heading.squared_length() > 0) {
      const double angle = value.projectile_curve_amplitude *
          std::sin(value.projectile_curve_frequency * (flight_age + dt * 0.5));
      const double speed = value.velocity.length();
      value.velocity = core::Vec2{
          value.projectile_heading.x * std::cos(angle) - value.projectile_heading.y * std::sin(angle),
          value.projectile_heading.x * std::sin(angle) + value.projectile_heading.y * std::cos(angle)} * speed;
      if (!native_launch_clock) value.projectile_age += dt;
      body->facing = core::normalized_or(value.velocity, body->facing, 1e-9);
    }
    if (wasp_flight) {
      // Jungle/Jungle-2: the curved 600-unit drive and straight 1400-unit
      // launch boost are independent vectors. The loading clock supplies the
      // curve phase; release itself retains the straight launch heading.
      const double angle = flight_age == 0 ? 0 : value.projectile_curve_amplitude *
          std::sin(value.projectile_curve_phase + value.projectile_curve_frequency * flight_age);
      const auto heading = core::Vec2{
          value.projectile_heading.x * std::cos(angle) - value.projectile_heading.y * std::sin(angle),
          value.projectile_heading.x * std::sin(angle) + value.projectile_heading.y * std::cos(angle)};
      const auto drive = heading * value.projectile_cruise_speed;
      body->facing = core::normalized_or(drive + value.petal_projectile_inertia,
                                         value.projectile_heading, 1e-9);
      const double decay = std::pow(.992, dt * 1000);
      body->position += drive * dt + value.petal_projectile_inertia * (.125 * (1 - decay));
      value.petal_projectile_inertia = value.petal_projectile_inertia * decay;
      value.velocity = drive + value.petal_projectile_inertia;
    } else if (value.projectile_speed_response > 0 && value.projectile_cruise_speed > 0) {
      const double response = value.projectile_speed_response;
      const double speed = value.velocity.length();
      const auto heading = core::normalized_or(value.velocity, body->facing, 1e-9);
      const double cruise = value.projectile_cruise_speed;
      const bool native_boost = value.native_projectile_type == 2 ||
                                value.native_projectile_type == 6 ||
                                value.native_projectile_type == 7;
      const double decay = native_boost ? std::pow(0.992, dt * 1000) : std::exp(-response * dt);
      // Garden-3 Hornet and Jungle-2 Mantis independently resolve the native
      // .992/ms retention and 125ms kernel for their 1400-unit launch boost.
      const double travel = native_boost ? 0.125 * (1 - decay) : (1 - decay) / response;
      body->position += heading * (cruise * dt + (speed - cruise) * travel);
      value.velocity = heading * (cruise + (speed - cruise) * decay);
    } else {
      body->position += value.velocity * dt;
    }
    if (value.lifetime <= 0) {
      record("projectile-expired", entity, body->life, body->position, 0, "lifetime");
      expired.push_back(entity);
    }
  }
  for (const auto entity : expired) {
    erase_entity(entity);
  }
  for (const auto entity : landed_webs) {
    break_petal(entity, "web-landed");
  }
}

bool WorldInstance::spawn_lightning(core::EntityId source, core::AccountId owner, core::LifeId life,
                                    core::Vec2 position, double damage, int bounces, double radius,
                                    double shock_seconds, core::EntityId first_target) {
  std::set<core::EntityId> hit;
  if (source.valid()) {
    hit.insert(source);
  }
  auto origin = position;
  const auto* source_profile = profile(source);
  const bool battery = source_profile && source_profile->petal == Petal::battery;
  const double chain_radius = battery ? petal_behavior(Petal::battery).param("chainRange", 300) : radius;
  auto visual_origin = !battery && store_.find(source) ? store_.find(source)->position : position;
  core::EntityId last = source;
  for (int index = 0; index < bounces; ++index) {
    core::EntityId best{};
    const auto* previous = index > 0 ? profile(last) : nullptr;
    const double origin_radius = battery && previous ? previous->radius : 0;
    double best_distance = index == 0 ? radius : chain_radius;
    store_.for_each([&](const sim::Body& body) {
      const auto offset = body.position - origin;
      if (!body.alive || hit.contains(body.id)) {
        return;
      }
      const auto* target = profile(body.id);
      if (!target) {
        return;
      }
      const bool missile = target->kind == EntityKind::projectile || target->native_projectile_type;
      const bool candidate = owner.valid()
                                 ? enemy_body(owner, *target) || (missile && target->hostile)
                                 : (is_friendly_target_body(*target) ||
                                    (missile && target->owner.valid()));
      if (!candidate || target->health <= 0 || respawn_guarded(*target) ||
          (target->kind == EntityKind::mob &&
           behavior(target->mob).mechanic("immuneMobEffects", 0) != 0)) {
        return;
      }
      const double padding = battery ? origin_radius + target->radius : 0;
      if (std::abs(offset.x) > best_distance + padding || std::abs(offset.y) > best_distance + padding)
        return;
      const double distance = offset.length() - padding;
      if (distance <= best_distance) {
        best = body.id;
        best_distance = distance;
      }
    });
    if (index == 0 && first_target.valid()) {
      const auto* first = store_.find(first_target);
      const auto* target = profile(first_target);
      if (first && first->alive && target && target->health > 0 && !respawn_guarded(*target) &&
          !(target->kind == EntityKind::mob &&
            behavior(target->mob).mechanic("immuneMobEffects", 0) != 0) &&
          (owner.valid() ? enemy_body(owner, *target) : is_friendly_target_body(*target))) {
        best = first_target;
      }
    }
    if (!best.valid()) {
      break;
    }
    hit.insert(best);
    const auto* body = store_.find(best);
    auto* target = profile(best);
    const bool missile = target->kind == EntityKind::projectile || target->native_projectile_type;
    if (!missile) {
      DamageEvent event;
      event.target = best;
      event.attacker = source;
      event.owner = owner;
      event.attacker_life = life;
      event.amount = -damage;
      event.kind = DamageKind::lightning;
      event.cause = "lightning";
      apply_damage(event);
      if (shock_seconds > 0) {
        if (auto* head = profile(target->health_owner)) target = head;
        target->status.shock_until = std::max(target->status.shock_until, elapsed_ + shock_seconds);
        target->knockback = {};
        target->velocity = {};
      }
    }
    record("lightning-arc", best, body->life, body->position, missile ? 0 : damage,
           "chain", last, owner, life);
    events_.back().source_position = visual_origin;
    origin = body->position;
    visual_origin = body->position;
    last = best;
  }
  return last != source;
}

core::EntityId WorldInstance::spawn_effect_petal(Petal kind, Rarity rarity, std::string name,
                                                 core::Vec2 position, double radius,
                                                 core::Vec2 velocity, double lifetime,
                                                 core::LifeId owner_life, core::AccountId owner) {
  const auto entity = spawn_entity(EntityKind::projectile, std::move(name), position, radius,
                                   radius > 0 ? 1 : 1, owner, owner_life);
  auto& value = profiles_.at(entity);
  value.petal = kind;
  value.rarity = rarity;
  value.velocity = velocity;
  value.lifetime = lifetime;
  value.previous_position = position;
  value.hostile = !owner.valid();
  return entity;
}

core::EntityId WorldInstance::spawn_ground_petal(Petal kind, Rarity rarity, core::Vec2 position,
                                                 double radius, double lifetime, double damage,
                                                 core::LifeId owner_life) {
  if (store_.size() >= maximum_entities) {
    return {};
  }
  const auto& definition = petal_definition(kind);
  const auto entity =
      spawn_entity(EntityKind::petal, definition.name, position, radius, 1, {}, owner_life);
  auto& value = profiles_.at(entity);
  value.petal = definition.kind;
  value.rarity = rarity;
  value.damage = damage;
  value.lifetime = lifetime > 0 ? elapsed_ + lifetime : 0;
  value.orbit = false;
  value.effect_radius = radius;
  value.native_web = kind == Petal::web || kind == Petal::electric_web;
  if (const auto* owner = players_.find_life(owner_life)) {
    value.owner = owner->account;
    if (value.native_web) value.projectile_source = owner->body;
  }
  if (kind == Petal::pollen) {
    if (const auto* rules = definition_for_rarity(kind, rarity)) {
      value.max_health = rules->health.value_or(1);
      value.health = value.max_health;
    }
  }
  record("ground-petal", entity, {}, position, radius, std::string(petal_sid(kind)));
  return entity;
}

void WorldInstance::refresh_web_slow() {
  for (auto& [entity, value] : profiles_) {
    (void)entity;
    value.status.web_slow_factor = 1;
    value.status.web_slow_electric = false;
  }
  bool indexed = false;
  std::vector<std::size_t> candidates;
  for (const auto& [entity, web] : profiles_) {
    // Lifetime expiry is settled after movement in update_ground_petals. The
    // recording's expiry frame still contains the final slowed interval;
    // its next movement frame accelerates without a residual Web timer.
    if (!web.native_web || web.health <= 0 || web.lifetime <= 0) continue;
    const auto* body = store_.find(entity);
    if (!body || !body->alive) continue;
    if (!indexed) {
      rebuild_index(false);
      indexed = true;
    }
    const double radius = std::max(web.effect_radius, web.radius);
    entity_index_.query(core::aabb_around(body->position, radius), candidates);
    for (const auto slot : candidates) {
      const auto* other = store_.find_slot(slot);
      if (!other || !other->alive) continue;
      auto* target = profile(other->id);
      if (!target || target->health <= 0 ||
          (other->position - body->position).length() > radius + target->radius) continue;
      if (auto* head = profile(target->health_owner)) target = head;
      if (target->kind != EntityKind::mob && target->kind != EntityKind::player) continue;
      if (respawn_guarded(*target)) continue;
      if (web.hostile ? !is_friendly_body(*target) : !enemy_body(web.owner, *target)) continue;
      if (target->kind == EntityKind::mob) {
        const auto& rules = behavior(target->mob);
        if (rules.mechanic("immuneMobEffects", 0) != 0 || rules.defends(MobDefenseKind::immune_web))
          continue;
      }
      const bool electric = web.petal == Petal::electric_web;
      const double factor = web_slow_factor(web.rarity, target->rarity, electric, web.hostile);
      if (factor < target->status.web_slow_factor) {
        target->status.web_slow_factor = factor;
        target->status.web_slow_rarity = web.rarity;
        target->status.web_slow_electric = electric;
      }
    }
  }
  for (auto& [entity, value] : profiles_) {
    (void)entity;
    if (const auto* head = profile(value.health_owner)) {
      value.status.web_slow_factor = head->status.web_slow_factor;
      value.status.web_slow_rarity = head->status.web_slow_rarity;
      value.status.web_slow_electric = head->status.web_slow_electric;
    }
  }
}

void WorldInstance::update_ground_petals(double dt) {
  std::vector<core::EntityId> expired;
  std::vector<std::size_t> candidates;
  std::map<std::tuple<core::EntityId, core::LifeId, core::EntityId>, DamageEvent> electric_damage;
  bool indexed = false;
  for (auto& [entity, value] : profiles_) {
    if (value.kind != EntityKind::petal || value.orbit) {
      continue;
    }
    auto* body = store_.find(entity);
    if (!body) {
      continue;
    }
    if (value.lifetime > 0 && elapsed_ >= value.lifetime) {
      record("ground-petal-expired", entity, {}, body->position, 0, "lifetime");
      expired.push_back(entity);
      continue;
    }
    const auto& behavior_value = petal_behavior(value.petal);
    const auto ability = behavior_value.ability;
    if (value.lifetime <= 0 || !behavior_value.defined || (ability != PetalAbility::web &&
                                    ability != PetalAbility::poison)) {
      continue;
    }
    const double radius = std::max(value.effect_radius, value.radius);
    const auto apply_effect = [&](const sim::Body& other) {
      if (other.id == entity || !other.alive) {
        return;
      }
      auto* target = profile(other.id);
      if (!target || (other.position - body->position).length() > radius + target->radius) {
        return;
      }
      if (auto* head = profile(target->health_owner)) target = head;
      if (target->kind != EntityKind::mob && target->kind != EntityKind::player) return;
      if (value.hostile ? !is_friendly_body(*target) : !enemy_body(value.owner, *target)) return;
      if (target->kind == EntityKind::mob) {
        if (behavior(target->mob).mechanic("immuneMobEffects", 0) != 0) return;
        const auto found = mob_brains_.find(other.id);
        if (found != mob_brains_.end() && found->second.behavior &&
            found->second.behavior->defends(MobDefenseKind::immune_web)) {
          return;
        }
      }
      if (ability == PetalAbility::web) {
        if (target->kind != EntityKind::mob && target->kind != EntityKind::player) {
          return;
        }
        if (value.petal == Petal::electric_web && value.damage > 0) {
          DamageEvent event;
          event.target = other.id;
          event.attacker = entity;
          event.owner = value.owner;
          event.attacker_life = value.owner_life;
          event.amount = -value.damage * dt;
          event.kind = DamageKind::lightning;
          event.cause = "electric-web";
          event.interval_seconds = dt;
          const auto key = std::tuple{other.id, value.owner_life,
              value.owner_life.valid() ? core::EntityId{} : entity};
          auto [entry, inserted] = electric_damage.try_emplace(key, event);
          if (!inserted && event.amount < entry->second.amount) entry->second = event;
        }
      } else {
        DamageEvent event;
        event.target = other.id;
        event.attacker = entity;
        event.owner = value.owner;
        event.attacker_life = value.owner_life;
        event.amount = -value.damage * dt;
        event.interval_seconds = dt;
        event.kind = ability == PetalAbility::poison ? DamageKind::poison : DamageKind::radiation;
        event.cause = value.hostile                 ? "mob-pollen"
                      : ability == PetalAbility::poison ? "pollen-poison"
                                                        : "radiation";
        apply_damage(event);
      }
    };
    const auto area = core::aabb_around(body->position, radius);
    if (area.valid() && area.intersects(entity_index_.bounds())) {
      if (!indexed) {
        rebuild_index(false);
        indexed = true;
      }
      entity_index_.query(area, candidates);
      for (const auto candidate : candidates) {
        if (const auto* other = store_.find_slot(candidate)) {
          apply_effect(*other);
        }
      }
    } else {
      store_.for_each(apply_effect);
    }
  }
  for (const auto& [key, event] : electric_damage) {
    (void)key;
    apply_damage(event);
  }
  for (const auto entity : expired) {
    erase_entity(entity);
  }
}

void WorldInstance::trigger_web_contact(core::EntityId entity, EntityProfile& web,
                                        EntityProfile& other) {
  (void)entity;
  (void)web;
  (void)other;
}

void WorldInstance::trigger_lightning_petal(core::EntityId entity, EntityProfile& petal,
                                            EntityProfile& target) {
  const auto& behavior_value = petal_behavior(petal.petal);
  const int bounces = static_cast<int>(behavior_value.param("bounces", 3));
  const double damage = behavior_value.param("lightningDamage", petal.damage);
  spawn_lightning(entity, petal.owner, petal.owner_life, target.previous_position, damage,
                  std::max(1, bounces), 260, 0.4);
}

void WorldInstance::explode_petal(core::EntityId entity, EntityProfile& petal,
                                  core::Vec2 position) {
  const auto& behavior_value = petal_behavior(petal.petal);
  const int count = std::max(1, static_cast<int>(behavior_value.param("children", 3)));
  const double speed = behavior_value.param("childSpeed", 380);
  const double damage = behavior_value.param("childDamage", petal.damage);
  const double spread = behavior_value.param("childSpread", tau / static_cast<double>(count));
  const double base = std::atan2(petal.velocity.y, petal.velocity.x);
  for (int index = 0; index < count; ++index) {
    const double angle = base + spread * static_cast<double>(index);
    const core::Vec2 direction{std::cos(angle), std::sin(angle)};
    const auto child = spawn_effect_petal(petal.petal, petal.rarity, petal.name, position, 8,
                                          direction * speed, 1.2, petal.owner_life, petal.owner);
    auto& child_profile = profiles_.at(child);
    child_profile.damage = damage;
    child_profile.chain_bounces = static_cast<int>(behavior_value.param("childChain", 0));
  }
  record("petal-explode", entity, petal.owner_life, position, count, "explode");
}

void WorldInstance::refresh_allegiance() {
  corrupted_.clear();
  // Only active, equipped slots count. The effect is not tied to a collidable
  // petal or cooldown. A suppressed slot in a shortcut must not cure its owner.
  for (const auto& slot : petal_slots_) {
    if (slot.kind != Petal::corruption || !petal_enabled(slot)) continue;
    const auto* player = players_.find_life(slot.owner_life);
    if (!player || player->phase != sim::PlayerPhase::alive) continue;
    corrupted_.insert(player->account);
    if (slot.rarity < Rarity::eternal) continue;
    const auto* body = store_.find(player->body);
    if (!body) continue;
    // Native tooltip confirms Eternal aura, but no distance. This is a local
    // tuning value, not a server measurement. Never chain the aura through peers.
    const double radius = petal_behavior(slot.kind).param("corruptionRadius", 600);
    for (const auto& [account, other] : players_.records()) {
      const auto* nearby = store_.find(other.body);
      if (nearby && other.phase == sim::PlayerPhase::alive &&
          (nearby->position - body->position).squared_length() <= radius * radius)
        corrupted_.insert(account);
    }
  }
}

WorldInstance::Relation WorldInstance::relation(core::AccountId a, core::AccountId b) const {
  if (a == b) return Relation::ally;
  const bool ca = corrupted_.contains(a), cb = corrupted_.contains(b);
  // An ownerless friendly body (Digger) is part of the normal PvE side.
  if (!a.valid() || !b.valid()) return ca || cb ? Relation::enemy : Relation::ally;
  if (map_->map_id() == "hel" || map_->map_id() == "rift") return Relation::enemy;
  if (!ca && !cb) return Relation::ally;
  // A low-level bystander can neither hurt nor be hurt by a corrupted player.
  if ((!ca && player_level(a) < 20) || (!cb && player_level(b) < 20))
    return Relation::neutral;
  return Relation::enemy;
}

bool WorldInstance::opposed(core::AccountId source, const EntityProfile& target) const {
  if (!is_friendly_body(target) || relation(source, target.owner) != Relation::enemy)
    return false;
  // Both directions, including indirect attacks. A protected owner cannot use
  // summons or projectiles to attack a player from inside spawn protection.
  const auto available = [&](core::AccountId account) {
    if (!account.valid()) return true;
    const auto* player = players_.find_account(account);
    const auto* flower = player ? profile(player->body) : nullptr;
    const auto* body = player ? store_.find(player->body) : nullptr;
    return flower && body && player->phase == sim::PlayerPhase::alive &&
           elapsed_ + 1e-9 >= flower->status.spawn_protected_until &&
           elapsed_ >= flower->status.burrow_until && !map_->shortcut(body->position) &&
           !map_->petals_disabled(body->position);
  };
  return available(source) && available(target.owner);
}

bool WorldInstance::enemy_body(core::AccountId source, const EntityProfile& target) const {
  return is_hostile_mob_body(target) ||
         ((target.kind == EntityKind::player || target.kind == EntityKind::mob) &&
          opposed(source, target));
}

bool WorldInstance::is_allied_mob_body(const EntityProfile& profile) const {
  return profile.kind == EntityKind::mob &&
         (is_friendly_body(profile) ||
          (catalog_ && profile.mob != Mob::none &&
           catalog_->mob_behavior(profile.mob).aggro == MobAggro::ally));
}

bool WorldInstance::is_hostile_mob_body(const EntityProfile& profile) const {
  return profile.kind == EntityKind::mob && !is_allied_mob_body(profile);
}

void WorldInstance::resolve_contacts(double dt) {
  std::vector<std::size_t> candidates;
  std::vector<core::EntityId> spent_projectiles;
  std::vector<core::EntityId> broken_petals;
  std::vector<core::EntityId> lightning_hits;
  bool indexed = false;
  // Separate swept bounds keep visibility, body collisions, and projectile
  // candidate ordering unchanged. Reuse the regular index for legacy targets.
  std::optional<core::QuadTree> petal_hitbox_index;
  std::vector<std::size_t> hitbox_candidates;
  std::vector<std::size_t> merged;
  const auto shape_for = [this](const EntityProfile& profile) {
    if (profile.map_object != MapObjectKind::none || !is_hostile_mob_body(profile)) {
      return MobHitbox{};
    }
    return experimental_mob_hitbox(profile.mob);
  };
  const auto build_hitbox_index = [&] {
    std::vector<std::pair<std::size_t, core::Aabb>> boxes;
    auto bounds = map_->bounds();
    for (const auto& [target, profile] : profiles_) {
      const auto shape = shape_for(profile);
      if (shape.parts.empty()) continue;
      if (const auto* body = store_.find(target); body && body->alive) {
        const auto box = swept_disc_bounds(profile.previous_position, body->position,
                                           profile.radius * std::max(1.0, shape.bound_ratio));
        boxes.emplace_back(target.slot, box);
        bounds.min_x = std::min(bounds.min_x, box.min_x);
        bounds.min_y = std::min(bounds.min_y, box.min_y);
        bounds.max_x = std::max(bounds.max_x, box.max_x);
        bounds.max_y = std::max(bounds.max_y, box.max_y);
      }
    }
    petal_hitbox_index.emplace(bounds, 16, 8);
    for (const auto& [slot, box] : boxes) petal_hitbox_index->insert(slot, box);
  };

  const auto native_missile = [&](const EntityProfile& source) {
    if (!combat_rules_.native_missile_durability || source.kind != EntityKind::projectile ||
        !source.hostile || source.owner.valid() || source.projectile_attached || source.native_web ||
        source.lifetime <= 0) return false;
    // The existing candidate maps 1/2/3/6/7 to Dandelion, Hornet,
    // Scorpion, Mantis and Wasp. Web, Pearl, modded and allied shots stay out.
    switch (source.native_projectile_type) {
      case 1: case 2: case 3: case 6: case 7: return true;
      default: return false;
    }
  };
  const auto independent_interceptor = [](const EntityProfile& defender) {
    // Continue to run the separate Lightning discharge / Glass cooldown
    // branches. We do not apply another direct retaliation from them.
    return defender.kind == EntityKind::petal &&
           (defender.petal == Petal::lightning || defender.petal == Petal::glass);
  };
  const auto contact_base = [&](const EntityProfile& source, bool orbiting, core::LifeId source_life) {
    double damage = source.damage;
    if (orbiting) {
      damage *= petal_behavior(source.petal).param("damageMultiplier", 1);
    }
    if (source.petal == Petal::triangle) {
      if (const auto* rules = definition_for_rarity(Petal::triangle, source.rarity)) {
        const auto attr = [&](const char* key, double fallback) {
          const auto row = rules->attributes.find(key);
          return row == rules->attributes.end() ? fallback : row->second;
        };
        const auto boost_rarity = static_cast<std::uint32_t>(attr(
            "triangle_boost_rarity_index", client_rarity(source.rarity)));
        int count = 0;
        for (const auto& slot : petal_slots_) {
          if (slot.owner_life == source_life && petal_enabled(slot) &&
              slot.kind == Petal::triangle &&
              slot.copy_index == 0 && client_rarity(slot.rarity) == boost_rarity) ++count;
        }
        if (client_rarity(source.rarity) == boost_rarity) count = std::max(0, count - 1);
        damage = attr("triangle_base_damage", source.damage) +
                 attr("triangle_bonus_damage", 0) * count;
      }
    }
    return damage;
  };
  const auto contact_payload = [&](DamageEvent& event, const EntityProfile& source) {
    event.slow_factor = source.slow_on_hit;
    event.slow_seconds = source.slow_seconds;
    event.slow_electric = source.slow_electric;
    event.slow_rarity = source.rarity;
    event.armor_debuff = source.armor_debuff_on_hit;
    event.armor_debuff_seconds = source.armor_debuff_seconds;
    event.armor_debuff_stacks = source.armor_debuff_stacks;
    event.heal_reduction = source.heal_reduction_on_hit;
    event.heal_reduction_seconds = source.heal_reduction_seconds;
    event.poison_dps = source.poison_on_hit;
    event.poison_seconds = source.poison_seconds;
    event.poison_mob = source.mob;
    if (const auto* origin = profile(source.projectile_source); origin) {
      event.poison_mob = origin->mob;
    }
    if (source.kind == EntityKind::player) {
      const auto talents = talent_stats(source.owner);
      event.poison_dps = std::max(event.poison_dps, source.damage * talents.body_poison);
      if (talents.body_poison > 0) event.poison_seconds = talents.body_poison_seconds;
    }
    event.chain = source.chain_bounces;
    event.chain_damage = source.chain_damage;
    event.knockback = source.knockback_amount;
  };

  for (auto& [entity, value] : profiles_) {
    auto* first_profile = &value;
    const bool orbiting_petal = first_profile->kind == EntityKind::petal &&
                               (first_profile->orbit || first_profile->web_flight);
    const bool ground_pollen = first_profile->kind == EntityKind::petal &&
                               !first_profile->orbit && first_profile->petal == Petal::pollen &&
                               first_profile->lifetime > elapsed_;
    const bool ground_honey = first_profile->kind == EntityKind::petal &&
                              !first_profile->orbit && first_profile->petal == Petal::honey;
    const bool ground_uranium = first_profile->kind == EntityKind::petal &&
                                !first_profile->orbit && first_profile->petal == Petal::uranium &&
                                first_profile->lifetime > elapsed_;
    const bool projectile = first_profile->kind == EntityKind::projectile;
    const auto* projectile_source = projectile ? profile(first_profile->projectile_source) : nullptr;
    const bool summon_projectile = projectile && first_profile->owner.valid() &&
        (first_profile->native_projectile_type != 0 ||
         (projectile_source && projectile_source->kind == EntityKind::mob &&
          projectile_source->owner == first_profile->owner));
    const bool petal_projectile = projectile && !summon_projectile &&
        first_profile->owner_life.valid() &&
        (first_profile->petal == Petal::missile || first_profile->petal == Petal::magic_missile ||
         first_profile->petal == Petal::mecha_missile || first_profile->petal == Petal::blueberries);
    const bool player = first_profile->kind == EntityKind::player;
    const bool summon = first_profile->kind == EntityKind::mob && is_friendly_body(*first_profile);
    if (!orbiting_petal && !ground_pollen && !ground_honey && !ground_uranium &&
        !projectile && !player && !summon) {
      continue;
    }
    const auto* first = store_.find(entity);
    if (!first || !first->alive) {
      continue;
    }
    if (first_profile->petal == Petal::glass) {
      std::erase_if(first_profile->contact_cooldowns,
                    [&](const auto& pair) { return pair.second <= elapsed_; });
    }
    if (projectile && (first_profile->projectile_attached ||
                       (!first_profile->owner.valid() && !first_profile->hostile))) {
      continue;
    }
    const bool hostile_projectile = projectile && first_profile->hostile;
    const bool durable_missile = native_missile(*first_profile);
    if (projectile && first_profile->lifetime <= 0) {
      continue;
    }

    if ((player &&
         (first_profile->status.burrow_until > elapsed_ || map_->shortcut(first->position))) ||
        mob_underground(entity)) {
      continue;
    }
    const auto previous = first_profile->previous_position;
    const double envelope = first_profile->radius + combat_rules_.mob_speed + mob_radius;
    const core::Aabb broad{std::min(previous.x, first->position.x) - envelope,
                           std::min(previous.y, first->position.y) - envelope,
                           std::max(previous.x, first->position.x) + envelope,
                           std::max(previous.y, first->position.y) + envelope};
    if (!indexed) {
      rebuild_index(false);
      indexed = true;
    }
    entity_index_.query(broad, candidates);
    const bool shape_contact = combat_rules_.experimental_petal_hitboxes &&
                               orbiting_petal && !first_profile->hostile;
    if (shape_contact) {
      if (!petal_hitbox_index) build_hitbox_index();
      petal_hitbox_index->query(swept_disc_bounds(previous, first->position,
                                                  first_profile->radius), hitbox_candidates);
      // Each logical mob can occur in both indexes. Keep slot ordering and
      // run retaliation/damage exactly once for that pair.
      if (!hitbox_candidates.empty()) {
        merged.clear();
        std::set_union(candidates.begin(), candidates.end(), hitbox_candidates.begin(),
                       hitbox_candidates.end(), std::back_inserter(merged));
        candidates.swap(merged);
      }
    }
    if (projectile) {
      std::stable_sort(candidates.begin(), candidates.end(), [&](auto left, auto right) {
        const auto* left_body = store_.find_slot(left);
        const auto* right_body = store_.find_slot(right);
        return segment_fraction(previous, first->position, left_body->position) <
               segment_fraction(previous, first->position, right_body->position);
      });
    }
    for (const auto candidate : candidates) {
      const auto* second = store_.find_slot(candidate);
      if (!second || !second->alive || second->id == entity) {
        continue;
      }
      const auto target = second->id;
      const auto* second_profile = profile(target);
      if (!second_profile) {
        continue;
      }
      if (second_profile->kind == EntityKind::drop) {
        continue;
      }
      if (second_profile->kind == EntityKind::player &&
          (second_profile->status.burrow_until > elapsed_ || map_->shortcut(second->position)))
        continue;
      if (mob_underground(target)) {
        continue;
      }

      bool valid_target{};
      // A PvE pair (petal/summon against a wild mob) needs an explicit
      // retaliation. In PvP each side has its OWN attacking pass. Never run
      // the PvE rebound or multi-hit mob loop again for these pairs.
      const bool opposing_side = !hostile_projectile && !first_profile->hostile &&
          (first_profile->owner.valid() || summon) && is_friendly_target_body(*second_profile) &&
          opposed(first_profile->owner, *second_profile);
      if (opposing_side) {
        valid_target = second_profile->health > 0 && !second_profile->native_web &&
                       second_profile->petal != Petal::corruption &&
                       first_profile->petal != Petal::corruption;
      } else if (ground_pollen || ground_honey || ground_uranium) {
        valid_target = first_profile->hostile
                           ? is_friendly_target_body(*second_profile)
                           : is_hostile_mob_body(*second_profile) ||
                                 (second_profile->kind == EntityKind::projectile && second_profile->hostile);
      } else if (hostile_projectile) {
        valid_target = is_friendly_target_body(*second_profile) &&
                       !(second_profile->kind == EntityKind::petal && !second_profile->orbit &&
                         !second_profile->web_flight) &&
                       second_profile->kind != EntityKind::projectile;
        if (second_profile->kind == EntityKind::player) {
          valid_target = true;
        }
      } else if (summon || first_profile->owner.valid() || player || orbiting_petal) {
        // Mounted seeds/missiles have their own HP, just like released shots.
        // Keeping them out of the attacking-projectile pass must not exclude
        // them from ordinary flower, petal and interceptor damage.
        valid_target = is_hostile_mob_body(*second_profile) ||
                       (second_profile->kind == EntityKind::projectile && second_profile->hostile &&
                        second_profile->health > 0 && !second_profile->native_web);
        if ((summon || summon_projectile) && valid_target && second_profile->mob != Mob::none) {
          const auto allegiance = catalog_->mob_behavior(second_profile->mob).aggro;
          valid_target = allegiance != MobAggro::npc && !summon_excluded(second_profile->mob);
        }
      }
      if (!valid_target) {
        continue;
      }
      // Let the missile's swept pass own ordinary pairs; the reverse walk
      // uses only a local broadphase and would miss fast crossing shots.
      if ((player || summon || orbiting_petal) && !independent_interceptor(*first_profile) &&
          native_missile(*second_profile)) continue;
      if (durable_missile && second_profile->kind == EntityKind::player &&
          respawn_guarded(*second_profile)) continue;
      if (first_profile->petal == Petal::glass &&
          first_profile->contact_cooldowns.contains(target)) continue;
      if (first_profile->ignore.valid() && first_profile->ignore == target) {
        continue;
      }
      const auto shape = shape_contact ? shape_for(*second_profile) : MobHitbox{};
      const bool overlaps_target = shape.parts.empty()
          ? swept_overlap(previous, first->position, second_profile->previous_position,
                          second->position, first_profile->radius + second_profile->radius)
          : swept_mob_hitbox(previous, first->position, first_profile->radius,
                              second_profile->previous_position, second->position,
                              second_profile->previous_facing, second->facing,
                              second_profile->radius, shape);
      if (!overlaps_target) continue;

      const auto cause = projectile       ? "projectile-contact"
                         : orbiting_petal || ground_pollen || ground_honey || ground_uranium
                             ? "petal-contact"
                                          : "body-contact";
      const auto source_life = first_profile->owner_life.valid() ? first_profile->owner_life
                                                               : first->life;
      record("collision", second->id, second->life, second->position, 0, cause, first->id,
             first_profile->owner, source_life);
      if (orbiting_petal && first_profile->petal == Petal::lightning) {
        spawn_lightning(first->id, first_profile->owner, source_life, second->position,
                        first_profile->chain_damage, first_profile->chain_bounces, 260, 0.3);
        broken_petals.push_back(first->id);
        break;
      }
      if (first_profile->petal == Petal::glass) {
        first_profile->contact_cooldowns[target] = elapsed_ + 1;
      }
      DamageEvent hit;
      hit.target = second->id;
      hit.attacker = first->id;
      hit.owner = first_profile->owner;
      hit.attacker_life = source_life;
      const double damage = contact_base(*first_profile, orbiting_petal, source_life);
      // Keep the private projectile exchanges; normal orbiting petals also
      // trade up to ten hits per tick, alternating recharge/remaining health.
      // Glass's explicit cooldown and ground effects stay single-hit.
      const bool exchange = !opposing_side && (petal_projectile || durable_missile ||
          (orbiting_petal && first_profile->petal != Petal::glass &&
           second_profile->kind == EntityKind::mob));
      hit.amount = exchange ? -damage : -contact_damage(*first_profile, damage);
      if (exchange) { hit.contact_petal = first->id; hit.contact_mob = second->id; }
      hit.native_missile_contact = durable_missile;
      if (projectile) hit.projectile_death_source = first_profile->projectile_death_source;
      hit.kind = first_profile->petal == Petal::mjolnir || first_profile->petal == Petal::blueberries ? DamageKind::lightning : DamageKind::physical;
      if (first_profile->petal == Petal::blueberries) {
        record("lightning-arc", target, second->life, second->position, -hit.amount,
               "blueberries", first->id, first_profile->owner, source_life);
        events_.back().source_position = first->position;
      }
      hit.cause = cause;
      // A spent projectile can be erased before the queued hit settles.
      // Keep only the direct attack type, never a pre-scaled damage amount:
      // poison and chain events still resolve through their own paths.
      if (combat_rules_.typed_petal_projectiles && projectile && !summon_projectile &&
          !first_profile->hostile && first_profile->owner.valid() &&
          first_profile->owner_life.valid() &&
          (!first_profile->projectile_source.valid() ||
           (projectile_source && projectile_source->kind == EntityKind::player))) {
        const auto attack = catalog_combat_types(first_profile->petal, first_profile->rarity).attack;
        if (attack && (*attack == AttackType::lightning) == (hit.kind == DamageKind::lightning)) {
          const auto ability = petal_behavior(first_profile->petal).ability;
          if (ability == PetalAbility::projectile || ability == PetalAbility::multi_projectile ||
              ability == PetalAbility::bouncing_projectile)
            hit.projectile_attack = attack;
        }
      }
      contact_payload(hit, *first_profile);
      if (!exchange && first_profile->petal == Petal::dice && first_profile->owner_life.valid()) {
        const double chance = std::clamp(0.05 + 0.04 * player_stats(first_profile->owner_life).luck, 0.0, 1.0);
        if (rng_.unit(core::RngStream::effects) < chance) {
          hit.amount *= 35;
          record("dice-critical", first->id, first->life, first->position, -hit.amount, "luck");
        }
      }
      if (!exchange) apply_damage(hit);
      DamageEvent rebound;
      if (first_profile->chain_bounces > 0) {
        lightning_hits.push_back(second->id);
      }

      if (durable_missile && !independent_interceptor(*second_profile) &&
          second_profile->ignore != first->id) {
        const auto defender_life = second_profile->owner_life.valid() ? second_profile->owner_life
                                                                      : second->life;
        const bool petal = second_profile->kind == EntityKind::petal;
        rebound.target = first->id;
        rebound.attacker = second->id;
        rebound.owner = second_profile->owner;
        rebound.attacker_life = defender_life;
        rebound.amount = -contact_base(*second_profile, petal, defender_life);
        rebound.kind = second_profile->petal == Petal::mjolnir ||
                       second_profile->petal == Petal::blueberries
                           ? DamageKind::lightning : DamageKind::physical;
        rebound.cause = petal ? "petal-contact" : "body-contact";
        contact_payload(rebound, *second_profile);
        rebound.contact_petal = first->id;
        rebound.contact_mob = second->id;
        rebound.native_missile_contact = true;
      }
      if (!opposing_side && (!projectile || petal_projectile)) {
        if (second_profile->kind == EntityKind::mob ||
            (petal_projectile && second_profile->kind == EntityKind::projectile) ||
            (ground_pollen && second_profile->damage > 0)) {
          DamageEvent retaliation;
          retaliation.target = first->id;
          retaliation.attacker = second->id;
          retaliation.owner = second_profile->owner;
          retaliation.attacker_life = second_profile->owner_life.valid()
                                         ? second_profile->owner_life : second->life;
          retaliation.amount = -contact_damage(*second_profile, second_profile->damage);
          retaliation.kind = second_profile->mob == Mob::jellyfish
                                 ? DamageKind::lightning : DamageKind::physical;
          retaliation.cause = "mob-contact";
          retaliation.poison_dps = second_profile->poison_on_hit;
          retaliation.poison_seconds = second_profile->poison_seconds;
          retaliation.poison_mob = second_profile->mob;
          if (exchange) {
            retaliation.contact_petal = first->id; retaliation.contact_mob = second->id;
            rebound = retaliation;
          } else apply_damage(retaliation);
          if ((player || summon) && !respawn_guarded(*first_profile) &&
              (second_profile->mob == Mob::firefly || second_profile->mob == Mob::firefly_magic)) {
            auto brain = mob_brains_.find(second->id);
            if (brain != mob_brains_.end() && elapsed_ + 1e-9 >= brain->second.lightning_timer) {
              const auto& rules = mob_definition(second_profile->mob).rarities[second_profile->rarity];
              if (rules && rules->attributes.contains("lightning")) {
                const int bounces = rules->attributes.contains("bounces")
                    ? static_cast<int>(rules->attributes.at("bounces")) : 5;
                spawn_lightning(second->id, second_profile->owner, second->life,
                    second->position, rules->attributes.at("lightning"), bounces,
                    brain->second.behavior->mechanic("lightningChainRadius", 360), 0.35, first->id);
                // Repeated-contact cooldown is not exposed by the capture/wiki.
                brain->second.lightning_timer = elapsed_ +
                    brain->second.behavior->mechanic("lightningContactInterval", 1);
              }
            }
          }
        }
      }
      if (exchange) {
        const int limit = !durable_missile && second_profile->kind == EntityKind::mob ? 10 : 1;
        for (int i = 0; i < limit; ++i) {
          apply_damage(hit);
          if (rebound.target.valid()) apply_damage(rebound);
        }
      }
      if (projectile) {
        if (durable_missile) continue;  // Lifetime or zero HP retires the entity.
        if (petal_projectile) {
          record("projectile-hit", first->id, first->life, first->position, 0, "projectile-contact");
          continue;
        }
        spent_projectiles.push_back(first->id);
        if (first_profile->chain_bounces > 0) {
          lightning_hits.push_back(second->id);
        }
        break;
      }
    }
  }
  resolve_body_collisions(dt);
  for (const auto entity : spent_projectiles) {
    auto* body = store_.find(entity);
    auto* value = profile(entity);
    if (body) {
      record("projectile-hit", entity, body->life, body->position, 0, "projectile-contact");
      if (value && value->chain_bounces > 0) {
        // Chain lightning travels from the impact.
        // The hit target already queued its own damage above.
      }
    }
    erase_entity(entity);
  }
  for (const auto entity : broken_petals) {
    break_petal(entity, "lightning-contact");
  }
  (void)lightning_hits;
}

void WorldInstance::apply_petal_on_hit(core::LifeId life) {
  if (petals_disabled(life)) return;
  for (auto& slot : petal_slots_) {
    if (slot.owner_life != life || slot.kind != Petal::battery || !petal_enabled(slot) ||
        slot.charges <= 0 || !profile(slot.entity)) {
      continue;
    }
    const auto& behavior_value = petal_behavior(slot.kind);
    if (!behavior_value.defined) {
      continue;
    }
    if (behavior_value.ability == PetalAbility::lightning &&
        behavior_value.activation == PetalActivation::on_hit) {
      const auto* player = players_.find_life(life);
      const auto* owner = player ? store_.find(player->body) : nullptr;
      if (!player || !owner) {
        continue;
      }
      double damage = slot.damage;
      int bounces = 3;
      if (const auto* rules = definition_for_rarity(slot.kind, slot.rarity); rules != nullptr) {
        if (const auto found = rules->attributes.find("lightning");
            found != rules->attributes.end()) {
          damage = found->second;
        }
        if (const auto found = rules->attributes.find("bounces");
            found != rules->attributes.end()) {
          bounces = static_cast<int>(found->second);
        }
      }
      // Battery survivors keep moving past the recorded arc. Do not apply a
      // fixed shock timer or clear their existing pursuit/collision velocity.
      if (spawn_lightning(slot.entity, player->account, life, owner->position, damage,
                          std::max(1, bounces), behavior_value.param("range", 600), 0)) {
        --slot.charges;
        // Resolve this discharge before a later equipped Battery can target
        // a mob that just died. Lightning cannot itself trigger a Battery.
        apply_health_changes();
        if (slot.charges == 0) break_petal(slot.entity, "battery-charges");
      }
    }
  }
}

void WorldInstance::apply_petal_on_death(core::LifeId life) {
  if (petals_disabled(life)) return;
  for (const auto& slot : petal_slots_) {
    if (slot.owner_life != life || slot.kind == Petal::none || !petal_enabled(slot)) {
      continue;
    }
    const auto& behavior_value = petal_behavior(slot.kind);
    if (!behavior_value.defined) {
      continue;
    }
    if (behavior_value.ability != PetalAbility::revive &&
        behavior_value.ability != PetalAbility::undead) {
      continue;
    }
    if (behavior_value.activation != PetalActivation::on_death &&
        behavior_value.activation != PetalActivation::passive) {
      continue;
    }
    record("petal-on-death", slot.entity, life, {}, 0, std::string(petal_sid(slot.kind)));
    break;
  }
}

void WorldInstance::apply_health_changes() {
  std::vector<DamageEvent> changes;
  changes.swap(pending_health_);
  for (auto& change : changes) {
    if (const auto* segment = profile(change.target); segment && segment->health_owner.valid()) {
      change.target = segment->health_owner;
    }
  }
  const auto contacts = std::stable_partition(changes.begin(), changes.end(),
      [](const auto& event) { return !event.contact_petal.valid(); });
  std::stable_sort(changes.begin(), contacts,
                   [](const auto& left, const auto& right) {
                     if (left.target != right.target) {
                       return left.target < right.target;
                     }
                     if (left.attacker != right.attacker) {
                       return left.attacker < right.attacker;
                     }
                     return left.amount < right.amount;
                   });
  std::vector<DamageEvent> followups;
  // Relic is a link, not an indiscriminate redirect to everyone in sight.
  // Native tabs, ordinary and Eternal wearers share a bounded, non-transitive
  // team link. Wild termites are never on a flower's side.
  std::set<core::LifeId> relic_wearers, aura_players;
  std::vector<core::LifeId> relic_auras;
  const bool has_damage = std::ranges::any_of(changes, [](const auto& change) {
    return change.amount < 0 && !change.psionic_shared && !change.nonlethal_self_cost;
  });
  const bool has_wearer_heal = combat_rules_.relic_wearer_healing &&
      std::ranges::any_of(changes, [&](const auto& change) {
        if (change.amount <= 0 || change.psionic_shared) return false;
        const auto* recipient = profile(change.target);
        return recipient && recipient->kind == EntityKind::player;
      });
  if (has_damage || has_wearer_heal) {
    for (const auto& slot : petal_slots_) {
      if (slot.kind != Petal::relic || !petal_enabled(slot) || petals_disabled(slot.owner_life))
        continue;
      relic_wearers.insert(slot.owner_life);
      if (has_damage && slot.rarity >= Rarity::eternal) relic_auras.push_back(slot.owner_life);
    }
  }
  const auto allied = [&](const EntityProfile& first, const EntityProfile& second) {
    if (!first.owner.valid() || !second.owner.valid())
      return !first.owner.valid() && !second.owner.valid();
    return relation(first.owner, second.owner) == Relation::ally;
  };
  for (const auto aura_life : relic_auras) {
    const auto* source = players_.find_life(aura_life);
    const auto* source_body = source ? store_.find(source->body) : nullptr;
    const auto* source_profile = source ? profile(source->body) : nullptr;
    if (!source_body || !source_profile || source_profile->health <= 0) continue;
    for (const auto& [account, player] : players_.records()) {
      (void)account;
      const auto* body = store_.find(player.body);
      const auto* candidate = profile(player.body);
      if (player.phase == sim::PlayerPhase::alive && body && candidate &&
          candidate->health > 0 && allied(*source_profile, *candidate) &&
          (body->position - source_body->position).squared_length() <= 2000 * 2000)
        aura_players.insert(player.life);
    }
  }
  bool indexed_psionics = false;
  const auto index_psionics = [&] {
    if (!indexed_psionics) { rebuild_index(false); indexed_psionics = true; }
  };
  std::vector<std::size_t> psionic_candidates;
  std::vector<core::EntityId> psionic_neighbors;
  const auto connected = [&](const EntityProfile& candidate, bool healing) {
    // The current healing tooltip specifically names other wearers. Do not infer
    // a healing aura for unequipped flowers or wild/summoned termites from it.
    if (candidate.kind == EntityKind::mob) return !healing && is_psionic_mob(candidate.mob);
    return candidate.kind == EntityKind::player &&
           (relic_wearers.contains(candidate.owner_life) ||
            (!healing && aura_players.contains(candidate.owner_life)));
  };
  // Different poison sources in the same interval share each Lotus's finite
  // DPS budget. Cotton and Lotus are visited in active-loadout order below.
  std::map<std::tuple<core::EntityId, std::size_t, double>, double> lotus_budgets;
  bool exchange_active = false;
  double native_rebound_fraction = 1;
  for (auto change : changes) {
    if (change.contact_petal.valid()) {
      const auto* shot = profile(change.contact_petal);
      const auto* defender = profile(change.contact_mob);
      const auto* target_health = defender;
      if (defender && defender->health_owner.valid()) target_health = profile(defender->health_owner);
      const EntityProfile* dice_source = nullptr;
      if (change.attacker == change.contact_petal) {
        exchange_active = shot && shot->health > 0 && target_health && target_health->health > 0;
        if (!exchange_active) continue;
        change.amount = -contact_damage(*shot, -change.amount);
        dice_source = shot;
        if (change.native_missile_contact) {
          // Read both fractions before either side settles. A later pair
          // sees the remaining HP and cannot hit with a destroyed missile.
          native_rebound_fraction = contact_damage(*defender, 1);
          if (const auto* body = store_.find(change.contact_petal))
            record("projectile-hit", body->id, body->life, body->position, 0, "projectile-contact");
        }
      } else {
        if (!exchange_active || !shot || shot->health <= 0 || !target_health) continue;
        if (change.native_missile_contact) {
          change.amount *= native_rebound_fraction;
          dice_source = defender;
        }
      }
      if (dice_source && dice_source->petal == Petal::dice && dice_source->owner_life.valid()) {
        const double chance = std::clamp(0.05 + 0.04 * player_stats(dice_source->owner_life).luck, 0.0, 1.0);
        if (rng_.unit(core::RngStream::effects) < chance) {
          change.amount *= 35;
          record("dice-critical", change.attacker, dice_source->owner_life,
                 store_.find(change.attacker)->position, -change.amount, "luck");
        }
      }
    }
    auto* target = store_.find(change.target);
    auto* value = profile(change.target);
    if (!target || !target->alive || !value || !std::isfinite(change.amount)) {
      continue;
    }
    if (combat_rules_.wild_beetle_undead && value->kind == EntityKind::mob &&
        value->status.undead_until > 0 && (value->health <= 0 || change.amount > 0)) {
      // No heal after fatal transition, including queued heals on its expiry tick.
      continue;
    }
    // The ordinary contact amount already reflects Claw's remaining durability.
    // Decide the flat bonus here (not when contacts are queued): a preceding
    // exchange in this same tick may already have crossed the health threshold.
    if (combat_rules_.claw_contact_bonus && change.kind == DamageKind::physical &&
        change.amount <= 0 && !change.psionic_shared && change.cause == "petal-contact") {
      const auto* claw = profile(change.attacker);
      if (claw && claw->kind == EntityKind::petal && claw->petal == Petal::claw) {
        if (value->health > 0.8 * value->max_health) {
          if (const auto* tier = definition_for_rarity(Petal::claw, claw->rarity)) {
            const auto bonus = tier->attributes.find("extra_damage");
            if (bonus != tier->attributes.end()) change.amount -= bonus->second;
          }
        }
        if (value->kind == EntityKind::player ||
            (value->kind == EntityKind::mob &&
             (value->mob == Mob::mecha_flower || value->mob == Mob::gambler)))
          change.amount *= 0.5;
      }
    }
    if (change.amount < 0 && value->kind == EntityKind::petal) {
      const auto* rules = definition_for_rarity(value->petal, value->rarity);
      if (rules && !rules->health) continue;
    }

    // An attack can carry poison, slow or armor loss even with zero direct
    // damage. Reject it before attaching effects, without rejecting heals.
    if (value->kind == EntityKind::player && change.amount <= 0 &&
        (respawn_guarded(*value) ||
         (change.amount < 0 && elapsed_ + 1e-9 < value->status.invulnerable_until))) {
      record("damage-blocked", target->id, target->life, target->position, 0, "respawn-protection",
             change.attacker, change.owner, change.attacker_life);
      continue;
    }
    if (value->kind == EntityKind::player && change.amount < 0 &&
        ((value->status.burrow_until > elapsed_ && change.cause != "sponge-destroyed" &&
           change.cause != "sponge-repayment") || map_->shortcut(target->position))) continue;
    double damage_multiplier = 1;
    if (value->kind == EntityKind::mob) {
      if (value->mob == Mob::fire_ant_burrow && change.amount <= 0) {
        record("damage-blocked", target->id, target->life, target->position, 0,
               "fire-ant-swarm", change.attacker, change.owner, change.attacker_life);
        continue;
      }
      // Read the catalog directly: effects can arrive before the first AI tick.
      if (catalog_ && change.amount <= 0 &&
          behavior(value->mob).mechanic("invulnerable", 0) != 0) {
        record("damage-blocked", target->id, target->life, target->position, 0,
               "invulnerable", change.attacker, change.owner, change.attacker_life);
        continue;
      }
      const auto brain = mob_brains_.find(target->id);
      if (brain != mob_brains_.end() && brain->second.underground && change.amount < 0 &&
          change.kind != DamageKind::poison && change.kind != DamageKind::radiation) continue;
      if (brain != mob_brains_.end() && brain->second.behavior) {
        const auto& defense = *brain->second.behavior;
        if (defense.defends(MobDefenseKind::immune_poison) && change.kind == DamageKind::poison) {
          record("damage-blocked", target->id, target->life, target->position, 0, "immune-poison",
                 change.attacker, change.owner, change.attacker_life);
          continue;
        }
        if (defense.defends(MobDefenseKind::immune_lightning) &&
            change.kind == DamageKind::lightning) {
          record("damage-blocked", target->id, target->life, target->position, 0,
                 "immune-lightning", change.attacker, change.owner, change.attacker_life);
          continue;
        }
        // Older catalogs modeled the termite link as flat 98% mitigation.
        // Never stack that placeholder on top of the actual shared damage.
        if (!is_psionic_mob(value->mob) && defense.defends(MobDefenseKind::damage_mitigation)) {
          auto& state = brain->second;
          const auto& rarity_rules = mob_definition(value->mob).rarities[value->rarity];
          const auto attribute = [&](std::string_view key, double fallback) {
            if (rarity_rules) {
              const auto found = rarity_rules->attributes.find(std::string(key));
              if (found != rarity_rules->attributes.end()) return found->second;
            }
            return fallback;
          };
          const int maximum = std::max(0, static_cast<int>(
              attribute("charges", defense.mechanic("charges", 3.0))));
          const double interval = std::max(0.001,
              attribute("interval", defense.mechanic("chargeReloadSeconds", 1.0)));
          if (!state.mitigation_initialized) {
            state.mitigation_initialized = true;
            state.mitigation_charges = maximum;
          } else if (state.mitigation_charges < maximum &&
                     elapsed_ + 1e-9 >= state.mitigation_timer) {
            const int due = 1 + static_cast<int>(
                std::floor((elapsed_ - state.mitigation_timer + 1e-9) / interval));
            state.mitigation_charges = std::min(maximum, state.mitigation_charges + due);
            state.mitigation_timer += due * interval;
          }
          if (state.mitigation_charges > 0 && change.amount < 0) {
            const double keep =
                std::clamp(1.0 + defense.mechanic("mitigationPercent", -98.0) / 100.0, 0.0, 1.0);
            record("damage-mitigated", target->id, target->life, target->position,
                   -change.amount * (1 - keep), "charges", change.attacker, change.owner,
                   change.attacker_life);
            if (state.mitigation_charges == maximum) {
              state.mitigation_timer = elapsed_ + interval;
            }
            --state.mitigation_charges;
            damage_multiplier = keep;
          }
        }
      }
    }
    // Ghosts are only damageable by flowers that carry ghost vision.
    if (value->kind == EntityKind::mob && value->invisible && change.amount < 0) {
      bool sees = false;
      if (change.owner.valid()) {
        if (const auto* owner = players_.find_account(change.owner)) {
          for (const auto& slot : petal_slots_) {
            if (slot.owner_life != owner->life || !petal_enabled(slot) ||
                petals_disabled(owner->life)) {
              continue;
            }
            if (slot.kind == Petal::goggles) {
              sees = true;
            }
          }
        }
      }
      if (!sees) {
        record("damage-blocked", target->id, target->life, target->position, 0, "invisible",
               change.attacker, change.owner, change.attacker_life);
        continue;
      }
    }
    if (change.amount < 0 && value->evasion > 0 && change.kind == DamageKind::physical) {
      const double roll = rng_.unit(core::RngStream::effects);
      if (roll < value->evasion) {
        record("damage-dodged", target->id, target->life, target->position, 0, "evasion",
               change.attacker, change.owner, change.attacker_life);
        continue;
      }
    }

    // Use the existing bounded, non-transitive link. Damage is split before
    // armor/Sponge; healing is split before each recipient's debuff/HP cap.
    // Secondary events carry only this installment and cannot fan out again.
    const bool healing_link = combat_rules_.relic_wearer_healing && change.amount > 0 &&
                              relic_wearers.size() > 1;
    const bool damage_link = change.amount < 0 && !change.nonlethal_self_cost &&
                             change.cause != "sponge-repayment" &&
                             change.cause != "sponge-destroyed" && change.cause != "salt-reflect";
    if ((damage_link || healing_link) && !change.psionic_shared && connected(*value, healing_link)) {
      const double radius = value->kind == EntityKind::mob
          ? behavior(value->mob).mechanic("psionicRadius", 2000) : 2000;
      psionic_neighbors.clear();
      const auto consider = [&](const auto* other) {
        const auto* candidate = other ? profile(other->id) : nullptr;
        if (!other || other->id == target->id || !other->alive || !candidate ||
            candidate->health <= 0 || !connected(*candidate, healing_link) ||
            !allied(*value, *candidate) ||
            (other->position - target->position).squared_length() > radius * radius) return;
        psionic_neighbors.push_back(other->id);
      };
      if (healing_link) {
        // A continuous Leaf heal need not rebuild/query the entire mob index.
        for (const auto life : relic_wearers)
          if (const auto* player = players_.find_life(life)) consider(store_.find(player->body));
      } else {
        index_psionics();
        entity_index_.query(core::aabb_around(target->position, radius), psionic_candidates);
        for (const auto slot : psionic_candidates) consider(store_.find_slot(slot));
      }
      if (!psionic_neighbors.empty()) {
        change.amount /= static_cast<double>(psionic_neighbors.size() + 1);
        for (const auto other : psionic_neighbors) {
          DamageEvent split;
          split.target = other;
          split.attacker = change.attacker;
          split.owner = change.owner;
          split.attacker_life = change.attacker_life;
          split.amount = change.amount;
          split.kind = change.kind;
          split.cause = change.cause;
          split.armor_pierce = change.armor_pierce;
          split.lifesteal = change.lifesteal;
          split.interval_seconds = change.interval_seconds;
          split.interval_start = change.interval_start;
          split.projectile_attack = change.projectile_attack;
          split.psionic_shared = true;
          followups.push_back(split);
        }
        record("psionic-split", target->id, target->life, target->position, std::abs(change.amount),
               healing_link ? "healing-connection" : "connection",
               change.attacker, change.owner, change.attacker_life);
      }
    }

    if (change.amount > 0) {
      // Healing: reduced by the Dandelion missile debuff, clamped to max health,
      // and the surplus converted to shield by an Amulet-style petal.
      double heal = change.amount;
      if (heal > 0) {
        heal *= std::clamp(1.0 - value->status.heal_reduction, 0.0, 1.0);
      }
      const double before = value->health;
      value->health = std::clamp(before + heal, 0.0, value->max_health);
      const double applied_heal = value->health - before;
      // Project the final healing tick, rather than waiting for the next AI pass.
      if (combat_rules_.calibrated_starfish_recovery && value->mob == Mob::starfish &&
          value->health >= value->max_health) {
        if (auto it = mob_brains_.find(target->id); it != mob_brains_.end()) {
          it->second.defensive = false;
        }
      }
      if (applied_heal > 0) {
        record("health-change", target->id, target->life, target->position, applied_heal,
               change.cause, change.attacker, change.owner, change.attacker_life);
      }
      const auto life_stats = stats_.find(target->life);
      if (life_stats != stats_.end() && life_stats->second.shield_conversion > 0) {
        const double overheal = heal - applied_heal;
        if (overheal > 0) {
          const double granted = overheal * life_stats->second.shield_conversion;
          value->status.shield = std::min(value->max_health, value->status.shield + granted);
          value->status.shield_max = std::max(value->status.shield_max, value->status.shield);
          record("shield-grant", target->id, target->life, target->position, granted, "overheal",
                 change.attacker, change.owner, change.attacker_life);
        }
      }
      continue;
    }
    // Crown summons stay alive for their fixed six-second undead lifetime.
    if (value->kind == EntityKind::mob && value->mob == Mob::beetle_mummy &&
        value->owner.valid() && value->lifetime > elapsed_) continue;
    double amount = -change.amount * damage_multiplier;
    const auto attack_type = hit_attack_type(change, profile(change.attacker), combat_rules_);
    const auto body_type = primary_combat_types(value).body;
    // One settlement point for each damage packet; the separate poison DPS
    // payload below remains unscaled until its own periodic event is applied.
    // The relative order here is a local testing hook, not an official claim.
    if (attack_type && body_type) {
      if (const auto multiplier = combat_rules_.matchups.get(*attack_type, *body_type))
        amount *= *multiplier;
    }
    const bool sponge_repayment = change.cause == "sponge-repayment" ||
                                 change.cause == "sponge-destroyed";
    TalentEffects source_talents;
    if (const auto* owner = players_.find_life(change.attacker_life)) source_talents = talent_stats(owner->account);
    if (change.kind == DamageKind::poison && change.cause != "poison") amount *= source_talents.poison;
    if (value->kind == EntityKind::player && change.amount < 0) {
      const auto& life_stats = stats_.find(target->life);
      if (life_stats != stats_.end() && life_stats->second.collision_resistance > 0 &&
          (change.cause == "body-contact" || change.cause == "mob-contact")) {
        const double reduced = amount * (1.0 - life_stats->second.collision_resistance);
        record("damage-mitigated", target->id, target->life, target->position, amount - reduced,
               "disc", change.attacker, change.owner, change.attacker_life);
        amount = reduced;
      }
    }
    if (value->kind == EntityKind::player && change.kind == DamageKind::physical &&
        amount > 0 && (change.cause == "mob-contact" || change.cause == "body-contact")) {
      apply_petal_on_hit(target->life);
    }
    if (value->kind == EntityKind::player && value->status.undead(elapsed_)) {
      amount *= 0.25;  // Bandage: 75% body damage reduction while undead.
    }
    if (value->kind == EntityKind::player) {
      // Salt reflects a share of incoming mob damage before mitigation.
      for (const auto& slot : petal_slots_) {
        if (slot.owner_life != target->life || slot.kind != Petal::salt ||
            !petal_enabled(slot)) {
          continue;
        }
        if (!slot.entity.valid() || !store_.find(slot.entity)) {
          continue;
        }
        const auto& behavior_value = petal_behavior(slot.kind);
        if (behavior_value.ability != PetalAbility::reflect) {
          continue;
        }
        const auto* attacker = store_.find(change.attacker);
        const auto* attacker_profile = profile(change.attacker);
        if (!attacker || !attacker_profile || attacker_profile->kind != EntityKind::mob) {
          continue;
        }
        const double fraction = behavior_value.param("reflectFraction", 1.0);
        DamageEvent reflect;
        reflect.target = change.attacker;
        reflect.attacker = target->id;
        reflect.owner = target->life.valid() ? change.owner : change.owner;
        reflect.attacker_life = target->life;
        reflect.amount = -amount * fraction;
        reflect.armor_pierce = 1.0;
        reflect.cause = "salt-reflect";
        followups.push_back(reflect);
        record("damage-reflected", target->id, target->life, target->position, amount * fraction,
               "salt", change.attacker, change.owner, change.attacker_life);
      }
      // Sponge defers all eligible damage. It has no health pool of its own;
      // Cotton/Rubber receive the periodic repayments later in the pipeline.
      for (const auto& slot : petal_slots_) {
        if (slot.owner_life != target->life || !petal_enabled(slot)) {
          continue;
        }
        if (slot.kind != Petal::sponge) {
          continue;
        }
        auto* petal_body = store_.find(slot.entity);
        auto* petal_profile_value = profile(slot.entity);
        if (!petal_body || !petal_profile_value || petal_profile_value->health <= 0) {
          continue;
        }
        if (sponge_repayment || change.kind == DamageKind::poison ||
            change.cause == "salt-reflect") continue;
        const auto* rules = definition_for_rarity(slot.kind, slot.rarity);
        const double period = rules && rules->attributes.contains("period")
            ? rules->attributes.at("period") : 3.0;
        const double absorbed = amount;
        if (absorbed <= 0) {
          continue;
        }
        petal_profile_value->sponge_damage.push_back(
            {absorbed, absorbed / std::max(0.001, period),
             change.kind == DamageKind::lightning, change.nonlethal_self_cost});
        petal_profile_value->petal_counter += absorbed;
        amount = 0;
        record("damage-absorbed", slot.entity, target->life, petal_body->position, absorbed,
               "absorb", change.attacker, change.owner, change.attacker_life);
        break;
      }
      // Nazar absorbs almost all of a hit while it has charges.
      for (auto& slot : petal_slots_) {
        if (slot.owner_life != target->life || slot.kind != Petal::nazar ||
            !petal_enabled(slot)) {
          continue;
        }
        if (!slot.entity.valid() || !store_.find(slot.entity) || slot.charges <= 0) {
          continue;
        }
        if (amount <= 0) break;
        const double kept = amount * 0.02;
        record("damage-absorbed", slot.entity, target->life, target->position, amount - kept,
               "nazar-charge", change.attacker, change.owner, change.attacker_life);
        amount = kept;
        --slot.charges;
        if (slot.charges == 0) break_petal(slot.entity, "nazar-charges");
        break;
      }
    }
    if (value->kind == EntityKind::petal && value->petal == Petal::glass) {
      // Glass never loses health while it is out; it only expires on reload.
      record("damage-blocked", target->id, target->life, target->position, 0, "glass",
             change.attacker, change.owner, change.attacker_life);
      continue;
    }
    if (value->kind == EntityKind::petal && value->petal == Petal::chip &&
        change.kind == DamageKind::physical) {
      const double evasion = 0.9;
      if (rng_.unit(core::RngStream::effects) < evasion) {
        record("damage-dodged", target->id, target->life, target->position, 0, "chip",
               change.attacker, change.owner, change.attacker_life);
        continue;
      }
    }
    if (change.kind == DamageKind::physical) {
      const double armor = value->armor - value->status.armor_debuff;
      if (armor != 0 && amount > 0) {
        const double reduced = std::max(0.0, amount - armor * (1 - change.armor_pierce));
        record("damage-mitigated", target->id, target->life, target->position, amount - reduced,
               "armor", change.attacker, change.owner, change.attacker_life);
        amount = reduced;
      }
      if (value->kind == EntityKind::petal && value->petal == Petal::bone) {
        value->armor *= 0.5;
      }
      if (value->kind == EntityKind::player) {
        if (auto* root = active_root(target->life); root && root->charges > 0) {
          --root->charges;
          if (const auto* rules = definition_for_rarity(root->kind, root->rarity)) {
            if (const auto row = rules->attributes.find("flower_armor"); row != rules->attributes.end()) {
              value->armor = std::max(0.0, value->armor - row->second);
            }
          }
        }
      }
    } else if (change.kind == DamageKind::poison) {
      const auto& life_stats = stats_.find(target->life);
      const double resistance =
          life_stats == stats_.end() ? 0.0 : life_stats->second.poison_resistance;
      amount *= std::clamp(1.0 - resistance, 0.0, 1.0);
    }
    if (value->kind == EntityKind::player) {
      // The current Petals wiki explicitly orders Cotton/Lotus left to right:
      // an earlier Cotton can spend health before a later Lotus negates poison.
      std::vector<const PetalSlot*> absorbers;
      for (const auto& slot : petal_slots_) {
        if (slot.owner_life == target->life && petal_enabled(slot) &&
            (slot.kind == Petal::cotton || slot.kind == Petal::magic_cotton ||
             (slot.kind == Petal::rubber && change.kind == DamageKind::lightning) ||
             (slot.kind == Petal::lotus && slot.copy_index == 0))) {
          absorbers.push_back(&slot);
        }
      }
      std::stable_sort(absorbers.begin(), absorbers.end(), [](const auto* left, const auto* right) {
        return left->loadout_slot < right->loadout_slot;
      });
      for (const auto* slot : absorbers) {
        if (slot->kind == Petal::lotus) {
          if (change.kind != DamageKind::poison || change.interval_seconds <= 0) continue;
          const auto* rules = definition_for_rarity(slot->kind, slot->rarity);
          if (!rules) continue;
          const auto attr = rules->attributes.find("poison_resistance");
          if (attr == rules->attributes.end()) continue;
          const double start = change.interval_start > 0 ? change.interval_start
                                                        : elapsed_ - change.interval_seconds;
          auto [budget, inserted] = lotus_budgets.try_emplace(
              std::tuple{target->id, slot->loadout_slot, start},
              attr->second * change.interval_seconds);
          (void)inserted;
          const double negated = std::min(amount, budget->second);
          amount -= negated;
          budget->second -= negated;
          continue;
        }
        auto* absorber = profile(slot->entity);
        if (!absorber || absorber->health <= 0 || amount <= 0) continue;
        if (slot->kind == Petal::magic_cotton) {
          const auto* rules = definition_for_rarity(slot->kind, slot->rarity);
          const double ratio = rules && rules->attributes.contains("damage_absorption_per_mana")
              ? rules->attributes.at("damage_absorption_per_mana") : 0;
          if (ratio <= 0) continue;
          auto& mana = mana_[target->life];
          const double absorbed = std::min(amount, mana * ratio);
          mana = std::max(0.0, mana - absorbed / ratio);
          amount -= absorbed;
          if (absorbed > 0) {
            record("damage-absorbed", slot->entity, target->life, target->position, absorbed,
                   "magic-cotton", change.attacker, change.owner, change.attacker_life);
            record("mana-spent", slot->entity, target->life, target->position, absorbed / ratio,
                   "magic-cotton");
          }
          continue;
        }
        const double absorbed = std::min(amount, absorber->health);
        absorber->health -= absorbed;
        amount -= absorbed;
        record("damage-absorbed", slot->entity, target->life, target->position, absorbed,
               slot->kind == Petal::rubber ? "rubber" : "cotton",
               change.attacker, change.owner, change.attacker_life);
      }
    }
    const auto* friendly_attacker = profile(change.attacker);
    const bool digger_attack = friendly_attacker && friendly_attacker->mob == Mob::digger &&
        friendly_attacker->kind == EntityKind::mob && friendly_attacker->health > 0 &&
        store_.find(change.attacker) && store_.find(change.attacker)->alive;
    if (value->kind == EntityKind::mob && amount > 0 && (change.owner.valid() || digger_attack)) {
      const auto found = mob_brains_.find(target->id);
      if (found != mob_brains_.end() && found->second.behavior) {
        auto& brain = found->second;
        const bool firefly_radiation = (value->mob == Mob::firefly || value->mob == Mob::firefly_magic) &&
            (change.kind == DamageKind::radiation ||
             (change.kind == DamageKind::poison && change.cause == "radiation"));
        const bool gated = !firefly_radiation &&
            brain.behavior->aggro_min_rarity &&
            client_rarity(value->rarity) < client_rarity(*brain.behavior->aggro_min_rarity);
        // Passive mobs never retaliate from plain damage; only a forced
        // provocation (Uranium, Light Bulb) wakes them.
        // Petals and already-consumed projectiles provoke their living owner.
        // A live friendly mob instead provokes retaliation against its own body.
        // Require the damage's owner life so old sources cannot provoke after
        // their flower dies, respawns or leaves this world.
        const auto* owner = players_.find_account(change.owner);
        const auto* owner_body = owner ? store_.find(owner->body) : nullptr;
        const auto* owner_profile = owner ? profile(owner->body) : nullptr;
        const bool current_owner =
            owner && owner->phase == sim::PlayerPhase::alive &&
            owner->life == change.attacker_life && owner_body && owner_body->alive &&
            owner_body->life == owner->life && owner_profile &&
            owner_profile->kind == EntityKind::player && owner_profile->owner == change.owner &&
            owner_profile->health > 0;
        const bool owner_targetable = current_owner &&
            owner_profile->status.spawn_protected_until <= elapsed_ + 1e-9;
        core::EntityId provoker = owner_targetable ? owner->body
                                     : digger_attack ? change.attacker : core::EntityId{};
        if (current_owner) {
          const auto* attacker = store_.find(change.attacker);
          const auto* attacker_profile = profile(change.attacker);
          if (attacker && attacker->alive && attacker_profile &&
              attacker_profile->kind == EntityKind::mob &&
              attacker_profile->owner == change.owner &&
              attacker_profile->owner_life == change.attacker_life && attacker_profile->health > 0) {
            provoker = attacker->id;
          }
          // A colony reacts to damage to its own nest/queen, rather than
          // waking every ant of the same species elsewhere in the world.
          const Mob defender = value->mob == Mob::ant_hole ? Mob::ant_worker
                               : value->mob == Mob::ant_queen ? Mob::ant_soldier
                                                            : Mob::none;
          if (defender != Mob::none && provoker.valid()) {
            for (const auto child_id : brain.summons) {
              const auto* child = profile(child_id);
              const auto child_brain = mob_brains_.find(child_id);
              if (!child || child->mob != defender || child->health <= 0 ||
                  child_brain == mob_brains_.end()) continue;
              child_brain->second.aggro = true;
              child_brain->second.provoked = true;
              child_brain->second.memory_until = elapsed_ + aggro_memory_seconds;
              child_brain->second.target = provoker;
            }
          }
        }
        if (provoker.valid() && value->mob == Mob::termite_egg) {
          index_psionics();
          entity_index_.query(core::aabb_around(target->position, 2000), psionic_candidates);
          for (const auto slot : psionic_candidates) {
            const auto* other = store_.find_slot(slot);
            const auto* candidate = other ? profile(other->id) : nullptr;
            if (!other || !candidate || !other->alive || candidate->health <= 0 ||
                candidate->owner.valid() || !is_psionic_mob(candidate->mob) ||
                (other->position - target->position).squared_length() > 2000 * 2000) continue;
            if (const auto child = mob_brains_.find(other->id); child != mob_brains_.end()) {
              child->second.aggro = child->second.provoked = true;
              child->second.target = provoker;
              child->second.memory_until = elapsed_ + aggro_memory_seconds;
            }
          }
        }
        if (!gated && provoker.valid() && brain.behavior->aggro != MobAggro::object &&
            (brain.behavior->aggro != MobAggro::passive || value->mob == Mob::moth)) {
          brain.aggro = true;
          brain.provoked = true;
          if (value->mob == Mob::moth) brain.fled = true;
          brain.memory_until = elapsed_ + aggro_memory_seconds;
          brain.target = provoker;
        }
        brain.last_damage_time = elapsed_;
      }
    }
    if (value->status.shield > 0 && amount > 0) {
      const double absorbed = std::min(value->status.shield, amount);
      value->status.shield -= absorbed;
      value->status.shield = std::max(0.0, value->status.shield);
      record("shield-absorb", target->id, target->life, target->position, absorbed, "shield",
             change.attacker, change.owner, change.attacker_life);
      amount -= absorbed;
    }
    if (amount <= 0 && change.poison_dps <= 0 && change.armor_debuff == 0 &&
        change.heal_reduction == 0 && std::abs(change.slow_factor - 1) < 1e-9) {
      continue;
    }

    // Payload statuses apply even when the raw damage is fully mitigated.
    if (change.poison_dps > 0 && value->kind != EntityKind::petal) {
      PoisonEffect effect{change.poison_dps * source_talents.poison,
                          elapsed_ + change.poison_seconds * source_talents.poison_duration,
                          change.attacker, change.attacker_life, change.owner, change.poison_mob};
      auto& effects = value->status.poison_effects;
      const auto same = std::find_if(effects.begin(), effects.end(), [&](const auto& previous) {
        return previous.source == effect.source && previous.dps == effect.dps;
      });
      if (same == effects.end()) effects.push_back(effect);
      else same->until = std::max(same->until, effect.until);
      value->status.refresh_poison(elapsed_);
    }
    if (change.armor_debuff > 0) {
      value->status.armor_debuffs.push_back({change.armor_debuff,
          elapsed_ + change.armor_debuff_seconds, change.armor_debuff_stacks});
      value->status.refresh_armor_debuffs(elapsed_);
    }
    if (change.heal_reduction > 0) {
      // Frozen English tooltip: 20%, "Stacks with itself", duration 30s.
      // Per-hit expiry is a local model; the client exports no timer algorithm.
      value->status.healing_debuffs.emplace_back(change.heal_reduction,
                                                elapsed_ + change.heal_reduction_seconds);
      value->status.refresh_healing_debuffs(elapsed_);
    }
    if (change.slow_factor < 1 && change.slow_seconds > 0) {
      value->status.slow_factor = std::min(value->status.slow_factor, change.slow_factor);
      value->status.slow_until = std::max(value->status.slow_until, elapsed_ + change.slow_seconds);
      value->status.slow_rarity = change.slow_rarity;
      value->status.slow_electric = change.slow_electric;
    }
    if (change.knockback > 0 && value->map_object == MapObjectKind::none &&
        (value->kind == EntityKind::mob || value->kind == EntityKind::player)) {
      const auto direction = core::normalized_or(
          target->position - (change.attacker.valid() && profile(change.attacker)
                                  ? store_.find(change.attacker)->position
                                  : target->position),
          {1, 0}, 1e-9);
      value->knockback += direction * change.knockback;
    }

    if (amount <= 0) continue;
    const auto before = value->health;
    if (combat_rules_.wild_beetle_undead && value->kind == EntityKind::mob &&
        !value->owner.valid() && (value->mob == Mob::beetle_mummy || value->mob == Mob::beetle_pharaoh)) {
      auto brain = mob_brains_.find(target->id);
      if (brain != mob_brains_.end() && !brain->second.summoner.valid()) {
        if (value->status.undead(elapsed_)) {
          // Keep status payloads/knockback and independent loot credit, not Fang healing.
          if (change.owner.valid()) contributions_[target->id][change.owner] += amount;
          last_damage_[target->id] = change;
          record("damage-blocked", target->id, target->life, target->position, amount,
                 "mob-undead", change.attacker, change.owner, change.attacker_life);
          continue;
        }
        if (brain->second.undead_until == 0 && before > 0 && amount >= before && catalog_) {
          const auto& rules = mob_definition(value->mob).rarities[value->rarity];
          if (rules) {
            const auto duration = rules->attributes.find("undead_duration");
            if (duration != rules->attributes.end() && duration->second > 0) {
              value->status.undead_until = brain->second.undead_until = elapsed_ + duration->second;
              value->status.shield = 0;
              amount = std::max(0.0, before - 1.0);
              last_damage_[target->id] = change;
              record("mob-undead", target->id, target->life, target->position, duration->second,
                     "fatal-damage", change.attacker, change.owner, change.attacker_life);
            }
          }
        }
      }
    }
    if (change.nonlethal_self_cost) {
      amount = std::min(amount, std::max(0.0, before - 1.0));
      if (amount <= 0) continue;
    }
    if (value->kind == EntityKind::player && amount >= before) {
      const auto talent = talent_stats(value->owner);
      const auto readiness_clock = elapsed_ +
          (combat_rules_.second_chance_enable_warmup ? 1e-9 : 0.0);
      if (talent.second_chance_seconds > 0 && second_chance_ready_[value->owner] <= readiness_clock) {
        second_chance_ready_[value->owner] = elapsed_ + talent.second_chance_cooldown;
        value->status.invulnerable_until = elapsed_ + talent.second_chance_seconds;
        value->status.second_chance_until = value->status.invulnerable_until;
        amount = std::max(0.0, before - 1.0);
        record("second-chance", target->id, target->life, target->position,
               talent.second_chance_seconds, "fatal-damage", change.attacker, value->owner, target->life);
      }
    }
    value->health = std::clamp(before + (-amount), 0.0, value->max_health);
    const auto applied = value->health - before;
    if (applied == 0) {
      continue;
    }
    if (applied < 0 && value->kind == EntityKind::mob && value->mob == Mob::dandelion) {
      if (auto brain = mob_brains_.find(target->id);
          brain != mob_brains_.end() && !brain->second.dandelion_firing) {
        brain->second.dandelion_firing = true;
        brain->second.attack_timer = elapsed_;
      }
    }
    record("health-change", target->id, target->life, target->position, applied, change.cause,
           change.attacker, change.owner, change.attacker_life, amount, change.kind);
    events_.back().attack_type = attack_type;
    events_.back().body_type = body_type;
    last_damage_[change.target] = change;
    if (value->health == 0) {
      if (value->kind == EntityKind::player) {
        value->killer_mob.reset();
        if (const auto* attacker = profile(change.attacker);
            attacker && attacker->kind == EntityKind::mob && attacker->mob != Mob::none) {
          value->killer_mob.emplace(attacker->mob, attacker->rarity);
        } else if (change.projectile_death_source) {
          value->killer_mob = change.projectile_death_source;
        }
      }
    }
    if (value->kind == EntityKind::player && change.amount < 0) {
      std::vector<core::EntityId> powders;
      for (const auto& slot : petal_slots_) {
        if (slot.owner_life == target->life && petal_enabled(slot) &&
            slot.kind == Petal::powder && slot.entity.valid()) {
          powders.push_back(slot.entity);
        }
      }
      for (const auto powder : powders) break_petal(powder, "powder-flower-damaged");
    }
    if (value->kind == EntityKind::mob && change.owner.valid()) {
      contributions_[change.target][change.owner] += -applied;
      if (const auto ant = mob_brains_.find(change.target);
          ant != mob_brains_.end() && ant->second.summoner_kind == Mob::fire_ant_burrow &&
          profile(ant->second.summoner)) {
        // The burrow has no damageable body. Hits on its own swarm carry the
        // contribution and killer attribution through to its eventual reward.
        contributions_[ant->second.summoner][change.owner] += -applied;
        last_damage_[ant->second.summoner] = change;
      }
      const auto* attacking_petal = profile(change.attacker);
      const auto* flower = players_.find_life(change.attacker_life);
      if (attacking_petal && attacking_petal->petal == Petal::fang && flower &&
          flower->phase == sim::PlayerPhase::alive &&
          (change.cause == "petal-contact" || change.cause == "projectile-contact")) {
        double share = 0.35;
        if (const auto* rules = definition_for_rarity(Petal::fang, attacking_petal->rarity);
            rules != nullptr) {
          if (const auto found = rules->attributes.find("damage_healed");
              found != rules->attributes.end()) {
            share = found->second > 1 ? found->second / 100.0 : found->second;
          }
        }
        DamageEvent heal;
        heal.target = flower->body;
        heal.attacker = change.attacker;
        heal.owner = change.owner;
        heal.attacker_life = change.attacker_life;
        heal.amount = -applied * std::clamp(share, 0.0, 1.0) *
                      player_stats(flower->life).heal_multiplier;
        heal.cause = "fang-heal";
        apply_damage(heal);
      }
    }
    if (value->kind == EntityKind::mob && !change.owner.valid() && digger_attack) {
      auto credit = contributions_[change.attacker];
      if (const auto source = mob_brains_.find(change.attacker); source != mob_brains_.end()) {
        if (const auto parent = contributions_.find(source->second.summoner);
            parent != contributions_.end()) {
          for (const auto& [account, contribution] : parent->second)
            credit[account] = std::max(credit[account], contribution);
        }
      }
      double total = 0;
      for (const auto& [account, contribution] : credit) {
        (void)account;
        total += contribution;
      }
      if (total > 0) {
        for (const auto& [account, contribution] : credit)
          contributions_[change.target][account] += -applied * contribution / total;
      }
    }
    if (change.lifesteal > 0 && change.attacker.valid()) {
      const double healed = -applied * change.lifesteal;
      if (healed > 0) {
        DamageEvent followup;
        followup.target = change.attacker;
        followup.amount = healed;
        followup.kind = DamageKind::true_damage;
        followup.cause = "lifesteal";
        followups.push_back(followup);
      }
    }
    if (change.chain > 0 && change.chain_damage > 0) {
      spawn_lightning(change.attacker, change.owner, change.attacker_life, target->position,
                      change.chain_damage, change.chain, 260, 0.3);
    }
  }
  for (const auto& followup : followups) {
    apply_damage(followup);
  }
  if (!pending_health_.empty()) {
    apply_health_changes();
  }
  for (auto& [id, segment] : profiles_) {
    (void)id;
    if (const auto* head = profile(segment.health_owner); head) {
      segment.health = head->health;
      segment.max_health = head->max_health;
      segment.status = head->status;
    }
  }
}

void WorldInstance::settle_deaths() {
  for (const auto& snapshot : store_.snapshot()) {
    auto* body = store_.find(snapshot.id);
    const auto* value = profile(snapshot.id);
    if (!body || !body->alive || !value || value->health > 0) {
      continue;
    }
    const auto kind = value->kind;
    const auto id = body->id;
    const auto life = body->life;
    const auto position = body->position;

    if (kind == EntityKind::player) {
      if (value->status.undead(elapsed_)) {
        continue;  // Bandage keeps a 0-health flower alive until it expires.
      }
      apply_petal_on_death(life);
      apply_death(life);
      continue;
    }
    if (kind == EntityKind::petal) {
      break_petal(id, "contact-damage");
      continue;
    }
    if (kind != EntityKind::mob) {
      erase_entity(id);
      continue;
    }
    if (value->map_object != MapObjectKind::none) {
      record("map-object-destroyed", id, life, position, 0,
             std::string(map_object_definition(value->map_object).sid));
      erase_entity(id);
      continue;  // Map-only targets never grant mob XP or catalogue drops.
    }
    if (value->health_owner.valid()) {
      erase_entity(id);
      continue;  // Leech body segments never award independent loot or XP.
    }
    if (value->mob == Mob::ant_egg && hatch_ant_egg(id)) {
      continue;
    }
    const auto found = mob_brains_.find(id);
    if (found != mob_brains_.end() && found->second.undead_until > elapsed_) {
      continue;
    }
    if (found != mob_brains_.end() && found->second.behavior) {
      const auto& mob_behavior = *found->second.behavior;
      if (value->mob == Mob::ant_hole) {
        mob_summon(id, const_cast<EntityProfile&>(*value), found->second);
      } else if (value->mob == Mob::dandelion) {
        release_dandelion_missiles(id, const_cast<EntityProfile&>(*value), found->second, true);
      }
      if (value->mob == Mob::bubble) {
        // The wiki establishes radial force, but not its radius or magnitude.
        // Keep those local values explicit; this burst does not queue invented damage.
        const double reach = mob_behavior.mechanic("deathKnockbackRadius", value->radius + 150);
        const double impulse = mob_behavior.mechanic("deathKnockbackSpeed", 600);
        for (auto& [other, target] : profiles_) {
          auto* target_body = store_.find(other);
          if (!target_body || !target_body->alive || other == id || target.health <= 0 ||
              (target.kind != EntityKind::player && target.kind != EntityKind::mob) ||
              target.mob == Mob::sponge || target.map_object != MapObjectKind::none ||
              (target.kind == EntityKind::mob &&
               behavior(target.mob).mechanic("immovable", 0) != 0)) continue;
          const auto offset = target_body->position - position;
          if (offset.length() > reach + target.radius) continue;
          target.knockback += core::normalized_or(offset, {1, 0}, 1e-9) * impulse;
        }
        record("mob-knockback-burst", id, life, position, reach, "bubble-death");
      }
      if (const auto* explode = mob_behavior.ability(MobAbilityKind::explode_on_death)) {
        const double radius = explode->radius > 0 ? explode->radius : 120;
        for (const auto& other : store_.snapshot()) {
          if (!other.alive || other.id == id) {
            continue;
          }
          auto* other_profile = profile(other.id);
          if (!other_profile || other_profile->kind != EntityKind::player) {
            continue;
          }
          const double distance = (other.position - position).length();
          if (distance > radius) {
            continue;
          }
          DamageEvent event;
          event.target = other.id;
          event.attacker = id;
          event.amount = -explode->damage;
          event.cause = "explode";
          apply_damage(event);
        }
        record("mob-explode", id, life, position, radius, "death");
      }
      for (const auto& ability : mob_behavior.abilities) {
        if (ability.kind == MobAbilityKind::summon && ability.trigger == MobTrigger::on_death) {
          mob_summon(id, const_cast<EntityProfile&>(*value), found->second);
        }
      }
    }

    if (value->mob == Mob::digger && found != mob_brains_.end()) {
      if (const auto parent = contributions_.find(found->second.summoner);
          parent != contributions_.end()) {
        for (const auto& [account, contribution] : parent->second)
          contributions_[id][account] = std::max(contributions_[id][account], contribution);
      }
    }
    if (found != mob_brains_.end()) {
      if (const auto credit = contributions_.find(id); credit != contributions_.end()) {
        for (const auto child : found->second.summons) {
          if (const auto* dependent = profile(child); dependent && dependent->mob == Mob::digger) {
            for (const auto& [account, contribution] : credit->second)
              contributions_[child][account] = std::max(contributions_[child][account], contribution);
          }
        }
      }
    }
    const auto damage = last_damage_.find(id);
    const auto detail = damage == last_damage_.end() ? DamageEvent{} : damage->second;
    const auto* killer = detail.owner.valid() ? players_.find_account(detail.owner)
                                             : players_.find_life(detail.attacker_life);
    const auto* killer_body = killer ? store_.find(killer->body) : nullptr;
    const auto* killer_profile = killer ? profile(killer->body) : nullptr;
    const bool living_killer = killer && killer->phase == sim::PlayerPhase::alive &&
        killer_body && killer_body->alive && killer_profile && killer_profile->health > 0 &&
        (!detail.attacker_life.valid() || detail.attacker_life == killer->life);
    if (living_killer && value->mob != Mob::beetle_mummy &&
        value->owner != killer->account && !petals_disabled(killer->life)) {
      for (const auto& slot : petal_slots_) {
        if (slot.owner_life != killer->life || slot.kind != Petal::totem ||
            !petal_enabled(slot)) continue;
        auto* totem = profile(slot.entity);
        if (!totem || totem->health <= 0) continue;
        const auto* rules = definition_for_rarity(slot.kind, slot.rarity);
        const double duration = rules && rules->attributes.contains("duration")
            ? rules->attributes.at("duration") : 10;
        totem->healing_stack_expiry.push_back(elapsed_ + duration);
        totem->petal_counter = static_cast<double>(totem->healing_stack_expiry.size());
        const auto* totem_body = store_.find(slot.entity);
        record("totem-stack", slot.entity, killer->life,
               totem_body ? totem_body->position : killer_body->position,
               totem->petal_counter, "mob-last-hit", id, killer->account, killer->life);
      }
    }
    std::vector<core::EntityId> shared_segments;
    for (const auto& [other, other_profile] : profiles_) {
      if (other_profile.health_owner == id) shared_segments.push_back(other);
    }
    for (const auto segment : shared_segments) erase_entity(segment);
    for (auto& [other, other_brain] : mob_brains_) {
      if (other != id && other_brain.leader == id) {
        other_brain.leader = {};
        const auto* successor = profile(other);
        const auto* successor_behavior = other_brain.behavior;
        const bool retaliates = successor && successor_behavior &&
                                successor_behavior->aggro != MobAggro::passive &&
                                (!successor_behavior->aggro_min_rarity ||
                                 client_rarity(successor->rarity) >=
                                     client_rarity(*successor_behavior->aggro_min_rarity));
        // Garden-SuperHornet: Rare successors keep wandering at25; Epic+
        // successors turn toward the cutter and pursue at300.
        if (living_killer && retaliates &&
            killer_profile->status.spawn_protected_until <= elapsed_ + 1e-9) {
          other_brain.target = killer->body;
          other_brain.aggro = true;
          other_brain.provoked = true;
          other_brain.memory_until = elapsed_ + aggro_memory_seconds;
          other_brain.sampled_target = {};
          other_brain.movement_velocity = {};
        }
        record("mob-promoted", other, {}, position, 0, "segment-leader");
      }
    }
    record("death", id, life, position, 0, detail.cause, detail.attacker, detail.owner,
           detail.attacker_life);
    if (value->owner.valid()) {
      erase_entity(id);
      continue;
    }
    core::AccountId winner;
    double highest{};
    for (const auto& [account, contribution] : contributions_[id]) {
      record("reward-contribution", id, life, position, contribution, "mob-damage", {}, account);
      if (contribution > highest) {
        winner = account;
        highest = contribution;
      }
    }
    core::LifeId winner_life;
    if (const auto* player = players_.find_account(winner)) {
      winner_life = player->life;
    }
    const auto mob = value->mob;
    const auto rarity = value->rarity;
    // Centipede bodies have no exported stat/drop rows, but each segment earns
    // the same rewards as its head, including a body promoted after a cut.
    const auto reward_mob = [mob] {
      switch (mob) {
        case Mob::centipede_body: return Mob::centipede;
        case Mob::centipede_evil_body: return Mob::centipede_evil;
        case Mob::centipede_desert_body: return Mob::centipede_desert;
        case Mob::centipede_hel_body: return Mob::centipede_hel;
        default: return mob;
      }
    }();
    const auto& definition = mob_definition(reward_mob);
    if (winner.valid() && mob_defeat_handler_) {
      pending_mob_defeats_.push_back({
          winner,
          mob,
          rarity,
          drop_epoch_ + ":" + std::to_string(id_.value()) + ":defeat:" + std::to_string(id.slot) +
              ":" + std::to_string(id.generation),
          mob_experience(definition, rarity),
      });
    }
    erase_entity(id);
    if (definition.drops.empty()) continue;
    const auto full = [&] { return drops_.size() >= maximum_drops || store_.size() >= maximum_entities; };
    if (full()) {
      record("drop-capacity", id, life, position, 0, "mob-death");
      continue;
    }
    std::uint64_t attempts = base_drop_multiplier();
    std::optional<Rarity> orb_cap;
    if (winner_life.valid()) {
      const auto chance = player_stats(winner_life).extra_drop_chance;
      if (chance > 0 && rng_.unit(core::RngStream::effects) < std::clamp(chance, 0.0, 1.0))
        attempts *= 2;  // Clover adds one independent attempt per base roll, not cloned loot.
      for (const auto& slot : petal_slots_) {
        if (slot.owner_life == winner_life && slot.kind == Petal::orb && petal_enabled(slot) &&
            (!orb_cap || slot.rarity > *orb_cap)) orb_cap = slot.rarity;
      }
    }
    std::map<DropKey, std::uint64_t> totals;
    std::vector<DropKey> order;
    for (const auto& loot : definition.drops) {
      for (const auto& [key, count] : roll_drop_batch(rng_, loot, rarity, orb_cap, attempts)) {
        auto [it, fresh] = totals.try_emplace(key, 0);
        if (fresh) order.push_back(key);
        it->second += count;
      }
    }
    const auto first = drops_.size();
    for (const auto& key : order) {
      auto remaining = totals.at(key);
      while (remaining && !full()) {
        const auto count = static_cast<std::uint32_t>(std::min<std::uint64_t>(
            remaining, std::numeric_limits<std::uint32_t>::max()));
        const auto drop = spawn_drop(key.first, key.second, position, winner_life, count);
        profiles_.at(drop).lifetime = elapsed_ + mob_drop_lifetime;
        record("drop-created", drop, winner_life, position, count, "mob-death", id, winner);
        remaining -= count;
      }
      if (remaining) {
        record("drop-capacity", id, life, position, 0, "mob-death");
        break;
      }
    }
    const auto cards = drops_.size() - first;
    if (cards > 1) for (std::size_t i = 0; i < cards; ++i) {
      const double angle = tau * static_cast<double>(i) / static_cast<double>(cards);
      drops_[first + i].destination = map_->resolve_move(position,
          core::Vec2{std::cos(angle), std::sin(angle)} * 75, 35);
    }
  }
}

}  // namespace florr::world
