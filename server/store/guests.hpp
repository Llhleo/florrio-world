#pragma once

#include <sqlite3.h>

#include "core/talents.hpp"
#include "core/player_options.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace florr::store {

// Stored in equipment/1 operation fingerprints; independent of client wire IDs.
namespace equipment_operation {
inline constexpr std::uint32_t swap = 2;
inline constexpr std::uint32_t select_loadout = 10;
inline constexpr std::uint32_t equip_from_inventory = 12;
inline constexpr std::uint32_t assign_secondary = 14;
inline constexpr std::uint32_t unequip_to_inventory = 23;
}  // namespace equipment_operation

struct Guest {
  std::string token;
  bool restored;
};

struct AccountResult {
  bool success{};
  std::string token, name, error;
};

struct Passkey {
  std::string credential_id, account, public_key, user_handle;
  std::int32_t algorithm{};
  std::uint32_t sign_count{};
};
struct WorldProgress {
  std::string map_id, checkpoint_map, checkpoint_id;
  int tier{};
  std::uint64_t last_touched{}, death_count{};
  bool eligible{true};
};

struct InventoryEntry {
  std::uint32_t type{};
  int rarity{};
  std::int64_t count{};
};

struct AdminRosterCounts {
  std::int64_t total{}, unlocked{};
};

struct AdminPlayer {
  std::int64_t id{};
  std::string name;
};

struct MobDefeatCount {
  std::uint32_t type{};
  std::uint8_t rarity{};
  std::uint32_t count{};
};

struct EquipmentEntry {
  std::uint32_t slot{};
  std::uint32_t type{};
  int rarity{};
  bool operator==(const EquipmentEntry&) const = default;
};

struct SavedLoadout {
  std::uint32_t index{};
  std::vector<EquipmentEntry> equipment;
  float zoom{1};
  bool operator==(const SavedLoadout&) const = default;
};

struct PlayerSettings {
  std::vector<SavedLoadout> loadouts;
  bool auto_save{true};
  std::optional<std::uint32_t> selected_loadout;
  core::PlayerOptions options;
};

struct EconomyResult {
  bool committed{}, replayed{}, success{};
  std::uint64_t version{};
  std::uint32_t produced{}, consumed{};
  std::string error;
};

struct CraftRoll {
  double value{};
  std::uint32_t failure_loss{};
};

struct PickupResult {
  bool committed{};
  bool replayed{};
  std::uint64_t version{};
  std::int64_t count{};
  std::string error;
};

struct PickupOutbox {
  std::string key;
  std::uint32_t type{};
  int rarity{};
  std::int64_t count{};
  std::uint64_t version{};
};

struct NameResult {
  bool committed{};
  bool replayed{};
  std::uint64_t version{};
  std::string name;
  std::string error;
};

class Guests {
 public:
  explicit Guests(const std::filesystem::path& path);
  ~Guests();
  Guests(const Guests&) = delete;
  Guests& operator=(const Guests&) = delete;
  void enable_password_accounts();
  AccountResult register_account(const std::string& name, const std::string& password);
  [[nodiscard]] AccountResult account_token(const std::string& name, const std::string& password) const;
  Guest identify(const std::string& token);
  [[nodiscard]] bool has_passkey(const std::string& token) const;
  [[nodiscard]] std::optional<Passkey> passkey(const std::string& credential_id) const;
  bool add_passkey(const Passkey& credential);
  // Compare-and-swap serializes assertion counters across sockets/processes.
  bool advance_passkey_counter(const std::string& credential_id, std::uint32_t previous,
                               std::uint32_t next);
  // Inventory counts include equipped copies. The first admission grants the
  // starter once, including for accounts created before starter grants existed.
  bool ensure_starter(const std::string& token);
  [[nodiscard]] std::vector<EquipmentEntry> equipment(const std::string& token) const;
  // Counts include equipped copies; all mutations serialize with pickup transactions.
  EconomyResult change_equipment(const std::string& token, const std::string& key,
                                 std::uint32_t operation, const std::vector<EquipmentEntry>& items,
                                 std::optional<std::uint32_t> loadout_index = std::nullopt);
  [[nodiscard]] PlayerSettings settings(const std::string& token) const;
  // Settings merge the supplied saved slots without consuming or equipping items.
  // A saved descriptor can outlive ownership; applying it still validates inventory.
  EconomyResult save_settings(const std::string& token, const std::string& key,
                              const std::vector<SavedLoadout>& loadouts,
                              std::optional<bool> auto_save = std::nullopt,
                              const core::PlayerOptions& options = {});
  EconomyResult craft(const std::string& token, const std::string& key, std::uint32_t type,
                      int rarity, std::uint32_t selected, std::uint32_t observed_count,
                      const std::function<CraftRoll()>& next_roll);

