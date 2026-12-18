#pragma once

#include "app/candidate/cf6185d2_local_catalog.hpp"
#include "app/candidate/cf6185d2_progress.hpp"
#include "app/candidate/cf6185d2_talents.hpp"
#include "core/bytes.hpp"
#include "core/hash.hpp"
#include "core/high_zone_density.hpp"
#include "core/level_stats.hpp"
#include "world/world_instance.hpp"
#include "wire/candidate/cf6185d2_settings.hpp"

#include <openssl/crypto.h>
#include <openssl/rand.h>
#include <sqlite3.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace florr::app::candidate {

// Opt-in loopback private state. No production host, legacy schema or token
// provider references this class. In particular, an unknown token fails closed.
class LocalPreviewSave {
 public:
  struct Actor {
    std::string map, map_hash;
    world::TransferPlayer player;
    [[nodiscard]] bool dead() const { return player.health==0; }
  };
  struct Admission {
    std::string token, display_name, public_id;
  };

  explicit LocalPreviewSave(const std::filesystem::path& directory) {
    namespace fs=std::filesystem;
    const auto state=fs::symlink_status(directory);
    if (!fs::is_directory(state) || (state.permissions() & (fs::perms::group_all | fs::perms::others_all)) != fs::perms::none)
      throw std::invalid_argument("Candidate save directory must be a private, non-symlink directory");
    for (const auto& entry:fs::directory_iterator(directory)) {
      const auto name=entry.path().filename().string();
      if (name!=database_filename && name!=std::string(database_filename)+"-journal")
        throw std::invalid_argument("Candidate save directory contains unrelated files");
      if (!private_file(entry.path(),entry.symlink_status()))
        throw std::invalid_argument("Candidate save directory contains an unsafe file");
    }
    const auto path=directory / database_filename;
    const auto file=fs::symlink_status(path);
    const bool creating=file.type()==fs::file_type::not_found;
    if (!creating && (!private_file(path,file) || !has_candidate_header(path)))
      throw std::invalid_argument("Candidate save is not a marked, private preview database");
    sqlite3* handle{};
    const int options=SQLITE_OPEN_READWRITE | SQLITE_OPEN_NOFOLLOW |
                      (creating ? SQLITE_OPEN_CREATE : 0);
    const auto open=sqlite3_open_v2(path.string().c_str(),&handle,options,nullptr);
    db_.reset(handle);
    if (open!=SQLITE_OK) throw std::runtime_error("Could not open candidate save");
    if (creating) fs::permissions(path,fs::perms::owner_read | fs::perms::owner_write,fs::perm_options::replace);
    check(sqlite3_busy_timeout(db_.get(),250));
    check(sqlite3_db_config(db_.get(),SQLITE_DBCONFIG_DEFENSIVE,1,nullptr));
    // Read-only classification occurs before any schema changes. The fixed
    // name isn't enough to classify a legacy or unrelated SQLite database.
    const auto app=pragma("PRAGMA application_id"), version=pragma("PRAGMA user_version");
    if (creating ? (app!=0 || version!=0) : (app!=application_id || version!=schema_version))
      throw std::runtime_error("Candidate save identity or schema mismatch");
    exec("PRAGMA trusted_schema=OFF; PRAGMA locking_mode=EXCLUSIVE; PRAGMA synchronous=FULL; BEGIN EXCLUSIVE");
    if (creating) {
      exec("CREATE TABLE cf_preview_guest("
           "slot INTEGER PRIMARY KEY CHECK(slot=1),"
           "digest TEXT NOT NULL CHECK(length(digest)=64),"
           "actor BLOB CHECK(actor IS NULL OR (typeof(actor)='blob' AND length(actor) BETWEEN 1 AND 2048)));"
           "PRAGMA application_id=1128679504; PRAGMA user_version=1");
    }
    // Additive, candidate-only upgrade. Existing v1 actor rows stay intact.
    exec("CREATE TABLE IF NOT EXISTS cf_preview_progress("
         "slot INTEGER PRIMARY KEY CHECK(slot=1) REFERENCES cf_preview_guest(slot),"
         "counts BLOB NOT NULL CHECK(typeof(counts)='blob' AND length(counts)=7520))");
    // Additive only: v1 actor/progress bytes, the digest and the public
    // account id never contain the display name. A rollback ignores this row.
    exec("CREATE TABLE IF NOT EXISTS cf_preview_name("
         "slot INTEGER PRIMARY KEY CHECK(slot=1) REFERENCES cf_preview_guest(slot),"
         "nickname TEXT NOT NULL CHECK(typeof(nickname)='text' AND length(nickname) BETWEEN 3 AND 13))");
    exec("CREATE TABLE IF NOT EXISTS cf_preview_owner_unlock("
         "slot INTEGER PRIMARY KEY CHECK(slot=1) REFERENCES cf_preview_guest(slot),"
         "digest TEXT NOT NULL CHECK(typeof(digest)='text' AND length(digest)=64))");
    // Keep the v1 living blob valid for rollback. A death is committed before
    // projection, and any subsequent living write (including from older
    // binaries) atomically clears the separate pending respawn.
    exec("CREATE TABLE IF NOT EXISTS cf_preview_death("
         "slot INTEGER PRIMARY KEY CHECK(slot=1) REFERENCES cf_preview_guest(slot),"
         "actor BLOB NOT NULL CHECK(typeof(actor)='blob' AND length(actor) BETWEEN 1 AND 2048));"
         "CREATE TRIGGER IF NOT EXISTS cf_preview_life_committed "
         "AFTER UPDATE OF actor ON cf_preview_guest "
         "BEGIN DELETE FROM cf_preview_death WHERE slot=NEW.slot; END");
    exec("CREATE TABLE IF NOT EXISTS cf_preview_settings("
         "slot INTEGER PRIMARY KEY CHECK(slot=1) REFERENCES cf_preview_guest(slot),"
         "present INTEGER NOT NULL CHECK(typeof(present)='integer' AND present BETWEEN 0 AND 67108863),"
         "enabled INTEGER NOT NULL CHECK(typeof(enabled)='integer' AND enabled BETWEEN 0 AND 67108863))");
    // This additive row is ignored by older preview binaries. The actor's
    // current talent bits continue to use the original durable actor format.
    exec("CREATE TABLE IF NOT EXISTS cf_preview_talent_presets("
         "slot INTEGER PRIMARY KEY CHECK(slot=1) REFERENCES cf_preview_guest(slot),"
         "digest TEXT NOT NULL CHECK(typeof(digest)='text' AND length(digest)=64),"
         "active INTEGER NOT NULL CHECK(typeof(active)='integer' AND active BETWEEN 0 AND 4),"
         "saved BLOB NOT NULL CHECK(typeof(saved)='blob' AND length(saved)=71))");
    exec("CREATE TABLE IF NOT EXISTS cf_preview_equipment_presets("
         "slot INTEGER PRIMARY KEY CHECK(slot=1) REFERENCES cf_preview_guest(slot),"
         "digest TEXT NOT NULL CHECK(typeof(digest)='text' AND length(digest)=64),"
         "saved BLOB NOT NULL CHECK(typeof(saved)='blob' AND length(saved) BETWEEN 1 AND 921),"
         "active INTEGER CHECK(active IS NULL OR (typeof(active)='integer' AND active BETWEEN 0 AND 19)))");
    read_existing();
    exec("COMMIT");  // Exclusive mode retains SQLite's lock until close.
  }

