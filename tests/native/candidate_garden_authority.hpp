#pragma once

#include "app/world_router.hpp"
#include "app/candidate/timed_super.hpp"
#include "app/candidate/cf6185d2_lifecycle.hpp"
#include "app/candidate/cf6185d2_local_catalog.hpp"
#include "app/candidate/cf6185d2_mechanics.hpp"
#include "app/candidate/cf6185d2_progress.hpp"
#include "core/high_zone_density.hpp"
#include "world/world_instance.hpp"

#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>

namespace florr::candidate_test {

// The seam between candidate wire tests and the actual existing WorldInstance.
// This has no sockets, filesystem writes or account/client token persistence.
class GardenAuthority {
 public:
  struct SharedWorld {
    std::shared_ptr<const world::WorldCatalog> catalog;
    // Every current and lazily opened map shares this candidate-only policy.
    std::shared_ptr<std::uint32_t> drop_multiplier=std::make_shared<std::uint32_t>(1);
    std::shared_ptr<unsigned> high_zone_density=std::make_shared<unsigned>(core::default_high_zone_density_percent);
    std::uint32_t max_level_tp{399};
    world::WorldInstance primary;
    std::unique_ptr<app::WorldRouter> router;
    std::map<core::AccountId,std::weak_ptr<app::candidate::PreviewJournal>> journals;
    // Public m28 holds a fresh Ready here until the existing shared clock
    // actually runs. A closed lobby has no queued WorldInstance command.
    std::map<core::AccountId,core::ConnectionId> fresh_ready;
    std::optional<app::candidate::TimedSuper> timed_super;
    SharedWorld(const std::filesystem::path& root, bool natural_ecology, bool map_transfers,
                const std::optional<std::filesystem::path>& stage, bool multiplayer,
                bool initial_join_protection=false)
        : catalog(std::make_shared<const world::WorldCatalog>(
              stage ? app::candidate::cf6185d2::load_staged_catalog(root,*stage)
                    : world::WorldCatalog::load(root / "data/catalog/catalog.json"))),
          primary(core::WorldInstanceId(1),
                  world::GardenMap::load((root / "data/maps/world/garden.compiled.json").string()),
                  42,catalog) {
      const auto initialize = [natural_ecology,multiplayer,initial_join_protection,rate=drop_multiplier,
                               density=high_zone_density](world::WorldInstance& instance) {
        instance.set_high_zone_density_handler([density]{return *density;});
        instance.set_base_drop_multiplier_handler([rate]{return *rate;});
        namespace cf = app::candidate::cf6185d2;
        auto rules=cf::local_mechanic_rules(instance.combat_rules(),cf::LocalContactGeometry::diagram_preview);
        rules.personal_drops=multiplayer;
        rules.initial_join_protection=initial_join_protection;
        instance.set_combat_rules(rules);
        if (!natural_ecology) instance.enqueue_fixture("empty");
      };
      initialize(primary);
      if (map_transfers) {
        router=std::make_unique<app::WorldRouter>(primary,catalog,1,
            app::WorldRouter::ProjectionLookup::active_account);
        router->set_initializer(initialize);
        router->load_maps(root / "data/maps/index.json");
      }
    }
  };

  explicit GardenAuthority(const std::filesystem::path& root, bool natural_ecology=false,
                           bool map_transfers=false,
                           const std::optional<std::filesystem::path>& stage=std::nullopt,bool multiplayer=false,
                           bool initial_join_protection=false)
      : GardenAuthority(std::make_shared<SharedWorld>(root,natural_ecology,map_transfers,stage,multiplayer,
                                                      initial_join_protection),
                        core::AccountId(1)) {}

  GardenAuthority(std::shared_ptr<SharedWorld> shared,core::AccountId account)
      : shared_(std::move(shared)),account_(account) {
    if (!shared_ || !account_.valid()) throw std::invalid_argument("Missing candidate world or account");
    world().enqueue_name(account_,"CfGarden");
  }
  [[nodiscard]] const std::shared_ptr<SharedWorld>& shared_world() const { return shared_; }

  void bind_journal(const std::shared_ptr<app::candidate::PreviewJournal>& journal) {
    shared_->journals[account_]=journal;
    auto weak=std::weak_ptr<SharedWorld>(shared_);
    world().set_pickup_handler([weak](core::AccountId owner,const world::DroppedItem& item) {
      const auto shared=weak.lock();
      if (!shared) return false;
      const auto entry=shared->journals.find(owner);
      const auto journal=entry==shared->journals.end() ? nullptr : entry->second.lock();
      return journal && journal->pickup(item);
    });
    world().set_mob_defeat_handler([weak](const world::MobDefeat& event) {
      const auto shared=weak.lock();
      if (!shared) return false;
      const auto entry=shared->journals.find(event.account);
      const auto journal=entry==shared->journals.end() ? nullptr : entry->second.lock();
      return journal && journal->defeat(event);
    });
  }