  // `drop_key` is a server-generated persistent identity, shared by every
  // claimant. Never use a client request number or a wire handle here.
  PickupResult pickup(const std::string& token, const std::string& drop_key, std::uint32_t type,
                      int rarity, std::int64_t count = 1,
                      const std::string& rules_version = "w2-local-pickup/1");
  [[nodiscard]] std::vector<InventoryEntry> inventory(const std::string& token) const;
  [[nodiscard]] std::int64_t public_player_id(const std::string& token) const;
  [[nodiscard]] std::vector<AdminPlayer> admin_players(std::int64_t after, bool locked_only = false) const;
  [[nodiscard]] AdminRosterCounts admin_roster_counts() const;
  [[nodiscard]] std::optional<std::string> admin_player_token(std::int64_t id) const;
  EconomyResult admin_set_item(const std::string& token, const std::string& operation,
                               std::uint32_t type, int rarity, std::uint32_t count,
                               std::optional<std::uint32_t> slot);
  std::optional<std::size_t> admin_unlock_players(const std::vector<std::string>& players,
                                                  const std::vector<InventoryEntry>& items,
                                                  bool fill_talents = false);
  // Empty/unknown identity receives the global default. Only the account's
  // own guest token can look up the private full-unlock entitlement.
  [[nodiscard]] std::uint32_t talent_limit(const std::string& token = {}) const;
  [[nodiscard]] std::uint32_t base_drop_multiplier() const { return drop_multiplier_.load(); }
  bool set_base_drop_multiplier(std::uint32_t expected, std::uint32_t value);
  [[nodiscard]] unsigned high_zone_density_percent() const { return high_zone_density_.load(); }
  bool set_high_zone_density_percent(unsigned expected, unsigned value);
  bool set_talent_limit(std::uint32_t limit);
  void record_mob_defeat(const std::string& token, const std::string& key, std::uint32_t type,
                         std::uint8_t rarity, std::uint32_t experience);
  [[nodiscard]] std::vector<MobDefeatCount> mob_defeats(const std::string& token) const;
  [[nodiscard]] std::int64_t experience(const std::string& token) const;
  [[nodiscard]] core::TalentSet talents(const std::string& token) const;
  // An absent ID resets all talents. Individual refunds also remove dependants.
  // Uses the same durable request ledger as equipment and crafting.
  EconomyResult change_talents(const std::string& token, const std::string& key,
                              std::optional<std::uint32_t> talent, bool unlock = true);
  // The permanent nickname is empty until the original client's name dialog
  // commits once. A committed name is never replaced by a later request.
  [[nodiscard]] std::string name(const std::string& token) const;
  NameResult set_name(const std::string& token, const std::string& name);
  [[nodiscard]] std::uint64_t profile_version(const std::string& token) const;
  [[nodiscard]] std::uint64_t pickup_count() const;
  // Notifications are available only after the inventory and operation commit.
  [[nodiscard]] std::vector<PickupOutbox> pending_pickups(const std::string& token,
                                                          std::size_t limit = 128) const;
  void acknowledge_pickup(const std::string& token, const std::string& drop_key);
  [[nodiscard]] std::optional<WorldProgress> world_progress(const std::string& token) const;
  [[nodiscard]] std::vector<std::string> visited_maps(const std::string& token) const;
  void save_world_progress(const std::string& token, const WorldProgress& progress);

 private:
  std::atomic<std::uint32_t> drop_multiplier_{1};
  std::atomic<unsigned> high_zone_density_{};
  sqlite3* db_{};
  mutable std::mutex mutex_;
  bool ensure_starter_locked(const std::string& token);
};
}  // namespace florr::store