  [[nodiscard]] Admission authorize(std::string_view requested_token, std::string_view allocated_token={}) {
    if (requested_token.empty()) {
      if (!digest_.empty()) throw std::invalid_argument("Candidate guest identity required");
      const auto token=allocated_token.empty() ? make_token() : std::string(allocated_token);
      if (!valid_guest_token(token)) throw std::invalid_argument("Invalid allocated candidate identity");
      const auto digest=core::sha256_hex(token);
      auto row=statement("INSERT INTO cf_preview_guest(slot,digest) VALUES(1,?1)");
      check(sqlite3_bind_text(row.get(),1,digest.data(),static_cast<int>(digest.size()),SQLITE_TRANSIENT));
      done(row);
      digest_=digest;
      authorized_=true;
      return profile(token);
    }
    if (!matches_token(requested_token))
      throw std::invalid_argument("Invalid candidate guest identity");
    authorized_=true;
    return profile(requested_token);
  }

  [[nodiscard]] bool has_identity() const { return !digest_.empty(); }
  [[nodiscard]] static bool valid_guest_token(std::string_view token) {
    return token.starts_with(token_prefix) && hexadecimal(token.substr(token_prefix.size()),64);
  }
  [[nodiscard]] bool matches_token(std::string_view token) const {
    if (!has_identity() || !valid_guest_token(token)) return false;
    const auto expected=core::sha256_hex(token);
    return CRYPTO_memcmp(expected.data(),digest_.data(),digest_.size())==0;
  }
  [[nodiscard]] static std::string allocate_guest_token() { return make_token(); }

  struct BulkState { unsigned pending{}, applied{}; };
  [[nodiscard]] std::string public_id() const { return has_identity() ? "preview-"+digest_.substr(0,24) : ""; }
  [[nodiscard]] const std::string& display_id() const { return nickname_; }
  [[nodiscard]] bool matches_directory(std::string_view key) const { return has_identity() && digest_==key; }
  [[nodiscard]] BulkState bulk_state() const {
    auto exists=statement("SELECT 1 FROM sqlite_schema WHERE type='table' AND name='cf_preview_bulk_grant'");
    if (sqlite3_step(exists.get())!=SQLITE_ROW) return {};
    done(exists);
    auto row=statement("SELECT b.pending,b.applied FROM cf_preview_bulk_grant b "
                       "JOIN cf_preview_guest g USING(slot) WHERE b.slot=1 AND b.digest=g.digest");
    const auto code=sqlite3_step(row.get());
    if (code==SQLITE_DONE) return {};
    if (code!=SQLITE_ROW || sqlite3_column_type(row.get(),0)!=SQLITE_INTEGER ||
        sqlite3_column_type(row.get(),1)!=SQLITE_INTEGER) throw std::runtime_error("Invalid bulk state");
    const auto pending=sqlite3_column_int(row.get(),0), applied=sqlite3_column_int(row.get(),1);
    if (pending<0 || pending>2 || applied<0 || applied>2) throw std::runtime_error("Invalid bulk mode");
    done(row);
    return {static_cast<unsigned>(pending),static_cast<unsigned>(applied)};
  }
  bool queue_bulk_grant(bool fill_talents) {
    if (!has_identity() || needs_nickname() || !actor_) return false;
    exec("BEGIN IMMEDIATE");
    try {
      exec("CREATE TABLE IF NOT EXISTS cf_preview_bulk_grant("
           "slot INTEGER PRIMARY KEY CHECK(slot=1) REFERENCES cf_preview_guest(slot),"
           "digest TEXT NOT NULL CHECK(length(digest)=64),"
           "pending INTEGER NOT NULL CHECK(pending BETWEEN 0 AND 2),"
           "applied INTEGER NOT NULL CHECK(applied BETWEEN 0 AND 2))");
      auto row=statement("INSERT INTO cf_preview_bulk_grant(slot,digest,pending,applied) "
                         "SELECT slot,digest,?1,0 FROM cf_preview_guest WHERE slot=1 "
                         "ON CONFLICT(slot) DO UPDATE SET pending=max(pending,excluded.pending) "
                         "WHERE digest=excluded.digest");
      check(sqlite3_bind_int(row.get(),1,fill_talents?2:1));
      done(row);
      if (sqlite3_changes(db_.get())!=1) throw std::runtime_error("Target no longer matches bulk entitlement");
      exec("COMMIT");
      return true;
    } catch (...) { exec("ROLLBACK"); throw; }
  }
  // Called only after the real guest is authenticated, and before binding a
  // new actor. No open game socket is modified by the admin request.
  bool apply_bulk_grant(const world::WorldCatalog& catalog) {
    if (!authorized_) throw std::logic_error("Candidate profile not authorized");
    const auto mode=bulk_state().pending;
    if (!mode || !actor_) return false;
    auto items=progress(catalog);
    for (const auto& type:catalog.petals()) {
      if (type.kind==world::Petal::none) continue;
      for (std::size_t rank=0;rank<10;++rank) {
        const auto rarity=static_cast<world::Rarity>(rank);
        if (type.rarities[rarity]) {
          auto& count=items.inventory.at(PreviewProgress::index(type.kind,rarity));
          count=std::max(count,20u);
        }
      }
    }
    Actor updated=*actor_;
    const auto dead=updated.dead();
    const auto fraction=updated.player.health/updated.player.max_health;
    updated.player.level=200;
    for (const auto& def:core::talent_definitions())
      if (mode==2 || def.sid.starts_with("inventory")) updated.player.talents.insert(def.id);
    updated.player.max_health=core::level_health(200,core::talent_effects(updated.player.talents).health);
    updated.player.health=dead ? 0 : std::clamp(fraction*updated.player.max_health,
        std::numeric_limits<double>::min(),updated.player.max_health);
    auto bytes=encode(updated,dead);
    exec("BEGIN IMMEDIATE");
    try {
      record_progress(items);
      auto row=statement(dead ? "UPDATE cf_preview_death SET actor=?1 WHERE slot=1"
                              : "UPDATE cf_preview_guest SET actor=?1 WHERE slot=1");
      check(sqlite3_bind_blob(row.get(),1,bytes.data(),static_cast<int>(bytes.size()),SQLITE_TRANSIENT));
      done(row);
      if (sqlite3_changes(db_.get())!=1) throw std::runtime_error("Bulk actor is missing");
      auto mark=statement("UPDATE cf_preview_bulk_grant SET applied=max(applied,pending),pending=0 "
                          "WHERE slot=1 AND digest=?1 AND pending=?2");
      check(sqlite3_bind_text(mark.get(),1,digest_.data(),static_cast<int>(digest_.size()),SQLITE_TRANSIENT));
      check(sqlite3_bind_int(mark.get(),2,static_cast<int>(mode)));
      done(mark);
      if (sqlite3_changes(db_.get())!=1) throw std::runtime_error("Bulk grant no longer matches account");
      exec("COMMIT");
    } catch (...) { exec("ROLLBACK"); throw; }
    if (!dead) encoded_=std::move(bytes);
    actor_=std::move(updated);
    return true;
  }

