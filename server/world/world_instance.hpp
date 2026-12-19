#pragma once

#include "core/high_zone_density.hpp"
#include "core/id.hpp"
#include "core/rng.hpp"
#include "core/spatial.hpp"
#include "sim/authority.hpp"
#include "sim/entity_store.hpp"
#include "sim/player_input.hpp"
#include "sim/player_session.hpp"
#include "world/behavior_types.hpp"
#include "world/combat_types.hpp"
#include "world/garden_map.hpp"
#include "world/status_effects.hpp"
#include "world/talents.hpp"
#include "world/level_stats.hpp"
#include "world/world_catalog.hpp"

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace florr::world {

enum class EntityKind : std::uint8_t {
  player,
  petal,
  mob,
  projectile,
  drop
};

[[nodiscard]] inline const char* entity_kind_name(EntityKind kind) {
  switch (kind) {
    case EntityKind::player:
      return "player";
    case EntityKind::petal:
      return "petal";
    case EntityKind::mob:
      return "mob";
    case EntityKind::projectile:
      return "projectile";
    case EntityKind::drop:
      return "drop";
  }
  return "unknown";
}

[[nodiscard]] inline std::uint32_t client_entity_type(EntityKind kind, Petal petal, Mob mob,
                                                      MapObjectKind object = MapObjectKind::none) {
  if (object != MapObjectKind::none) {
    return client_map_object(object);
  }
  return kind == EntityKind::mob ? client_mob(mob) : client_petal(petal);
}

// All combat values below are LOCAL-CHOICE. Tooltip numbers in the frozen
// catalog are display evidence, not recovered official server algorithms.
// The rules can be replaced without changing the collision/event pipeline.
struct CombatRules {
  double orbit_speed{2.5};
  double neutral_radius{65};
  double attack_radius{130};
  double defend_radius{40};
  double pickup_radius{65};
  double mob_speed{65};
  double mob_aggro_radius{550};
  double projectile_speed{500};
  double projectile_lifetime{1.8};
  double missile_activation{0.5};
  double rose_activation{1.5};
  double rose_heal{7.5};
  double respawn_protection{5};
  double transfer_protection{2};
  MatchupMultipliers matchups{};
  bool experimental_petal_hitboxes{};
  bool typed_petal_projectiles{};
  bool personal_drops{};
  // Opt-in: include rescues, indirect targeting, status payloads and the native
  // health flag in the existing fresh-life window. Legacy hosts keep their policy.
  bool full_respawn_guard{};
  // Candidate gateway opt-in: a genuinely new life gets the same bounded
  // spawn guard on its first ordinary Ready as it does after respawn.
  bool initial_join_protection{};
  // Keep legacy hosts on their existing Bubble/magic activation policy.
  bool bubble_controls{};
  bool precise_magic_petals{};
  // m28: native slot readiness gates the owner-only continuous healing effects.
  bool continuous_heal_readiness{};
  // Mounted Hornet, Scorpion and Wasp shots keep previous damage on release.
  bool preserve_mounted_missile_health{};
  // Public 35adb4f catalog observations; preserve the legacy profile by default.
  bool modern_rock_fly_balance{};
  // New candidate only: Second Chance must be continuously enabled for 10s.
  bool second_chance_enable_warmup{};
  // New candidate: only the reviewed, detached hostile missile families.
  bool native_missile_durability{};
  // Ocean-2 calibration: Starfish recovery rate and same-tick full-HP state.
  bool calibrated_starfish_recovery{};
  // Candidate-only, per-exchange physical Claw bonus. Legacy settlement is unchanged.
  bool claw_contact_bonus{};
  // 35adb4f: received healing, in addition to damage, is shared between wearers.
  bool relic_wearer_healing{};
  // Candidate only: a wild Mummy/Pharaoh spends its catalog-duration Undead life.
  bool wild_beetle_undead{};
  // Candidate only: Crown-created Mummies belong to the worn source slot.
  bool crown_bound_summons{};
  // Candidate only: Blood Stinger pays its display cost per materialized copy.
  bool blood_stinger_spawn_cost{};
  // Historical Super Wasp brood evidence, explicitly opted in by m28 only.
  bool calibrated_super_wasp_brood{};
  bool calibrated_super_hornet_spin{};
  bool calibrated_super_wasp_spin{};

  // Only the two observed wild Super shooters opt in, and only on m28.
  [[nodiscard]] std::uint8_t calibrated_stinger_type(Mob mob, Rarity rarity, core::AccountId owner) const {
    if (rarity != Rarity::super || owner.valid()) return 0;
    if (mob == Mob::hornet && calibrated_super_hornet_spin) return 2;
    if (mob == Mob::wasp && calibrated_super_wasp_spin) return 7;
    return 0;
  }
};

struct SpongeDamage {
  double remaining{};
  double per_second{};
  bool lightning{};
  bool nonlethal_self_cost{};
};

struct EntityProfile {
  EntityKind kind{EntityKind::mob};
  std::string name;
  double radius{25};
  double display_radius{25};
  double health{1};
  double max_health{1};
  core::AccountId owner;
  core::LifeId owner_life;
  std::optional<std::size_t> summon_loadout_slot;
  bool orbit{};
  double orbit_radius{};
  double orbit_phase{};
  Rarity rarity{Rarity::common};
  Petal petal{Petal::none};
  Mob mob{Mob::none};
  MapObjectKind map_object{MapObjectKind::none};
  double damage{};
  double speed{};
  double aggro_radius{};
  core::Vec2 velocity;
  // Orbit spring velocity uses legacy's units/millisecond.
  core::Vec2 orbit_velocity;
  core::EntityId attraction_target{};
  double attraction_until{};
  std::vector<SpongeDamage> sponge_damage;
  std::vector<double> healing_stack_expiry;
  double petal_counter{};
  core::Vec2 knockback;
  // Travel already integrated from knockback this tick, excluded from control
  // velocity when calculating the next contact impulse.
  core::Vec2 knockback_displacement;
  core::Vec2 previous_position;
  core::Vec2 previous_facing{1, 0};
  // Last position checked against this instance's immutable terrain. Revalidate
  // the current radius and mob-only restrictions before using it for recovery.
  core::Vec2 reachable_position;
  double reachable_radius{-1};
  bool separating_crowded_landing{};
  std::uint32_t drop_count{1};
  double lifetime{};
  double next_action_time{};
  std::optional<std::pair<Mob, Rarity>> killer_mob;
  // Immutable display provenance for candidate Super Wasp missiles. The
  // shooter can die before the independent projectile hits a flower.
  std::optional<std::pair<Mob, Rarity>> projectile_death_source{};
  std::optional<std::size_t> spawn_area;  // Set for mobs counted in a spawn area's population.
  core::Vec2 birth_position;  // Immutable admin diagnostics, never a movement constraint.
  bool admin_spawned{};
  // Combat and status state shared by every body kind. Armor is catalogue
  // Armor for mobs, and equipped-petal armor for flowers. Evasion is 0..1.
  double armor{};
  // Optional per-target training controls, used only by the CF native preview.
  struct TrainingDummyControls {
    std::uint8_t base_damage{10}, base_armor{1}, attack{}, body{};
    [[nodiscard]] CombatTypes combat_types() const {
      constexpr std::array attacks{AttackType::normal,AttackType::poison,AttackType::lightning,
                                  AttackType::blunt,AttackType::pierce,AttackType::soft};
      constexpr std::array bodies{BodyType::normal,BodyType::armored,BodyType::tough,BodyType::soft};
      return {attacks.at(attack),bodies.at(body)};
    }
  };
  std::optional<TrainingDummyControls> training_controls;
  double evasion{};
  bool invisible{};
  StatusEffects status;
  // Projectile / aura payload. A projectile or ground petal carries exactly the
  // effects its source petal or mob attack describes.
  double effect_radius{};
  double poison_on_hit{};
  double poison_seconds{};
  double armor_debuff_on_hit{};
  double armor_debuff_seconds{};
  bool armor_debuff_stacks{};
  double heal_reduction_on_hit{};
  double heal_reduction_seconds{};
  double slow_on_hit{1};
  double slow_seconds{};
  bool slow_electric{};
  int bounces{};
  int chain_bounces{};
  double chain_damage{};
  bool homing{};
  bool piercing{};
  bool hostile{};
  core::EntityId ignore;
  double growth{};
  double knockback_amount{};
  bool segment{};
  double heal_on_hit{};
  std::map<core::EntityId, double> contact_cooldowns;
  std::uint8_t native_projectile_type{};
  core::EntityId projectile_source;
  bool native_web{};
  // Web keeps its orbiting petal handle and HP throughout its damped flight.
  bool web_flight{};
  bool projectile_attached{};
  core::Vec2 projectile_offset;
  // Leech segments keep their own collision bodies while sharing head health/status.
  core::EntityId health_owner;
  core::Vec2 projectile_heading;
  double projectile_age{};
  double projectile_curve_amplitude{};
  double projectile_curve_frequency{};
  // Wasp's curve clock starts when the mounted missile is created.
  double projectile_curve_phase{};
  core::Vec2 petal_projectile_inertia;
  // Recorded mob shots approach a cruising velocity after launch. Zero keeps
  // the existing constant-velocity path for other projectile families.
  double projectile_cruise_speed{};
  double projectile_speed_response{};
  // Non-owning pointer into this world's immutable map, only for an armed
  // source entrance. Arrival never inherits this body-local state.
  const MapWarp* charging_portal{};
};

// Per-mob decision state. Kept outside EntityProfile so projection code never
// depends on AI internals and so a body can be re-used without stale timers.
struct MobBrain {
  const MobBehavior* behavior{};
  bool aggro{};
  bool provoked{};
  core::EntityId target;
  double memory_until{};
  core::Vec2 home;
  double home_radius{};
  bool returning_home{};
  double summon_search_at{}, summon_route_at{};
  core::Vec2 summon_route_goal;
  std::deque<core::Vec2> summon_route;
  core::Vec2 wander_direction{1, 0};
  bool idle_heading_initialized{};
  double idle_curve_turn{};
  core::Vec2 movement_velocity;
  // Friendly Sandstorms wait for sustained travel before following a heading.
  core::Vec2 storm_owner_heading;
  double storm_heading_seconds{};
  double wander_until{};
  double idle_pulse_period{};
  double idle_pulse_time{};
  double phase{};
  double attack_timer{};
  double dash_until{};
  double dash_cooldown{};
  core::Vec2 dash_direction{1, 0};
  bool underground{};
  double burrow_state_changed_at{};
  double burrow_until{};
  double surface_at{};
  double trail_timer{};
  double summon_timer{};
  double lightning_timer{};
  double teleport_timer{};
  double aura_timer{};
  core::EntityId leader;
  core::EntityId carrying;
  bool carry_spawned{};
  core::EntityId carrier;
  double flee_until{};
  core::EntityId attached;
  double attach_angle{};
  double follow_distance{};
  double undead_until{};
  bool fled{};
  bool mitigation_initialized{};
  int mitigation_charges{};
  double mitigation_timer{};
  double last_damage_time{};
  // Wild summons belong to one spawning mob, independently of petal owners.
  core::EntityId summoner;
  Mob summoner_kind{Mob::none};
  std::vector<core::EntityId> summons;  // Only children of this wild mob.
  double hatch_at{};
  double hatch_time{};
  double lay_pause_until{};
  bool egg_pending{};
  double lowest_health_fraction{1};
  std::map<Mob, int> summons_released;
  core::EntityId sampled_target;
  core::Vec2 sampled_target_position;
  double target_sample_time{};
  double special_started{};
  double special_until{};
  double special_cooldown{};
  core::Vec2 spin_center;
  int special_shots{};
  core::EntityId spin_stinger;
  int fired_projectiles{};
  bool dandelion_seeded{};
  bool dandelion_firing{};
  bool spider_weaving{};
  std::vector<core::EntityId> dandelion_seeds;
  double honey_exposure_seconds{};
  int burst_shots{};
  double burst_timer{};
  double drain_timer{};
  bool defensive{};
  core::EntityId mounted_projectile;
  double mounted_projectile_ready{};
  double shot_release_at{};
  double shot_recovery_until{};
  core::Vec2 shot_direction;
  double strafe_direction{1};
};

[[nodiscard]] inline bool is_friendly_body(const EntityProfile& profile) {
  return profile.kind == EntityKind::player || profile.owner.valid() ||
         (profile.kind == EntityKind::mob && profile.mob == Mob::digger);
}
[[nodiscard]] inline bool is_psionic_mob(Mob mob) {
  return mob == Mob::termite_baby || mob == Mob::termite_worker ||
         mob == Mob::termite_soldier || mob == Mob::termite_overmind;
}
[[nodiscard]] inline bool summon_excluded(Mob mob) {
  return mob == Mob::termite_mound || mob == Mob::assembler;
}
[[nodiscard]] inline bool is_friendly_target_body(const EntityProfile& profile) {
  return profile.kind == EntityKind::player ||
         (profile.kind == EntityKind::petal && (profile.orbit || profile.web_flight) &&
          profile.health > 0) ||
         ((profile.kind == EntityKind::mob || profile.kind == EntityKind::projectile) &&
          is_friendly_body(profile));
}

struct WorldEntityView {
  core::EntityId id;
  core::LifeId life;
  EntityKind kind{EntityKind::mob};
  std::string name;
  core::Vec2 position;
  core::Vec2 facing;
  double radius{25};
  double health{1};
  double max_health{1};
  bool alive{true};
  core::AccountId owner;
  Petal petal{Petal::none};
  Mob mob{Mob::none};
  Rarity rarity{Rarity::common};
  core::LifeId owner_life;
  double collision_radius{25};
  bool attack{};
  bool defend{};
  MapObjectKind map_object{MapObjectKind::none};
  bool invulnerable{};
  std::uint32_t appearance_flags{};
  std::uint8_t native_projectile_type{};
  core::EntityId projectile_source;
  double shield{};
  bool native_web{};
  std::uint16_t effect_flags{};
  bool projectile_attached{};
  core::Vec2 projectile_offset;
  std::uint8_t mob_state{};
  core::EntityId segment_leader;
  bool segmented{};
  std::uint32_t drop_count{1};
  double mana{};
  double max_mana{};
  std::uint8_t petal_flags{};
  double orbit_speed{};
};

struct PetalStateView {
  core::LifeId owner_life;
  core::EntityId entity;
  std::string name;
  Petal kind{Petal::none};
  double phase{};
  double reload_remaining{};
  double reload_seconds{};
  std::size_t loadout_slot{};
};

struct WorldEvent {
  std::uint64_t tick{};
  std::string type;
  core::EntityId entity;
  core::LifeId life;
  core::Vec2 position;
  double value{};
  std::uint64_t sequence{};
  std::string cause;
  core::EntityId attacker;
  core::AccountId owner;
  core::LifeId attacker_life;
  double health_after{};
  core::Vec2 source_position;
  // Native feedback retains overkill; value remains the actual health delta.
  double hit_damage{};
  DamageKind damage_kind{DamageKind::physical};
  // Diagnostic metadata only; never projected into the frozen client protocol.
  std::optional<AttackType> attack_type{};
  std::optional<BodyType> body_type{};
};

struct DroppedItem {
  core::EntityId entity;
  std::string item;
  Rarity rarity{Rarity::common};
  core::Vec2 position;
  core::LifeId owner;
  std::string key;
  Petal kind{Petal::none};
  std::uint64_t count{1};
  core::Vec2 destination;
  double next_merge_time{};
  bool pickup_attempted{};
};

// One queued damage application. Mitigation (armor, evasion, shield, status)
// happens in apply_health_changes after every contact of the tick is known.
struct DamageEvent {
  core::EntityId target;
  core::EntityId attacker;
  core::AccountId owner;
  core::LifeId attacker_life;
  double amount{};
  DamageKind kind{DamageKind::physical};
  std::string cause;
  double armor_pierce{};
  double lifesteal{};
  double slow_factor{1};
  double slow_seconds{};
  Rarity slow_rarity{Rarity::common};
  bool slow_electric{};
  double armor_debuff{};
  double armor_debuff_seconds{};
  double heal_reduction{};
  double heal_reduction_seconds{};
  double poison_dps{};
  double poison_seconds{};
  double knockback{};
  int chain{};
  double chain_damage{};
  // The time represented by a continuous damage application (for flat DPS negation).
  double interval_seconds{};
  double interval_start{};
  Mob poison_mob{Mob::none};
  bool armor_debuff_stacks{};
  core::EntityId contact_petal;
  core::EntityId contact_mob;
  // A split is mitigated once by the recipient, but cannot split again.
  bool psionic_shared{};
  // Single-use projectile entities can expire before queued HP settlement.
  std::optional<AttackType> projectile_attack{};
  // Kept with the queued hit even if the missile is spent before settlement.
  std::optional<std::pair<Mob, Rarity>> projectile_death_source{};
  bool native_missile_contact{};
  // A source-owned cost may reach shields/absorbers, but not other players
  // or the last 1 HP; deferred Sponge installments retain this property.
  bool nonlethal_self_cost{};
};

enum class JoinSpawn { regular, respawn, garden_respawn };
enum class TransferArrival { portal, saved_life };
struct JoinQueueEntry {
  core::AccountId account;
  core::ConnectionId connection;
  JoinSpawn spawn{JoinSpawn::regular};
};
struct LeaveQueueEntry {
  core::ConnectionId connection;
  sim::LeaveKind kind{sim::LeaveKind::disconnected};
};
struct InputQueueEntry {
  core::ConnectionId connection;
  core::LifeId life;
  sim::PlayerInput input;
  std::optional<core::Vec2> bubble_press{};
};
struct RespawnQueueEntry {
  core::ConnectionId connection;
  core::LifeId life;
};

// One authoritative world. Network callbacks enqueue work; step() applies the
// documented provisional phases. The pickup callback commits durable state
// synchronously before a drop is removed or a pickup event becomes visible.
struct LoadoutPetal {
  Petal kind{Petal::none};
  Rarity rarity{Rarity::common};
  bool operator==(const LoadoutPetal&) const = default;
};
using Loadout = std::array<LoadoutPetal, 20>;
inline constexpr std::size_t active_loadout_slots = 10;
struct PetalSlotStatus {
  double health_fraction{1};
  double recharge_progress{1};
  // A missing counter hides the native slot label; zero is a visible value.
  std::optional<std::uint32_t> counter;
  // Native cross reserved for Super+ mob special attacks; normal disable uses recharge 0.
  bool disabled{};
};

struct MobDefeat {
  core::AccountId account;
  Mob kind;
  Rarity rarity;
  std::string key;
  std::uint32_t experience;
};

struct SpawnAreaStatus {
  std::size_t capacity{};
  std::size_t population{};
  double next_attempt{};
  std::uint64_t attempted_positions{};
  std::uint64_t successful_spawns{};
  std::string id;
  std::uint64_t blocked_attempts{}, unsupported_spawns{}, rare_spawns{};
};

struct CheckpointProgress {
  std::string map_id, checkpoint_id;
  int tier{};
  std::uint64_t last_touched{}, death_count{};
  bool eligible{true};
};

struct TransferPlayer {
  core::AccountId account;
  core::ConnectionId connection;
  core::LifeId life;
  core::Vec2 position;
  double health{}, max_health{};
  std::string name;
  Loadout loadout{};
  std::optional<CheckpointProgress> checkpoint;
  TalentSet talents;
  std::uint32_t level{1};
  double second_chance_remaining{};
  double mana{};
};

class WorldInstance {
 public:
  WorldInstance(core::WorldInstanceId id, GardenMap map, std::uint64_t seed = 1,
                std::shared_ptr<const WorldCatalog> catalog = nullptr);
  WorldInstance(core::WorldInstanceId id, std::shared_ptr<const GardenMap> map,
                std::uint64_t seed = 1, std::shared_ptr<const WorldCatalog> catalog = nullptr);

  [[nodiscard]] core::WorldInstanceId id() const { return id_; }
  [[nodiscard]] const GardenMap& map() const { return *map_; }
  [[nodiscard]] std::uint64_t tick() const { return tick_; }
  [[nodiscard]] const sim::EntityStore& bodies() const { return store_; }
  [[nodiscard]] sim::EntityStore& bodies() {
    interest_index_state_ = InterestIndex::unavailable;
    return store_;
  }
  [[nodiscard]] const sim::PlayerRegistry& players() const { return players_; }
  [[nodiscard]] sim::PlayerRegistry& players() { return players_; }
  [[nodiscard]] const sim::LifeAuthority& authority() const { return authority_; }
  [[nodiscard]] sim::LifeAuthority& authority() { return authority_; }
  [[nodiscard]] const std::deque<WorldEvent>& events() const { return events_; }
  [[nodiscard]] std::deque<WorldEvent>::const_iterator events_after(std::uint64_t cursor) const;
  [[nodiscard]] const std::vector<DroppedItem>& drops() const { return drops_; }
  [[nodiscard]] std::uint64_t event_cursor() const { return event_sequence_; }
  [[nodiscard]] double elapsed() const { return elapsed_; }
  // A dispatcher must complete the call (or rethrow its exception) before
  // returning. The router uses it to keep external handlers on its own thread.
  using CallbackDispatcher = std::function<void(std::function<void()>)>;
  void set_callback_dispatcher(CallbackDispatcher dispatcher) {
    callback_dispatcher_ = std::move(dispatcher);
  }

  [[nodiscard]] std::vector<PetalStateView> petal_states() const;
  [[nodiscard]] std::array<PetalSlotStatus, active_loadout_slots>
  petal_slot_status(core::LifeId life) const;
  [[nodiscard]] const CombatRules& combat_rules() const { return combat_rules_; }
  [[nodiscard]] const WorldCatalog* catalog() const { return catalog_.get(); }
  // A caller must opt into headroom beyond an explicit small-host base budget.
  // It is usable only by ordinary high-tier spawners, never as extra low slots.
  void set_ecology_budget(std::size_t population, std::size_t high_zone_headroom = 0);
  using HighZoneDensityHandler = std::function<unsigned()>;
  void set_high_zone_density_handler(HighZoneDensityHandler handler) {
    high_zone_density_handler_ = std::move(handler);
    next_density_read_ = 0;
  }
  [[nodiscard]] std::optional<TransferPlayer> transfer_snapshot(core::AccountId account) const;
  // A separate snapshot for the isolated candidate's confirmed-death journal.
  // It is never a transferable actor and cannot pass accept_transfer.
  [[nodiscard]] std::optional<TransferPlayer> death_snapshot(core::AccountId account) const;
  bool stage_saved_respawn(const TransferPlayer& restored);
  [[nodiscard]] bool can_receive_transfer(core::AccountId account, core::Vec2 position) const;
  [[nodiscard]] std::optional<core::Vec2> available_transfer_point(core::AccountId account,
                                                                   core::Vec2 position) const;
  bool detach_transfer(core::AccountId account, core::LifeId expected_life);
  bool accept_transfer(const TransferPlayer& player, core::Vec2 position,
                       TransferArrival arrival = TransferArrival::portal);
  [[nodiscard]] const CheckpointProgress* checkpoint_progress(core::AccountId account) const;
  void restore_checkpoint(core::AccountId account, const CheckpointProgress& progress);
  using CheckpointHandler = std::function<bool(core::AccountId, const CheckpointProgress&)>;
  void set_checkpoint_handler(CheckpointHandler handler) {
    checkpoint_handler_ = std::move(handler);
  }
  [[nodiscard]] PlayerStats player_stats(core::LifeId life) const;
  [[nodiscard]] int absorb_charges(core::LifeId life) const;
  void set_catalog(std::shared_ptr<const WorldCatalog> catalog);
  void set_combat_rules(const CombatRules& rules);
  using MobDefeatHandler = std::function<bool(const MobDefeat&)>;
  void set_mob_defeat_handler(MobDefeatHandler handler) {
    mob_defeat_handler_ = std::move(handler);
  }
  using BaseDropMultiplierHandler = std::function<std::uint32_t()>;
  void set_base_drop_multiplier_handler(BaseDropMultiplierHandler handler) {
    base_drop_multiplier_handler_ = std::move(handler);
  }
  using PickupHandler = std::function<bool(core::AccountId, const DroppedItem&)>;
  void set_pickup_handler(PickupHandler handler) { pickup_handler_ = std::move(handler); }
  // A host supplies a fresh namespace for drop and defeat keys on each boot. Tests use the
  // deterministic constructor namespace so their replay digests are stable.
  void set_drop_epoch(std::string epoch);

  void enqueue_join(core::AccountId account, core::ConnectionId connection,
                    JoinSpawn spawn = JoinSpawn::regular);
  // Display-only permanent nickname for one account. Applied at a tick
  // boundary, before joins, so a new player profile uses it immediately.
  void enqueue_name(core::AccountId account, std::string name);
  void enqueue_loadout(core::AccountId account, const Loadout& loadout);
  void enqueue_talents(core::AccountId account, const TalentSet& talents);
  void enqueue_level(core::AccountId account, std::uint32_t level);
  [[nodiscard]] TalentEffects talent_stats(core::AccountId account) const;
  [[nodiscard]] const TalentSet& player_talents(core::AccountId account) const;
  [[nodiscard]] std::uint32_t player_level(core::AccountId account) const;
  [[nodiscard]] const Loadout* loadout(core::AccountId account) const;
  void enqueue_leave(core::ConnectionId connection, sim::LeaveKind kind);
  bool enqueue_input(core::ConnectionId connection, core::LifeId life,
                     const sim::PlayerInput& input);
  void enqueue_kill(core::LifeId life);
  void enqueue_respawn(core::ConnectionId connection, core::LifeId life);
  void enqueue_rescue(core::ConnectionId rescuer, core::LifeId rescuer_life,
                      core::LifeId target_life);
  void enqueue_expire(core::AccountId account);
  void expire_account(core::AccountId account);
  // A persisted, disconnected guest is being evicted from the in-memory
  // cache. This is not an ordinary home-map switch or active-player leave.
  void retire_persisted_account(core::AccountId account) {
    expire_account(account);
    checkpoints_.erase(account);
    unrevivable_until_.erase(account);
  }
  void enqueue_fixture(std::string name = "default");
  void step(double dt);
  [[nodiscard]] bool has_player_work() const;

  [[nodiscard]] std::optional<WorldEntityView> view(core::EntityId id) const;
  [[nodiscard]] std::vector<WorldEntityView> visible_entities() const;
  [[nodiscard]] std::size_t admin_super_population() const;
  // Called between simulation steps by the candidate's shared clock only.
  [[nodiscard]] bool has_timed_super() const { return timed_super_.valid(); }
  [[nodiscard]] core::EntityId try_spawn_timed_super();
  enum class InterestSegmentWalk { legacy_tree, compact_live_slots };
  [[nodiscard]] std::vector<WorldEntityView> entities_in_interest(core::Vec2 center,
                                                                  double radius) const;
  [[nodiscard]] std::vector<WorldEntityView> entities_in_interest(
      core::Vec2 center, double radius, InterestSegmentWalk walk) const;
  [[nodiscard]] const EntityProfile* profile(core::EntityId id) const;
  [[nodiscard]] EntityProfile* profile(core::EntityId id);

  // Fixture helpers use the same bodies and combat pipeline as the production
  // world. Only the development host exposes them to external callers.
  core::EntityId spawn_entity(EntityKind kind, std::string name, core::Vec2 position, double radius,
                              double health, core::AccountId owner = {},
                              core::LifeId owner_life = {});
  core::EntityId spawn_mob(Mob kind, core::Vec2 position, double radius, double health);
  core::EntityId spawn_mob_from_catalog(Mob kind, Rarity rarity, core::Vec2 position);
  core::EntityId admin_spawn_mob(Mob kind, Rarity rarity, core::Vec2 position);
  bool admin_remove_mob(core::EntityId entity);
  core::EntityId spawn_petal(core::LifeId owner_life, Petal kind, core::Vec2 position,
                             double radius, double health, double orbit_radius, double orbit_phase);
  core::EntityId spawn_petal_from_catalog(core::LifeId owner_life, Petal kind, Rarity rarity,
                                          core::Vec2 position, double orbit_radius,
                                          double orbit_phase);
  core::EntityId spawn_drop(Petal kind, Rarity rarity, core::Vec2 position,
                            core::LifeId owner = {}, std::uint32_t count = 1);
  bool erase_entity(core::EntityId entity);
  void ensure_dev_fixture(core::Vec2 spawn);

  [[nodiscard]] core::Vec2 spawn_point() const { return map_->spawn_point(); }
  [[nodiscard]] std::string digest() const;
  [[nodiscard]] std::size_t spawn_area_count() const { return spawn_slots_.size(); }
  [[nodiscard]] std::vector<SpawnAreaStatus> spawn_area_status() const;

 private:
  const PetalDefinition& petal_definition(Petal kind) const;
  const MobDefinition& mob_definition(Mob kind) const;
  [[nodiscard]] const PetalRarityRules* definition_for_rarity(Petal kind, Rarity rarity) const;

  struct PetalSlot {
    core::LifeId owner_life;
    core::EntityId entity;
    std::size_t loadout_slot{20};
    unsigned copy_index{};
    unsigned copies{1};
    std::string name;
    Petal kind{Petal::none};
    Rarity rarity{Rarity::common};
    PetalEffect effect{PetalEffect::contact};
    const PetalBehavior* behavior{};
    double radius{};
    double health{};
    double damage{};
    double heal{};
    double activation_seconds{};
    double phase{};
    double reload_seconds{};
    double reload_remaining{};
    double reload_duration{};
    bool swapped_reload{};
    // Set by successful materialization; survives ordinary contact breakage only.
    bool healing_ready{};
    double active_seconds{};
    double attack_timer{};
    double ability_timer{};
    double orbit_scale{1};
    int charges{};
    core::EntityId placed{};
    core::EntityId anchor{};
    std::vector<core::EntityId> summons;
    // New petals and returning Egg shells cannot displace an existing phase anchor.
    bool entering_orbit{};
    bool disabled{};
    bool mimic{};
  };

  [[nodiscard]] PetalSlot* active_root(core::LifeId life);
  [[nodiscard]] const PetalSlot* active_root(core::LifeId life) const;
  [[nodiscard]] bool petal_enabled(const PetalSlot& slot) const;
  [[nodiscard]] bool petals_disabled(core::LifeId life) const;
  [[nodiscard]] double petal_rotation_speed(core::LifeId life) const;
  void apply_join(const JoinQueueEntry& entry);
  void apply_leave(const LeaveQueueEntry& entry);
  void apply_death(core::LifeId life);
  void apply_respawn(const RespawnQueueEntry& entry);
  [[nodiscard]] std::optional<TransferPlayer> snapshot_player(core::AccountId account, bool dead) const;
  void apply_input(const InputQueueEntry& entry, double dt);
  void advance_held_movement(double dt);
  [[nodiscard]] double movement_speed(core::LifeId life) const;
  void equip_initial_petals(core::LifeId life);
  void recharge_continuous_healers(core::LifeId life);
  void equip_slot(core::LifeId life, std::size_t index, const LoadoutPetal& item,
                  core::Vec2 position, bool swapped);
  [[nodiscard]] unsigned petal_copies(core::LifeId life, Petal kind, Rarity rarity,
                                       std::size_t slot) const;
  void space_equipped_petals(core::LifeId life, double phase, bool preserve_phase = false);
  core::EntityId materialize_petal(PetalSlot& slot);
  void break_petal(core::EntityId entity, std::string cause, core::QuadTree* placement = nullptr);
  void remove_slot_summons(core::LifeId life, std::size_t slot);
  void remove_petal_summons(PetalSlot& slot);
  void remove_owned_entities(core::LifeId life);
  void remove_orphans();
  void update_petals(double dt);
  void update_mobs(double dt);
  void update_projectiles(double dt);
  void update_statuses(double dt);
  // Placement probes in one AI phase share an index of the current solid bodies.
  struct MobPlacementIndex {
    bool ready{};
  };
  [[nodiscard]] core::QuadTree* prepare_mob_placement(MobPlacementIndex* placement);
  void update_mob_attack(core::EntityId entity, EntityProfile& mob, MobBrain& brain,
                         MobPlacementIndex& placement, double dt);
  void mob_summon(core::EntityId entity, EntityProfile& mob, MobBrain& brain,
                  MobPlacementIndex* placement = nullptr);
  core::EntityId spawn_mob_projectile(core::EntityId source, EntityProfile& mob,
                                      const MobAbility& ability, core::Vec2 direction,
                                      core::EntityId reuse = {}, bool stinger_spin = false);
  bool spawn_lightning(core::EntityId source, core::AccountId owner, core::LifeId life,
                       core::Vec2 position, double damage, int bounces, double radius,
                       double shock_seconds, core::EntityId first_target = {});
  void apply_damage(const DamageEvent& event);
  void apply_contact_damage(core::EntityId attacker, core::EntityId target, EntityProfile& source,
                            EntityProfile& victim, std::string cause);
  core::EntityId spawn_ground_petal(Petal kind, Rarity rarity, core::Vec2 position, double radius,
                                    double lifetime, double damage, core::LifeId owner_life = {});
  core::EntityId spawn_effect_petal(Petal kind, Rarity rarity, std::string name,
                                    core::Vec2 position, double radius, core::Vec2 velocity,
                                    double lifetime, core::LifeId owner_life,
                                    core::AccountId owner);
  void release_petal_effects(core::EntityId entity);
  void recompute_player_stats(core::LifeId life);
  void update_mana(double dt);
  void resolve_mimics(core::LifeId life);
  [[nodiscard]] double mana_cost(const PetalSlot& slot) const;
  bool spend_mana(const PetalSlot& slot, double cost, std::string_view cause);
  void configure_petal(PetalSlot& slot, Petal kind, Rarity rarity);
  void apply_petal_on_death(core::LifeId life);
  void apply_petal_on_hit(core::LifeId life);
  void trigger_web_contact(core::EntityId entity, EntityProfile& web, EntityProfile& other);
  void trigger_lightning_petal(core::EntityId entity, EntityProfile& petal, EntityProfile& target);
  void explode_petal(core::EntityId entity, EntityProfile& petal, core::Vec2 position);
  void update_ground_petals(double dt);
  void refresh_web_slow();
  [[nodiscard]] const MobBehavior& behavior(Mob kind) const;
  [[nodiscard]] const PetalBehavior& petal_behavior(Petal kind) const;
  [[nodiscard]] PlayerStats& stats(core::LifeId life);
  [[nodiscard]] double mob_speed_for(const MobBrain& brain, const EntityProfile& mob) const;
  bool hatch_ant_egg(core::EntityId egg, MobPlacementIndex* placement = nullptr);
  void initialize_dandelion_missiles(core::EntityId entity, EntityProfile& mob, MobBrain& brain);
  void initialize_mounted_missile(core::EntityId entity, EntityProfile& mob, MobBrain& brain);
  [[nodiscard]] bool has_calibrated_stinger_spin(const EntityProfile& mob) const {
    return combat_rules_.calibrated_stinger_type(mob.mob, mob.rarity, mob.owner) != 0;
  }
  core::EntityId stage_spin_stinger(core::EntityId entity, const EntityProfile& mob);
  void cancel_stinger_spin(MobBrain& brain);
  void advance_stinger_spin(core::EntityId entity, EntityProfile& mob, MobBrain& brain,
                           MobPlacementIndex& placement, double dt);
  void release_dandelion_missiles(core::EntityId entity, EntityProfile& mob, MobBrain& brain,
                                 bool all);
  void provoke_mobs(core::EntityId source, core::AccountId owner, core::LifeId life, core::Vec2 pos,
                    double radius, bool force);
  void update_knockback(double dt);
  [[nodiscard]] bool respawn_guarded(const EntityProfile& value) const {
    return combat_rules_.full_respawn_guard && value.kind == EntityKind::player &&
           elapsed_ + 1e-9 < value.status.spawn_protected_until;
  }
  // Neutral actors do not attack one another and cannot share heals or damage.
  // Petals, shots and summons inherit their flower's side, never their species'.
  enum class Relation { ally, neutral, enemy };
  std::set<core::AccountId> corrupted_;
  void refresh_allegiance();
  [[nodiscard]] Relation relation(core::AccountId a, core::AccountId b) const;
  [[nodiscard]] bool opposed(core::AccountId source, const EntityProfile& target) const;
  [[nodiscard]] bool enemy_body(core::AccountId source, const EntityProfile& target) const;
  [[nodiscard]] bool is_allied_mob_body(const EntityProfile& profile) const;
  [[nodiscard]] bool is_hostile_mob_body(const EntityProfile& profile) const;
  void resolve_contacts(double dt);
  void apply_health_changes();
  void settle_deaths();
  void commit_mob_defeats();
  std::uint32_t base_drop_multiplier() const;
  void update_drops(double dt);
  void collect_drops();
  void apply_high_zone_density(unsigned percent);
  void update_spawn_areas();
  void update_checkpoints();
  bool rescue_player(core::LifeId rescuer, core::LifeId target, double protection = 5,
                     double cooldown = 600);
  void resolve_body_collisions(double dt);
  [[nodiscard]] bool mob_underground(core::EntityId entity) const;
  enum class BirthPolicy { ordinary, natural };
  [[nodiscard]] bool clear_of_players_for_birth(core::Vec2 position, double radius) const;
  // An optional index must reflect all currently live solid bodies.
  [[nodiscard]] bool position_available(core::Vec2 position, double radius,
                                        core::EntityId ignore = {},
                                        const core::QuadTree* index = nullptr,
                                        bool underground_worm = false) const;
  [[nodiscard]] std::optional<core::Vec2> free_near(core::Vec2 position, double radius,
                                                    core::EntityId ignore = {},
                                                    const core::QuadTree* index = nullptr,
                                                    bool underground_worm = false,
                                                    double minimum_search_distance = 0,
                                                    BirthPolicy policy = BirthPolicy::ordinary) const;
  [[nodiscard]] double sample_mob_radius(Mob kind, Rarity rarity, double scale = 1.0);
  core::EntityId spawn_mob_with_radius(Mob kind, Rarity rarity, core::Vec2 position, double radius,
                                       core::QuadTree* index = nullptr,
                                       BirthPolicy policy = BirthPolicy::ordinary);
  core::EntityId spawn_mob_near(Mob kind, Rarity rarity, core::Vec2 position,
                               double radius_scale = 1.0, core::QuadTree* index = nullptr);
  [[nodiscard]] std::uint32_t flower_appearance(core::LifeId life) const;
  void apply_fixture(std::string_view name);
  void rebuild_index(bool include_dead) const;
  std::optional<core::Vec2> available_spawn(core::AccountId account = {}) const;
  std::optional<core::Vec2> checkpoint_respawn(core::AccountId account) const;
  void consume_checkpoint_respawn(core::AccountId account);
  void clear_damage_credit(core::AccountId account);
  std::optional<core::Vec2> garden_respawn();
  std::optional<core::Vec2> safe_near(core::Vec2 center, double radius,
                                      const MapShape* region = nullptr,
                                      core::EntityId ignore = {}) const;
  void record(std::string type, core::EntityId entity, core::LifeId life, core::Vec2 position,
              double value = 0, std::string cause = {}, core::EntityId attacker = {},
              core::AccountId owner = {}, core::LifeId attacker_life = {}, double hit_damage = 0,
              DamageKind damage_kind = DamageKind::physical);

  core::WorldInstanceId id_;
  std::shared_ptr<const GardenMap> map_;
  std::shared_ptr<const WorldCatalog> catalog_;
  core::IdSequence<core::LifeTag> lives_;
  sim::EntityStore store_;
  sim::LifeAuthority authority_;
  sim::PlayerRegistry players_;
  template <typename Callback>
  auto external_call(Callback&& callback) const {
    if (!callback_dispatcher_) {
      return callback();
    }
    std::optional<std::invoke_result_t<Callback>> result;
    callback_dispatcher_([&] { result.emplace(callback()); });
    return std::move(*result);
  }

  CallbackDispatcher callback_dispatcher_;
  core::RngStreams rng_;
  CombatRules combat_rules_;
  std::map<core::EntityId, EntityProfile> profiles_;
  std::map<core::EntityId, MobBrain> mob_brains_;
  std::map<core::LifeId, PlayerStats> stats_;
  std::map<core::LifeId, double> mana_;
  std::vector<PetalSlot> petal_slots_;
  std::map<core::AccountId, Loadout> loadouts_, pending_loadouts_;
  std::map<core::AccountId, TalentSet> talents_, pending_talents_;
  std::map<core::AccountId, std::uint32_t> levels_, pending_levels_;
  std::map<core::AccountId, double> second_chance_ready_;
  std::map<core::AccountId, std::string> names_, pending_names_;
  std::map<core::AccountId, CheckpointProgress> checkpoints_;
  std::map<core::AccountId, std::map<int, std::string>> touched_checkpoints_;
  CheckpointHandler checkpoint_handler_;
  struct RescueRequest {
    core::ConnectionId rescuer;
    core::LifeId rescuer_life, target_life;
    double cooldown{600};
  };
  std::deque<RescueRequest> rescue_queue_;
  std::map<core::AccountId, double> unrevivable_until_;
  std::deque<JoinQueueEntry> join_queue_;
  std::deque<LeaveQueueEntry> leave_queue_;
  std::map<core::ConnectionId, InputQueueEntry> input_queue_;
  std::map<core::LifeId, core::Vec2> bubble_taps_;
  struct HeldMovement {
    core::LifeId life;
    std::uint64_t accepted_tick{};
    double remaining{};
  };
  std::map<core::ConnectionId, HeldMovement> held_movement_;
  std::deque<core::LifeId> kill_queue_;
  std::map<core::ConnectionId, core::LifeId> respawn_queue_;
  std::deque<core::AccountId> expire_queue_;
  std::vector<DroppedItem> drops_;
  std::deque<WorldEvent> events_;
  std::vector<DamageEvent> pending_health_;
  std::map<core::EntityId, std::map<core::AccountId, double>> contributions_;
  std::map<core::EntityId, DamageEvent> last_damage_;
  BaseDropMultiplierHandler base_drop_multiplier_handler_;
  PickupHandler pickup_handler_;
  MobDefeatHandler mob_defeat_handler_;
  std::deque<MobDefeat> pending_mob_defeats_;
  double next_defeat_commit_{};
  std::string drop_epoch_;
  std::uint64_t drop_sequence_{};
  std::uint64_t event_sequence_{};
  double elapsed_{};
  enum class InterestIndex { unavailable, pending, current };
  mutable core::QuadTree entity_index_;
  mutable InterestIndex interest_index_state_{InterestIndex::unavailable};
  struct SpawnSlot {
    const MapSpawnArea* area{};
    double next_spawn{};
    std::size_t capacity{};
    std::size_t base_capacity{};
    std::size_t population{};
    std::uint64_t attempted_positions{};
    std::uint64_t successful_spawns{};
    std::uint64_t blocked_attempts{}, unsupported_spawns{}, rare_spawns{};
  };
  std::vector<SpawnSlot> spawn_slots_;
  HighZoneDensityHandler high_zone_density_handler_;
  unsigned high_zone_density_percent_{core::default_high_zone_density_percent};
  double next_density_read_{};
  std::size_t ecology_budget_;
  std::uint64_t tick_{};
  bool fixture_spawned_{};
  bool ecology_started_{};
  std::optional<std::string> fixture_requested_;
  core::EntityId timed_super_;
};

}  // namespace florr::world