  // Home row IDs in this native build are not region resource kinds or
  // discovery group IDs. Row 4 is Hel, not Ant Hell. No substitute map.
  static constexpr std::array<std::string_view,5> home_maps{"garden","desert","ocean","jungle","hel"};
  [[nodiscard]] std::uint16_t home_map_mask() const {
    std::uint16_t mask{};
    if (shared_->router) for (std::size_t i=0;i<home_maps.size();++i)
      if (shared_->router->maps().contains(std::string(home_maps[i]))) mask |= 1u << i;
    return mask;
  }

  [[nodiscard]] const world::GardenMap* home_map(unsigned row) const {
    if (row>=home_maps.size() || !(home_map_mask() & (1u<<row))) return nullptr;
    return shared_->router->maps().at(std::string(home_maps[row])).get();
  }

  // A lobby preview does not migrate the owner. Commit a different selection
  // on Ready, using only the server-owned equipment, name and progression.
  // WorldRouter retires any old document's disconnected body and queued work.
  void start_selected(core::ConnectionId connection,unsigned row) {
    const auto* target=home_map(row);
    const auto previous=player();
    if (!target || !connection.valid() || (connection_.valid() &&
        (connection_!=connection || !previous || previous->alive)))
      throw std::logic_error("Not at the candidate home screen");
    if (target->map_id()==world().map().map_id()) return;
    const auto level=pending_resume_ ? pending_resume_->level : world().player_level(account_);
    const auto talents=pending_resume_ ? pending_resume_->talents : world().player_talents(account_);
    const auto* worn=pending_resume_ ? &pending_resume_->loadout : world().loadout(account_);
    const auto gear=worn ? std::optional{*worn} : std::nullopt;
    const auto name=pending_resume_ ? pending_resume_->name : entry_name_;
    if (!shared_->router->select_start_map(account_,target->map_id()))
      throw std::runtime_error("Unavailable candidate home map");
    world().enqueue_name(account_,name);
    world().enqueue_level(account_,level);
    world().enqueue_talents(account_,talents);
    if (gear) world().enqueue_loadout(account_,*gear);
    pending_resume_.reset();
    next_spawn_=world::JoinSpawn::respawn;
  }

  bool queue_scheduled_fresh_ready(core::ConnectionId connection) {
    if (!connection.valid() || connection_.valid() || pending_resume_ ||
        next_spawn_!=world::JoinSpawn::regular || &world()!=&shared_->primary ||
        world().players().find_account(account_))
      return false;
    if (!shared_->fresh_ready.emplace(account_,connection).second) return false;
    connection_=connection;
    last_sequence_=0;
    return true;
  }
  [[nodiscard]] bool fresh_ready_waiting(core::ConnectionId connection) const {
    const auto item=shared_->fresh_ready.find(account_);
    return item!=shared_->fresh_ready.end() && item->second==connection;
  }
  void cancel_scheduled_fresh_ready(core::ConnectionId connection) {
    if (connection_!=connection || !fresh_ready_waiting(connection)) return;
    shared_->fresh_ready.erase(account_);
    connection_={};
  }

  world::WorldEntityView join(core::ConnectionId connection) {
    if (!connection.valid() || connection_.valid())
      throw std::invalid_argument("Fixture requires a fresh connection");
    if (pending_resume_) {
      auto saved=*pending_resume_;
      // Session handles are process-local. Let the real registry create a
      // new life and entity on this authoritative map.
      saved.account=account_;
      saved.connection=connection;
      saved.life=core::LifeId(1);
      if (saved.health==0) {
        if (!world().stage_saved_respawn(saved))
          throw std::runtime_error("Could not stage respawn for the saved death");
        tick();
      } else if (!world().accept_transfer(saved,saved.position,world::TransferArrival::saved_life)) {
        throw std::runtime_error("Could not restore candidate player into the saved location");
      }
      pending_resume_.reset();
    } else {
      world().enqueue_join(account_,connection,next_spawn_);
      // Ready in a new document cannot replay the previous death modal.
      // The join rebinds first; the same step validates the exact dead life
      // and applies ordinary checkpoint, gear and protection rules once.
      const auto* previous=world().players().find_account(account_);
      if (previous && !previous->controller.valid() && previous->phase==sim::PlayerPhase::dead)
        world().enqueue_respawn(connection,previous->life);
      next_spawn_=world::JoinSpawn::regular;
      tick();
    }
    const auto* current = world().players().find_connection(connection);
    if (!current || current->account != account_ || !current->life.valid())
      throw std::runtime_error("Authoritative Garden did not assign the test player");
    connection_ = connection;
    last_sequence_ = 0;
    return player().value();
  }

  void leave(core::ConnectionId connection) {
    if (connection != connection_ || !connection.valid()) return;
    world().enqueue_leave(connection, sim::LeaveKind::disconnected);
    tick();
    connection_ = {};
  }

  // An intentional quit ends this run; a dropped socket still uses leave().
  // Move only the account route and progression into its Garden lobby.
  // Ready, not the quit itself, creates a new protected flower.
  void quit(core::ConnectionId connection) {
    if (!connection.valid() || connection!=connection_)
      throw std::invalid_argument("Quit requires the active connection");
    acknowledge_destination();
    world().enqueue_leave(connection,sim::LeaveKind::voluntary);
    tick();
    connection_={};
    if (home_map(0)) start_selected(connection,0);
    next_spawn_=world::JoinSpawn::garden_respawn;
  }