  [[nodiscard]] bool needs_nickname() const { return nickname_.empty(); }

  [[nodiscard]] bool full_owner_unlock() const {
    if (!authorized_) throw std::logic_error("Candidate profile not authorized");
    return has_owner_entitlement();
  }

  [[nodiscard]] bool has_owner_entitlement() const {
    auto row=statement("SELECT 1 FROM cf_preview_owner_unlock u "
                       "JOIN cf_preview_guest g USING(slot) WHERE u.slot=1 AND u.digest=g.digest");
    const auto status=sqlite3_step(row.get());
    if (status==SQLITE_DONE) return false;
    if (status!=SQLITE_ROW) throw std::runtime_error("Invalid candidate owner unlock");
    done(row);
    return true;
  }

  bool choose_nickname(const std::string& value) {
    if (!authorized_ || !needs_nickname() || !valid_nickname(value)) return false;
    auto row=statement("INSERT INTO cf_preview_name(slot,nickname) "
                       "SELECT slot,?1 FROM cf_preview_guest WHERE slot=1 AND digest=?2 "
                       "ON CONFLICT(slot) DO NOTHING");
    check(sqlite3_bind_text(row.get(),1,value.data(),static_cast<int>(value.size()),SQLITE_TRANSIENT));
    check(sqlite3_bind_text(row.get(),2,digest_.data(),static_cast<int>(digest_.size()),SQLITE_TRANSIENT));
    done(row);
    if (sqlite3_changes(db_.get())!=1) return false;
    nickname_=value;
    if (actor_) actor_->player.name=nickname_;
    return true;
  }

  [[nodiscard]] const std::optional<Actor>& actor() const { return actor_; }

  // This table belongs only to the candidate's persistent primary database.
  // No administrator credential or game guest identity is stored in it.
  [[nodiscard]] std::pair<std::uint32_t,std::uint32_t> admin_tuning() const {
    auto exists=statement("SELECT 1 FROM sqlite_schema WHERE type='table' AND name='cf_preview_tuning'");
    const auto code=sqlite3_step(exists.get());
    if (code==SQLITE_DONE) return {1,399};
    if (code!=SQLITE_ROW) throw std::runtime_error("Cannot inspect candidate tuning");
    done(exists);
    auto row=statement("SELECT drops,tp FROM cf_preview_tuning WHERE slot=1");
    const auto result=sqlite3_step(row.get());
    if (result==SQLITE_DONE) return {1,399};
    if (result!=SQLITE_ROW || sqlite3_column_type(row.get(),0)!=SQLITE_INTEGER ||
        sqlite3_column_type(row.get(),1)!=SQLITE_INTEGER)
      throw std::runtime_error("Cannot read candidate tuning");
    auto drops=sqlite3_column_int64(row.get(),0), tp=sqlite3_column_int64(row.get(),1);
    if (drops<1 || drops>PreviewProgress::max_owned || tp<399 || tp>993)
      throw std::runtime_error("Invalid candidate tuning");
    return {static_cast<std::uint32_t>(drops),static_cast<std::uint32_t>(tp)};
  }
  void store_admin_tuning(std::uint32_t drops,std::uint32_t tp) {
    if (drops<1 || drops>PreviewProgress::max_owned || tp<399 || tp>993)
      throw std::invalid_argument("Invalid candidate tuning");
    exec("CREATE TABLE IF NOT EXISTS cf_preview_tuning("
         "slot INTEGER PRIMARY KEY CHECK(slot=1),drops INTEGER NOT NULL CHECK(drops BETWEEN 1 AND 2097151),"
         "tp INTEGER NOT NULL CHECK(tp BETWEEN 399 AND 993))");
    auto row=statement("INSERT INTO cf_preview_tuning(slot,drops,tp) VALUES(1,?1,?2) "
                       "ON CONFLICT(slot) DO UPDATE SET drops=excluded.drops,tp=excluded.tp");
    check(sqlite3_bind_int64(row.get(),1,drops));
    check(sqlite3_bind_int64(row.get(),2,tp));
    done(row);
  }

