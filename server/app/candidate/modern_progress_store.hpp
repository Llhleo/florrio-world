#pragma once

#include "app/candidate/cf6185d2_progress.hpp"
#include "core/bytes.hpp"

#include <sqlite3.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

namespace florr::app::candidate::modern_progress {

// A local storage format, not the 35adb4f wire layout. Leave the old wire's
// rank stride and gallery encoding entirely intact.
struct Progress {
  static constexpr std::size_t inventory_size = 1210;
  static constexpr std::size_t gallery_species = 87;
  static constexpr std::size_t gallery_ranks = 8;
  static constexpr std::size_t bytes = (inventory_size + gallery_species * gallery_ranks) * 4;
  static constexpr std::size_t cf_bytes = 7520;
  static constexpr std::size_t crystal_ranks = 9;
  std::array<std::uint32_t, inventory_size> inventory{};
  std::array<std::uint32_t, gallery_species * gallery_ranks> mob_defeats{};

  static Progress from_cf(const PreviewProgress& legacy) {
    Progress result;
    std::copy(legacy.inventory.begin(), legacy.inventory.end(), result.inventory.begin());
    std::copy(legacy.mob_defeats.begin(), legacy.mob_defeats.end(), result.mob_defeats.begin());
    return result;
  }

  // A bounded projection for inspection/tests, not a lossless downgrade.
  [[nodiscard]] PreviewProgress cf_projection() const {
    PreviewProgress result;
    std::copy_n(inventory.begin(), result.inventory.size(), result.inventory.begin());
    std::copy_n(mob_defeats.begin(), result.mob_defeats.size(), result.mob_defeats.begin());
    return result;
  }

  std::uint32_t& crystal(std::size_t rank) {
    if (rank >= crystal_ranks) throw std::out_of_range("Unsupported Crystal Shard rank");
    return inventory[1200 + rank];
  }

  std::uint32_t& scarab(std::size_t species, std::size_t rank) {
    if (species < 85 || species > 86 || rank >= gallery_ranks)
      throw std::out_of_range("Unsupported Scarab species or Gallery rank");
    return mob_defeats[species * gallery_ranks + rank];
  }

  bool operator==(const Progress&) const = default;
};

// No gateway includes this API. Use only on a stopped candidate save or an
// existing verified snapshot, with a fresh destination under a private parent.
enum class OptIn { isolated_candidate_copy };

// Server-side payload, never a client request. The copied trial accepts only
// a selected individual world-drop key, not a merged stack or a guessed roll.
struct SelectedCrystalDrop {
  std::string_view key;
  unsigned item, rank;
  std::uint64_t count;
};

class Store {
 public:
  static constexpr std::string_view filename = "m28-modern-preview.sqlite3";
  static constexpr std::string_view cf_filename = "cf6185d2-preview.sqlite3";

  explicit Store(OptIn, const std::filesystem::path& directory)
      : db_(open_private(directory, filename, current_version, SQLITE_OPEN_READWRITE)) {}