  bool queue(core::ConnectionId connection, const sim::PlayerInput& input) {
    if (!connection.valid() || connection != connection_ || input.sequence <= last_sequence_ ||
        !input.finite()) return false;
    const auto* current = world().players().find_connection(connection);
    if (!current || !world().enqueue_input(connection, current->life, input)) return false;
    last_sequence_ = input.sequence;
    return true;
  }
  bool queue_respawn(core::ConnectionId connection,core::LifeId expected_life) {
    if (next_spawn_==world::JoinSpawn::respawn && connection==connection_) {
      world().enqueue_join(account_,connection,world::JoinSpawn::respawn);
      next_spawn_=world::JoinSpawn::regular;
      return true;
    }
    return connection==connection_ && app::candidate::cf6185d2::queue_bound_respawn(
        world(),account_,connection,expected_life);
  }

  bool accept(core::ConnectionId connection, const sim::PlayerInput& input) {
    if (!queue(connection,input)) return false;
    tick();
    return true;
  }

  [[nodiscard]] std::optional<world::WorldEntityView> player() const {
    const auto* current = world().players().find_account(account_);
    if (!current || !current->body.valid()) return std::nullopt;
    return world().view(current->body);
  }
  void tick(bool scheduled=false) {
    if (shared_->router) {
      if (scheduled) {
        auto& pending=shared_->fresh_ready;
        for (auto it=pending.begin();it!=pending.end();) {
          try {
            shared_->primary.enqueue_join(it->first,it->second);
          } catch (const std::invalid_argument&) {
            // Both IDs were validated on admission. The world's own
            // bounded join queue is full: preserve the remaining tickets.
            break;
          }
          it=pending.erase(it);
        }
      }
      shared_->router->step(.05,true);
      if (shared_->timed_super)
        shared_->timed_super->poll(app::candidate::TimedSuper::Clock::now(),shared_->router->worlds());
    } else shared_->primary.step(.05);
  }
  [[nodiscard]] world::WorldInstance& world() {
    return shared_->router ? *shared_->router->world_for(account_) : shared_->primary;
  }
  [[nodiscard]] const world::WorldInstance& world() const {
    return shared_->router ? std::as_const(*shared_->router->world_for(account_)) : shared_->primary;
  }
  void prepare_persistent_name(std::string name) {
    if (connection_.valid()) throw std::logic_error("Preview player is already bound");
    entry_name_=name;
    if (pending_resume_) pending_resume_->name=name;
    else world().enqueue_name(account_,std::move(name));
  }
  [[nodiscard]] const core::TalentSet& profile_talents() const {
    return pending_resume_ ? pending_resume_->talents : world().player_talents(account_);
  }
  [[nodiscard]] std::uint32_t profile_level() const {
    return pending_resume_ ? pending_resume_->level : world().player_level(account_);
  }
  void detach_for_bulk_resume() {
    if (connection_.valid()) throw std::logic_error("Cannot replace a bound player");
    acknowledge_destination();
    if (player()) world().expire_account(account_);
  }
  void prepare_persistent_resume(const std::string& map_id,std::string_view map_hash,
                                 const world::TransferPlayer& saved) {
    if (connection_.valid() || player()) throw std::logic_error("Preview player is already present");
    const auto matches=[&](const world::WorldInstance& target) {
      if (target.map().map_id()!=map_id || target.map().resume_hash()!=map_hash ||
          (saved.health!=0 && !target.can_receive_transfer(account_,saved.position))) return false;
      for (const auto& item:saved.loadout) {
        if (item.kind==world::Petal::none) continue;
        const auto* definition=target.catalog()->find_petal(item.kind);
        if (!definition || !definition->rarities[item.rarity]) return false;
      }
      return true;
    };
    // Failed proof must not commit or reassign world ownership.
    if (shared_->router ? !shared_->router->restore_checked(account_,map_id,matches) : !matches(world()))
      throw std::invalid_argument("Saved candidate resource, location or loadout no longer matches");
    entry_name_=saved.name;
    pending_resume_=saved;
  }
  [[nodiscard]] std::optional<world::TransferPlayer> persistent_snapshot() const {
    return world().transfer_snapshot(account_);
  }

  [[nodiscard]] std::optional<world::TransferPlayer> death_snapshot() const {
    return world().death_snapshot(account_);
  }

  void acknowledge_destination() {
    if (shared_->router) shared_->router->confirm_projection(account_,world());
  }

 private:
  std::shared_ptr<SharedWorld> shared_;
  const core::AccountId account_;
  core::ConnectionId connection_;
  std::uint32_t last_sequence_{};
  std::optional<world::TransferPlayer> pending_resume_;
  std::string entry_name_{"CfGarden"};
  world::JoinSpawn next_spawn_{world::JoinSpawn::regular};
};

}  // namespace florr::candidate_test