  // Only the persistent gateway owner uses this setting. No per-player tables
  // or existing tuning rows need migration, including when rolling back.
  [[nodiscard]] unsigned high_zone_density_percent() const {
    auto exists=statement("SELECT 1 FROM sqlite_schema WHERE type='table' AND name='cf_preview_spawn_density'");
    const auto code=sqlite3_step(exists.get());
    if (code==SQLITE_DONE) return core::default_high_zone_density_percent;
    if (code!=SQLITE_ROW) throw std::runtime_error("Cannot inspect candidate density");
    done(exists);
    auto row=statement("SELECT high_zone_percent FROM cf_preview_spawn_density WHERE slot=1");
    const auto result=sqlite3_step(row.get());
    if (result==SQLITE_DONE) return core::default_high_zone_density_percent;
    if (result!=SQLITE_ROW || sqlite3_column_type(row.get(),0)!=SQLITE_INTEGER)
      throw std::runtime_error("Cannot read candidate density");
    const auto value=sqlite3_column_int64(row.get(),0);
    if (value<core::min_high_zone_density_percent || value>core::max_high_zone_density_percent)
      throw std::runtime_error("Invalid candidate density");
    return static_cast<unsigned>(value);
  }
  void store_high_zone_density_percent(unsigned value) {
    if (!core::valid_high_zone_density_percent(value)) throw std::invalid_argument("Invalid candidate density");
    exec("CREATE TABLE IF NOT EXISTS cf_preview_spawn_density("
         "slot INTEGER PRIMARY KEY CHECK(slot=1),high_zone_percent INTEGER NOT NULL "
         "CHECK(typeof(high_zone_percent)='integer' AND high_zone_percent BETWEEN 50 AND 400))");
    auto row=statement("INSERT INTO cf_preview_spawn_density(slot,high_zone_percent) VALUES(1,?1) "
                       "ON CONFLICT(slot) DO UPDATE SET high_zone_percent=excluded.high_zone_percent");
    check(sqlite3_bind_int64(row.get(),1,value));
    done(row);
  }

  struct AdminInventory {
    PreviewProgress items;
    world::Loadout equipped;
    std::size_t slots;
    std::string revision;
  };
  [[nodiscard]] AdminInventory admin_inventory(const world::WorldCatalog& catalog) const {
    if (!actor_ || !has_identity() || needs_nickname()) throw std::logic_error("No saved character");
    AdminInventory value{read_progress(catalog),actor_->player.loadout,
                         core::talent_effects(actor_->player.talents).slots,{}};
    core::ByteWriter fingerprint;
    fingerprint.cstring(public_id()).varuint(static_cast<std::uint32_t>(value.slots));
    for (const auto item:value.equipped)
      fingerprint.varuint(world::client_petal(item.kind)).varuint(world::client_rarity(item.rarity));
    for (auto count:value.items.inventory) fingerprint.u32(count);
    const auto bytes=fingerprint.take();
    value.revision=core::sha256_hex(std::string_view(reinterpret_cast<const char*>(bytes.data()),bytes.size()));
    return value;
  }

  // The gateway serializes this with admission and only calls it for offline
  // accounts. A fresh revision protects a stale browser tab, while an in-flight
  // bulk grant takes precedence over individual edits. Never forge game auth.
  std::string admin_edit(const world::WorldCatalog& catalog,std::string_view expected,
                         std::optional<world::LoadoutPetal> item,std::uint32_t count,
                         std::optional<std::uint32_t> slot) {
    if (bulk_state().pending) return "queued";
    auto current=admin_inventory(catalog);
    if (current.revision!=expected) return "stale";
    if (slot && (*slot>=current.equipped.size() || *slot%world::active_loadout_slots>=current.slots)) return "locked";
    if (!item && !slot) return "invalid";
    if (item) {
      const auto* definition=catalog.find_petal(item->kind);
      if (!definition || item->kind==world::Petal::none || !definition->rarities[item->rarity] ||
          count>PreviewProgress::max_owned) return "invalid";
      current.items.inventory.at(PreviewProgress::index(item->kind,item->rarity))=count;
    }
    if (slot) current.equipped.at(*slot)=item.value_or(world::LoadoutPetal{});
    auto required=current.items;
    required.include_saved_loadout(current.equipped);
    if (required!=current.items) return "ownership";
    Actor updated=*actor_;
    updated.player.loadout=current.equipped;
    const auto dead=updated.dead();
    auto bytes=encode(updated,dead);
    exec("BEGIN IMMEDIATE");
    try {
      write_progress(current.items);
      auto row=statement(dead ? "UPDATE cf_preview_death SET actor=?1 WHERE slot=1"
                              : "UPDATE cf_preview_guest SET actor=?1 WHERE slot=1");
      check(sqlite3_bind_blob(row.get(),1,bytes.data(),static_cast<int>(bytes.size()),SQLITE_TRANSIENT));
      done(row);
      if (sqlite3_changes(db_.get())!=1) throw std::runtime_error("Missing actor at inventory edit");
      exec("COMMIT");
    } catch (...) { exec("ROLLBACK"); throw; }
    if (!dead) encoded_=std::move(bytes);
    actor_=std::move(updated);
    admin_resume_=true;
    return {};
  }
  bool needs_admin_resume() const { return admin_resume_; }
  void confirm_admin_resume() { admin_resume_=false; }

