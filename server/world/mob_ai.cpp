#include "world/world_instance.hpp"

#include "world/combat_math.hpp"
#include "world/rarity_radius.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <queue>
#include <string>

namespace florr::world {
namespace {

constexpr double default_missile_speed = 320;
constexpr double default_missile_lifetime = 3.0;
constexpr double default_attack_interval = 2.0;
// LOCAL: wiki specifies losing sight and eventual Honey immunity, without
// durations. Retain a six-second sight grace and cumulative Honey exposure.
constexpr double default_aggro_memory = 6.0;
constexpr double local_honey_immunity_exposure_seconds = 6.0;
constexpr double fallback_aggro_radius = 550;

MobBehavior make_fallback(MobAI ai) {
  MobBehavior behavior;
  behavior.family = "fallback";
  behavior.summary = "Catalog has no behavior record; legacy catalog AI is used.";
  if (ai == MobAI::stationary) {
    behavior.aggro = MobAggro::passive;
    behavior.idle = MobIdle::stationary;
    behavior.pursuit = MobPursuit::none;
    behavior.speed = MobSpeedClass::very_slow;
  } else {
    behavior.aggro = MobAggro::aggressive;
    behavior.idle = MobIdle::wander;
    behavior.pursuit = MobPursuit::direct;
    behavior.speed = MobSpeedClass::moderate;
  }
  return behavior;
}

const MobBehavior& fallback_behavior(MobAI ai) {
  static const MobBehavior stationary = make_fallback(MobAI::stationary);
  static const MobBehavior chase = make_fallback(MobAI::chase);
  return ai == MobAI::stationary ? stationary : chase;
}

core::Vec2 rotate(core::Vec2 value, double radians) {
  const double cosine = std::cos(radians);
  const double sine = std::sin(radians);
  return {value.x * cosine - value.y * sine, value.x * sine + value.y * cosine};
}

// Local bounded A* for owned combat mobs. Do not run a map-wide search per tick.
// Every link uses the same swept-disc collision routine as movement.
std::deque<core::Vec2> summon_route(const GardenMap& map, core::Vec2 start,
                                    core::Vec2 goal, double radius) {
  auto clear = [&](core::Vec2 a, core::Vec2 b) {
    return (map.resolve_mob_move(a, b - a, radius) - b).length() < 0.5;
  };
  if (clear(start, goal)) return {goal};
  using Cell = std::pair<int, int>;
  struct Node { double cost, score; Cell parent; };
  using QueueEntry = std::pair<double, Cell>;
  std::priority_queue<QueueEntry, std::vector<QueueEntry>, std::greater<QueueEntry>> open;
  std::map<Cell, Node> nodes;
  const double step = std::clamp(radius * 0.75, 24.0, 72.0);
  auto position = [&](Cell c) { return start + core::Vec2{c.first * step, c.second * step}; };
  const Cell root{0, 0};
  nodes.emplace(root, Node{0, (goal-start).length(), root});
  open.push({nodes.at(root).score, root});
  Cell best = root;
  double best_distance = (goal - start).length();
  bool reached = false;
  constexpr std::array<Cell, 8> directions{{{1,0},{-1,0},{0,1},{0,-1},{1,1},{1,-1},{-1,1},{-1,-1}}};
  for (unsigned expanded = 0; !open.empty() && expanded < 96;) {
    const auto [score, cell] = open.top(); open.pop();
    const auto node = nodes.at(cell);
    if (score > node.score + 1e-9) continue;
    ++expanded;
    const auto at = position(cell);
    const double distance = (goal-at).length();
    if (distance < best_distance) { best = cell; best_distance = distance; }
    if (clear(at, goal)) { best = cell; reached = true; break; }
    for (const auto& [dx,dy] : directions) {
      const Cell next{cell.first+dx, cell.second+dy};
      if (std::abs(next.first) > 14 || std::abs(next.second) > 14) continue;
      const auto point = position(next);
      if (!clear(at, point)) continue;
      const double cost = node.cost + (point-at).length();
      const auto prior = nodes.find(next);
      if (prior != nodes.end() && prior->second.cost <= cost) continue;
      const double priority = cost + (goal-point).length();
      nodes.insert_or_assign(next, Node{cost, priority, cell});
      open.push({priority, next});
    }
  }
  std::deque<core::Vec2> route;
  if (reached) route.push_front(goal);
  while (best != root) {
    route.push_front(position(best));
    best = nodes.at(best).parent;
  }
  return route;
}

}  // namespace

double WorldInstance::mob_speed_for(const MobBrain& brain, const EntityProfile& mob) const {
  const auto& value = *brain.behavior;
  double speed = value.mechanic(
      "chaseSpeed", combat_rules_.mob_speed * speed_class_multiplier(value.speed));
  if (mob.owner.valid()) {
    speed = value.mechanic("summonChaseSpeed", speed);
  }
  if (mob.mob == Mob::spider && mob.rarity >= Rarity::legendary) {
    speed = value.mechanic("highRarityChaseSpeed", speed);
  }
  if (value.carry_mob != Mob::none && brain.carrying.valid()) {
    speed = value.mechanic("carryChaseSpeed", speed);
  }
  speed *= value.mechanic("speedScale", 1.0);
  if (value.pursuit == MobPursuit::speed_from_health ||
      value.defends(MobDefenseKind::speed_from_health)) {
    const double fraction = mob.max_health > 0 ? mob.health / mob.max_health : 0;
    // Sewers: the stable Roach cohorts fit 250 + 500*sqrt(HP fraction).
    // These are recording fits, rather than a recovered server formula.
    const double minimum = value.mechanic("minimumChaseSpeed", speed * 0.25);
    speed = minimum + (speed - minimum) *
        std::pow(std::clamp(fraction, 0.0, 1.0), value.mechanic("healthSpeedExponent", 1));
  }
  speed *= mob.status.movement_scale(elapsed_);
  return speed;
}

core::EntityId WorldInstance::spawn_mob_projectile(core::EntityId source, EntityProfile& mob,
                                                  const MobAbility& ability, core::Vec2 direction,
                                                  core::EntityId reuse, bool stinger_spin) {
  const auto* source_body = store_.find(source);
  const bool mantis_pea = mob.mob == Mob::mantis && ability.kind == MobAbilityKind::pea;
  // Jungle-2 type-6 first points resolve the previous body centre, before
  // this tick's shooter movement, without a forward muzzle offset.
  const auto origin = mantis_pea || stinger_spin ? mob.previous_position :
      source_body ? source_body->position : mob.previous_position;
  if (store_.size() >= maximum_entities && !profile(reuse)) return {};
  const auto& definition = mob_definition(mob.mob);
  const auto rarity = stinger_spin ? Rarity::ultra : mob.rarity;
  const auto& rules = definition.rarities[rarity];
  const char* damage_key = ability.kind == MobAbilityKind::dandelion_missile
                               ? "dandelion_damage" : ability.kind == MobAbilityKind::pea
                               ? "mantis_pea_damage" : ability.kind == MobAbilityKind::pearl
                               ? "pearl_damage" : "missile_damage";
  const char* health_key = ability.kind == MobAbilityKind::dandelion_missile
                               ? "dandelion_health" : ability.kind == MobAbilityKind::pea
                               ? "mantis_pea_health" : ability.kind == MobAbilityKind::pearl
                               ? "pearl_health" : "missile_health";
  const double attribute_damage = rules && rules->attributes.count(damage_key) > 0
                                      ? rules->attributes.at(damage_key)
                                      : mob.damage;
  const double damage = ability.damage > 0 ? ability.damage : attribute_damage;
  const double speed = ability.speed > 0 ? ability.speed : default_missile_speed;
  const int count = stinger_spin ? 1 : std::max(1, ability.count);
  const double spread = count > 1 ? tau / static_cast<double>(count) : 0;
  const double base_angle = std::atan2(direction.y, direction.x);
  core::EntityId first;
  Petal visual = Petal::missile;
  switch (ability.kind) {
    case MobAbilityKind::pea:
      visual = Petal::peas;
      break;
    case MobAbilityKind::pollen:
      visual = Petal::pollen;
      break;
    case MobAbilityKind::pearl:
      visual = Petal::pearl;
      break;
    case MobAbilityKind::dandelion_missile:
      visual = Petal::dandelion;
      break;
    case MobAbilityKind::poison_missile:
      visual = Petal::iris;
      break;
    default:
      visual = Petal::missile;
      break;
  }
  for (int index = 0; index < count; ++index) {
    if (store_.size() >= maximum_entities && !(index == 0 && profile(reuse))) break;
    const double angle = base_angle + spread * static_cast<double>(index);
    const core::Vec2 aim{std::cos(angle), std::sin(angle)};
    const auto position = mantis_pea ? origin : origin + aim * (mob.radius + 6);
    const auto entity = index == 0 && profile(reuse) ? reuse :
        spawn_effect_petal(visual, rarity, definition.name, position,
                          radius_for_rarity(ability.radius > 0 ? ability.radius : 9, rarity),
                          aim * speed, default_missile_lifetime, mob.owner_life, mob.owner);
    if (!entity.valid()) break;
    if (!first.valid()) first = entity;
    auto& projectile = profiles_.at(entity);
    if (entity == reuse) {
      const double offset = stinger_spin ? 1.2 * mob.radius + projectile.radius :
          mob.radius * (mob.mob == Mob::scorpion ? 0.2875 : 47.0 / 30.0);
      store_.find(entity)->position = origin + aim * offset;
      projectile.previous_position = store_.find(entity)->position;
      projectile.projectile_attached = false;
      projectile.velocity = aim * speed;
      projectile.lifetime = default_missile_lifetime;
    }
    projectile.projectile_source = source;
    if (mob.mob == Mob::hornet) projectile.native_projectile_type = 2;
    if (mob.mob == Mob::scorpion) projectile.native_projectile_type = 3;
    if (mob.mob == Mob::dandelion) projectile.native_projectile_type = 1;
    if (mob.mob == Mob::mantis) projectile.native_projectile_type = 6;
    if (mob.mob == Mob::wasp) {
      projectile.native_projectile_type = 7;
      if (combat_rules_.calibrated_stinger_type(mob.mob, mob.rarity, mob.owner) == 7)
        projectile.projectile_death_source.emplace(mob.mob, mob.rarity);
    }
    if (mob.mob == Mob::shell) projectile.native_projectile_type = 8;
    projectile.projectile_heading = aim;
    if (ability.kind == MobAbilityKind::curved_missile) {
      const auto& behavior = catalog_->mob_behavior(mob.mob);
      // Jungle/Jungle-2 resolve a one-radian curve whose clock starts while
      // the missile is mounted. The special's clock follows its own lower
      // tier's body scale, not the Super mother's (Super-Wasp recording).
      const double curve_body_radius = stinger_spin
          ? mob_radius_for_rarity(mob.mob, definition.simulation_radius, rarity) : mob.radius;
      projectile.projectile_curve_amplitude = behavior.mechanic("missileCurveAmplitude", 1);
      projectile.projectile_curve_frequency = behavior.mechanic("missileCurveFrequency", 10) *
          definition.simulation_radius / curve_body_radius;
      projectile.projectile_curve_phase =
          projectile.projectile_age * projectile.projectile_curve_frequency;
    }
    projectile.projectile_age = 0;
    if (mob.mob == Mob::hornet || mob.mob == Mob::scorpion || mob.mob == Mob::wasp) {
      const auto& behavior = catalog_->mob_behavior(mob.mob);
      const double launch_speed = behavior.mechanic("missileLaunchSpeed", speed);
      projectile.velocity = aim * launch_speed;
      projectile.projectile_cruise_speed = speed;
      projectile.projectile_speed_response = behavior.mechanic("missileSpeedResponse", 0);
      if (mob.mob == Mob::wasp) {
        projectile.petal_projectile_inertia = aim * (launch_speed - speed);
      }
    }
    if (mantis_pea) {
      const auto& behavior = catalog_->mob_behavior(mob.mob);
      projectile.velocity = aim * behavior.mechanic("peaLaunchSpeed", speed);
      projectile.projectile_cruise_speed = speed;
      projectile.projectile_speed_response = behavior.mechanic("peaSpeedResponse", 0);
    }
    projectile.damage = damage;
    projectile.hostile = !mob.owner.valid();
    if (!combat_rules_.preserve_mounted_missile_health || entity != reuse) {
      projectile.health = projectile.max_health =
          rules && rules->attributes.count(health_key) > 0 ? rules->attributes.at(health_key) : 1;
    }
    projectile.homing = ability.homing;
    projectile.chain_bounces = ability.bounces;
    projectile.chain_damage = damage;
    if (ability.poison) {
      projectile.poison_on_hit = rules && rules->attributes.contains("missile_poison_per_second")
                                     ? rules->attributes.at("missile_poison_per_second")
                                     : damage * 0.5;
      projectile.poison_seconds = rules && rules->attributes.contains("missile_poison_duration_seconds")
                                     ? rules->attributes.at("missile_poison_duration_seconds") : 3.0;
      // Poison groups are keyed by the attacking species as well as its owner.
      projectile.mob = mob.mob;
    }
    if (ability.kind == MobAbilityKind::pea) {
      projectile.armor_debuff_on_hit = rules && rules->attributes.count("armor_debuff") > 0
                                           ? std::abs(rules->attributes.at("armor_debuff"))
                                           : 4.0;
      projectile.armor_debuff_seconds = 10.0;
      projectile.armor_debuff_stacks = true;
    }
    if (ability.kind == MobAbilityKind::dandelion_missile) {
      projectile.heal_reduction_on_hit = 0.20;
      projectile.heal_reduction_seconds = 30.0;
    }
    if (ability.kind == MobAbilityKind::shotgun_missile) {
      projectile.damage = damage * 0.5;
    }
    if (store_.find(entity)) {
      store_.find(entity)->facing = aim;
    }
  }
  record("mob-attack", source, mob.owner_life, origin, damage,
         std::string(mob_ability_name(ability.kind)));
  return first;
}

void WorldInstance::initialize_mounted_missile(core::EntityId entity, EntityProfile& mob,
                                               MobBrain& brain) {
  const bool scorpion = mob.mob == Mob::scorpion;
  if (brain.mounted_projectile.valid() && !profile(brain.mounted_projectile)) {
    brain.mounted_projectile = {};
    brain.shot_release_at = 0;
    brain.mounted_projectile_ready =
        elapsed_ + brain.behavior->mechanic("missileReloadDelay", 0.55);
    // Common--Epic Scorpions get one physical tail missile, including when
    // the flower destroys it while it is still attached.
    if (scorpion && mob.rarity < Rarity::legendary) brain.fired_projectiles = 1;
  }
  if (scorpion && mob.rarity < Rarity::legendary && brain.fired_projectiles > 0) return;
  if (profile(brain.mounted_projectile) || elapsed_ < brain.mounted_projectile_ready ||
      store_.size() >= maximum_entities) return;
  const auto* body = store_.find(entity);
  if (!body) return;
  const auto facing = core::normalized_or(body->facing, {1, 0}, 1e-9);
  // A new Hornet/Wasp missile starts near its abdomen. The next native transform
  // update extends the same handle to the tail; the client interpolates it.
  const double offset = mob.radius * (scorpion ? 0.2875 :
      mob.mob == Mob::hornet || mob.mob == Mob::wasp ? 2.0 / 3.0 : 47.0 / 30.0);
  const auto position = body->position - facing * offset;
  const auto missile = spawn_effect_petal(Petal::missile, mob.rarity, mob.name, position,
      mob.radius * (scorpion ? 0.1 : 11.0 / 30.0), {}, default_missile_lifetime,
      mob.owner_life, mob.owner);
  if (!missile.valid()) return;
  auto& value = profiles_.at(missile);
  value.projectile_source = entity;
  value.native_projectile_type = scorpion ? 3 : mob.mob == Mob::hornet ? 2 : 7;
  value.projectile_attached = true;
  value.projectile_offset = {-offset, 0};
  value.hostile = !mob.owner.valid();
  const auto& rules = mob_definition(mob.mob).rarities[mob.rarity];
  if (rules) {
    if (const auto health = rules->attributes.find("missile_health"); health != rules->attributes.end()) {
      value.health = value.max_health = health->second;
    }
  }
  store_.find(missile)->facing = facing * -1;
  brain.mounted_projectile = missile;
}

core::EntityId WorldInstance::stage_spin_stinger(core::EntityId entity, const EntityProfile& mob) {
  const auto* body = store_.find(entity);
  if (!body || store_.size() >= maximum_entities) return {};
  const auto facing = core::normalized_or(body->facing, {1, 0}, 1e-9);
  const auto offset = mob.radius * 2.0 / 3.0;
  const auto& definition = mob_definition(mob.mob);
  const double radius = radius_for_rarity(definition.simulation_radius * 11.0 / 30.0, Rarity::ultra);
  const auto id = spawn_effect_petal(Petal::missile, Rarity::ultra, mob.name,
      body->position - facing * offset, radius, {}, default_missile_lifetime,
      mob.owner_life, mob.owner);
  if (!id.valid()) return {};
  auto& projectile = profiles_.at(id);
  projectile.projectile_source = entity;
  projectile.native_projectile_type = combat_rules_.calibrated_stinger_type(mob.mob, mob.rarity, mob.owner);
  projectile.projectile_attached = true;
  projectile.projectile_offset = {-offset, 0};
  projectile.hostile = true;
  if (const auto& rules = definition.rarities[Rarity::ultra]; rules) {
    if (const auto hp = rules->attributes.find("missile_health"); hp != rules->attributes.end())
      projectile.health = projectile.max_health = hp->second;
  }
  store_.find(id)->facing = facing * -1;
  return id;
}

void WorldInstance::cancel_stinger_spin(MobBrain& brain) {
  brain.special_until = 0;
  if (brain.spin_stinger.valid()) erase_entity(brain.spin_stinger);
  brain.spin_stinger = {};
}

void WorldInstance::advance_stinger_spin(core::EntityId entity, EntityProfile& mob, MobBrain& brain,
                                         MobPlacementIndex& placement, double dt) {
  if (mob.health <= 0 || elapsed_ + 1e-9 < brain.special_started) return;
  const auto kind = mob.mob == Mob::wasp ? MobAbilityKind::curved_missile : MobAbilityKind::missile;
  if (const auto* missile = brain.behavior->ability(kind); missile && profile(brain.spin_stinger)) {
    const auto facing = core::normalized_or(store_.find(entity)->facing, {1, 0}, 1e-9);
    if (spawn_mob_projectile(entity, mob, *missile, facing * -1, brain.spin_stinger, true)
            .valid()) {
      // Hornet provides the measured recoil range; using it on Wasp is the upstream local fit.
      const auto impulse = facing * (400 + 80 * rng_.unit(core::RngStream::ecology));
      const double retention = std::pow(.992, dt * 1000);
      auto* body = store_.find(entity);
      const auto before = body->position;
      body->position = map_->resolve_mob_move(before, impulse * (.125 * (1 - retention)), mob.radius);
      if (placement.ready && body->position != before)
        entity_index_.update(entity.slot, core::aabb_around(body->position, mob.radius));
      mob.knockback_displacement += body->position - before;
      mob.knockback += impulse * retention;
    }
  }
  if (const auto* pending = profile(brain.spin_stinger);
      pending && pending->projectile_attached) erase_entity(brain.spin_stinger);
  brain.spin_stinger = {};
  if (elapsed_ + 1e-9 < brain.special_until) {
    brain.spin_stinger = stage_spin_stinger(entity, mob);
    return;
  }
  brain.special_until = 0;
  brain.attack_timer = elapsed_ + .5;
}

void WorldInstance::mob_summon(core::EntityId entity, EntityProfile& mob, MobBrain& brain,
                               MobPlacementIndex* placement) {
  const auto* body = store_.find(entity);
  if (!body) return;
  const auto origin = body->position;
  const auto facing = core::normalized_or(body->facing, {1, 0}, 1e-9);
  if (mob.mob == Mob::ant_queen && !brain.target.valid()) return;
  const auto spawn_child = [&](Mob kind, Rarity rarity, int ordinal, int count) {
    if (store_.size() >= maximum_entities) return core::EntityId{};
    const double angle = tau * (mob.mob == Mob::bush
        ? rng_.unit(core::RngStream::ecology)
        : static_cast<double>(ordinal) / static_cast<double>(std::max(1, count)));
    const auto position =
        mob.mob == Mob::fire_ant_burrow
            ? origin + core::Vec2{std::cos(angle), std::sin(angle)} *
                (std::sqrt(rng_.unit(core::RngStream::ecology)) * brain.home_radius)
        : mob.mob == Mob::ant_hole ? origin
        : mob.mob == Mob::ant_queen && kind == Mob::ant_egg
            ? origin - facing * mob.radius
            : origin + core::Vec2{std::cos(angle), std::sin(angle)} * (mob.radius + 18);
    auto* index = prepare_mob_placement(placement);
    // Recorded hole births share the hole's exact centre, even for a full
    // damage wave. Body overlap is intentional; normal collision resolves it.
    const bool laid_egg = mob.mob == Mob::ant_queen && kind == Mob::ant_egg;
    const bool exact_position = laid_egg || mob.mob == Mob::ant_hole ||
                                mob.mob == Mob::fire_ant_burrow;
    const auto radius = exact_position ? sample_mob_radius(kind, rarity) : 0.0;
    if (exact_position && map_->mob_blocked(position, radius)) {
      return core::EntityId{};
    }
    const auto spawned = exact_position
                             ? spawn_mob_with_radius(kind, rarity, position, radius, index)
                             : spawn_mob_near(kind, rarity, position, 1, index);
    if (!spawned.valid()) return spawned;
    auto& child = profiles_.at(spawned);
    child.owner = mob.owner;
    child.owner_life = mob.owner_life;
    child.summon_loadout_slot = mob.summon_loadout_slot;
    auto& child_brain = mob_brains_[spawned];
    child_brain.behavior = &catalog_->mob_behavior(kind);
    child_brain.home = origin;
    child_brain.home_radius = mob.radius;
    if (mob.mob == Mob::ant_hole || mob.mob == Mob::fire_ant_burrow) {
      // Like a hatchling, the released ant keeps its exact birth transform for
      // the first snapshot. Mutual ant separation begins on the next tick.
      child_brain.hatch_time = elapsed_;
    }
    child_brain.summoner = entity;
    child_brain.summoner_kind = mob.mob;
    brain.summons.push_back(spawned);
    child_brain.attack_timer = elapsed_ + 0.6;
    child_brain.trail_timer = elapsed_ + 0.5;
    child_brain.summon_timer = elapsed_ + 1.0;
    if (mob.mob == Mob::ant_queen && kind == Mob::ant_egg) {
      child_brain.hatch_at = elapsed_ + brain.behavior->mechanic("eggHatchSeconds", 1.0);
    }
    if (mob.mob == Mob::rock) {
      child.knockback = core::Vec2{std::cos(angle), std::sin(angle)} *
                        brain.behavior->mechanic("rockEjectSpeed", 400);
    }
    record("mob-summon", spawned, mob.owner_life, store_.find(spawned)->position, 1,
           std::string(mob_sid(kind)));
    return spawned;
  };

  if (mob.mob == Mob::garbage) {
    auto& released = brain.summons_released[Mob::fly];
    const bool dead = mob.health <= 0;
    const bool super = mob.rarity >= Rarity::super;
    if (super) {
      // Fly#Spawning: one Ultra for every newly crossed percent of lost HP;
      // this lifetime budget is independent of how many offspring remain alive.
      const double fraction = mob.max_health > 0 ? mob.health / mob.max_health : 1;
      brain.lowest_health_fraction =
          std::min(brain.lowest_health_fraction, std::clamp(fraction, 0.0, 1.0));
      const int due = static_cast<int>(std::floor(
          (1 - brain.lowest_health_fraction) * 100 + 1e-9));
      while (released < due) {
        if (!spawn_child(Mob::fly, Rarity::ultra, released, 100).valid()) break;
        ++released;
      }
    } else if (!dead && elapsed_ + 1e-9 >= brain.summon_timer) {
      brain.summon_timer = elapsed_ + brain.behavior->mechanic("flySpawnIntervalSeconds", 10);
      int alive = 0;
      for (const auto child_id : brain.summons) {
        const auto* child = profile(child_id);
        if (child && child->health > 0 && child->mob == Mob::fly) ++alive;
      }
      if (alive < brain.behavior->mechanic("maxConcurrentFlies", 3) &&
          released < brain.behavior->mechanic("maxTotalFlies", 6) &&
          spawn_child(Mob::fly, mob.rarity, released, 6).valid()) ++released;
    }
    // A separate marker prevents a repeated death hook from rerolling. The
    // ordinary-rarity probability is a documented local choice; only the
    // Super guarantee is specified by the current wiki.
    if (dead && !brain.summons_released.contains(Mob::garbage)) {
      brain.summons_released[Mob::garbage] = 1;
      if (super || rng_.unit(core::RngStream::ecology) <
                       brain.behavior->mechanic("deathFlyChance", 0.5)) {
        spawn_child(Mob::fly, mob.rarity, 0, 1);
      }
    }
    return;
  }

  if (mob.mob == Mob::fire_ant_burrow) {
    const int total = static_cast<int>(brain.behavior->mechanic("maxSpawnedSoldiers", 30));
    auto& triggered = brain.summons_released[Mob::fire_ant_burrow];
    auto& released = brain.summons_released[Mob::fire_ant_soldier];
    if (!triggered) {
      const double reach = brain.behavior->mechanic("triggerRadius", 300);
      for (const auto& [candidate_id, candidate] : profiles_) {
        const auto* candidate_body = store_.find(candidate_id);
        if ((candidate.kind != EntityKind::player &&
             !(candidate.kind == EntityKind::mob && candidate.owner.valid())) ||
            candidate.health <= 0 || (candidate.kind == EntityKind::player &&
             candidate.status.spawn_protected_until > elapsed_) || !candidate_body || !candidate_body->alive ||
            (candidate_body->position - origin).length() > reach + candidate.radius) continue;
        triggered = 1;
        brain.home_radius = mob.radius;
        mob.radius *= brain.behavior->mechanic("triggeredRadiusScale", 0.5);
        mob.display_radius = mob.radius;
        brain.summon_timer = elapsed_ + brain.behavior->mechanic("soldierReleaseInterval", 0.05);
        record("mob-burrow-trigger", entity, mob.owner_life, origin, mob.radius,
               "finite-fire-ant-swarm", candidate_id);
        // The current English wiki gives 5%; a single recording cannot infer it.
        if (rng_.unit(core::RngStream::ecology) <
            brain.behavior->mechanic("diggerSpawnChance", 0.05)) {
          spawn_child(Mob::digger, mob.rarity, 0, 1);
        }
        break;
      }
    }
    if (!triggered) return;
    while (released < total && elapsed_ + 1e-9 >= brain.summon_timer) {
      int rarity = static_cast<int>(client_rarity(mob.rarity));
      if (mob.rarity >= Rarity::ultra && released == 0) {
        // Current wiki: exactly one top-tier ant at Ultra/Super.
      } else if (rarity > 0) {
        const double roll = rng_.unit(core::RngStream::ecology);
        if (mob.rarity >= Rarity::ultra) rarity -= roll < 0.5 ? 1 : 2;
        else if (rarity == 1) rarity -= roll < 0.5 ? 1 : 0;
        else rarity -= roll < 0.05 ? 2 : roll < 0.75 ? 1 : 0;
      }
      if (!spawn_child(Mob::fire_ant_soldier, *rarity_from_client(std::max(0, rarity)),
                       released, total).valid()) break;
      ++released;
      brain.summon_timer += brain.behavior->mechanic("soldierReleaseInterval", 0.05);
    }
    if (released < total) return;
    bool alive = false;
    for (const auto child_id : brain.summons) {
      const auto* child = profile(child_id);
      if (child && child->mob == Mob::fire_ant_soldier && child->health > 0) {
        alive = true;
        break;
      }
    }
    if (!alive && mob.health > 0) {
      mob.health = 0;
      record("mob-burrow-cleared", entity, mob.owner_life, origin, released,
             "swarm-cleared");
    }
    return;
  }

  if (mob.mob == Mob::ant_hole) {
    // Wiki totals are lifetime totals for each individual hole. Regeneration or
    // killing an ant must not replenish a hole, and another hole's ants do not
    // consume this one's budget. The intermediate HP thresholds are local fits.
    const double fraction = mob.max_health > 0 ? mob.health / mob.max_health : 1;
    brain.lowest_health_fraction = std::min(brain.lowest_health_fraction, fraction);
    struct Wave { Mob kind; const char* initial_key; int initial; const char* total_key; int total;
      const char* start_key;
      double start;
      const char* end_key;
      double end;
    };
    const std::array waves{Wave{Mob::ant_baby, "initialBabyAnts", 3, "totalBabyAnts", 5,
                                "babyReleaseStart", 1.0, "babyReleaseEnd", 0.93},
                           Wave{Mob::ant_worker, "initialWorkerAnts", 2, "totalWorkerAnts", 8,
                                "workerReleaseStart", 0.95, "workerReleaseEnd", 0.6},
                           Wave{Mob::ant_soldier, "initialSoldierAnts", 1, "totalSoldierAnts", 26,
                                "soldierReleaseStart", 0.65, "soldierReleaseEnd", 0.0}};
    for (const auto& wave : waves) {
      const int initial = static_cast<int>(brain.behavior->mechanic(wave.initial_key, wave.initial));
      const int total = static_cast<int>(brain.behavior->mechanic(wave.total_key, wave.total));
      const double start = brain.behavior->mechanic(wave.start_key, wave.start);
      const double end = brain.behavior->mechanic(wave.end_key, wave.end);
      const double progress = std::clamp(
          (start - brain.lowest_health_fraction) / std::max(1e-9, start - end), 0.0, 1.0);
      const int due = initial + static_cast<int>(std::floor(progress * (total - initial) + 1e-9));
      auto& released = brain.summons_released[wave.kind];
      while (released < due) {
        auto rarity = mob.rarity;
        if (client_rarity(rarity) > 0 &&
            rng_.unit(core::RngStream::ecology) <
                brain.behavior->mechanic("lowerRarityAntChance", 0.5)) {
          rarity = *rarity_from_client(client_rarity(rarity) - 1);
        }
        if (!spawn_child(wave.kind, rarity, released, total).valid()) {
          break;
        }
        ++released;
      }
    }
    const double queen_threshold = brain.behavior->mechanic("queenSpawnHealthPercent", 40) / 100;
    if (brain.lowest_health_fraction < queen_threshold &&
        brain.summons_released[Mob::ant_queen] == 0 &&
        spawn_child(Mob::ant_queen, mob.rarity, 0, 1).valid()) {
      ++brain.summons_released[Mob::ant_queen];
    }
    // Current English Digger#Spawning gives 10% for Ant Holes and takes
    // precedence over the conflicting Chinese 2%; a recording cannot measure it.
    if (fraction <= 0 && !brain.summons_released.contains(Mob::digger)) {
      auto& diggers = brain.summons_released[Mob::digger];
      if (rng_.unit(core::RngStream::ecology) <
              brain.behavior->mechanic("diggerSpawnChancePercent", 10) / 100 &&
          spawn_child(Mob::digger, mob.rarity, 0, 1).valid()) {
        ++diggers;
      }
    }
    // Only workers from this hole answer damage to it; unrelated wild workers
    // and the population belonging to another hole stay neutral.
    if (brain.target.valid() && elapsed_ - brain.last_damage_time < 0.25) {
      for (const auto child_id : brain.summons) {
        const auto* child = profile(child_id);
        const auto child_brain = mob_brains_.find(child_id);
        if (child && child->mob == Mob::ant_worker && child_brain != mob_brains_.end()) {
          child_brain->second.target = brain.target;
          child_brain->second.aggro = true;
          child_brain->second.memory_until = elapsed_ + default_aggro_memory;
        }
      }
    }
    return;
  }

  const auto* summon = brain.behavior->ability(MobAbilityKind::summon);
  if (summon == nullptr || !summon->active_for(mob.rarity)) {
    return;
  }
  if (summon->summon_kind == Mob::none) {
    return;
  }
  const bool recorded_wasp = combat_rules_.calibrated_super_wasp_brood &&
      mob.mob == Mob::wasp && mob.rarity == Rarity::super && !mob.owner.valid();
  if (recorded_wasp) {
    if (!brain.egg_pending &&
        (!brain.target.valid() || brain.special_until > 0 || brain.shot_release_at > 0 ||
         elapsed_ + 1e-9 < brain.shot_recovery_until)) return;
    std::erase_if(brain.summons, [this](core::EntityId child) {
      const auto* value = profile(child);
      return !value || value->health <= 0;
    });
    if (!brain.egg_pending) {
      // The interval is upstream's bounded scheduling choice; the 0.8 s
      // pre-birth state is measured. Do not start it when the brood is full.
      brain.summon_timer = elapsed_ + 5;
      if (brain.summons.size() >= 2) return;
      brain.egg_pending = true;
      brain.lay_pause_until = elapsed_ + .8;
      brain.movement_velocity = {};
      return;
    }
    // Death/invalid target already cancels laying in targeting. Ordinary
    // range loss should not postpone a begun warning into an unseen birth.
    if (elapsed_ + 1e-9 < brain.lay_pause_until) return;
    brain.lay_pause_until = 0;
    brain.egg_pending = false;
    brain.summon_timer = elapsed_ + 5;
    if (brain.summons.size() < 2 && mob_definition(Mob::wasp).rarities[Rarity::ultra]) {
      spawn_child(Mob::wasp, Rarity::ultra, 0, 1);
    }
    return;
  }
  // A capped mother still waits for the next laying attempt. Otherwise every
  // capped Queen scans the entire mob population on each simulation tick.
  if (!brain.egg_pending) {
    brain.summon_timer =
        elapsed_ + std::max(1.0, summon->interval_seconds > 0
                                     ? summon->interval_seconds
                                     : brain.behavior->mechanic("summonIntervalSeconds", 2.5));
  }
  Rarity child_rarity = mob.rarity;
  if (mob.mob == Mob::ant_queen || mob.mob == Mob::hornet || mob.mob == Mob::wasp) {
    child_rarity = static_cast<Rarity>(std::max(0, static_cast<int>(client_rarity(mob.rarity)) - 1));
  } else if (mob.mob == Mob::rock || (mob.mob == Mob::bubble && mob.rarity == Rarity::super)) {
    child_rarity = mob.rarity == Rarity::super && rng_.unit(core::RngStream::ecology) < 0.5
                       ? Rarity::mythic : Rarity::ultra;
  } else if (mob.mob == Mob::bush) {
    // The Jungle encounter uses a pool of Ultra species. The catalogue stores
    // one summon entry per species rather than a distinct attack for each.
    child_rarity = Rarity::ultra;
    std::vector<const MobAbility*> candidates;
    for (const auto& ability : brain.behavior->abilities) {
      if (ability.kind == MobAbilityKind::summon && ability.trigger == MobTrigger::on_damage &&
          ability.active_for(mob.rarity) && ability.summon_kind != Mob::none &&
          mob_definition(ability.summon_kind).rarities[child_rarity]) {
        candidates.push_back(&ability);
      }
    }
    if (candidates.empty()) return;
    const auto index = static_cast<std::size_t>(
        rng_.unit(core::RngStream::ecology) * candidates.size());
    summon = candidates[std::min(index, candidates.size() - 1)];
  } else if (mob.mob == Mob::beetle_pharaoh) {
    child_rarity = mob.rarity == Rarity::super ? Rarity::mythic : Rarity::ultra;
  }
  const auto& summon_definition = mob_definition(summon->summon_kind);
  if (!summon_definition.rarities[child_rarity]) {
    // Name-only catalogue entries (status: missing) cannot be instantiated.
    return;
  }
  const int maximum = mob.mob == Mob::ant_queen
          ? static_cast<int>(brain.behavior->mechanic("soldierSummonCap", 20))
          : (mob.mob == Mob::hornet || mob.mob == Mob::wasp) ? 5 : mob.mob == Mob::rock
          ? static_cast<int>(maximum_entities) :
      summon->maximum > 0
          ? summon->maximum
          : std::max(1, static_cast<int>(brain.behavior->mechanic("maxSummons", 4)));
  int alive = 0;
  for (const auto child_id : brain.summons) {
    const auto* child = profile(child_id);
    if (child && child->health > 0 &&
        (mob.mob == Mob::bush || child->mob == summon->summon_kind ||
         (mob.mob == Mob::ant_queen && child->mob == Mob::ant_soldier))) ++alive;
  }
  if (alive >= maximum) {
    brain.egg_pending = false;
    return;
  }
  if (mob.mob == Mob::ant_queen) {
    if (!brain.egg_pending) {
      // Native state bit 2 starts before the egg exists. The egg appears at
      // the rear on the first tick after the roughly 0.3s laying pause.
      brain.egg_pending = true;
      brain.lay_pause_until = elapsed_ + brain.behavior->mechanic("eggLayPauseSeconds", 0.3);
      brain.movement_velocity = {};
      return;
    }
    if (elapsed_ + 1e-9 < brain.lay_pause_until) {
      return;
    }
    brain.egg_pending = false;
  }
  const int count = std::max(1, summon->count);
  for (int index = 0; index < count && alive < maximum; ++index, ++alive) {
    const auto spawned = spawn_child(summon->summon_kind, child_rarity, index, count);
    if (!spawned.valid()) {
      continue;
    }
  }
}

bool WorldInstance::hatch_ant_egg(core::EntityId egg, MobPlacementIndex* placement) {
  if (store_.size() >= maximum_entities) return false;
  const auto found = mob_brains_.find(egg);
  const auto* egg_profile = profile(egg);
  const auto* egg_body = store_.find(egg);
  if (found == mob_brains_.end() || !egg_profile || !egg_body ||
      egg_profile->mob != Mob::ant_egg || found->second.summoner_kind != Mob::ant_queen) {
    return false;
  }
  const auto parent = found->second.summoner;
  const auto petal_slot = egg_profile->summon_loadout_slot;
  const auto home = found->second.home;
  const auto position = egg_body->position;
  const auto rarity = egg_profile->rarity;
  const auto owner = egg_profile->owner;
  const auto life = egg_profile->owner_life;
  const double radius = sample_mob_radius(Mob::ant_soldier, rarity);
  if (map_->mob_blocked(position, radius)) return false;
  auto* index = prepare_mob_placement(placement);
  // The shell and hatchling share a position in Ant-Hell-2. A free-space
  // search sees the still-present shell as a blocker and incorrectly ejects
  // the Soldier to another position.
  const auto soldier = spawn_mob_with_radius(Mob::ant_soldier, rarity, position, radius, index);
  if (!soldier.valid()) return false;
  profiles_.at(soldier).owner = owner;
  profiles_.at(soldier).owner_life = life;
  profiles_.at(soldier).summon_loadout_slot = petal_slot;
  auto& brain = mob_brains_[soldier];
  brain.behavior = &catalog_->mob_behavior(Mob::ant_soldier);
  brain.summoner = parent;
  brain.summoner_kind = Mob::ant_queen;
  if (const auto mother = mob_brains_.find(parent); mother != mob_brains_.end()) {
    mother->second.summons.push_back(soldier);
  }
  brain.home = home;
  brain.hatch_time = elapsed_;
  erase_entity(egg);
  if (index) {
    index->remove(egg.slot);
  }
  record("mob-hatch", soldier, life, position, 1, "ant_soldier");
  return true;
}

void WorldInstance::initialize_dandelion_missiles(core::EntityId entity, EntityProfile& mob,
                                                MobBrain& brain) {
  if (brain.dandelion_seeded) return;
  brain.dandelion_seeded = true;
  const auto* source = brain.behavior->ability(MobAbilityKind::dandelion_missile);
  if (!source) return;
  const auto* body = store_.find(entity);
  if (!body) return;
  const auto origin = body->position;
  const double rotation = std::atan2(body->facing.y, body->facing.x);
  const auto& rules = mob_definition(mob.mob).rarities[mob.rarity];
  const auto attribute = [&](const char* key, double fallback) {
    if (!rules) return fallback;
    const auto found = rules->attributes.find(key);
    return found == rules->attributes.end() ? fallback : found->second;
  };
  // Captured Garden plants carry ten native type-1 entities at 36-degree
  // intervals. Current field44 attaches their local transforms to the mob.
  const int budget = std::clamp(static_cast<int>(brain.behavior->mechanic("missileCount", 10)), 1, 128);
  for (int index = 0; index < budget && store_.size() < maximum_entities; ++index) {
    const double angle = tau * index / budget;
    const core::Vec2 offset = core::Vec2{std::cos(angle), std::sin(angle)} * (1.8 * mob.radius);
    const auto seed = spawn_effect_petal(Petal::dandelion, mob.rarity, mob.name,
        origin + rotate(offset, rotation), 0.36 * mob.radius, {}, default_missile_lifetime,
        mob.owner_life, mob.owner);
    auto& projectile = profiles_.at(seed);
    projectile.projectile_source = entity;
    projectile.native_projectile_type = 1;
    projectile.projectile_attached = true;
    projectile.projectile_offset = offset;
    projectile.damage = source->damage > 0 ? source->damage : attribute("dandelion_damage", mob.damage);
    projectile.health = projectile.max_health = attribute("dandelion_health", 1);
    projectile.heal_reduction_on_hit = 0.20;
    projectile.heal_reduction_seconds = 30.0;
    store_.find(seed)->facing = rotate({std::cos(angle), std::sin(angle)}, rotation);
    brain.dandelion_seeds.push_back(seed);
  }
}

void WorldInstance::release_dandelion_missiles(core::EntityId entity, EntityProfile& mob,
                                             MobBrain& brain, bool all) {
  initialize_dandelion_missiles(entity, mob, brain);
  const auto* source = brain.behavior->ability(MobAbilityKind::dandelion_missile);
  const auto* body = store_.find(entity);
  if (!source || !body) return;
  const auto origin = body->position;
  const double rotation = std::atan2(body->facing.y, body->facing.x);
  const double speed = source->speed > 0 ? source->speed : default_missile_speed;
  const auto budget = static_cast<int>(brain.dandelion_seeds.size());
  // Garden-AntHole 971807..971862 starts at local slot zero and advances 36
  // degrees, independently of the target's direction. Destroyed slots are
  // skipped within the same firing interval.
  while (brain.fired_projectiles < budget) {
    const auto seed = brain.dandelion_seeds[static_cast<std::size_t>(brain.fired_projectiles++)];
    auto* projectile = profile(seed);
    auto* seed_body = store_.find(seed);
    if (!projectile || !seed_body || projectile->health <= 0 || !projectile->projectile_attached)
      continue;  // Destroyed seeds never regrow or return in the death volley.
    seed_body->position = origin + rotate(projectile->projectile_offset, rotation);
    const auto aim = core::normalized_or(seed_body->position - origin, {1, 0}, 1e-9);
    seed_body->facing = aim;
    projectile->previous_position = seed_body->position;
    projectile->projectile_attached = false;
    projectile->velocity = aim * brain.behavior->mechanic("missileLaunchSpeed", speed);
    projectile->projectile_cruise_speed = speed;
    projectile->projectile_speed_response = brain.behavior->mechanic("missileSpeedResponse", 0);
    projectile->lifetime = default_missile_lifetime;
    record("mob-attack", entity, mob.owner_life, origin, projectile->damage, "dandelion_missile");
    if (!all) break;
  }
}

void WorldInstance::update_mob_attack(core::EntityId entity, EntityProfile& mob, MobBrain& brain,
                                      MobPlacementIndex& placement, double dt) {
  const auto& value = *brain.behavior;
  const auto* body = store_.find(entity);
  if (!body) {
    return;
  }
  // EntityStore can relocate its bodies when an attack spawns entities.
  // Keep values rather than borrowed Body pointers across those spawns.
  const auto origin = body->position;
  const auto life = body->life;
  const auto* target = brain.target.valid() ? store_.find(brain.target) : nullptr;
  const bool has_target = target != nullptr;
  const auto target_id = has_target ? target->id : core::EntityId{};
  const auto target_position = has_target ? target->position : core::Vec2{};
  const double distance = has_target ? (target_position - origin).length() : 0;
  core::Vec2 target_velocity;
  if (has_target && brain.sampled_target == target_id && elapsed_ > brain.target_sample_time) {
    target_velocity = (target_position - brain.sampled_target_position) *
                      (1.0 / (elapsed_ - brain.target_sample_time));
  }
  brain.sampled_target = target_id;
  brain.sampled_target_position = target_position;
  brain.target_sample_time = elapsed_;
  if (mob.mob == Mob::ant_hole || mob.mob == Mob::garbage || mob.mob == Mob::fire_ant_burrow) {
    mob_summon(entity, mob, brain, &placement);
    return;
  }
  if (mob.mob == Mob::dandelion) {
    // Damage starts one autonomous, finite spiral. Losing the provoking flower
    // or moving outside an arbitrary shot range must not interrupt it.
    const auto* seed = value.ability(MobAbilityKind::dandelion_missile);
    if (seed && brain.dandelion_firing && elapsed_ + 1e-9 >= brain.attack_timer &&
        brain.fired_projectiles < static_cast<int>(brain.dandelion_seeds.size())) {
      release_dandelion_missiles(entity, mob, brain, false);
      brain.attack_timer = elapsed_ + (seed->interval_seconds > 0 ? seed->interval_seconds : 0.2);
    }
    return;
  }

  // The antenna warning is exclusive with both ordinary fire and the spin.
  // The common laying timer completes or cancels before attacks resume.
  if (mob.mob == Mob::wasp && brain.egg_pending) return;

  const bool calibrated_spin = has_calibrated_stinger_spin(mob);
  if (calibrated_spin && brain.special_until > 0) {
    advance_stinger_spin(entity, mob, brain, placement, dt);
    return;
  }
  if (calibrated_spin && mob.health > 0 && has_target &&
      elapsed_ + 1e-9 >= brain.special_cooldown && brain.shot_release_at <= 0 &&
      elapsed_ + 1e-9 >= brain.shot_recovery_until && profile(brain.mounted_projectile)) {
    brain.special_started = elapsed_ + 2;
    brain.special_until = brain.special_started + 5;
    brain.special_cooldown = brain.special_until + 10 + 5 * rng_.unit(core::RngStream::ecology);
    brain.movement_velocity = {};
    record("mob-special-start", entity, mob.owner_life, origin, 0,
           mob.mob == Mob::wasp ? "wasp-spin" : "hornet-spin");
    return;
  }
  if (!calibrated_spin && mob.rarity >= Rarity::super &&
      (mob.mob == Mob::hornet || mob.mob == Mob::wasp || mob.mob == Mob::spider)) {
    if (has_target && brain.special_until <= 0 && elapsed_ >= brain.special_cooldown) {
      const bool hornet = mob.mob == Mob::hornet || mob.mob == Mob::wasp;
      brain.special_started = elapsed_ + value.mechanic("specialWindupSeconds", 0.3);
      brain.special_until = brain.special_started +
          value.mechanic("specialSpinSeconds", hornet ? 3.0 : 1.5);
      brain.special_cooldown = brain.special_until + value.mechanic("specialIntervalSeconds", 8.0);
      brain.special_shots = 0;
      brain.shot_release_at = 0;
      brain.spin_center = origin - core::Vec2{value.mechanic("spinOrbitRadius", 120), 0};
      brain.movement_velocity = {};
      record("mob-special-start", entity, mob.owner_life, origin, 0,
             mob.mob == Mob::wasp ? "wasp-spin" : hornet ? "hornet-spin" : "spider-spin");
    }
    if (brain.special_until > 0) {
      if ((mob.mob == Mob::hornet || mob.mob == Mob::wasp) && elapsed_ >= brain.special_started) {
        const int volleys = std::clamp(static_cast<int>(value.mechanic("superSpinMissileVolleys", 3)), 1, 10);
        const int per_volley = std::clamp(static_cast<int>(value.mechanic("spinMissilesPerVolley", 24)), 1, 64);
        const int total = volleys * per_volley;
        const double progress = std::clamp((elapsed_ - brain.special_started) /
                                              (brain.special_until - brain.special_started), 0.0, 1.0);
        const int due = std::min(total, static_cast<int>(std::floor(progress * total)) + 1);
        const auto* missile = value.ability(mob.mob == Mob::wasp
            ? MobAbilityKind::curved_missile : MobAbilityKind::missile);
        if (missile) {
          auto lower = mob;
          lower.rarity = *rarity_from_client(client_rarity(mob.rarity) - 1);
          auto shot = *missile;
          shot.count = 1;
          while (brain.special_shots < due) {
            const double angle = tau * brain.special_shots / per_volley;
            spawn_mob_projectile(entity, lower, shot, {std::cos(angle), std::sin(angle)});
            ++brain.special_shots;
          }
        }
      }
      if (elapsed_ < brain.special_until) return;
      if (mob.mob == Mob::spider) {
        const auto patch = spawn_ground_petal(Petal::web, mob.rarity, origin,
            value.mechanic("giantWebRadius", 500), value.mechanic("giantWebLifetime", 10), 0);
        if (auto* web = profile(patch)) {
          web->hostile = !mob.owner.valid();
          web->owner = mob.owner;
          web->owner_life = mob.owner_life;
          web->native_web = true;
          web->projectile_source = entity;
        }
        record("mob-giant-web", entity, mob.owner_life, origin,
               value.mechanic("giantWebRadius", 500), "spider-spin");
      }
      brain.special_until = 0;
      brain.attack_timer = elapsed_ + 0.5;
    }
  }

  for (const auto& ability : value.abilities) {
    if (!ability.active_for(mob.rarity)) {
      continue;
    }
    double range = ability.range > 0 ? ability.range : 620;
    if ((mob.mob == Mob::hornet || mob.mob == Mob::wasp) &&
        value.mechanic("missileRangeIncludesRadii", 0) != 0) {
      const auto* target_profile = profile(target_id);
      range += mob.radius + (target_profile ? target_profile->radius : 0);
    }
    switch (ability.kind) {
      case MobAbilityKind::missile:
      case MobAbilityKind::curved_missile:
      case MobAbilityKind::homing_missile:
      case MobAbilityKind::shotgun_missile:
      case MobAbilityKind::poison_missile:
      case MobAbilityKind::pea:
      case MobAbilityKind::dandelion_missile: {
        if (mob.mob == Mob::scorpion && mob.rarity < Rarity::legendary &&
            brain.fired_projectiles > 0) break;
        const bool rear_shooter = mob.mob == Mob::hornet || mob.mob == Mob::wasp;
        const bool winding_up = rear_shooter && brain.shot_release_at > 0;
        const bool mantis_burst = mob.mob == Mob::mantis && ability.kind == MobAbilityKind::pea;
        // Published type-6 launches continue through the retained-lock band,
        // including a third pea near 971 centre units. No separate 620-unit
        // firing boundary is supported; target validity/retention gates it.
        if (!winding_up && (!has_target || (!mantis_burst && distance > range))) {
          if (ability.kind == MobAbilityKind::pea) brain.burst_shots = 0;
          break;
        }
        if (winding_up && elapsed_ + 1e-9 < brain.shot_release_at) {
          break;
        }
        if (ability.kind == MobAbilityKind::pea && mob.mob == Mob::mantis) {
          if (brain.burst_shots == 0 && elapsed_ < brain.attack_timer) break;
          if (elapsed_ + 1e-9 < brain.burst_timer) break;
          if (brain.burst_shots == 0) {
            brain.attack_timer = elapsed_ + (ability.interval_seconds > 0
                ? ability.interval_seconds : 10.0 / 3.0);
          }
          const double lead = distance / (ability.speed > 0 ? ability.speed : 600);
          const double sign = brain.burst_shots == 1 ? 1 : brain.burst_shots == 2 ? -1 : 0;
          const auto aim = core::normalized_or(target_position + target_velocity * (sign * lead) -
              origin, {1, 0}, 1e-9);
          auto shot = ability;
          shot.count = 1;
          spawn_mob_projectile(entity, mob, shot, aim);
          brain.burst_timer = elapsed_ + value.mechanic("peaBurstSpacingSeconds", 1.0 / 3.0);
          if (++brain.burst_shots >= 3) brain.burst_shots = 0;
          break;
        }
        if (!winding_up && elapsed_ < brain.attack_timer) {
          break;
        }
        auto aim_position = target_position;
        if (!winding_up && (mob.mob == Mob::hornet || mob.mob == Mob::wasp) &&
            mob.rarity >= Rarity::epic) {
          const double shot_speed = value.mechanic(
              "missilePredictionSpeed", ability.speed > 0 ? ability.speed : default_missile_speed);
          // The recorded Hornet locks this intercept when it turns, before the
          // 0.3s windup. Its fitted prediction speed differs from cruise speed.
          const auto offset = target_position - origin;
          const double a = target_velocity.squared_length() - shot_speed * shot_speed;
          const double b = 2 * offset.dot(target_velocity);
          const double c = offset.squared_length();
          double intercept = 0;
          if (std::abs(a) < 1e-9) {
            if (b < -1e-9) intercept = -c / b;
          } else if (const double discriminant = b * b - 4 * a * c; discriminant >= 0) {
            const double first = (-b - std::sqrt(discriminant)) / (2 * a);
            const double second = (-b + std::sqrt(discriminant)) / (2 * a);
            if (first > 0) intercept = first;
            if (second > 0 && (intercept == 0 || second < intercept)) intercept = second;
          }
          aim_position += target_velocity * std::min(intercept, default_missile_lifetime);
        }
        const auto aim = winding_up ? brain.shot_direction
                                    : core::normalized_or(aim_position - origin, {1, 0}, 1e-9);
        auto ability_value = ability;
        if (ability_value.count <= 1 && ability.kind == MobAbilityKind::shotgun_missile) {
          ability_value.count = 5;
        }
        const bool mounted = mob.mob == Mob::hornet || mob.mob == Mob::wasp ||
                             mob.mob == Mob::scorpion;
        if (mounted && !profile(brain.mounted_projectile)) {
          brain.shot_release_at = 0;
          break;
        }
        if (mounted) {
          store_.find(entity)->facing = aim * -1;
        }
        const double windup = rear_shooter ? value.mechanic("missileWindupSeconds", 0.3) : 0;
        if (rear_shooter && !winding_up && windup > 0) {
          brain.shot_direction = aim;
          brain.shot_release_at = elapsed_ + windup;
          brain.shot_recovery_until = elapsed_ + value.mechanic("missileHoldSeconds", 0.5);
          record("mob-shot-windup", entity, mob.owner_life, origin, windup,
                 mob.mob == Mob::wasp ? "wasp" : "hornet");
          break;
        }
        spawn_mob_projectile(entity, mob, ability_value, aim,
                             mounted ? brain.mounted_projectile : core::EntityId{});
        brain.shot_release_at = 0;
        if (mounted) {
          brain.mounted_projectile = {};
          brain.mounted_projectile_ready = elapsed_ + value.mechanic("missileReloadDelay", 0.55);
          ++brain.fired_projectiles;
        }
        double interval = ability.interval_seconds > 0 ? ability.interval_seconds
                                                       : default_attack_interval;
        if (mob.mob == Mob::hornet || mob.mob == Mob::wasp || mob.mob == Mob::scorpion) {
          store_.find(entity)->facing = aim * -1;
          const auto recoil = aim * -value.mechanic("missileRecoil", 140);
          if (rear_shooter) {
            // Garden-3's attachment-clear frame already includes this step's
            // recoil travel. The general knockback pass has run, so integrate
            // only this newly added impulse here rather than delaying a tick.
            const double retention = std::pow(.992, dt * 1000);
            auto* source = store_.find(entity);
            const auto before = source->position;
            source->position = map_->resolve_mob_move(before,
                recoil * (.125 * (1 - retention)), mob.radius);
            mob.knockback_displacement += source->position - before;
            mob.knockback += recoil * retention;
          } else {
            mob.knockback += recoil;
          }
          if (mob.mob != Mob::scorpion && mob.rarity >= Rarity::legendary) {
            interval *= value.mechanic("fastFireIntervalScale", 0.65);
          }
          interval = value.mechanic(
              "missileIntervalRarity" + std::to_string(client_rarity(mob.rarity)), interval);
        }
        // Per-rarity recording fits describe release-to-release periods.
        brain.attack_timer = elapsed_ + std::max(0.0, interval - windup);
        break;
      }
      case MobAbilityKind::lightning_chain: {
        if (mob.mob == Mob::firefly || mob.mob == Mob::firefly_magic) break;
        if (mob.mob == Mob::jellyfish && !has_target) break;
        if (elapsed_ < brain.lightning_timer) {
          break;
        }
        const auto& rules = mob_definition(mob.mob).rarities[mob.rarity];
        const double damage = ability.damage > 0 ? ability.damage
                              : rules && rules->attributes.count("lightning") > 0
                                  ? rules->attributes.at("lightning")
                                  : mob.damage;
        const int bounces = ability.bounces > 0 ? ability.bounces
                            : rules && rules->attributes.count("bounces") > 0
                                ? static_cast<int>(rules->attributes.at("bounces"))
                                : 3;
        spawn_lightning(entity, mob.owner, life, origin, damage, std::max(1, bounces),
                        range > 0 ? range : 360, 0.35);
        brain.lightning_timer = elapsed_ + std::max(0.6, ability.interval_seconds);
        break;
      }
      case MobAbilityKind::laser: {
        if (!has_target || distance > range || elapsed_ < brain.lightning_timer) {
          break;
        }
        const auto& rules = mob_definition(mob.mob).rarities[mob.rarity];
        const double damage = ability.damage > 0 ? ability.damage
                              : rules && rules->attributes.count("damage_lightning") > 0
                                  ? rules->attributes.at("damage_lightning")
                                  : mob.damage;
        const auto heading = core::normalized_or(target_position - origin, {1, 0}, 1e-9);
        const auto end = origin + heading * range;
        for (const auto& [account, player] : players_.records()) {
          (void)account;
          if (player.phase != sim::PlayerPhase::alive) {
            continue;
          }
          const auto* player_body = store_.find(player.body);
          if (!player_body) {
            continue;
          }
          const auto to_player = player_body->position - origin;
          const double along = to_player.dot(heading);
          if (along < 0 || along > range) {
            continue;
          }
          const double off = std::abs(to_player.x * heading.y - to_player.y * heading.x);
          if (off > 42 + player_radius) {
            continue;
          }
          DamageEvent event;
          event.target = player.body;
          event.attacker = entity;
          event.attacker_life = life;
          event.amount = -damage;
          event.kind = DamageKind::lightning;
          event.cause = "laser";
          apply_damage(event);
        }
        record("mob-laser", entity, life, end, damage, "laser");
        brain.lightning_timer = elapsed_ + std::max(0.8, ability.interval_seconds);
        break;
      }
      case MobAbilityKind::pollen:
      case MobAbilityKind::pearl: {
        if (ability.kind == MobAbilityKind::pearl && !has_target) break;
        if (elapsed_ < brain.trail_timer) {
          break;
        }
        const Petal kind = ability.kind == MobAbilityKind::pollen ? Petal::pollen : Petal::pearl;
        const auto& rules = mob_definition(mob.mob).rarities[mob.rarity];
        const char* damage_key =
            ability.kind == MobAbilityKind::pollen ? "pollen_damage" : "pearl_damage";
        const double damage = rules && rules->attributes.count(damage_key) > 0
                                  ? rules->attributes.at(damage_key)
                                  : mob.damage;
        const double radius = ability.kind == MobAbilityKind::pollen
            ? radius_for_rarity(ability.radius > 0 ? ability.radius : 7, mob.rarity)
            : radius_for_rarity(ability.radius > 0 ? ability.radius : 11, mob.rarity);
        const auto ground = spawn_ground_petal(
            kind, mob.rarity, origin, radius,
            ability.duration_seconds > 0 ? ability.duration_seconds :
                ability.kind == MobAbilityKind::pollen ? 5 : 12, damage);
        if (auto* ground_profile = profile(ground)) {
          ground_profile->hostile = !mob.owner.valid();
          ground_profile->owner = mob.owner;
          ground_profile->owner_life = mob.owner_life;
          if (ability.kind == MobAbilityKind::pollen && mob.mob == Mob::bumble_bee) {
            ground_profile->native_projectile_type = 5;
            ground_profile->projectile_source = entity;
          }
          if (ability.kind == MobAbilityKind::pearl && mob.mob == Mob::shell) {
            ground_profile->native_projectile_type = 8;
            ground_profile->projectile_source = entity;
          }
          const char* health_key = ability.kind == MobAbilityKind::pollen
              ? "pollen_health" : "pearl_health";
          if (rules && rules->attributes.count(health_key) > 0) {
            ground_profile->health = ground_profile->max_health = rules->attributes.at(health_key);
          }
        }
        const double interval = mob.mob == Mob::bumble_bee
            ? value.mechanic("pollenIntervalSeconds", 0.32) : ability.interval_seconds;
        brain.trail_timer = elapsed_ + std::max(mob.mob == Mob::bumble_bee ? 0.05 : 1.0, interval);
        break;
      }
      case MobAbilityKind::web_trail:
      case MobAbilityKind::electric_web_trail: {
        if (mob.mob == Mob::spider) {
          if (!brain.aggro) {
            brain.spider_weaving = false;
            break;
          }
          if (!brain.spider_weaving) {
            brain.spider_weaving = true;
            brain.trail_timer = elapsed_;
          }
        }
        if (elapsed_ < brain.trail_timer) {
          break;
        }
        if (mob.mob != Mob::spider && brain.movement_velocity.squared_length() < 1) {
          break;
        }
        const Petal kind =
            ability.kind == MobAbilityKind::web_trail ? Petal::web : Petal::electric_web;
        const double radius = ability.radius > 0 ? ability.radius :
            mob.mob == Mob::spider ? mob.radius * value.mechanic("webRadiusScale", 0.7) : 60;
        const auto ground = spawn_ground_petal(
            kind, mob.rarity, origin, radius,
            ability.duration_seconds > 0 ? ability.duration_seconds : 10, ability.damage);
        if (auto* patch = profile(ground)) {
          patch->hostile = !mob.owner.valid();
          patch->owner = mob.owner;
          patch->owner_life = mob.owner_life;
          if (mob.mob == Mob::spider) {
            patch->native_web = true;
            patch->projectile_source = entity;
          }
        }
        const double interval = mob.mob == Mob::spider
            ? value.mechanic("webTrailIntervalSeconds", 0.6) : ability.interval_seconds;
        brain.trail_timer = elapsed_ + std::max(0.2, interval);
        break;
      }
      case MobAbilityKind::poison_aura:
      case MobAbilityKind::radiation_aura: {
        if (elapsed_ < brain.aura_timer) {
          break;
        }
        const double radius = ability.radius > 0 ? ability.radius : 120;
        const double damage = ability.damage > 0 ? ability.damage : mob.damage * 0.5;
        for (const auto& [account, player] : players_.records()) {
          (void)account;
          if (player.phase != sim::PlayerPhase::alive) {
            continue;
          }
          const auto* player_body = store_.find(player.body);
          if (!player_body) {
            continue;
          }
          if ((player_body->position - origin).length() > radius + player_radius) {
            continue;
          }
          DamageEvent event;
          event.target = player.body;
          event.attacker = entity;
          event.attacker_life = life;
          event.amount = -damage;
          event.kind = ability.kind == MobAbilityKind::poison_aura ? DamageKind::poison
                                                                   : DamageKind::radiation;
          event.cause =
              ability.kind == MobAbilityKind::poison_aura ? "poison-aura" : "radiation-aura";
          apply_damage(event);
        }
        brain.aura_timer = elapsed_ + std::max(0.3, ability.interval_seconds);
        break;
      }
      case MobAbilityKind::summon: {
        if (ability.trigger == MobTrigger::periodic && elapsed_ >= brain.summon_timer) {
          mob_summon(entity, mob, brain, &placement);
        } else if (ability.trigger == MobTrigger::on_damage &&
                   elapsed_ - brain.last_damage_time < 0.2 && elapsed_ >= brain.summon_timer) {
          mob_summon(entity, mob, brain, &placement);
        } else if (ability.trigger == MobTrigger::player_nearby && elapsed_ >= brain.summon_timer) {
          // Structures wake on proximity even while they have no combat has_target.
          double best = range;
          bool near = false;
          for (const auto& [account, player] : players_.records()) {
            (void)account;
            if (player.phase != sim::PlayerPhase::alive) {
              continue;
            }
            const auto* player_body = store_.find(player.body);
            const auto* player_profile = profile(player.body);
            if (!player_body || !player_profile ||
                elapsed_ + 1e-9 < player_profile->status.spawn_protected_until) {
              continue;
            }
            const double distance_to_player = (player_body->position - origin).length();
            if (distance_to_player < best) {
              best = distance_to_player;
              near = true;
            }
          }
          if (near) {
            mob_summon(entity, mob, brain, &placement);
          }
        }
        break;
      }
      case MobAbilityKind::psionic: {
        if (elapsed_ < brain.aura_timer) {
          break;
        }
        const double radius = ability.radius > 0 ? ability.radius : 420;
        for (const auto& [account, player] : players_.records()) {
          (void)account;
          if (player.phase != sim::PlayerPhase::alive) {
            continue;
          }
          const auto* player_body = store_.find(player.body);
          if (!player_body) {
            continue;
          }
          const auto* player_profile = profile(player.body);
          if (!player_profile || elapsed_ + 1e-9 < player_profile->status.spawn_protected_until ||
              (player_body->position - origin).length() > radius) {
            continue;
          }
          for (auto& slot : petal_slots_) {
            if (slot.owner_life != player.life) {
              continue;
            }
            remove_petal_summons(slot);
            // Psionic suppression also cancels an aura surviving an ordinary break.
            slot.healing_ready = false;
            if (slot.reload_remaining > 0) {
              continue;
            }
            slot.reload_remaining = std::max(slot.reload_seconds, 2.0);
            slot.reload_duration = slot.reload_remaining;
            if (slot.entity.valid()) {
              if (slot.behavior && slot.behavior->ability == PetalAbility::summon &&
                  slot.behavior->activation == PetalActivation::on_break) {
                erase_entity(slot.entity);
                slot.entity = {};
                slot.active_seconds = 0;
              } else {
                break_petal(slot.entity, "psionic", placement.ready ? &entity_index_ : nullptr);
              }
            }
            record("petal-disabled", {}, player.life, player_body->position, 0, "psionic");
          }
        }
        brain.aura_timer = elapsed_ + std::max(3.0, ability.interval_seconds);
        break;
      }
      case MobAbilityKind::swallow: {
        if (mob.mob == Mob::worm && brain.underground) break;
        const auto* victim = profile(target_id);
        const double reach = ability.radius > 0 ? ability.radius
                                               : mob.radius + (victim ? victim->radius : 0);
        if (!has_target || distance > reach) {
          break;
        }
        if (elapsed_ < brain.attack_timer) {
          break;
        }
        DamageEvent event;
        event.target = brain.target;
        event.attacker = entity;
        event.attacker_life = life;
        event.amount = -(ability.damage > 0 ? ability.damage : mob.damage * 0.25);
        event.kind = DamageKind::poison;
        event.poison_dps =
            ability.poison_per_second > 0 ? ability.poison_per_second : mob.damage * 0.5;
        event.poison_seconds = 3.0;
        event.cause = "swallowed";
        apply_damage(event);
        record("swallowed", brain.target, life, target_position, 1, "swallow");
        brain.attack_timer = elapsed_ + 1.0;
        break;
      }
      case MobAbilityKind::undead_revive:
      case MobAbilityKind::explode_on_death:
      case MobAbilityKind::lifesteal:
      case MobAbilityKind::contact:
      case MobAbilityKind::poison_contact:
      case MobAbilityKind::dash:
      case MobAbilityKind::lightning_contact:
        break;
    }
  }
}

void WorldInstance::update_mobs(double dt) {
  MobPlacementIndex placement;
  std::vector<core::EntityId> expired_summons;
  for (const auto& [entity, value] : profiles_) {
    if (value.kind == EntityKind::mob && value.owner.valid() && value.lifetime > 0 && elapsed_ >= value.lifetime)
      expired_summons.push_back(entity);
  }
  for (const auto id : expired_summons) {
    if (const auto* value = profile(id); value && store_.find(id)) {
      record("death", id, value->owner_life, store_.find(id)->position, 0, "summon-expired");
    }
    erase_entity(id);
  }
  std::vector<core::EntityId> hatchlings;
  for (const auto& [entity, brain] : mob_brains_) {
    if (!(brain.hatch_at > 0 && elapsed_ >= brain.hatch_at)) {
      continue;
    }
    const auto* value = profile(entity);
    if (value && value->health > 0) {
      hatchlings.push_back(entity);
    }
  }
  for (const auto egg : hatchlings) {
    hatch_ant_egg(egg, &placement);
  }
  const auto hostile_target = [&](core::AccountId owner, const EntityProfile& candidate) {
    if (summon_excluded(candidate.mob) || !enemy_body(owner, candidate)) return false;
    if (is_friendly_body(candidate)) return true;
    if (candidate.mob != Mob::none) {
      const auto allegiance = catalog_->mob_behavior(candidate.mob).aggro;
      if (allegiance == MobAggro::npc) return false;
    }
    return true;
  };
  std::vector<core::EntityId> summoned_targets;
  std::vector<core::EntityId> summon_enemies;
  // Bound expensive searches across the whole world, not just per summon.
  unsigned summon_path_budget = 4;
  std::vector<core::EntityId> honey_targets;
  for (const auto& [entity, candidate] : profiles_) {
    if (candidate.kind == EntityKind::mob && is_friendly_body(candidate)) {
      summoned_targets.push_back(entity);
    }
    // Candidate lists are shared, hostility is not. Filter from the summon's
    // point of view when selecting AND when retaining a target.
    if (candidate.health > 0 &&
        ((candidate.kind == EntityKind::mob && candidate.mob != Mob::none) ||
         candidate.kind == EntityKind::player)) summon_enemies.push_back(entity);
    if (candidate.kind == EntityKind::petal && candidate.petal == Petal::honey && !candidate.orbit) {
      honey_targets.push_back(entity);
    }
  }
  for (auto& [entity, mob] : profiles_) {
    if (mob.kind != EntityKind::mob || mob.map_object != MapObjectKind::none) {
      continue;
    }
    auto* body = store_.find(entity);
    if (!body || !body->alive) {
      continue;
    }

    const auto set_position = [&](core::Vec2 position) {
      if (placement.ready && position != body->position) {
        entity_index_.update(entity.slot, core::aabb_around(position, mob.radius));
      }
      body->position = position;
    };
    auto found = mob_brains_.find(entity);
    if (found == mob_brains_.end()) {
      MobBrain brain;
      const auto& definition = mob_definition(mob.mob);
      const auto& behavior = catalog_->mob_behavior(mob.mob);
      brain.behavior = behavior.defined ? &behavior : &fallback_behavior(definition.ai);
      brain.underground = mob.mob == Mob::worm;
      if (brain.underground) {
        brain.burrow_until = elapsed_ + brain.behavior->mechanic("burrowSeconds", 2.0);
      }
      brain.home = body->position;
      brain.wander_direction = {1, 0};
      brain.wander_until = elapsed_ + brain.behavior->mechanic("wanderMinSeconds", 1.0);
      brain.attack_timer = elapsed_ + 0.6;
      brain.lightning_timer = elapsed_ + 1.0;
      brain.summon_timer = elapsed_ +
          (mob.mob == Mob::garbage ? brain.behavior->mechanic("flySpawnIntervalSeconds", 10) : 1.0);
      brain.trail_timer = elapsed_ + 0.5;
      brain.aura_timer = elapsed_ + 1.0;
      brain.teleport_timer = elapsed_ + 2.0;
      brain.dash_cooldown = elapsed_ + 2.0;
      brain.special_cooldown = elapsed_ + brain.behavior->mechanic("specialIntervalSeconds", 8.0);
      brain.follow_distance = mob.radius * 2.2;
      mob_brains_.emplace(entity, brain);
      found = mob_brains_.find(entity);
    }
    auto& brain = found->second;
    if (brain.hatch_time == elapsed_) continue;
    const auto& value = *brain.behavior;
    if (mob.mob == Mob::digger && !mob.owner.valid()) {
      brain.defensive = mob.health < mob.max_health * value.mechanic("defensiveHealthFraction", .05);
      DamageEvent decay;
      decay.target = entity;
      decay.amount = -mob.max_health * dt / std::max(1.0, value.mechanic("lifespanSeconds", 180));
      decay.kind = DamageKind::true_damage;
      decay.cause = "digger-decay";
      apply_damage(decay);
    }
    if (mob.mob == Mob::moth && brain.last_damage_time > 0 &&
        elapsed_ - brain.last_damage_time <= dt + 1e-9) {
      brain.fled = true;
    }
    if (mob.mob == Mob::starfish) {
      const double fraction = mob.max_health > 0 ? mob.health / mob.max_health : 1;
      if (mob.status.heal_reduction >= 1 || fraction >= 1) brain.defensive = false;
      else if (fraction < value.mechanic("defensiveHealthFraction", 0.5)) brain.defensive = true;
      if (brain.defensive) {
        DamageEvent heal;
        heal.target = entity;
        const double rate = combat_rules_.calibrated_starfish_recovery
                                ? 1.0 / 3.0
                                : value.mechanic("regenPercentMaxHealthPerSecond", 40) / 100.0;
        heal.amount = mob.max_health * rate * dt;
        heal.cause = "starfish-regeneration";
        apply_damage(heal);
      }
    }
    if (mob.mob == Mob::shell &&
        elapsed_ - brain.last_damage_time >= value.mechanic("shieldRegenDelay", 5)) {
      // Ocean-2 526145..526165: body stays 82/255 while shield recharges.
      // A full-health requirement in the wiki conflicts with this current capture.
      mob.status.shield = std::min(mob.status.shield_max, mob.status.shield +
          mob.max_health * value.mechanic("shieldRegenPerSecond", 0.05) * dt);
    }
    if (mob.mob == Mob::dandelion && !brain.dandelion_seeded) {
      initialize_dandelion_missiles(entity, mob, brain);
      body = store_.find(entity);
    }
    if (mob.mob == Mob::hornet || mob.mob == Mob::wasp || mob.mob == Mob::scorpion) {
      initialize_mounted_missile(entity, mob, brain);
      body = store_.find(entity);
    }

    // Silverfish spawn holding a Garbage of their own rarity.
    if (value.carry_mob != Mob::none && !brain.carry_spawned) {
      brain.carry_spawned = true;
      const auto origin = body->position;
      const auto life = body->life;
      const auto carried =
          spawn_mob_near(value.carry_mob, mob.rarity, origin + core::Vec2{0, mob.radius + 14}, 1,
                         prepare_mob_placement(&placement));
      body = store_.find(entity);
      if (carried.valid()) {
        auto& carried_brain = mob_brains_[carried];
        carried_brain.behavior = &catalog_->mob_behavior(value.carry_mob);
        carried_brain.carrier = entity;
        carried_brain.attach_angle = 0;
        carried_brain.summon_timer = elapsed_ +
            carried_brain.behavior->mechanic("flySpawnIntervalSeconds", 10);
        brain.carrying = carried;
        auto& carried_profile = profiles_.at(carried);
        carried_profile.projectile_attached = true;
        carried_profile.projectile_source = entity;
        carried_profile.projectile_offset = {mob.radius + carried_profile.radius, 0};
        const auto attached_position = body->position +
            core::normalized_or(body->facing, {1, 0}, 1e-9) *
                carried_profile.projectile_offset.x;
        auto* carried_body = store_.find(carried);
        carried_profile.knockback_displacement += attached_position - carried_body->position;
        carried_body->position = attached_position;
        record("carry-acquired", carried, life, origin, 0, "garbage");
      }
    }

    // Carried mobs ride on their carrier (Silverfish + Garbage).
    if (brain.carrier.valid()) {
      const auto* carrier = store_.find(brain.carrier);
      if (carrier == nullptr || !carrier->alive) {
        brain.carrier = {};
        mob.projectile_attached = false;
        mob.projectile_source = {};
        mob.projectile_offset = {};
      } else {
        // field44 makes x/y local to the carrier: Sewers 64143 records
        // [210,0] = Legendary Garbage radius120 + Silverfish radius90.
        // It is allowed to clip into walls; resolving this as an independent
        // body breaks both the native attachment and its rotating hitbox.
        const double offset = mob.radius + profile(carrier->id)->radius;
        mob.projectile_attached = true;
        mob.projectile_source = brain.carrier;
        mob.projectile_offset = {offset, 0};
        mob.knockback = {};
        set_position(carrier->position +
                     core::normalized_or(carrier->facing, {1, 0}, 1e-9) * offset);
        update_mob_attack(entity, mob, brain, placement, dt);
        continue;
      }
    }
    if (mob.status.shocked(elapsed_)) {
      brain.movement_velocity = {};
      continue;
    }

    // Stick and Magic Stick summons steer from the owner's travel, not the
    // cursor, a nearby enemy, or the wild Sandstorm's random heading.
    if (mob.mob == Mob::sandstorm && mob.owner.valid()) {
      const auto* owner = players_.find_life(mob.owner_life);
      const auto* flower = owner ? store_.find(owner->body) : nullptr;
      const auto* flower_profile = flower ? profile(flower->id) : nullptr;
      core::Vec2 desired;
      if (owner && owner->phase == sim::PlayerPhase::alive && flower && flower->alive &&
          flower_profile) {
        const auto owner_velocity = (flower->position - flower_profile->previous_position -
                                     flower_profile->knockback_displacement) / dt;
        const double speed = owner_velocity.length();
        // Community gameplay notes describe an approximately one-second
        // sustained movement threshold; all other constants are local tuning.
        if (speed >= 70) {
          const auto heading = owner_velocity / speed;
          if (heading.dot(brain.storm_owner_heading) < 0.7) {
            brain.storm_owner_heading = heading;
            brain.storm_heading_seconds = 0;
          }
          brain.storm_heading_seconds = std::min(1.0, brain.storm_heading_seconds + dt);
          if (brain.storm_heading_seconds >= 1.0) {
            const double phase = elapsed_ * 2.2 + (entity.slot % 97) * 2.399963;
            const double deviation = owner->defend ? 0.08 : owner->attack ? 0.46 : 0.25;
            const auto drift = rotate(heading, deviation * std::sin(phase));
            const auto offset = body->position - flower->position;
            // Drift ahead to open a path without outrunning the owner forever.
            // A soft lateral correction keeps old storms useful after turns.
            const double ahead = offset.dot(heading);
            const double boost = std::clamp((420 - ahead) * 0.38, -280.0, 185.0);
            const auto side = offset - heading * ahead;
            desired = drift * std::clamp(speed + boost, 0.0, 680.0) -
                      core::normalized_or(side, {}, 1e-9) * std::clamp(side.length() * 0.48, 0.0, 160.0);
          }
        } else {
          brain.storm_heading_seconds = 0;
        }
      } else {
        brain.storm_heading_seconds = 0;
      }

      // Exponential relaxation both retains momentum after a turn/stop and
      // settles cleanly. Integrate it over the tick, rather than snapping.
      constexpr double response = 4.2;
      const double gain = -std::expm1(-response * dt);
      const auto residual = brain.movement_velocity - desired;
      const auto displacement = desired * dt + residual * (gain / response);
      brain.movement_velocity = desired + residual * (1 - gain);
      set_position(map_->resolve_mob_move(body->position, displacement, mob.radius));
      if (brain.movement_velocity.squared_length() > 1e-9) {
        body->facing = core::normalized_or(brain.movement_velocity, body->facing, 1e-9);
      }
      continue;
    }

    // Egg and Crown summons have a separate owner-aware controller, rather than inheriting
    // wild aggression gates. Wiki priority: aggressive > neutral > passive.
    // Ant-Hell captures measure 300/350 units/s for allied ant/beetle pursuit;
    // leash radii, wandering and steering below are local tuning choices.
    const bool ant_summon = mob.mob == Mob::ant_soldier || mob.mob == Mob::termite_soldier;
    const bool beetle_summon = mob.mob == Mob::beetle || mob.mob == Mob::beetle_hel ||
                               mob.mob == Mob::beetle_mummy;
    if (mob.owner.valid() && (ant_summon || beetle_summon)) {
      const auto* owner = players_.find_life(mob.owner_life);
      const auto* flower = owner ? store_.find(owner->body) : nullptr;
      if (!owner || owner->phase != sim::PlayerPhase::alive || !flower || !flower->alive) {
        brain.target = {}; brain.aggro = false; brain.movement_velocity = {};
        continue;
      }
      const double follow = value.mechanic("ownerFollowDistance", 220);
      const double leash = std::max(follow * 3.0, 600.0);
      const double owner_distance = (flower->position - body->position).length();
      if (owner_distance > leash) brain.returning_home = true;
      if (brain.returning_home && owner_distance <= follow) brain.returning_home = false;
      auto valid = [&](core::EntityId id) {
        const auto* candidate = profile(id);
        const auto* target = store_.find(id);
        return candidate && target && target->alive && candidate->health > 0 &&
            !candidate->invisible && !mob_underground(id) &&
            hostile_target(mob.owner, *candidate) &&
            (target->position - flower->position).length() <= leash + candidate->radius;
      };
      if (brain.returning_home || !valid(brain.target)) brain.target = {};
      if (!brain.returning_home && elapsed_ >= brain.summon_search_at) {
        brain.summon_search_at = elapsed_ + 0.25 + 0.01 * (entity.slot % 11);
        int best_priority = 4;
        double best_distance = std::numeric_limits<double>::infinity();
        core::EntityId best{};
        for (const auto id : summon_enemies) {
          if (!valid(id)) continue;
          const auto* candidate = profile(id);
          const auto* other = store_.find(id);
          const double distance = (other->position-body->position).length()-candidate->radius;
          if (distance > leash) continue;
          const auto aggro = is_friendly_body(*candidate) ? MobAggro::aggressive :
              catalog_->mob_behavior(candidate->mob).aggro;
          const int priority = aggro == MobAggro::aggressive ? 0 : aggro == MobAggro::neutral ? 1 : 2;
          const double score = distance - (id == brain.target ? 35.0 : 0.0);
          if (priority < best_priority || (priority == best_priority && score < best_distance)) {
            best = id; best_priority = priority; best_distance = score;
          }
        }
        brain.target = best;
      }
      const auto* enemy = brain.target.valid() ? store_.find(brain.target) : nullptr;
      brain.aggro = enemy != nullptr;
      const bool chasing = enemy != nullptr;
      const double speed = value.mechanic("summonChaseSpeed", ant_summon ? 300.0 : 350.0) *
                           mob.status.movement_scale(elapsed_);
      core::Vec2 goal = flower->position;
      if (chasing) {
        const auto* enemy_profile = profile(brain.target);
        // A Hel Beetle keeps its egg stats but receives the species' blink.
        if (mob.mob == Mob::beetle_hel && elapsed_ >= brain.teleport_timer &&
            (body->position - enemy->position).length() < 520) {
          brain.teleport_timer = elapsed_ + value.mechanic("teleportInterval", 5);
          const auto direction = core::normalized_or(enemy->position - body->position,
                                                      body->facing, 1e-9);
          const auto destination = enemy->position - direction * (enemy_profile->radius + mob.radius + 8);
          if (position_available(destination, mob.radius, entity, prepare_mob_placement(&placement))) {
            record("mob-teleport", entity, body->life, body->position, 0, "teleport");
            set_position(destination);
            // Teleportation is not travel through intervening bodies.
            mob.previous_position = destination;
            brain.summon_route.clear();
            brain.summon_route_at = 0;
          }
        }
        const auto delta = body->position - enemy->position;
        const auto outward = core::normalized_or(delta, body->facing, 1e-9);
        // Aim slightly inside contact range, but do not route into a wall
        // just because a large enemy's centre is inaccessible.
        goal = enemy->position + outward * std::max(0.0, (enemy_profile->radius + mob.radius) * 0.85);
      } else if (owner_distance <= follow && !brain.returning_home) {
        if (!brain.idle_heading_initialized || elapsed_ >= brain.wander_until) {
          brain.idle_heading_initialized = true;
          brain.phase = rng_.unit(core::RngStream::ecology) * tau;
          brain.wander_until = elapsed_ + (ant_summon ? 0.8 : 1.8) + rng_.unit(core::RngStream::ecology);
        }
        const double angle = brain.phase + (ant_summon ? 0.9 : 0.35) * std::sin(elapsed_ * (ant_summon ? 3.0 : 1.5));
        goal = flower->position + core::Vec2{std::cos(angle), std::sin(angle)} * (follow * 0.65);
      }
      if (elapsed_ >= brain.summon_route_at) {
        // Open terrain needs no graph search. Stagger blocked-route work so
        // that a group of Egg/Crown summons cannot all search in one tick.
        const bool direct = (map_->resolve_mob_move(body->position, goal-body->position,
            mob.radius) - goal).length() < 0.5;
        if (direct || summon_path_budget > 0) {
          brain.summon_route_goal = goal;
          if (direct) {
            brain.summon_route = {goal};
          } else {
            --summon_path_budget;
            brain.summon_route = summon_route(*map_, body->position, goal, mob.radius);
          }
          brain.summon_route_at = elapsed_ + 0.50 + 0.02 * (entity.slot % 11);
        }
      }
      while (!brain.summon_route.empty() && (brain.summon_route.front()-body->position).length() < 12) {
        brain.summon_route.pop_front();
      }
      const auto waypoint = brain.summon_route.size() <= 1 &&
          (map_->resolve_mob_move(body->position, goal-body->position, mob.radius)-goal).length() < 0.5
          ? goal : (brain.summon_route.empty() ? goal : brain.summon_route.front());
      const auto delta = waypoint-body->position;
      const double drive = chasing || owner_distance > follow ? speed : speed * (ant_summon ? 0.42 : 0.35);
      const double distance = delta.length();
      const auto desired = core::normalized_or(delta, {}, 1e-9) * std::min(drive, distance/dt);
      const double response = value.mechanic("movementResponse", ant_summon ? 10.0 : 6.0);
      const double decay = std::exp(-std::max(1.0,response)*dt);
      const double previous_speed = brain.movement_velocity.length();
      // Smooth speed, but do not re-blend the old heading into a turn that
      // has already been rate-limited. That suppressed U-turns on the leash.
      if (beetle_summon && distance > 12 && previous_speed > 10) {
        const auto heading = core::normalized_or(brain.movement_velocity, body->facing, 1e-9);
        const auto target_heading = core::normalized_or(delta, heading, 1e-9);
        const double angle = std::atan2(heading.x * target_heading.y - heading.y * target_heading.x,
                                        heading.x * target_heading.x + heading.y * target_heading.y);
        // Use the measured pursuit rate only while pursuing. During a
        // recall the tighter local leash must still allow completion of a
        // U-turn without flying away from a stationary owner.
        const double turn = (chasing ? value.mechanic("pursuitTurnRate", 1.4) : 3.5) * dt;
        const auto steered = rotate(heading, std::clamp(angle, -turn, turn));
        const double target_speed = desired.length() * std::max(0.2, std::cos(angle));
        brain.movement_velocity = steered * std::min(distance / dt,
            target_speed + (previous_speed - target_speed) * decay);
      } else {
        brain.movement_velocity = desired + (brain.movement_velocity-desired)*decay;
      }
      set_position(map_->resolve_mob_move(body->position, brain.movement_velocity*dt, mob.radius));
      if (brain.movement_velocity.squared_length() > 1e-9) {
        body->facing = core::normalized_or(brain.movement_velocity, body->facing, 1e-9);
      }
      // Contact damage is still resolved centrally, respecting PvE allegiance.
      continue;
    }

    // Aggression gate: Common/Unusual bees are passive even though the record's
    // base state is neutral.
    const bool rarity_allows_aggro =
        !value.aggro_min_rarity ||
        client_rarity(mob.rarity) >= client_rarity(*value.aggro_min_rarity);
    const bool friendly = mob.owner.valid() || value.aggro == MobAggro::ally;
    const double aggro_memory = value.mechanic("aggroMemorySeconds", default_aggro_memory);
    const bool always_passive = value.mechanic("neverLeavesPassive", 0) != 0;
    if (always_passive) {
      brain.target = {};
      brain.aggro = brain.provoked = false;
    }
    const bool can_aggro = rarity_allows_aggro && value.aggro != MobAggro::npc &&
                           value.aggro != MobAggro::object && !friendly && !always_passive;
    if (const auto* previous_target = brain.target.valid() ? profile(brain.target) : nullptr;
        previous_target && previous_target->petal == Petal::honey && !previous_target->orbit &&
        previous_target->health > 0 &&
        brain.honey_exposure_seconds < local_honey_immunity_exposure_seconds) {
      brain.honey_exposure_seconds += dt;
      if (brain.honey_exposure_seconds >= local_honey_immunity_exposure_seconds) {
        record("mob-honey-immune", entity, mob.owner_life, body->position,
               brain.honey_exposure_seconds, "cumulative-exposure");
      }
    }
    const bool accepts_honey = !friendly &&
        !(mob.mob == Mob::moth && brain.fled) &&
        brain.honey_exposure_seconds < local_honey_immunity_exposure_seconds &&
        value.idle != MobIdle::stationary &&
        value.aggro != MobAggro::npc && value.aggro != MobAggro::object &&
        mob.mob != Mob::hornet && mob.mob != Mob::bumble_bee &&
        mob.mob != Mob::sandstorm && mob.mob != Mob::bubble;
    const auto honey_target = [&](core::EntityId candidate_id, const EntityProfile& candidate) {
      if (!accepts_honey || candidate.kind != EntityKind::petal ||
          candidate.petal != Petal::honey || candidate.orbit || candidate.health <= 0) return false;
      const auto* rules = definition_for_rarity(Petal::honey, candidate.rarity);
      const auto* honey_body = store_.find(candidate_id);
      if (!rules || !honey_body || !honey_body->alive) return false;
      const auto limit = rules->attributes.find("max_mob_rarity_index");
      if (limit == rules->attributes.end() ||
          client_rarity(mob.rarity) > limit->second) return false;
      return (honey_body->position - body->position).length() <=
          std::max(candidate.effect_radius, candidate.radius) + mob.radius;
    };
    const auto visible_target = [&](core::EntityId candidate_id, const EntityProfile& candidate) {
      if (candidate.invisible) return false;
      if (candidate.kind != EntityKind::player) return true;
      const auto* candidate_body = store_.find(candidate_id);
      return candidate_body && candidate.status.spawn_protected_until <= elapsed_ + 1e-9 &&
             candidate.status.burrow_until <= elapsed_ &&
             !map_->petals_disabled(candidate_body->position);
    };

    // Retain or acquire a target.
    const sim::Body* target = brain.target.valid() ? store_.find(brain.target) : nullptr;
    if (target && !target->alive) {
      target = nullptr;
    }
    if (target) {
      const auto* target_profile = profile(brain.target);
      const bool valid = target_profile && target_profile->health > 0 &&
                         visible_target(brain.target, *target_profile) &&
                         (friendly ? hostile_target(mob.owner, *target_profile)
                                   : target_profile->kind == EntityKind::player ||
                                         (target_profile->kind == EntityKind::mob &&
                                          is_friendly_body(*target_profile)) ||
                                         honey_target(brain.target, *target_profile));
      if (!valid) {
        target = nullptr;
        brain.target = {};
        brain.aggro = false;
        brain.provoked = false;
        brain.fled = false;
        brain.sampled_target = {};
        brain.dash_until = 0;
        if (has_calibrated_stinger_spin(mob)) cancel_stinger_spin(brain);
        else brain.special_until = 0;
        brain.lay_pause_until = 0;
        brain.egg_pending = false;
        brain.attached = {};
        brain.movement_velocity = {};
      }
    }
    if (!target && brain.target.valid()) {
      if (has_calibrated_stinger_spin(mob)) cancel_stinger_spin(brain);
      brain.target = {};
      brain.aggro = false;
      brain.provoked = false;
      brain.fled = false;
      brain.egg_pending = false;
      brain.lay_pause_until = 0;
    }
    const auto aggro_radius = [&] {
      static const auto rarity_keys = [] {
        std::array<std::string, rarity_count> keys;
        for (const auto& rarity : rarity_registry) {
          keys[rarity.client_id] = "aggroRadiusRarity" + std::to_string(rarity.client_id);
        }
        return keys;
      }();
      const double fallback = mob.aggro_radius > 0 ? mob.aggro_radius : fallback_aggro_radius;
      double radius = value.mechanic("aggroRadius", fallback);
      radius += mob.radius * value.mechanic("aggroRadiusPerRadius", 0);
      radius *= value.mechanic("aggroRadiusScale", 1.0);
      radius *= std::pow(value.mechanic("aggroRadiusRarityScale", 1.0), client_rarity(mob.rarity));
      return value.mechanic(rarity_keys[client_rarity(mob.rarity)], radius);
    };
    if (target && value.mechanic("retainTargetUntilDeath", 0) == 0 && !brain.attached.valid()) {
      const auto* candidate = profile(brain.target);
      const double visibility = candidate && candidate->kind == EntityKind::player
          ? player_stats(target->life).aggro_multiplier : 1.0;
      const double target_radius =
          (candidate ? candidate->radius : 0) * value.mechanic("aggroIncludesTargetRadius", 0);
      const double distance = (target->position - body->position).length();
      // Jungle shooters have a wider range for retaining an existing lock
      // than for acquiring it. Their recorded exits follow distance, rather
      // than the generic six-second out-of-sight grace.
      const double retention = (aggro_radius() * visibility + target_radius) *
          value.mechanic("aggroRetentionScale", 1);
      if (distance < retention) {
        brain.memory_until = elapsed_ + aggro_memory;
      } else if (aggro_memory <= 0 || elapsed_ >= brain.memory_until) {
        record("mob-disengage", entity, mob.owner_life, body->position,
               distance - target_radius, "out-of-sight");
        target = nullptr;
        brain.target = {};
        brain.aggro = false;
        brain.provoked = false;
        brain.fled = false;
      }
    }
    // A placed Honey has its own health and becomes the preferred target;
    // passive and neutral mobs do not need their ordinary aggression gate.
    if (accepts_honey) {
      double best = std::numeric_limits<double>::infinity();
      for (const auto honey : honey_targets) {
        const auto* candidate = profile(honey);
        if (!candidate || !honey_target(honey, *candidate)) continue;
        const auto* honey_body = store_.find(honey);
        const double distance = (honey_body->position - body->position).length();
        if (distance < best) {
          best = distance;
          brain.target = honey;
          target = honey_body;
          brain.aggro = true;
          brain.memory_until = elapsed_ + aggro_memory;
        }
      }
    }
    if (!target && can_aggro && (!players_.records().empty() || !summoned_targets.empty()) &&
        (value.aggro == MobAggro::aggressive || brain.aggro ||
         (value.mechanics.contains("sightAggroMinRarity") &&
          client_rarity(mob.rarity) >= value.mechanic("sightAggroMinRarity")) ||
         (value.aggro == MobAggro::passive && brain.provoked))) {
      double best = std::numeric_limits<double>::infinity();
      const double radius = aggro_radius();
      const double target_radius_factor = value.mechanic("aggroIncludesTargetRadius", 0);
      auto consider = [&](core::EntityId candidate_id) {
        const auto* candidate = store_.find(candidate_id);
        const auto* candidate_profile = profile(candidate_id);
        if (!candidate || !candidate->alive || !candidate_profile ||
            candidate_profile->health <= 0) {
          return;
        }
        const double distance = (candidate->position - body->position).length() -
                                candidate_profile->radius * target_radius_factor;
        const double visibility = candidate_profile->kind == EntityKind::player
            ? player_stats(candidate->life).aggro_multiplier : 1.0;
        if (distance < radius * visibility && distance < best &&
            visible_target(candidate_id, *candidate_profile)) {
          best = distance;
          brain.target = candidate_id;
          brain.aggro = true;
          brain.memory_until = elapsed_ + aggro_memory;
        }
      };
      for (const auto& [account, player] : players_.records()) {
        (void)account;
        if (player.phase != sim::PlayerPhase::alive) {
          continue;
        }
        consider(player.body);
      }
      for (const auto other : summoned_targets) {
        consider(other);
      }
    } else if (!target && friendly) {
      double best = aggro_radius();
      store_.for_each([&](const sim::Body& other) {
        if (!other.alive) {
          return;
        }
        const auto* candidate_profile = profile(other.id);
        if (!candidate_profile || candidate_profile->health <= 0 ||
            !hostile_target(mob.owner, *candidate_profile)) {
          return;
        }
        const double distance = (other.position - body->position).length();
        if (distance < best) {
          best = distance;
          brain.target = other.id;
        }
      });
    }
    if (brain.target.valid()) {
      target = store_.find(brain.target);
      if (!target) {
        brain.target = {};
      }
    }
    if (brain.aggro && elapsed_ > brain.memory_until &&
        value.mechanic("retainTargetUntilDeath", 0) == 0 && !brain.attached.valid()) {
      brain.aggro = false;
      brain.provoked = false;
      brain.fled = false;
    }

    if (value.carry_mob != Mob::none && brain.carrying.valid()) {
      const auto* carried = store_.find(brain.carrying);
      if (carried == nullptr || !carried->alive) {
        brain.carrying = {};
        brain.flee_until = elapsed_ + value.carry_flee_seconds;
        record("carry-lost", entity, body->life, body->position, value.carry_flee_seconds,
               "garbage");
      }
    }
    const bool fleeing =
        value.carry_mob != Mob::none && !brain.carrying.valid() && elapsed_ < brain.flee_until;
    const double speed = mob_speed_for(brain, mob);
    const auto* target_body = target;
    auto advance_motion = [&](core::Vec2 desired, double response_override = -1) {
      const double turn_rate = value.mechanic("carryTurnRate", 0);
      if (brain.carrying.valid() && turn_rate > 0 && desired.squared_length() > 1e-9) {
        const auto facing = core::normalized_or(body->facing, {1, 0}, 1e-9);
        const double difference = std::remainder(
            std::atan2(desired.y, desired.x) - std::atan2(facing.y, facing.x), tau);
        desired = rotate(facing, std::clamp(difference, -turn_rate * dt, turn_rate * dt)) *
                  desired.length();
      }
      const double response =
          response_override >= 0 ? response_override : value.mechanic("movementResponse", 0);
      core::Vec2 displacement = desired * dt;
      if (response > 0) {
        const double decay = std::exp(-response * dt);
        displacement += (brain.movement_velocity - desired) * ((1.0 - decay) / response);
        brain.movement_velocity = desired + (brain.movement_velocity - desired) * decay;
      } else {
        brain.movement_velocity = desired;
      }
      set_position(map_->resolve_mob_move(body->position, displacement, mob.radius));
      if (value.mechanic("reverseAtWall", 0) != 0 && displacement.squared_length() > 1e-9 &&
          (body->position - mob.previous_position - mob.knockback_displacement).squared_length() <
              displacement.squared_length() * 0.25) {
        brain.wander_direction = brain.wander_direction * -1;
      }
      if ((mob.mob == Mob::hornet || mob.mob == Mob::wasp || mob.mob == Mob::mantis) &&
          target_body) {
        // Garden-2 954582: the head already faces the flower while recoil is
        // still carrying the body backward. Only the firing windup below
        // overrides this tracking with the locked, rear-facing shot direction.
        body->facing =
            core::normalized_or(target_body->position - body->position, body->facing, 1e-9);
      } else if (value.mechanic("faceMovementDrive", 0) != 0 && desired.squared_length() > 1e-9) {
        // The recorded Bee turns into the oscillating drive before its
        // velocity catches up; direct Ladybug pursuit also faces its target.
        body->facing = core::normalized_or(desired, body->facing, 1e-9);
      } else if (brain.movement_velocity.squared_length() > 1e-9) {
        body->facing = core::normalized_or(brain.movement_velocity, body->facing, 1e-9);
      }
    };

    if (brain.egg_pending && elapsed_ + 1e-9 >= brain.lay_pause_until) {
      mob_summon(entity, mob, brain, &placement);
      body = store_.find(entity);
      target_body = brain.target.valid() ? store_.find(brain.target) : nullptr;
    }
    if (elapsed_ < brain.lay_pause_until) {
      brain.movement_velocity = {};
      update_mob_attack(entity, mob, brain, placement, dt);
      continue;
    }

    if ((mob.mob == Mob::hornet || mob.mob == Mob::wasp) &&
        (brain.shot_release_at > 0 || elapsed_ + 1e-9 < brain.shot_recovery_until)) {
      advance_motion({}, value.mechanic("missileWindupBrakeResponse", 8));
      body->facing = brain.shot_direction * -1;
      update_mob_attack(entity, mob, brain, placement, dt);
      continue;
    }

    if (has_calibrated_stinger_spin(mob) && brain.special_until > 0) {
      brain.movement_velocity = {};
      if (elapsed_ + 1e-9 >= brain.special_started && elapsed_ + 1e-9 < brain.special_until)
        body->facing = rotate(body->facing, 3 * dt);
      update_mob_attack(entity, mob, brain, placement, dt);
      continue;
    }
    if (mob.rarity >= Rarity::super && elapsed_ < brain.special_until &&
        (mob.mob == Mob::hornet || mob.mob == Mob::wasp || mob.mob == Mob::spider)) {
      brain.movement_velocity = {};
      if (elapsed_ >= brain.special_started) {
        const double progress = std::clamp((elapsed_ - brain.special_started) /
                                              (brain.special_until - brain.special_started), 0.0, 1.0);
        const double angle = progress * tau * value.mechanic("specialSpinTurns", 3);
        body->facing = {std::cos(angle), std::sin(angle)};
        if (mob.mob == Mob::hornet || mob.mob == Mob::wasp) {
          const auto next = brain.spin_center + body->facing * value.mechanic("spinOrbitRadius", 120);
          set_position(map_->resolve_mob_move(body->position, next - body->position, mob.radius));
        }
      }
      update_mob_attack(entity, mob, brain, placement, dt);
      continue;
    }

    if (mob.mob == Mob::fly && brain.summoner_kind == Mob::garbage) {
      const auto* home = store_.find(brain.summoner);
      const auto* home_profile = profile(brain.summoner);
      if (!home || !home->alive || !home_profile || home_profile->health <= 0) {
        // A dead Garbage releases the tether permanently, including its final
        // death-spawned Fly. The Fly can retain its current combat target.
        brain.returning_home = false;
      } else {
        brain.home = home->position;
        const auto offset = brain.home - body->position;
        const double distance = offset.length();
        if (distance > value.mechanic("homeLeashDistance", 1200)) {
          brain.returning_home = true;
        }
        if (brain.returning_home) {
          brain.target = {};
          brain.aggro = false;
          brain.provoked = false;
          if (distance <= value.mechanic("homeStopDistance", 600)) {
            brain.returning_home = false;
            advance_motion({});
          } else {
            advance_motion(core::normalized_or(offset, body->facing, 1e-9) *
                           (value.mechanic("idleSpeed", 300) *
                            mob.status.movement_scale(elapsed_)));
          }
          update_mob_attack(entity, mob, brain, placement, dt);
          continue;
        }
      }
    }

    if (brain.summoner_kind == Mob::ant_hole &&
        (mob.mob == Mob::ant_baby || mob.mob == Mob::ant_worker)) {
      const auto* hole = store_.find(brain.summoner);
      if (!hole || !hole->alive || target_body) {
        brain.returning_home = false;
      } else {
        brain.home = hole->position;
        const auto offset = brain.home - body->position;
        const double distance = offset.length();
        const double leash =
            value.mechanic("holeHomeSurfaceDistance", 500) + brain.home_radius + mob.radius;
        if (distance > leash) {
          brain.returning_home = true;
        }
        if (brain.returning_home) {
          const double stop = value.mechanic("holeHomeStopDistance", 25);
          if (distance <= stop) {
            brain.returning_home = false;
            advance_motion({});
          } else {
            const auto heading = core::normalized_or(offset, body->facing, 1e-9);
            advance_motion(heading * (value.mechanic("homeReturnSpeed", 300) *
                                      mob.status.movement_scale(elapsed_)));
          }
          update_mob_attack(entity, mob, brain, placement, dt);
          continue;
        }
      }
    }

    if ((brain.summoner_kind == Mob::ant_queen && mob.mob == Mob::ant_soldier) ||
        brain.summoner_kind == Mob::hornet || brain.summoner_kind == Mob::wasp ||
        (brain.summoner_kind == Mob::ant_hole && mob.mob == Mob::ant_queen)) {
      const auto* parent = store_.find(brain.summoner);
      if (parent && parent->alive) brain.home = parent->position;
      // Queen hatchlings return to their mother before fighting a remote
      // target. Bound Hornets follow the parent only when they lack a target.
      const auto offset = brain.home - body->position;
      const double tether = brain.summoner_kind == Mob::ant_hole
          ? value.mechanic("holeLeashDistance", 1100) + mob.radius
          : value.mechanic("summonerFollowDistance", 220) + mob.radius;
      const bool returning = offset.length() > tether &&
          (brain.summoner_kind == Mob::ant_queen || brain.summoner_kind == Mob::ant_hole ||
           !target_body);
      if (returning) {
        brain.target = {};
        auto heading = core::normalized_or(offset, body->facing, 1e-9);
        if (brain.summoner_kind == Mob::hornet || brain.summoner_kind == Mob::wasp) {
          brain.phase += 3.2 * dt;
          heading = rotate(heading, 0.4 * std::sin(brain.phase));
        }
        advance_motion(heading * std::min(speed, (offset.length() - tether) / dt));
        update_mob_attack(entity, mob, brain, placement, dt);
        continue;
      }
    }

    // A segment follows its real leader even while the head has no combat target.
    if (value.pursuit == MobPursuit::segment && brain.leader.valid()) {
      const auto* leader = store_.find(brain.leader);
      if (leader && leader->alive) {
        const auto offset = leader->position - body->position;
        const double gap = std::max(0.0, offset.length() - brain.follow_distance);
        const auto heading = core::normalized_or(offset, body->facing, 1e-9);
        double follow_speed = speed;
        if (const auto head = mob_brains_.find(brain.leader); head != mob_brains_.end()) {
          if (mob.mob == Mob::centipede_desert_body &&
              brain.underground != head->second.underground &&
              elapsed_ + 1e-9 >= head->second.burrow_state_changed_at +
                  value.mechanic("segmentBurrowDelaySeconds", 0.05)) {
            brain.underground = head->second.underground;
            brain.burrow_state_changed_at = elapsed_;
          }
          follow_speed = std::max(follow_speed, head->second.movement_velocity.length() +
              value.mechanic("segmentCatchupMargin", 10) * mob.status.movement_scale(elapsed_));
        }
        advance_motion(heading * std::min(follow_speed, gap / dt));
        update_mob_attack(entity, mob, brain, placement, dt);
        continue;
      }
    }

    if (mob.mob == Mob::centipede_desert ||
        (mob.mob == Mob::centipede_desert_body && !brain.leader.valid())) {
      if (brain.burrow_until <= 0) {
        brain.burrow_until = elapsed_ + value.mechanic("surfaceMinSeconds", 7.2);
      }
      if (elapsed_ + 1e-9 >= brain.burrow_until) {
        brain.underground = !brain.underground;
        brain.burrow_state_changed_at = elapsed_;
        // Desert records resolve a three-second buried phase. Surface gaps
        // vary; the 7.2..9s distribution is an explicit local reconstruction.
        brain.burrow_until = elapsed_ + (brain.underground
            ? value.mechanic("burrowSeconds", 3)
            : std::lerp(value.mechanic("surfaceMinSeconds", 7.2),
                        value.mechanic("surfaceMaxSeconds", 9),
                        rng_.unit(core::RngStream::ecology)));
        record(brain.underground ? "mob-burrow" : "mob-surface", entity, body->life,
               body->position, 0, "desert-cycle");
      }
    }

    // Once underneath the target, commit to that spot for the windup and strike.
    // Field 96 stays buried during the windup; field 86 is independent aggro state.
    if (mob.mob == Mob::worm && brain.underground && brain.surface_at > 0) {
      brain.movement_velocity = {};
      if (elapsed_ >= brain.surface_at) {
        brain.underground = false;
        brain.surface_at = 0;
        brain.burrow_until = elapsed_ + value.mechanic("surfaceSeconds", 1.5);
        record("mob-surface", entity, body->life, body->position, 0, "burrow");
      }
      update_mob_attack(entity, mob, brain, placement, dt);
      continue;
    }
    // A surfaced Worm stays fixed even if its target leaves or hides.
    if (mob.mob == Mob::worm && !brain.underground) {
      brain.movement_velocity = {};
      if (elapsed_ < brain.burrow_until) {
        update_mob_attack(entity, mob, brain, placement, dt);
        continue;
      }
      brain.underground = true;
      brain.burrow_until = elapsed_ + value.mechanic("burrowSeconds", 2.0);
      record("mob-burrow", entity, body->life, body->position, 0, "burrow");
    }

    // Movement.
    if (!target_body) {
      if (mob.mob == Mob::digger && brain.defensive) {
        brain.movement_velocity = {};
        continue;
      }
      if (mob.owner.valid() && value.mechanic("ownerFollowDistance", 0) > 0) {
        const auto* owner = players_.find_life(mob.owner_life);
        const auto* owner_body = owner ? store_.find(owner->body) : nullptr;
        if (owner_body && owner_body->alive) {
          const auto offset = owner_body->position - body->position;
          const double gap = std::max(0.0, offset.length() -
                                              value.mechanic("ownerFollowDistance", 220));
          advance_motion(core::normalized_or(offset, body->facing, 1e-9) *
                         std::min(speed, gap / dt));
          update_mob_attack(entity, mob, brain, placement, dt);
          continue;
        }
      }
      switch (value.idle) {
        case MobIdle::stationary:
          break;
        case MobIdle::wander:
        case MobIdle::curve_wander: {
          const double pulse_minimum = value.mechanic("idlePulseMinSeconds", 0);
          if (pulse_minimum > 0) {
            if (brain.idle_pulse_period == 0) {
              const double maximum = std::max(pulse_minimum,
                  value.mechanic("idlePulseMaxSeconds", pulse_minimum));
              brain.idle_pulse_period = std::lerp(pulse_minimum, maximum,
                                                 rng_.unit(core::RngStream::ecology));
              brain.idle_pulse_time = brain.idle_pulse_period *
                                     rng_.unit(core::RngStream::ecology);
              const double angle = rng_.unit(core::RngStream::ecology) * tau;
              brain.wander_direction = {std::cos(angle), std::sin(angle)};
            }
            brain.idle_pulse_time += dt;
            if (brain.idle_pulse_time >= brain.idle_pulse_period) {
              brain.idle_pulse_time = std::fmod(brain.idle_pulse_time, brain.idle_pulse_period);
              const double angle = rng_.unit(core::RngStream::ecology) * tau;
              brain.wander_direction = {std::cos(angle), std::sin(angle)};
            }
            // Jungle-2/Ant-Hell-3: a squared-cosine drive with response 8/s
            // fits the measured ~125 peaks and entity-specific ~3s pulses.
            // The waveform and random phase/direction law are reconstruction
            // fits; the recording does not reveal the server's RNG formula.
            const double wave = .5 + .5 * std::cos(tau * brain.idle_pulse_time /
                                                  brain.idle_pulse_period);
            const double drive = value.mechanic("idleSpeed", 125) *
                std::pow(wave, value.mechanic("idlePulsePower", 2)) *
                mob.status.movement_scale(elapsed_);
            advance_motion(brain.wander_direction * drive);
            break;
          }
          const double idle_amplitude = value.mechanic("idleSineAmplitude", 0);
          const double continuous_turn = value.mechanic("idleCurveTurn", 0);
          if (idle_amplitude > 0 && !brain.idle_heading_initialized) {
            brain.idle_heading_initialized = true;
            const double angle = rng_.unit(core::RngStream::ecology) * tau;
            brain.wander_direction = {std::cos(angle), std::sin(angle)};
            brain.phase = rng_.unit(core::RngStream::ecology) * tau;
            if (continuous_turn > 0) {
              // A passive promoted head keeps its existing direction instead
              // of reversing into its attached tail when the curve starts.
              brain.wander_direction =
                  rotate(body->facing, -idle_amplitude * std::sin(brain.phase));
            }
          }
          if (continuous_turn > 0) {
            // Garden-SuperHornet: passive Garden heads, including cut-off
            // bodies, keep a slow drift plus a 0.6*sin(0.1*t) heading.
            if (brain.idle_curve_turn == 0) {
              brain.idle_curve_turn =
                  continuous_turn * (rng_.unit(core::RngStream::ecology) < 0.5 ? -1 : 1);
            }
            brain.wander_direction = rotate(brain.wander_direction, brain.idle_curve_turn * dt);
          } else if (value.mechanic("idleContinuousSine", 0) == 0 &&
                     elapsed_ >= brain.wander_until) {
            const double angle = rng_.unit(core::RngStream::ecology) * tau;
            const bool pause =
                rng_.unit(core::RngStream::ecology) < value.mechanic("wanderPauseChance", 0.35);
            brain.wander_direction =
                pause ? core::Vec2{} : core::Vec2{std::cos(angle), std::sin(angle)};
            const double minimum = value.mechanic("wanderMinSeconds", 1.2);
            const double maximum = std::max(minimum, value.mechanic("wanderMaxSeconds", 3.4));
            brain.wander_until =
                elapsed_ + (value.idle == MobIdle::curve_wander
                                ? 2.4
                                : std::lerp(minimum, maximum, rng_.unit(core::RngStream::ecology)));
          }
          if (value.idle == MobIdle::curve_wander && continuous_turn == 0) {
            const double turn = value.mechanic("curveTurn", 0.9) * dt;
            brain.wander_direction = rotate(brain.wander_direction, turn);
          }
          auto heading = brain.wander_direction;
          if (idle_amplitude > 0) {
            brain.phase += value.mechanic("idleSineFrequency", 3) * dt;
            heading = rotate(heading, idle_amplitude * std::sin(brain.phase));
          }
          const double idle_speed = value.mechanics.contains("idleSpeed")
                                        ? value.mechanic("idleSpeed") *
                                              mob.status.movement_scale(elapsed_)
                                        : speed * value.mechanic("idleSpeedScale", 0.45);
          advance_motion(heading * idle_speed);
          break;
        }
        case MobIdle::drift: {
          if (elapsed_ >= brain.wander_until) {
            const double angle = rng_.unit(core::RngStream::ecology) * tau;
            brain.wander_direction = {std::cos(angle), std::sin(angle)};
            brain.wander_until = elapsed_ + 4.0;
          }
          advance_motion(brain.wander_direction * (value.mechanics.contains("idleSpeed")
              ? value.mechanic("idleSpeed") * mob.status.movement_scale(elapsed_) : speed * 0.25));
          break;
        }
      }
      update_mob_attack(entity, mob, brain, placement, dt);
      continue;
    }

    const auto to_target = target_body->position - body->position;
    const double distance = to_target.length();
    const auto direction = core::normalized_or(to_target, {1, 0}, 1e-9);
    const auto tangent = core::Vec2{-direction.y, direction.x};
    auto move = [&](core::Vec2 heading, double scale) {
      if (heading.squared_length() <= 1e-9) {
        return;
      }
      advance_motion(core::normalized_or(heading, heading, 1e-9) * (speed * scale));
    };

    if (value.carry_mob != Mob::none && !brain.carrying.valid()) {
      core::EntityId best{};
      double best_gap = value.carry_seek_radius;
      for (const auto& [other, candidate] : profiles_) {
        if (candidate.kind != EntityKind::mob || candidate.mob != value.carry_mob ||
            candidate.rarity != mob.rarity || candidate.health <= 0) continue;
        const auto* other_body = store_.find(other);
        const auto found_brain = mob_brains_.find(other);
        if (!other_body || !other_body->alive ||
            (found_brain != mob_brains_.end() && found_brain->second.carrier.valid())) continue;
        const double gap = (other_body->position - body->position).length() -
                           candidate.radius - mob.radius;
        if (gap < best_gap) {
          best_gap = gap;
          best = other;
        }
      }
      if (best.valid()) {
        const auto offset = store_.find(best)->position - body->position;
        const double radii = mob.radius + profiles_.at(best).radius;
        // Consecutive-tick pickup examples lie at 0.986..1.090 times the
        // radius sum. A 1.1 contact band is a recording fit, not sight range.
        const double pickup = radii * value.mechanic("garbagePickupRadiusScale", 1.1);
        const double distance_to_bag = offset.length();
        advance_motion(core::normalized_or(offset, body->facing, 1e-9) *
                       std::min(speed, std::max(0.0, distance_to_bag - pickup) / dt));
        if ((store_.find(best)->position - body->position).length() <= pickup + 1e-9) {
          auto& picked_brain = mob_brains_[best];
          if (!picked_brain.behavior) {
            picked_brain.behavior = &catalog_->mob_behavior(value.carry_mob);
            picked_brain.summon_timer = elapsed_ +
                picked_brain.behavior->mechanic("flySpawnIntervalSeconds", 10);
          }
          picked_brain.carrier = entity;
          brain.carrying = best;
          auto& picked = profiles_.at(best);
          picked.projectile_attached = true;
          picked.projectile_source = entity;
          picked.projectile_offset = {radii, 0};
          picked.knockback = {};
          const auto attached_position = body->position +
              core::normalized_or(body->facing, {1, 0}, 1e-9) * radii;
          auto* picked_body = store_.find(best);
          // Acquiring a parent changes the transform immediately. The snap is
          // placement, not physical travel that can launch a touching body.
          picked.knockback_displacement += attached_position - picked_body->position;
          picked_body->position = attached_position;
          record("carry-acquired", best, body->life, body->position, 0, "garbage");
        }
        update_mob_attack(entity, mob, brain, placement, dt);
        continue;
      }
    }

    if (fleeing) {
      move(direction * -1, 1.0);
      update_mob_attack(entity, mob, brain, placement, dt);
      continue;
    }
    if (brain.defensive && (mob.mob == Mob::starfish || mob.mob == Mob::digger)) {
      advance_motion(direction * (-value.mechanic("fleeSpeed", 125) *
                                  mob.status.movement_scale(elapsed_)));
      update_mob_attack(entity, mob, brain, placement, dt);
      continue;
    }
    if (const auto* target_profile = profile(brain.target);
        value.pursuit == MobPursuit::none && target_profile &&
        target_profile->petal == Petal::honey) {
      move(direction, 1.0);
      update_mob_attack(entity, mob, brain, placement, dt);
      continue;
    }
    switch (value.pursuit) {
      case MobPursuit::none:
        break;
      case MobPursuit::direct:
      case MobPursuit::phase: {
        const double turn_rate = value.mechanic("pursuitTurnRate", 0);
        if (turn_rate > 0) {
          const auto facing = core::normalized_or(body->facing, direction, 1e-9);
          const double difference = std::remainder(std::atan2(direction.y, direction.x) -
              std::atan2(facing.y, facing.x), tau);
          const auto heading = rotate(facing, std::clamp(difference, -turn_rate * dt, turn_rate * dt));
          body->facing = heading;
          // Beetle slows during its slow turn. The cosine envelope is a local
          // fit to inferred drive; the 1.4 rad/s limit and 350 speed are measured.
          const double scale = value.mechanic("turnCosineSpeed", 0) != 0
              ? std::abs(heading.dot(direction)) : 1;
          advance_motion(heading * (speed * scale));
        } else if (mob.mob == Mob::scorpion && mob.rarity >= Rarity::legendary &&
                   distance < value.mechanic("standoff", 500)) {
          advance_motion(direction * (-value.mechanic("retreatSpeed", 250) *
                                      mob.status.movement_scale(elapsed_)));
          body->facing = direction;
        } else {
          move(direction, 1.0);
        }
        break;
      }
      case MobPursuit::sine: {
        const double amplitude = value.mechanic("sineAmplitude", 0.85);
        const double frequency = value.mechanic("sineFrequency", 3.2);
        brain.phase += frequency * dt;
        const auto heading = rotate(direction, std::sin(brain.phase) * amplitude);
        move(heading, 1.0);
        break;
      }
      case MobPursuit::strafe: {
        if (value.mechanic("standoffIncludesRadii", 0) != 0) {
          const auto* victim = profile(target_body->id);
          const double standoff = value.mechanic("standoff", 500) + mob.radius +
                                  (victim ? victim->radius : player_radius);
          // Jungle-2 Wasp/Mantis circle at 50 while aiming at their target.
          // Crossing the radius-sum boundary switches directly to pursuit;
          // close targets do not trigger the generic retreat/hover band.
          if (distance > standoff) move(direction, 1.0);
          else advance_motion(tangent * (value.mechanic("strafeSpeed", 50) *
                                         mob.status.movement_scale(elapsed_)));
          break;
        }
        double standoff = value.mechanic("standoff", 120) * (mob.radius / mob_radius);
        if (mob.mob == Mob::hornet || mob.mob == Mob::wasp || mob.mob == Mob::mantis ||
            mob.mob == Mob::jellyfish) {
          const auto* missile = value.ability(mob.mob == Mob::wasp
              ? MobAbilityKind::curved_missile : mob.mob == Mob::mantis
              ? MobAbilityKind::pea : mob.mob == Mob::jellyfish
              ? MobAbilityKind::lightning_chain : MobAbilityKind::missile);
          const double shot_range = missile && missile->range > 0 ? missile->range : 620;
          // These are centre distances, as in the attack gate. Keep the whole
          // local hover band within firing range; scaling by a Super body's
          // radius alone otherwise makes it retreat beyond its own sight.
          standoff = std::min(standoff, shot_range / 1.15);
        }
        brain.phase += value.mechanic("strafeDirection", 1) * dt;
        if (distance > standoff * 1.15) {
          move(direction, 1.0);
        } else if (distance < standoff * 0.85) {
          move(direction * -1, value.mechanic("retreatSpeedScale", 0.9));
        } else {
          move(tangent, value.mechanic("strafeSpeedScale", 0.8));
        }
        break;
      }
      case MobPursuit::strafe_dash: {
        const double standoff = value.mechanic("standoff", 130) * (mob.radius / mob_radius);
        if (elapsed_ < brain.dash_until) {
          const double dash_speed = value.mechanics.contains("dashSpeed")
              ? value.mechanic("dashSpeed") * mob.status.movement_scale(elapsed_)
              : speed * value.mechanic("dashSpeedScale", 2.2);
          advance_motion(brain.dash_direction * dash_speed);
          break;
        }
        if (brain.dash_until > 0) {
          brain.dash_until = 0;
          brain.strafe_direction *= -1;
        }
        if (elapsed_ >= brain.dash_cooldown && distance < standoff * 2.5) {
          brain.dash_until = elapsed_ + value.mechanic("dashSeconds", 0.9);
          brain.dash_direction = core::normalized_or(body->facing, direction, 1e-9);
          brain.dash_cooldown = elapsed_ + value.mechanic("dashInterval", 3.5);
          record("mob-dash", entity, body->life, body->position, 0, "dash");
          break;
        }
        if (distance > standoff * 1.15) {
          move(direction, 1.0);
        } else if (distance < standoff * 0.85) {
          move(direction * -1, 0.9);
        } else {
          brain.phase += 0.8 * dt * value.mechanic("strafeDirection", 1);
          move(tangent * brain.strafe_direction, value.mechanic("strafeSpeedScale", 0.85));
        }
        break;
      }
      case MobPursuit::dash: {
        if (mob.mob == Mob::shell) {
          if (elapsed_ >= brain.dash_cooldown) {
            brain.dash_direction = direction;
            brain.movement_velocity = direction * value.mechanic("dashImpulseSpeed", 3000);
            brain.dash_cooldown = elapsed_ + value.mechanic("dashInterval", 1.8);
            record("mob-dash", entity, body->life, body->position,
                   brain.movement_velocity.length(), "shell-impulse");
          }
          const double drag = value.mechanic("dashDrag", -std::log(0.72) / 0.04);
          const double decay = std::exp(-drag * dt);
          const auto displacement = brain.movement_velocity * ((1 - decay) / drag) *
                                    mob.status.movement_scale(elapsed_);
          set_position(map_->resolve_mob_move(body->position, displacement, mob.radius));
          brain.movement_velocity = brain.movement_velocity * decay;
          if (brain.movement_velocity.squared_length() < 1) brain.movement_velocity = {};
          body->facing = brain.dash_direction;
          break;
        }
        if (elapsed_ < brain.dash_until) {
          move(brain.dash_direction, value.mechanic("dashSpeedScale", 2.4));
          break;
        }
        if (elapsed_ >= brain.dash_cooldown) {
          brain.dash_until = elapsed_ + value.mechanic("dashSeconds", 0.35);
          brain.dash_direction = direction;
          brain.dash_cooldown = elapsed_ + value.mechanic("dashInterval", 1.6);
          record("mob-dash", entity, body->life, body->position, 0, "dash");
        } else {
          if (mob.mob == Mob::shell) brain.movement_velocity = {};
          else move(direction, 0.35);
        }
        break;
      }
      case MobPursuit::burrow: {
        if (mob.mob == Mob::centipede_desert) {
          move(direction, 1.0);
          break;
        }
        const double surface_range = value.mechanic("surfaceRange", 12);
        if (brain.underground) {
          // Check the new position too: a fast underground step can pass the
          // target entirely between samples. Do not overshoot a stationary flower.
          const auto before = body->position;
          const double step_distance = std::min(speed * dt, distance);
          advance_motion(direction * (step_distance / dt));
          const double remaining = (target_body->position - body->position).length();
          const auto* victim = profile(target_body->id);
          const double clearance_gap = std::max(0.0, mob.radius - (victim ? victim->radius : 0));
          // A flower can fit closer to a wall/corner than this larger circle.
          // Once wall sliding reaches that constrained endpoint, commit there
          // instead of waiting forever for the inaccessible flower centre.
          const bool corner_arrival = step_distance > 0 &&
              (body->position - before).length() < step_distance * .25 &&
              remaining <= surface_range + std::sqrt(2.0) * clearance_gap;
          if (remaining <= surface_range || corner_arrival) {
            brain.movement_velocity = {};
            brain.surface_at = std::max(brain.burrow_until,
                elapsed_ + value.mechanic("surfaceWindupSeconds", 1.0));
            record("mob-burrow-wait", entity, body->life, body->position,
                   brain.surface_at - elapsed_, "burrow");
          }
        }
        break;
      }
      case MobPursuit::attach: {
        if (brain.attached.valid()) {
          const auto* attached = store_.find(brain.attached);
          if (!attached || !attached->alive) {
            brain.attached = {};
          } else {
            const auto attached_position =
                attached->position +
                core::Vec2{std::cos(brain.attach_angle), std::sin(brain.attach_angle)} *
                    (mob.radius +
                     (profile(attached->id) ? profile(attached->id)->radius : player_radius));
            set_position(
                map_->resolve_mob_move(body->position, attached_position - body->position, mob.radius));
            if (value.has(MobAbilityKind::lifesteal)) {
              if (elapsed_ + 1e-9 >= brain.drain_timer) {
                const auto& rules = mob_definition(mob.mob).rarities[mob.rarity];
                DamageEvent event;
                event.target = brain.attached;
                event.attacker = entity;
                event.attacker_life = body->life;
                event.amount = -(rules && rules->attributes.contains("lifesteal")
                    ? rules->attributes.at("lifesteal") : 0);
                event.cause = "lifesteal";
                event.lifesteal = 1.0;
                apply_damage(event);
                brain.drain_timer = elapsed_ + value.mechanic("lifestealTickIntervalSeconds", 1);
              }
            }
          }
          break;
        }
        move(direction, 1.0);
        if (distance < mob.radius + player_radius + 6) {
          brain.attached = target_body->id;
          brain.attach_angle = std::atan2(body->position.y - target_body->position.y,
                                          body->position.x - target_body->position.x);
          brain.drain_timer = elapsed_ + value.mechanic("lifestealTickIntervalSeconds", 1);
          record("mob-attach", entity, body->life, body->position, 0, "attach");
        }
        break;
      }
      case MobPursuit::segment: {
        const auto* leader = brain.leader.valid() ? store_.find(brain.leader) : nullptr;
        if (!leader) {
          move(direction, 1.0);
          break;
        }
        const auto to_leader = leader->position - body->position;
        if (to_leader.length() > brain.follow_distance) {
          move(to_leader, 1.0);
        } else {
          body->facing = core::normalized_or(to_leader, body->facing, 1e-9);
        }
        break;
      }
      case MobPursuit::teleport: {
        move(direction, 1.0);
        if (elapsed_ >= brain.teleport_timer && distance < 520) {
          brain.teleport_timer = elapsed_ + value.mechanic("teleportInterval", 5.0);
          const auto target_radius =
              profile(target_body->id) ? profile(target_body->id)->radius : player_radius;
          const auto behind = target_body->position - direction * (target_radius + mob.radius + 8);
          if (position_available(behind, mob.radius, entity, prepare_mob_placement(&placement))) {
            record("mob-teleport", entity, body->life, body->position, 0, "teleport");
            set_position(behind);
          }
        }
        break;
      }
      case MobPursuit::flee: {
        const double fraction = mob.max_health > 0 ? mob.health / mob.max_health : 1;
        const bool wounded = mob.mob == Mob::moth ? brain.fled
            : fraction < value.mechanic("fleeBelow", 0.5);
        if (wounded) {
          auto heading = direction * -1;
          if (mob.mob == Mob::moth) {
            brain.phase += value.mechanic("sineFrequency", 3.2) * dt;
            heading = rotate(heading, value.mechanic("sineAmplitude", 0.85) *
                                         std::sin(brain.phase));
          }
          move(heading, 1.0);
          brain.fled = true;
        } else {
          move(direction, 1.0);
        }
        break;
      }
      case MobPursuit::speed_from_health:
        move(direction, 1.0);
        break;
    }

    // Orbiting attackers: the Mecha Flower's Cogwheels damage nearby flowers.
    if (value.mechanic("cogwheelRadius", 0.0) > 0 && elapsed_ >= brain.aura_timer) {
      const double radius = value.mechanic("cogwheelRadius", 95.0);
      const double damage = mob.damage * 0.6;
      for (const auto& [account, player] : players_.records()) {
        (void)account;
        if (player.phase != sim::PlayerPhase::alive) {
          continue;
        }
        const auto* player_body = store_.find(player.body);
        const auto* player_profile = profile(player.body);
        if (!player_body || !player_profile) {
          continue;
        }
        if ((player_body->position - body->position).length() > radius + player_profile->radius) {
          continue;
        }
        DamageEvent event;
        event.target = player.body;
        event.attacker = entity;
        event.attacker_life = body->life;
        event.amount = -damage;
        event.cause = "cogwheel";
        apply_damage(event);
      }
      brain.aura_timer = elapsed_ + std::max(0.3, value.mechanic("cogwheelInterval", 0.7));
      record("mob-cogwheel", entity, body->life, body->position, radius, "cogwheel");
    }

    // Aura defenses keep mobs above/below ground state consistent with the wire.
    if (mob.invisible && value.defends(MobDefenseKind::invisible)) {
      // Ghosts stay invisible until damaged; poisoning reveals them in
      // update_statuses.
    }
    update_mob_attack(entity, mob, brain, placement, dt);
  }
  // Iteration order must not leave the attached hitbox one movement tick
  // behind its carrier. Its network transform remains the native local offset.
  for (const auto& [entity, brain] : mob_brains_) {
    if (!brain.carrier.valid()) continue;
    auto* body = store_.find(entity);
    const auto* carrier = store_.find(brain.carrier);
    const auto* value = profile(entity);
    const auto* carrier_value = profile(brain.carrier);
    if (body && carrier && value && carrier_value && body->alive && carrier->alive) {
      body->position = carrier->position +
          core::normalized_or(carrier->facing, {1, 0}, 1e-9) *
              (value->radius + carrier_value->radius);
    }
  }
}

}  // namespace florr::world