  // Clone first; then initialize all v2 metadata/rows in one transaction.
  // No fallback to writing source, even if only the destination fails.
  static void migrate_copy(OptIn mode, const std::filesystem::path& source,
                           const std::filesystem::path& destination) {
    namespace fs = std::filesystem;
    auto original = open_private(source, cf_filename, cf_version, SQLITE_OPEN_READONLY);
    if (sqlite3_db_readonly(original.get(), "main") != 1)
      throw std::runtime_error("Original candidate save must be read-only");
    exec(original, "PRAGMA query_only=ON; BEGIN");
    // Read the signature inside the snapshot as well as before opening.
    verify_id(original, cf_version);
    const auto old = read_cf(original);
    const auto modern = old ? std::optional(Progress::from_cf(*old)) : std::nullopt;
    ensure_private_directory(destination.parent_path());
    if (!fs::create_directory(destination))
      throw std::runtime_error("Modern candidate destination must not exist");
    const auto target_file = destination / filename;
    try {
      fs::permissions(destination, fs::perms::owner_all, fs::perm_options::replace);
      auto target = open_database(target_file, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE);
      fs::permissions(target_file, fs::perms::owner_read | fs::perms::owner_write,
                      fs::perm_options::replace);
      copy_database(original, target);
      verify_id(target, cf_version);
      exec(target, "PRAGMA foreign_keys=ON; PRAGMA synchronous=FULL; BEGIN IMMEDIATE");
      try {
        // Preserve the embedded v1 data exactly. New rows are separate and
        // inaccessible to the previous reader, which rejects both name and version.
        exec(target, "CREATE TABLE m28_modern_progress("
                     "slot INTEGER PRIMARY KEY CHECK(slot=1) REFERENCES cf_preview_guest(slot),"
                     "counts BLOB NOT NULL CHECK(typeof(counts)='blob' AND length(counts)=7624));");
        static_assert(Progress::bytes == 7624);
        if (modern) persist(target, *modern);
        exec(target, "PRAGMA user_version=2");
        exec(target, "COMMIT");
      } catch (...) {
        sqlite3_exec(target.get(), "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
      }
      // Validate a real independent reopen before reporting a successful copy.
      target.reset();
      Store reopened(mode, destination);
      if (reopened.read() != modern)
        throw std::runtime_error("Modern candidate copy verification failed");
    } catch (...) {
      // Only newly-created standalone paths may be removed here. Never
      // recursively delete or touch any file under the source save.
      std::error_code ignored;
      fs::remove(target_file, ignored);
      fs::remove(target_file.string() + "-journal", ignored);
      fs::remove(destination, ignored);
      throw;
    }
  }

  // nullopt is intentionally different from zero progress: v1 starter/actor
  // import must still run at the eventual native account bootstrap boundary.
  [[nodiscard]] std::optional<Progress> read() const {
    auto row = statement(db_, "SELECT counts FROM m28_modern_progress WHERE slot=1");
    if (const auto rc = sqlite3_step(row.get()); rc != SQLITE_ROW) {
      if (rc == SQLITE_DONE) return std::nullopt;
      throw std::runtime_error("Could not read modern candidate progress");
    }
    auto input = bounded_blob(row, Progress::bytes);
    Progress result;
    read_items(input, result.inventory);
    for (auto& count : result.mob_defeats) count = input.u32();
    if (result.inventory.back() != 0) throw std::runtime_error("Unsupported Unique Crystal Shard");
    check_done(row);
    return result;
  }

  // Explicit offline rehearsal write, not callable over either wire.
  void write(const Progress& value) { persist(db_, value); }

  // Isolated copied-save trial only. The caller supplies an authoritative,
  // durable trial encounter ID, never a guest-provided reward or stack size.
  // True = applied, false = same event had already been applied.
  bool record_scarab_defeat(std::int64_t event, unsigned species, unsigned gallery_rank) {
    if ((species != 85 && species != 86) || gallery_rank >= Progress::gallery_ranks)
      throw std::invalid_argument("Unsupported trial Scarab species or Gallery rank");
    return trial_transaction(event, [&] {
      if (const auto old = trial_receipt(event)) {
        if (old->species != static_cast<int>(species) || old->gallery_rank != static_cast<int>(gallery_rank))
          throw std::invalid_argument("Conflicting trial encounter ID");
        return false;
      }
      // Do not evict old receipts: replaying one could regrant inventory.
      if (scalar(db_, "SELECT count(*) FROM m28_scarab_trial") >= 4096)
        throw std::runtime_error("Copied-profile trial journal full");
      auto progress = read();
      if (!progress) throw std::runtime_error("Trial requires initialized copied progress");
      auto& defeated = progress->scarab(species, gallery_rank);
      if (defeated == std::numeric_limits<std::uint32_t>::max()) throw std::overflow_error("Gallery full");
      ++defeated;
      persist(db_, *progress);
      auto add = statement(db_, "INSERT INTO m28_scarab_trial(id,species,gallery_rank) VALUES(?1,?2,?3)");
      bind_number(add, 1, event);
      bind_number(add, 2, species);
      bind_number(add, 3, gallery_rank);
      check_done(add);
      return true;
    });
  }

  // An explicitly selected eligible trial outcome, separate from defeat.
  // No drop probability, rank roll, world location or ownership is inferred.
  bool stage_crystal_drop(std::int64_t event, unsigned shard_rank) {
    return stage(event, shard_rank, nullptr);
  }

  bool collect_crystal_drop(std::int64_t event) {
    return collect(event, nullptr);
  }

  // Called only after an authority has linked an individual selected drop to
  // its encounter. These checks do not establish the link or select a reward.
  bool stage_selected_crystal_drop(std::int64_t event, const SelectedCrystalDrop& item) {
    validate_selected(item);
    return stage(event, item.rank, &item);
  }

  // Exact replays return false, meaning the same pickup was already committed.
  // An authority may remove the drop on either result, but not on exception.
  bool collect_selected_crystal_drop(std::int64_t event, const SelectedCrystalDrop& item) {
    validate_selected(item);
    return collect(event, &item);
  }

 private:
  static constexpr int app_id = 1128679504; // Candidate-only 'CFHP'.
  static constexpr int cf_version = 1;
  static constexpr int current_version = 2;
  static constexpr std::uintmax_t max_bytes = 16 * 1024 * 1024;
  using Database = std::unique_ptr<sqlite3, decltype(&sqlite3_close)>;
  using Statement = std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>;
  Database db_;

  struct TrialReceipt {
    int species, gallery_rank;
    std::optional<int> shard_rank;
    bool collected;
  };

  struct WorldBinding {
    std::string key;
    unsigned count;
  };

  static unsigned catalog_count(int species) { return species == 85 ? 1U : 10U; }

  static void validate_selected(const SelectedCrystalDrop& item) {
    if (item.item != 120 || item.rank >= Progress::crystal_ranks || item.key.empty() ||
        item.key.size() > 256 || !std::ranges::all_of(item.key, [](unsigned char c) { return c >= 33 && c <= 126; }))
      throw std::invalid_argument("Invalid selected Crystal pickup evidence");
  }

  auto binding(std::int64_t event) const -> std::optional<WorldBinding> {
    auto row = statement(db_, "SELECT world_key,quantity FROM m28_crystal_world_binding WHERE encounter=?1");
    bind_number(row, 1, event);
    const auto status = sqlite3_step(row.get());
    if (status == SQLITE_DONE) return {};
    if (status != SQLITE_ROW || sqlite3_column_type(row.get(), 0) != SQLITE_TEXT ||
        sqlite3_column_type(row.get(), 1) != SQLITE_INTEGER)
      throw std::runtime_error("Unreadable copied-world pickup binding");
    const auto* key = sqlite3_column_text(row.get(), 0);
    const auto length = sqlite3_column_bytes(row.get(), 0);
    const auto count = sqlite3_column_int(row.get(), 1);
    if (!key || length < 1 || length > 256 || (count != 1 && count != 10))
      throw std::runtime_error("Invalid copied-world pickup binding");
    WorldBinding result{std::string(reinterpret_cast<const char*>(key), static_cast<std::size_t>(length)),
                        static_cast<unsigned>(count)};
    check_done(row);
    return result;
  }

  static void expect_binding(const std::optional<WorldBinding>& linked, const SelectedCrystalDrop* item) {
    if (linked.has_value() != (item != nullptr) ||
        (item && (linked->key != item->key || linked->count != item->count)))
      throw std::invalid_argument("World pickup does not match the selected receipt");
  }

  bool stage(std::int64_t event, unsigned shard_rank, const SelectedCrystalDrop* item) {
    if (shard_rank >= Progress::crystal_ranks) throw std::invalid_argument("Unsupported trial Crystal rank");
    return trial_transaction(event, [&] {
      const auto row = trial_receipt(event);
      if (!row) throw std::invalid_argument("Unknown trial encounter");
      if (row->shard_rank) {
        expect_binding(binding(event), item);
        if (*row->shard_rank != static_cast<int>(shard_rank)) throw std::invalid_argument("Conflicting trial drop");
        return false;
      }
      if (item && item->count != catalog_count(row->species))
        throw std::invalid_argument("Selected stack does not match the rehearsed catalog case");
      auto update = statement(db_, "UPDATE m28_scarab_trial SET shard_rank=?2 WHERE id=?1");
      bind_number(update, 1, event);
      bind_number(update, 2, shard_rank);
      check_done(update);
      if (item) {
        auto insert = statement(db_, "INSERT INTO m28_crystal_world_binding(encounter,world_key,quantity) VALUES(?1,?2,?3)");
        bind_number(insert, 1, event);
        if (sqlite3_bind_text(insert.get(), 2, item->key.data(), static_cast<int>(item->key.size()),
                              SQLITE_TRANSIENT) != SQLITE_OK)
          throw std::runtime_error("Cannot bind selected world drop key");
        bind_number(insert, 3, static_cast<std::int64_t>(item->count));
        check_done(insert);
      }
      return true;
    });
  }

  bool collect(std::int64_t event, const SelectedCrystalDrop* item) {
    return trial_transaction(event, [&] {
      const auto row = trial_receipt(event);
      if (!row || !row->shard_rank) throw std::invalid_argument("No selected trial drop");
      const auto linked = binding(event);
      expect_binding(linked, item);
      if (item && item->rank != static_cast<unsigned>(*row->shard_rank))
        throw std::invalid_argument("World pickup rank does not match the selected receipt");
      if (row->collected) return false;
      auto progress = read();
      if (!progress) throw std::runtime_error("Trial requires initialized copied progress");
      auto& owned = progress->crystal(static_cast<unsigned>(*row->shard_rank));
      const unsigned amount = linked ? linked->count : catalog_count(row->species);
      if (owned > PreviewProgress::max_owned - amount) throw std::overflow_error("Crystal stack exceeds inventory cap");
      owned += amount;
      persist(db_, *progress);
      auto update = statement(db_, "UPDATE m28_scarab_trial SET collected=1 WHERE id=?1");
      bind_number(update, 1, event);
      check_done(update);
      return true;
    });
  }

  static void bind_number(const Statement& stmt, int field, std::int64_t n) {
    if (sqlite3_bind_int64(stmt.get(), field, n) != SQLITE_OK)
      throw std::runtime_error("Cannot bind copied-profile trial event");
  }

  std::optional<TrialReceipt> trial_receipt(std::int64_t event) const {
    auto row = statement(db_, "SELECT species,gallery_rank,shard_rank,collected FROM m28_scarab_trial WHERE id=?1");
    bind_number(row, 1, event);
    const int rc = sqlite3_step(row.get());
    if (rc == SQLITE_DONE) return {};
    if (rc != SQLITE_ROW) throw std::runtime_error("Cannot read copied-profile trial receipt");
    TrialReceipt result{sqlite3_column_int(row.get(), 0), sqlite3_column_int(row.get(), 1),
                        std::nullopt, sqlite3_column_int(row.get(), 3) != 0};
    if (sqlite3_column_type(row.get(), 2) != SQLITE_NULL) result.shard_rank = sqlite3_column_int(row.get(), 2);
    if ((result.species != 85 && result.species != 86) || result.gallery_rank < 0 ||
        result.gallery_rank >= static_cast<int>(Progress::gallery_ranks) ||
        (result.shard_rank && (*result.shard_rank < 0 || *result.shard_rank >= static_cast<int>(Progress::crystal_ranks))) ||
        (result.collected && !result.shard_rank)) throw std::runtime_error("Invalid copied-profile trial receipt");
    check_done(row);
    return result;
  }

  template <class Action>
  bool trial_transaction(std::int64_t event, Action action) {
    if (event <= 0) throw std::invalid_argument("Invalid trial encounter ID");
    exec(db_, "BEGIN IMMEDIATE");
    try {
      // Additive table, created only on an explicit trial operation. Older
      // V2 copies do not need re-import; unopened V1/production are untouched.
      exec(db_, "CREATE TABLE IF NOT EXISTS m28_scarab_trial("
                "id INTEGER PRIMARY KEY CHECK(id>0),"
                "slot INTEGER NOT NULL DEFAULT 1 CHECK(slot=1) REFERENCES m28_modern_progress(slot) ON DELETE CASCADE,"
                "species INTEGER NOT NULL CHECK(species IN(85,86)),"
                "gallery_rank INTEGER NOT NULL CHECK(gallery_rank BETWEEN 0 AND 7),"
                "shard_rank INTEGER CHECK(shard_rank BETWEEN 0 AND 8),"
                "collected INTEGER NOT NULL DEFAULT 0 CHECK(collected IN(0,1) AND (collected=0 OR shard_rank IS NOT NULL))) STRICT");
      exec(db_, "CREATE TABLE IF NOT EXISTS m28_crystal_world_binding("
                "encounter INTEGER PRIMARY KEY REFERENCES m28_scarab_trial(id) ON DELETE CASCADE,"
                "world_key TEXT NOT NULL UNIQUE CHECK(length(world_key) BETWEEN 1 AND 256),"
                "quantity INTEGER NOT NULL CHECK(quantity IN(1,10))) STRICT");
      const bool changed = action();
      exec(db_, "COMMIT");
      return changed;
    } catch (...) {
      sqlite3_exec(db_.get(), "ROLLBACK", nullptr, nullptr, nullptr);
      throw;
    }
  }

  static void ensure_private_directory(const std::filesystem::path& path) {
    namespace fs = std::filesystem;
    const auto status = fs::symlink_status(path);
    if (!fs::is_directory(status) ||
        (status.permissions() & (fs::perms::group_all | fs::perms::others_all)) != fs::perms::none)
      throw std::runtime_error("Expected a private non-symlink candidate directory");
  }

  static Database open_private(const std::filesystem::path& directory, std::string_view name,
                               int version, int flags) {
    namespace fs = std::filesystem;
    ensure_private_directory(directory);
    for (const auto& file : fs::directory_iterator(directory)) {
      if (file.path().filename() != name)
        throw std::runtime_error("Candidate save copy requires a quiescent, standalone directory");
    }
    const auto path = directory / name;
    const auto status = fs::symlink_status(path);
    if (!fs::is_regular_file(status) || fs::hard_link_count(path) != 1 ||
        (status.permissions() & (fs::perms::group_all | fs::perms::others_all)) != fs::perms::none ||
        fs::file_size(path) > max_bytes)
      throw std::runtime_error("Unsafe candidate progress file");
    // Reject unrelated formats before SQLite can process a hot journal.
    std::array<unsigned char, 100> header{};
    std::ifstream file(path, std::ios::binary);
    if (!file.read(reinterpret_cast<char*>(header.data()), header.size()))
      throw std::runtime_error("Incomplete candidate progress header");
    const auto be32 = [&](std::size_t i) {
      return (std::uint32_t(header[i]) << 24) | (std::uint32_t(header[i + 1]) << 16) |
             (std::uint32_t(header[i + 2]) << 8) | std::uint32_t(header[i + 3]);
    };
    if (std::string_view(reinterpret_cast<const char*>(header.data()), 16) !=
          std::string_view("SQLite format 3", 16) ||
        header[18] != 1 || header[19] != 1 || be32(60) != static_cast<unsigned>(version) ||
        be32(68) != static_cast<unsigned>(app_id))
      throw std::runtime_error("Invalid candidate progress identity");
    auto db = open_database(path, flags);
    verify_id(db, version);
    return db;
  }

  static Database open_database(const std::filesystem::path& path, int flags) {
    sqlite3* raw = nullptr;
    const auto result = sqlite3_open_v2(path.string().c_str(), &raw, flags | SQLITE_OPEN_NOFOLLOW, nullptr);
    Database db(raw, sqlite3_close);
    if (result != SQLITE_OK || sqlite3_busy_timeout(db.get(), 250) != SQLITE_OK ||
        sqlite3_db_config(db.get(), SQLITE_DBCONFIG_DEFENSIVE, 1, nullptr) != SQLITE_OK)
      throw std::runtime_error("Could not open isolated candidate progress");
    sqlite3_limit(db.get(), SQLITE_LIMIT_LENGTH, 65536);
    exec(db, "PRAGMA trusted_schema=OFF; PRAGMA foreign_keys=ON");
    return db;
  }

  static void exec(const Database& db, const char* sql) {
    if (sqlite3_exec(db.get(), sql, nullptr, nullptr, nullptr) != SQLITE_OK)
      throw std::runtime_error("Candidate progress SQL failed");
  }

  static Statement statement(const Database& db, const char* sql) {
    sqlite3_stmt* raw = nullptr;
    const auto code = sqlite3_prepare_v2(db.get(), sql, -1, &raw, nullptr);
    Statement result(raw, sqlite3_finalize);
    if (code != SQLITE_OK) throw std::runtime_error("Candidate progress statement failed");
    return result;
  }

  static void check_done(const Statement& row) {
    if (sqlite3_step(row.get()) != SQLITE_DONE)
      throw std::runtime_error("Candidate progress was not unique or could not be saved");
  }

  static int scalar(const Database& db, const char* sql) {
    const auto row = statement(db, sql);
    if (sqlite3_step(row.get()) != SQLITE_ROW || sqlite3_column_type(row.get(), 0) != SQLITE_INTEGER)
      throw std::runtime_error("Invalid candidate progress pragma");
    const auto value = sqlite3_column_int(row.get(), 0);
    check_done(row);
    return value;
  }

  static void verify_id(const Database& db, int version) {
    if (scalar(db, "PRAGMA application_id") != app_id || scalar(db, "PRAGMA user_version") != version)
      throw std::runtime_error("Incompatible candidate progress schema");
    const auto pages = scalar(db, "PRAGMA page_count"), page_size = scalar(db, "PRAGMA page_size");
    if (pages < 1 || page_size < 512 ||
        static_cast<std::uintmax_t>(pages) * static_cast<std::uintmax_t>(page_size) > max_bytes)
      throw std::runtime_error("Candidate progress source too large");
  }

  static core::ByteReader bounded_blob(const Statement& row, std::size_t size) {
    if (sqlite3_column_type(row.get(), 0) != SQLITE_BLOB ||
        sqlite3_column_bytes(row.get(), 0) != static_cast<int>(size))
      throw std::runtime_error("Candidate progress length mismatch");
    const auto* data = static_cast<const std::uint8_t*>(sqlite3_column_blob(row.get(), 0));
    if (!data) throw std::runtime_error("Candidate progress is missing");
    return core::ByteReader(std::span<const std::uint8_t>(data, size));
  }

  static void read_items(core::ByteReader& input, auto& inventory) {
    for (auto& count : inventory) {
      count = input.u32();
      if (count > PreviewProgress::max_owned)
        throw std::runtime_error("Out-of-range candidate inventory count");
    }
  }

  static std::optional<PreviewProgress> read_cf(const Database& db) {
    // Actual v1 originals may have never created the newer additive table.
    if (!scalar(db, "SELECT count(*) FROM sqlite_schema WHERE type='table' AND name='cf_preview_guest'"))
      throw std::runtime_error("Candidate source lacks guest schema");
    if (!scalar(db, "SELECT count(*) FROM sqlite_schema WHERE type='table' AND name='cf_preview_progress'"))
      return std::nullopt;
    const auto row = statement(db, "SELECT counts FROM cf_preview_progress WHERE slot=1");
    if (const auto rc = sqlite3_step(row.get()); rc != SQLITE_ROW) {
      if (rc == SQLITE_DONE) return std::nullopt;
      throw std::runtime_error("Invalid cf candidate progress row");
    }
    if (scalar(db, "SELECT count(*) FROM cf_preview_guest WHERE slot=1") != 1)
      throw std::runtime_error("Candidate progress has no guest");
    auto input = bounded_blob(row, Progress::cf_bytes);
    PreviewProgress result;
    static_assert((result.inventory.size() + result.mob_defeats.size()) * 4 == Progress::cf_bytes);
    read_items(input, result.inventory);
    for (auto& count : result.mob_defeats) count = input.u32();
    check_done(row);
    return result;
  }

  static void persist(const Database& db, const Progress& value) {
    if (value.inventory.back() != 0) throw std::invalid_argument("Unsupported Unique Crystal Shard");
    core::ByteWriter out;
    for (const auto count : value.inventory) {
      if (count > PreviewProgress::max_owned)
        throw std::invalid_argument("Out-of-range candidate inventory count");
      out.u32(count);
    }
    for (const auto count : value.mob_defeats) out.u32(count);
    const auto bytes = out.take();
    auto row = statement(db, "INSERT INTO m28_modern_progress(slot,counts) "
        "SELECT slot,?1 FROM cf_preview_guest WHERE slot=1 "
        "ON CONFLICT(slot) DO UPDATE SET counts=excluded.counts");
    if (sqlite3_bind_blob(row.get(), 1, bytes.data(), static_cast<int>(bytes.size()), SQLITE_TRANSIENT) != SQLITE_OK)
      throw std::runtime_error("Could not bind modern candidate progress");
    check_done(row);
    if (sqlite3_changes(db.get()) != 1)
      throw std::runtime_error("Modern progress has no copied candidate guest");
  }

  static void copy_database(const Database& original, const Database& target) {
    auto* raw = sqlite3_backup_init(target.get(), "main", original.get(), "main");
    if (!raw) throw std::runtime_error("Could not create candidate backup");
    // The marked database was size-checked inside the read transaction.
    // A BUSY/LOCKED source fails closed instead of waiting against a live save.
    const auto status = sqlite3_backup_step(raw, -1);
    const auto finished = sqlite3_backup_finish(raw);
    if (status != SQLITE_DONE || finished != SQLITE_OK)
      throw std::runtime_error("Could not copy quiescent candidate save");
  }
};

}  // namespace florr::app::candidate::modern_progress