  [[nodiscard]] PreviewProgress progress(const world::WorldCatalog& catalog) const {
    if (!authorized_) throw std::logic_error("Candidate profile not authorized");
    return read_progress(catalog);
  }
 private:
  [[nodiscard]] PreviewProgress read_progress(const world::WorldCatalog& catalog) const {
    auto row=statement("SELECT counts FROM cf_preview_progress WHERE slot=1");
    const auto status=sqlite3_step(row.get());
    if (status==SQLITE_DONE) {
      auto result=PreviewProgress::initial(catalog);
      if (actor_) result.include_saved_loadout(actor_->player.loadout);
      return result;
    }
    PreviewProgress result;
    static_assert((result.inventory.size()+result.mob_defeats.size())*4==7520);
    if (status!=SQLITE_ROW || sqlite3_column_type(row.get(),0)!=SQLITE_BLOB ||
        sqlite3_column_bytes(row.get(),0)!=7520)
      throw std::runtime_error("Invalid candidate progress record");
    const auto* data=static_cast<const std::uint8_t*>(sqlite3_column_blob(row.get(),0));
    if (!data) throw std::runtime_error("Missing candidate progress data");
    core::ByteReader input(std::span<const std::uint8_t>(data,7520));
    for (auto& count:result.inventory) {
      count=input.u32();
      if (count>PreviewProgress::max_owned) throw std::runtime_error("Invalid candidate item count");
    }
    for (auto& count:result.mob_defeats) count=input.u32();
    done(row);
    if (actor_) {
      auto required=result;
      required.include_saved_loadout(actor_->player.loadout);
      if (required!=result) throw std::runtime_error("Candidate loadout exceeds ownership");
    }
    return result;
  }

 public:
  using TalentPresets=wire::candidate::cf6185d2::TalentPresetSettings;
  [[nodiscard]] TalentPresets talent_presets() const {
    if (!authorized_) throw std::logic_error("Candidate talent presets not authorized");
    auto row=statement("SELECT p.active,p.saved FROM cf_preview_talent_presets p "
                       "JOIN cf_preview_guest g USING(slot) WHERE p.slot=1 AND p.digest=g.digest");
    const auto status=sqlite3_step(row.get());
    if (status==SQLITE_DONE) return {};
    constexpr auto packed_size=1+TalentPresets::count*wire::candidate::cf6185d2::CandidateTalentBits{}.size();
    if (status!=SQLITE_ROW || sqlite3_column_type(row.get(),0)!=SQLITE_INTEGER ||
        sqlite3_column_type(row.get(),1)!=SQLITE_BLOB || sqlite3_column_bytes(row.get(),1)!=packed_size)
      throw std::runtime_error("Invalid candidate talent presets");
    const auto active=sqlite3_column_int64(row.get(),0);
    const auto* data=static_cast<const std::uint8_t*>(sqlite3_column_blob(row.get(),1));
    if (active<0 || active>=static_cast<sqlite3_int64>(TalentPresets::count) || !data || data[0]>=32)
      throw std::runtime_error("Invalid candidate talent preset index");
    TalentPresets result;
    result.active=static_cast<std::uint8_t>(active);
    for (std::size_t i=0;i<result.saved.size();++i) {
      if (!(data[0]&(1u<<i))) continue;
      auto& bits=result.saved[i].emplace();
      std::copy_n(data+1+i*bits.size(),bits.size(),bits.begin());
    }
    done(row);
    return result;
  }

  void record_talent_presets(const TalentPresets& value) {
    if (!authorized_ || (value.active && *value.active>=TalentPresets::count))
      throw std::invalid_argument("Invalid candidate talent preset update");
    std::array<std::uint8_t,1+TalentPresets::count*wire::candidate::cf6185d2::CandidateTalentBits{}.size()> packed{};
    for (std::size_t i=0;i<value.saved.size();++i) {
      if (!value.saved[i]) continue;
      const auto& bits=*value.saved[i];
      packed[0]|=static_cast<std::uint8_t>(1u<<i);
      std::copy(bits.begin(),bits.end(),packed.begin()+1+i*bits.size());
    }
    auto row=statement("INSERT INTO cf_preview_talent_presets(slot,digest,active,saved) "
                       "SELECT slot,digest,?1,?2 FROM cf_preview_guest WHERE slot=1 AND digest=?3 "
                       "ON CONFLICT(slot) DO UPDATE SET digest=excluded.digest,active=excluded.active,saved=excluded.saved");
    check(sqlite3_bind_int(row.get(),1,value.active.value_or(0)));
    check(sqlite3_bind_blob(row.get(),2,packed.data(),static_cast<int>(packed.size()),SQLITE_TRANSIENT));
    check(sqlite3_bind_text(row.get(),3,digest_.data(),static_cast<int>(digest_.size()),SQLITE_TRANSIENT));
    done(row);
    if (sqlite3_changes(db_.get())!=1) throw std::runtime_error("Candidate talent presets lost their owner");
  }

  using EquipmentPresets=wire::candidate::cf6185d2::EquipmentPresets;
  [[nodiscard]] EquipmentPresets equipment_presets() const {
    if (!authorized_) throw std::logic_error("Candidate equipment presets not authorized");
    auto row=statement("SELECT p.saved,p.active FROM cf_preview_equipment_presets p "
                       "JOIN cf_preview_guest g USING(slot) WHERE p.slot=1 AND p.digest=g.digest");
    const auto status=sqlite3_step(row.get());
    if (status==SQLITE_DONE) return {};
    const auto size=sqlite3_column_bytes(row.get(),0);
    const auto* data=static_cast<const std::uint8_t*>(sqlite3_column_blob(row.get(),0));
    if (status!=SQLITE_ROW || sqlite3_column_type(row.get(),0)!=SQLITE_BLOB || !data ||
        size<1 || size>static_cast<int>(EquipmentPresets::max_encoded_size))
      throw std::runtime_error("Invalid candidate equipment presets");
    auto result=wire::candidate::cf6185d2::read_equipment_presets(
        wire::Reader(std::span(data,static_cast<std::size_t>(size))),true);
    if (!result) throw std::runtime_error("Invalid candidate equipment preset blob");
    if (sqlite3_column_type(row.get(),1)!=SQLITE_NULL) {
      const auto active=sqlite3_column_int64(row.get(),1);
      if (sqlite3_column_type(row.get(),1)!=SQLITE_INTEGER || active<0 ||
          active>=static_cast<sqlite3_int64>(EquipmentPresets::count))
        throw std::runtime_error("Invalid candidate active equipment page");
      result->active=static_cast<std::uint8_t>(active);
    }
    done(row);
    return *result;
  }

  void record_equipment_presets(const EquipmentPresets& value) {
    if (!authorized_) throw std::logic_error("Candidate equipment presets not authorized");
    if (value.active && *value.active>=EquipmentPresets::count)
      throw std::invalid_argument("Invalid candidate active equipment page");
    const auto packed=wire::candidate::cf6185d2::equipment_presets_body(value);
    auto row=statement("INSERT INTO cf_preview_equipment_presets(slot,digest,saved,active) "
                       "SELECT slot,digest,?1,?2 FROM cf_preview_guest WHERE slot=1 AND digest=?3 "
                       "ON CONFLICT(slot) DO UPDATE SET digest=excluded.digest,saved=excluded.saved,active=excluded.active");
    check(sqlite3_bind_blob(row.get(),1,packed.bytes.data(),static_cast<int>(packed.size()),SQLITE_TRANSIENT));
    if (value.active) check(sqlite3_bind_int(row.get(),2,*value.active));
    else check(sqlite3_bind_null(row.get(),2));
    check(sqlite3_bind_text(row.get(),3,digest_.data(),static_cast<int>(digest_.size()),SQLITE_TRANSIENT));
    done(row);
    if (sqlite3_changes(db_.get())!=1) throw std::runtime_error("Candidate equipment presets lost their owner");
  }

  using SettingsPreferences=wire::candidate::cf6185d2::SettingsPreferences;

  [[nodiscard]] SettingsPreferences preferences() const {
    if (!authorized_) throw std::logic_error("Candidate settings not authorized");
    auto row=statement("SELECT present,enabled FROM cf_preview_settings WHERE slot=1");
    const auto status=sqlite3_step(row.get());
    if (status==SQLITE_DONE) return {};
    if (status!=SQLITE_ROW || sqlite3_column_type(row.get(),0)!=SQLITE_INTEGER ||
        sqlite3_column_type(row.get(),1)!=SQLITE_INTEGER)
      throw std::runtime_error("Invalid candidate settings row");
    const auto present=sqlite3_column_int64(row.get(),0),enabled=sqlite3_column_int64(row.get(),1);
    if (present<0 || present>0x03ffffff || enabled<0 || enabled>0x03ffffff)
      throw std::runtime_error("Candidate settings mask out of range");
    SettingsPreferences result{static_cast<std::uint32_t>(present),static_cast<std::uint32_t>(enabled)};
    if (!result.valid()) throw std::runtime_error("Invalid candidate settings mask");
    done(row);
    return result;
  }

  void record_preferences(const SettingsPreferences& value) {
    if (!authorized_ || !value.valid()) throw std::invalid_argument("Invalid candidate settings update");
    auto row=statement("INSERT INTO cf_preview_settings(slot,present,enabled) "
                       "SELECT slot,?1,?2 FROM cf_preview_guest WHERE slot=1 "
                       "ON CONFLICT(slot) DO UPDATE SET present=excluded.present,enabled=excluded.enabled");
    check(sqlite3_bind_int64(row.get(),1,value.present));
    check(sqlite3_bind_int64(row.get(),2,value.enabled));
    done(row);
    if (sqlite3_changes(db_.get())!=1) throw std::runtime_error("Candidate settings lost their owner");
  }

  void record_progress(const PreviewProgress& value) {
    if (!authorized_) throw std::logic_error("Candidate profile not authorized");
    write_progress(value);
  }
 private:
  void write_progress(const PreviewProgress& value) {
    core::ByteWriter out;
    for (auto count:value.inventory) {
      if (count>PreviewProgress::max_owned) throw std::invalid_argument("Invalid candidate item count");
      out.u32(count);
    }
    for (auto count:value.mob_defeats) out.u32(count);
    const auto bytes=out.take();
    auto row=statement("INSERT INTO cf_preview_progress(slot,counts) "
                       "SELECT slot,?1 FROM cf_preview_guest WHERE slot=1 "
                       "ON CONFLICT(slot) DO UPDATE SET counts=excluded.counts");
    check(sqlite3_bind_blob(row.get(),1,bytes.data(),static_cast<int>(bytes.size()),SQLITE_TRANSIENT));
    done(row);
    if (sqlite3_changes(db_.get())!=1) throw std::runtime_error("Candidate progress lost its owner");
  }

 public:
  void record(const world::WorldInstance& world, const world::TransferPlayer& player) {
    if (digest_.empty() || !player.account.valid() || !player.connection.valid() ||
        !player.life.valid() || player.name!=display_name())
      throw std::logic_error("Candidate save lacks an authorized live actor");
    Actor value{world.map().map_id(), world.map().resume_hash(), player};
    const auto bytes=encode(value,false);
    if (bytes==encoded_ && actor_ && !actor_->dead()) return;
    // Update only an already-created row. Persist before replacing the
    // in-memory resume state, and never trust a position from the socket.
    auto row=statement("UPDATE cf_preview_guest SET actor=?1 WHERE slot=1");
    check(sqlite3_bind_blob(row.get(),1,bytes.data(),static_cast<int>(bytes.size()),SQLITE_TRANSIENT));
    done(row);
    if (sqlite3_changes(db_.get())!=1) throw std::runtime_error("Candidate save lost its owner");
    encoded_=bytes;
    actor_=std::move(value);
  }

  void record_death(const world::WorldInstance& world, const world::TransferPlayer& player) {
    if (!authorized_ || !player.account.valid() || !player.life.valid() || player.name!=display_name())
      throw std::logic_error("Candidate save lacks an authorized dead actor");
    Actor value{world.map().map_id(), world.map().resume_hash(), player};
    const auto bytes=encode(value,true);
    auto row=statement("INSERT INTO cf_preview_death(slot,actor) "
                       "SELECT slot,?1 FROM cf_preview_guest WHERE slot=1 "
                       "ON CONFLICT(slot) DO UPDATE SET actor=excluded.actor");
    check(sqlite3_bind_blob(row.get(),1,bytes.data(),static_cast<int>(bytes.size()),SQLITE_TRANSIENT));
    done(row);
    if (sqlite3_changes(db_.get())!=1) throw std::runtime_error("Candidate death lost its owner");
    actor_=std::move(value);
  }

  static constexpr std::string_view database_filename="cf6185d2-preview.sqlite3";
  static constexpr std::string_view token_prefix="cf6-";

 private:
  static constexpr int application_id=1128679504; // 'CFHP'
  static constexpr int schema_version=1;
  using Database=std::unique_ptr<sqlite3,decltype(&sqlite3_close)>;
  using Statement=std::unique_ptr<sqlite3_stmt,decltype(&sqlite3_finalize)>;
  using Bytes=std::vector<std::uint8_t>;

  static bool private_file(const std::filesystem::path& path,std::filesystem::file_status info) {
    namespace fs=std::filesystem;
    return fs::is_regular_file(info) && fs::hard_link_count(path)==1 &&
           (info.permissions() & (fs::perms::group_all | fs::perms::others_all))==fs::perms::none;
  }
  static bool has_candidate_header(const std::filesystem::path& path) {
    // Reject before sqlite3_open/implicit journal recovery could touch an
    // unrelated SQLite file. SQLite stores these two identifiers big endian.
    std::array<unsigned char,100> header{};
    std::ifstream input(path,std::ios::binary);
    if (!input.read(reinterpret_cast<char*>(header.data()),static_cast<std::streamsize>(header.size())))
      return false;
    const auto be32=[&](std::size_t i) {
      return (std::uint32_t(header[i])<<24) | (std::uint32_t(header[i+1])<<16) |
             (std::uint32_t(header[i+2])<<8) | std::uint32_t(header[i+3]);
    };
    const std::string_view magic(reinterpret_cast<const char*>(header.data()),16);
    return magic==std::string_view("SQLite format 3",16) &&
           header[18]==1 && header[19]==1 && be32(60)==schema_version && be32(68)==application_id;
  }
  static void check(int status) {
    if (status!=SQLITE_OK) throw std::runtime_error("Candidate SQLite operation failed");
  }
  [[nodiscard]] Statement statement(const char* sql) const {
    sqlite3_stmt* result{};
    const auto status=sqlite3_prepare_v2(db_.get(),sql,-1,&result,nullptr);
    Statement out(result,sqlite3_finalize);
    check(status);
    return out;
  }
  void exec(const char* sql) { check(sqlite3_exec(db_.get(),sql,nullptr,nullptr,nullptr)); }
  static void done(const Statement& query) {
    if (sqlite3_step(query.get())!=SQLITE_DONE) throw std::runtime_error("Candidate SQLite commit failed");
  }
  int pragma(const char* text) const {
    auto row=statement(text);
    if (sqlite3_step(row.get())!=SQLITE_ROW || sqlite3_column_type(row.get(),0)!=SQLITE_INTEGER)
      throw std::runtime_error("Cannot classify candidate save");
    return sqlite3_column_int(row.get(),0);
  }
  void read_existing() {
    auto row=statement("SELECT slot,digest,actor FROM cf_preview_guest");
    const auto status=sqlite3_step(row.get());
    if (status==SQLITE_DONE) return;
    if (status!=SQLITE_ROW || sqlite3_column_int(row.get(),0)!=1 ||
        sqlite3_column_type(row.get(),1)!=SQLITE_TEXT || sqlite3_column_bytes(row.get(),1)!=64)
      throw std::runtime_error("Invalid candidate save owner");
    const auto* data=sqlite3_column_text(row.get(),1);
    if (!data) throw std::runtime_error("Invalid candidate save owner");
    digest_.assign(reinterpret_cast<const char*>(data),64);
    if (!hexadecimal(digest_,64)) throw std::runtime_error("Invalid candidate save owner");
    auto name=statement("SELECT nickname FROM cf_preview_name WHERE slot=1");
    const auto result=sqlite3_step(name.get());
    if (result==SQLITE_ROW) {
      auto text=sqlite3_column_text(name.get(),0);
      if (!text || sqlite3_column_type(name.get(),0)!=SQLITE_TEXT || sqlite3_column_bytes(name.get(),0)>13)
        throw std::runtime_error("Invalid candidate display nickname");
      nickname_.assign(reinterpret_cast<const char*>(text),sqlite3_column_bytes(name.get(),0));
      if (!valid_nickname(nickname_)) throw std::runtime_error("Invalid candidate display nickname");
      done(name);
    } else if (result!=SQLITE_DONE) throw std::runtime_error("Cannot read candidate display nickname");
    if (sqlite3_column_type(row.get(),2)!=SQLITE_NULL) {
      const auto* body=static_cast<const std::uint8_t*>(sqlite3_column_blob(row.get(),2));
      const auto size=sqlite3_column_bytes(row.get(),2);
      if (sqlite3_column_type(row.get(),2)!=SQLITE_BLOB || !body || size<1 || size>2048)
        throw std::runtime_error("Invalid candidate save actor");
      encoded_.assign(body,body+size);
      actor_=decode(encoded_,display_name(),false);
    }
    done(row);
    auto death=statement("SELECT actor FROM cf_preview_death WHERE slot=1");
    const auto dead_status=sqlite3_step(death.get());
    if (dead_status==SQLITE_ROW) {
      const auto* body=static_cast<const std::uint8_t*>(sqlite3_column_blob(death.get(),0));
      const auto size=sqlite3_column_bytes(death.get(),0);
      if (sqlite3_column_type(death.get(),0)!=SQLITE_BLOB || !body || size<1 || size>2048)
        throw std::runtime_error("Invalid candidate saved death");
      actor_=decode(Bytes(body,body+size),display_name(),true);
      done(death);
    } else if (dead_status!=SQLITE_DONE) throw std::runtime_error("Cannot read candidate saved death");
  }
  // Same grammar as the original private store's valid_nickname. No
  // contact with the other service, its guest table or its authentication.
  static bool valid_nickname(std::string_view name) {
    if (name.size()<3 || name.size()>13) return false;
    unsigned letters_or_digits=0;
    bool separator=false;
    for (const auto c:name) {
      if (c=='_' || c=='-') {
        if (separator) return false;
        separator=true;
      } else {
        if (!((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9'))) return false;
        ++letters_or_digits;
        separator=false;
      }
    }
    return letters_or_digits>=3;
  }
  [[nodiscard]] std::string display_name() const {
    return needs_nickname() ? "CfGuest"+digest_.substr(0,6) : nickname_;
  }
  Admission profile(std::string_view token) const {
    return {std::string(token),display_name(),public_id()};
  }
  static bool hexadecimal(std::string_view value,std::size_t length) {
    return value.size()==length && std::all_of(value.begin(),value.end(),[](const char c){
      return (c>='0' && c<='9') || (c>='a' && c<='f');
    });
  }
  static std::string make_token() {
    std::array<unsigned char,32> entropy{};
    if (RAND_bytes(entropy.data(),static_cast<int>(entropy.size()))!=1)
      throw std::runtime_error("Candidate credential generation failed");
    std::string result(token_prefix);
    constexpr char hex[]="0123456789abcdef";
    for (auto byte:entropy) {result+=hex[byte>>4]; result+=hex[byte&15];}
    return result;
  }
  static bool resource(std::string_view map) {
    constexpr std::array<std::string_view,9> known{
        "training_grounds","garden","desert","ocean","jungle","ant_hell","hel","sewers","factory"};
    return std::find(known.begin(),known.end(),map)!=known.end();
  }
  static void validate(const Actor& data,bool dead) {
    const auto& p=data.player;
    const auto finite_stat=[](double n) {return std::isfinite(n) && n>=0 && n<=1e9;};
    // A private seeded actor may be persisted even though public routing
    // and Pyramid checkpoint records are not enabled by this whitelist.
    if ((!resource(data.map) && data.map!="pyramid") || !hexadecimal(data.map_hash,64) || !p.position.finite() ||
        std::abs(p.position.x)>1e8 || std::abs(p.position.y)>1e8 || p.level<1 || p.level>200 ||
        !finite_stat(p.health) || !finite_stat(p.max_health) || !(p.max_health>0) ||
        (p.health==0)!=dead || p.health>p.max_health ||
        !finite_stat(p.mana) || !finite_stat(p.second_chance_remaining) || p.talents.size()>112 ||
        std::any_of(p.talents.begin(),p.talents.end(),[](auto id){return !core::talent_definition(id);}))
      throw std::runtime_error("Invalid candidate saved actor");
    if (const auto& cp=p.checkpoint; cp && (!resource(cp->map_id) || cp->checkpoint_id.empty() ||
        cp->checkpoint_id.size()>256 || cp->checkpoint_id.find('\0')!=cp->checkpoint_id.npos ||
        cp->tier<0 || cp->tier>256))
      throw std::runtime_error("Invalid candidate saved checkpoint");
  }
  static Bytes encode(const Actor& value,bool dead) {
    validate(value,dead);
    const auto& p=value.player;
    core::ByteWriter out;
    out.u8(schema_version).cstring(value.map).cstring(value.map_hash)
       .f64(p.position.x).f64(p.position.y).f64(p.health).f64(p.max_health)
       .f64(p.mana).f64(p.second_chance_remaining).varuint(p.level)
       .varuint(static_cast<std::uint32_t>(p.talents.size()));
    for (auto id:p.talents) out.varuint(id);
    for (const auto& item:p.loadout) {
      out.varuint(world::client_petal(item.kind));
      if (item.kind!=world::Petal::none) out.u8(static_cast<std::uint8_t>(world::client_rarity(item.rarity)));
    }
    out.u8(p.checkpoint?1:0);
    if (const auto& c=p.checkpoint) {
      out.cstring(c->map_id).cstring(c->checkpoint_id).varuint(static_cast<std::uint32_t>(c->tier))
         .u64(c->last_touched).u64(c->death_count).u8(c->eligible?1:0);
    }
    return out.take();
  }
  static Actor decode(const Bytes& data,const std::string& name,bool dead) {
    core::ByteReader in(data);
    if (in.u8()!=schema_version) throw std::runtime_error("Unsupported candidate saved actor");
    Actor value;
    value.map=in.cstring(32);
    value.map_hash=in.cstring(64);
    auto& p=value.player;
    p.position={in.f64(),in.f64()};
    p.health=in.f64();
    p.max_health=in.f64();
    p.mana=in.f64();
    p.second_chance_remaining=in.f64();
    p.level=in.varuint();
    p.name=name;
    const auto talents=in.varuint();
    if (talents>112) throw std::runtime_error("Invalid candidate saved talents");
    for (unsigned i=0; i<talents; ++i)
      if (!p.talents.insert(in.varuint()).second) throw std::runtime_error("Duplicated candidate saved talent");
    for (auto& item:p.loadout) {
      const auto type=in.varuint();
      if (!type) continue;
      const auto rank=in.u8();
      const auto kind=cf6185d2::preview_petal_from_client(type,rank);
      const auto rarity=world::rarity_from_client(rank);
      if (!kind || !rarity) throw std::runtime_error("Unsupported candidate saved item");
      item={*kind,*rarity};
    }
    if (flag(in)) {
      world::CheckpointProgress cp;
      cp.map_id=in.cstring(32);
      cp.checkpoint_id=in.cstring(256);
      const auto tier=in.varuint();
      if (tier>256) throw std::runtime_error("Invalid candidate saved tier");
      cp.tier=static_cast<int>(tier);
      cp.last_touched=in.u64();
      cp.death_count=in.u64();
      cp.eligible=flag(in);
      p.checkpoint=std::move(cp);
    }
    if (!in.empty()) throw std::runtime_error("Unexpected candidate saved actor data");
    validate(value,dead);
    return value;
  }
  static bool flag(core::ByteReader& in) {
    const auto value=in.u8();
    if (value>1) throw std::runtime_error("Invalid candidate save flag");
    return value==1;
  }

  Database db_{nullptr,sqlite3_close};
  std::string digest_,nickname_;
  bool authorized_{}, admin_resume_{};
  Bytes encoded_;
  std::optional<Actor> actor_;
};

}  // namespace florr::app::candidate
