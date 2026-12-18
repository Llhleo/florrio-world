#include "app/candidate/cf6185d2_local_save.hpp"
#include "app/candidate/modern_progress_store.hpp"
#include "world/garden_map.hpp"

#include <barrier>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <future>
#include <limits>
#include <stdexcept>

namespace fs = std::filesystem;
namespace candidate = florr::app::candidate;
namespace modern = candidate::modern_progress;
namespace {
constexpr auto opt_in = modern::OptIn::isolated_candidate_copy;

void check(bool ok, const char* reason) {
  if (!ok) throw std::runtime_error(reason);
}
template <class Fn> void rejects(Fn&& run, const char* reason) {
  try { run(); }
  catch (const std::exception&) { return; }
  throw std::runtime_error(reason);
}
fs::path private_dir(const fs::path& path) {
  check(fs::create_directory(path), "Test directory already exists");
  fs::permissions(path, fs::perms::owner_all, fs::perm_options::replace);
  return path;
}
struct Scratch {
  fs::path path = private_dir(fs::temp_directory_path() / ("m28-progress-fixture-" +
      std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())));
  ~Scratch() { std::error_code ignored; fs::remove_all(path, ignored); }
};
std::string contents(const fs::path& path) {
  std::ifstream file(path, std::ios::binary);
  check(static_cast<bool>(file), "Missing fixture");
  return std::string(std::istreambuf_iterator<char>(file), {});
}
void sql_fixture(const fs::path& path, const char* sql) {
  sqlite3* raw = nullptr;
  const auto status = sqlite3_open_v2(path.string().c_str(), &raw,
      SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOFOLLOW, nullptr);
  std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
  check(status == SQLITE_OK && sqlite3_exec(raw, sql, nullptr, nullptr, nullptr) == SQLITE_OK,
        "Could not prepare SQLite fixture");
  fs::permissions(path, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace);
}
int local_scalar(const fs::path& file, const char* sql) {
  sqlite3* raw = nullptr;
  auto code = sqlite3_open_v2(file.string().c_str(), &raw, SQLITE_OPEN_READONLY | SQLITE_OPEN_NOFOLLOW, nullptr);
  std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
  check(code == SQLITE_OK, "Could not reopen copied SQLite for validation");
  sqlite3_stmt* statement = nullptr;
  code = sqlite3_prepare_v2(raw, sql, -1, &statement, nullptr);
  std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> row(statement, sqlite3_finalize);
  check(code == SQLITE_OK && sqlite3_step(statement) == SQLITE_ROW, "Missing copied SQLite row");
  const auto value = sqlite3_column_int(statement, 0);
  check(sqlite3_step(statement) == SQLITE_DONE, "Copied SQLite row is not unique");
  return value;
}
void genuine_profile_copy(const fs::path& root) {
  const auto source = private_dir(root / "genuine-cf-profile");
  const auto target = root / "expanded-profile";
  const auto cf = source / modern::Store::cf_filename;
  candidate::PreviewProgress before;
  before.inventory[1190] = 7;
  before.inventory[1198] = candidate::PreviewProgress::max_owned;
  before.inventory[18] = 42;
  before.mob_defeats[84 * 8 + 7] = std::numeric_limits<std::uint32_t>::max();
  before.mob_defeats[42 * 8 + 1] = 11;
  std::string disposable;
  {
    candidate::LocalPreviewSave original(source);
    disposable = original.authorize("").token;
    original.record_progress(before);
    original.record_preferences({8, 8});
  }
  const auto original_bytes = contents(cf);
  modern::Store::migrate_copy(opt_in, source, target);
  check(contents(cf) == original_bytes, "Migration changed the original SQLite file");
  auto desired = modern::Progress::from_cf(before);
  {
    modern::Store store(opt_in, target);
    check(store.read() == desired, "Copy did not preserve both old sections and zero-fill new cells");
    for (unsigned rank = 0; rank < 9; ++rank) desired.crystal(rank) = 5 + rank;
    for (unsigned rank = 0; rank < 8; ++rank) {
      desired.scarab(85, rank) = 80 + rank;
      desired.scarab(86, rank) = 90 + rank;
    }
    desired.scarab(86, 7) = std::numeric_limits<std::uint32_t>::max();
    store.write(desired);
    check(desired.cf_projection() == before, "New rows leaked into the old protocol shape");
    rejects([&] { desired.crystal(9) = 1; }, "Unsupported Crystal rank accepted");
    rejects([&] { desired.scarab(84, 0) = 1; }, "Old species silently remapped as Scarab");
    rejects([&] { desired.scarab(86, 8) = 1; }, "Invalid gallery rank wraps into another species");
    auto broken = desired;
    broken.inventory.back() = 1;
    rejects([&] { store.write(broken); }, "Out-of-contract inventory write accepted");
    broken.inventory.back() = 0;
    broken.crystal(0) = candidate::PreviewProgress::max_owned + 1;
    rejects([&] { store.write(broken); }, "Out-of-range Crystal count was persisted");
    check(store.read() == desired, "Rejected writes changed an already committed record");
  }
  modern::Store reopened(opt_in, target);
  check(reopened.read() == desired, "Modern rows did not survive restart");
  const auto copy = target / modern::Store::filename;
  check(local_scalar(copy, "SELECT length(counts) FROM cf_preview_progress") == 7520 &&
            local_scalar(copy, "SELECT length(counts) FROM m28_modern_progress") == 7624 &&
            local_scalar(copy, "SELECT enabled FROM cf_preview_settings") == 8,
        "Modern writes did not preserve the older blob and settings inside the copy");
  check(contents(cf) == original_bytes, "Rehearsal writes reached the source");
  rejects([&] { candidate::LocalPreviewSave wrong(target); }, "CF gateway opened the modern directory");
  const auto disguised = private_dir(root / "modern-with-cf-filename");
  fs::copy_file(target / modern::Store::filename, disguised / modern::Store::cf_filename);
  rejects([&] { candidate::LocalPreviewSave wrong(disguised); },
          "CF gateway accepted the v2 header under the legacy filename");
  {
    candidate::LocalPreviewSave rollback(source);
    (void)rollback.authorize(disposable);
    const auto settings = rollback.preferences();
    check(settings.present == 8 && settings.enabled == 8, "V1 rollback lost existing guest or settings");
  }
  rejects([&] { modern::Store::migrate_copy(opt_in, source, target); }, "Existing destination overwritten");
  check(reopened.read() == desired, "Repeated migration overwrote expanded progress");
}

void scarab_pickup_rehearsal(const fs::path& root) {
  const auto source = private_dir(root / "crystal-trial-v1");
  const auto target = root / "crystal-trial-v2";
  const auto cf = source / modern::Store::cf_filename;
  candidate::PreviewProgress legacy;
  legacy.inventory[1198] = 13;  // A real stored Fossil adjacent to the new ID.
  {
    candidate::LocalPreviewSave v1(source);
    (void)v1.authorize("");
    v1.record_progress(legacy);
  }
  const auto original = contents(cf);
  modern::Store::migrate_copy(opt_in, source, target);
  {
    modern::Store a(opt_in, target);
    check(a.record_scarab_defeat(1,85,2), "Normal defeat not recorded");
    check(a.record_scarab_defeat(2,86,7), "Golden defeat not recorded");
    check(!a.record_scarab_defeat(2,86,7), "Defeat replay granted Gallery twice");
    rejects([&]{ a.record_scarab_defeat(2,85,7); }, "Conflicting defeat replay accepted");
    rejects([&]{ a.record_scarab_defeat(0,85,1); }, "Nonpositive trial event ID accepted");
    rejects([&]{ a.record_scarab_defeat(3,86,8); }, "Unproven Gallery rank accepted");
    rejects([&]{ a.record_scarab_defeat(3,84,1); }, "Other species accepted");
    rejects([&]{ a.stage_crystal_drop(88,0); }, "Drop staged without trial defeat");
    rejects([&]{ a.collect_crystal_drop(1); }, "Unselected drop could be collected");
    rejects([&]{ a.stage_crystal_drop(1,9); }, "Unsupported petal rank accepted");
    check(a.stage_crystal_drop(1,8) && a.stage_crystal_drop(2,8), "Eligible fixture drop not staged");
    check(!a.stage_crystal_drop(2,8), "Repeated staging was not idempotent");
    rejects([&]{ a.stage_crystal_drop(2,0); }, "A replay changed staged rank");
    auto state = *a.read();
    check(state.crystal(8)==0 && state.scarab(85,2)==1 && state.scarab(86,7)==1,
          "Defeat/staging must not grant loot");
    check(a.collect_crystal_drop(1) && a.read()->crystal(8)==1,
          "Normal Scarab did not award a single collected shard");
    state = *a.read();
    state.crystal(8) = candidate::PreviewProgress::max_owned - 9;
    a.write(state);
    rejects([&]{ a.collect_crystal_drop(2); }, "Golden stack exceeded inventory cap");
    check(a.read()==state, "Partial Golden stack persisted on refusal");
    state.crystal(8)=1;
    a.write(state);
  }
  {
    modern::Store reopened(opt_in, target);
    check(!reopened.collect_crystal_drop(1), "Restart duplicated collected Normal stack");
    check(reopened.collect_crystal_drop(2), "Failed pickup lost pending Golden stack on restart");
    check(!reopened.stage_crystal_drop(2,8) && !reopened.collect_crystal_drop(2),
          "Completed Golden stack was reissued on replay");
    check(reopened.record_scarab_defeat(3,85,0), "Independent no-drop defeat did not count");
    auto state = *reopened.read();
    check(state.crystal(8)==11 && state.scarab(85,2)==1 && state.scarab(86,7)==1 &&
          state.scarab(85,0)==1 && state.crystal(0)==0 && state.cf_projection()==legacy,
          "Collected stack, Gallery or preserved legacy fields are incorrect");
    state.scarab(85,0)=std::numeric_limits<std::uint32_t>::max();
    reopened.write(state);
    rejects([&]{ reopened.record_scarab_defeat(4,85,0); }, "Gallery overflow silently wrapped");
    rejects([&]{ reopened.stage_crystal_drop(4,1); }, "Failed defeat left a staged event");
  }
  // Crash/failure window: inventory write succeeds inside the transaction;
  // fault injection makes the subsequent receipt mutation fail, then retry.
  const auto file = target / modern::Store::filename;
  sql_fixture(file, "CREATE TRIGGER m28_test_fault BEFORE UPDATE OF collected ON m28_scarab_trial "
                    "BEGIN SELECT RAISE(ABORT,'injected trial receipt failure'); END");
  {
    modern::Store trial(opt_in, target);
    check(trial.record_scarab_defeat(9,86,2) && trial.stage_crystal_drop(9,0),
          "Could not stage fault trial");
    const auto before = trial.read();
    rejects([&]{ trial.collect_crystal_drop(9); }, "Injected receipt failure ignored");
    check(before==trial.read(), "Failed receipt partially advanced inventory");
  }
  sql_fixture(file, "DROP TRIGGER m28_test_fault");
  {
    modern::Store one(opt_in, target), two(opt_in, target);
    std::barrier start(2);
    auto first = std::async(std::launch::async,[&] { start.arrive_and_wait(); return one.collect_crystal_drop(9); });
    auto second = std::async(std::launch::async,[&] { start.arrive_and_wait(); return two.collect_crystal_drop(9); });
    const bool accepted_one=first.get(), accepted_two=second.get();
    check(accepted_one!=accepted_two && one.read()->crystal(0)==10 && two.read()->crystal(0)==10,
          "Concurrent retry did not settle exactly once");
  }
  const auto other = root / "second-isolated-v2";
  modern::Store::migrate_copy(opt_in, source, other);
  {
    modern::Store separate(opt_in, other);
    rejects([&]{ separate.collect_crystal_drop(9); }, "Receipt crossed copied-account boundary");
    check(separate.read()->crystal(0)==0, "Second copy received first copy's inventory");
  }
  check(contents(cf)==original, "Isolated trial events modified v1 source");
}
void selected_pickup_boundary(const fs::path& root) {
  const auto source = private_dir(root / "keyed-crystal-v1");
  const auto target = root / "keyed-crystal-v2";
  {
    candidate::LocalPreviewSave v1(source);
    (void)v1.authorize("");
    v1.record_progress({});
  }
  const auto original = contents(source / modern::Store::cf_filename);
  modern::Store::migrate_copy(opt_in, source, target);
  constexpr modern::SelectedCrystalDrop normal{"trial-epoch:1:drop:7",120,0,1};
  constexpr modern::SelectedCrystalDrop golden{"trial-epoch:1:drop:8",120,8,10};
  constexpr modern::SelectedCrystalDrop wrong_kind{"trial-epoch:1:drop:8",119,8,10};
  constexpr modern::SelectedCrystalDrop wrong_rank{"trial-epoch:1:drop:8",120,7,10};
  constexpr modern::SelectedCrystalDrop merged{"trial-epoch:1:drop:8",120,8,11};
  constexpr modern::SelectedCrystalDrop wrong_key{"trial-epoch:1:drop:80",120,8,10};
  {
    modern::Store isolated(opt_in, target);
    check(isolated.record_scarab_defeat(1,85,2) && isolated.record_scarab_defeat(2,86,7) &&
          isolated.record_scarab_defeat(3,86,7), "Keyed fixture lacks credited defeats");
    rejects([&]{ isolated.stage_selected_crystal_drop(2,wrong_kind); }, "Fossil was accepted as Crystal");
    rejects([&]{ isolated.stage_selected_crystal_drop(2,merged); }, "Unproved merged stack accepted");
    rejects([&]{ isolated.stage_selected_crystal_drop(2,{std::string_view("bad\0",4),120,0,10}); }, "NUL in receipt key accepted");
    check(isolated.stage_selected_crystal_drop(1,normal) && isolated.stage_selected_crystal_drop(2,golden),
          "Matching keyed outcomes not selected");
    check(!isolated.stage_selected_crystal_drop(2,golden), "Exact retry reissued selection");
    rejects([&]{ isolated.stage_selected_crystal_drop(3,golden); }, "One world key bound to two encounters");
    rejects([&]{ isolated.stage_crystal_drop(2,8); }, "Unkeyed API recognized an authoritative selection");
    rejects([&]{ isolated.collect_crystal_drop(2); }, "Unkeyed API bypassed pickup evidence");
    for (const auto& invalid : {wrong_kind,wrong_rank,merged,wrong_key})
      rejects([&]{ isolated.collect_selected_crystal_drop(2,invalid); }, "Mismatching pickup evidence accepted");
    check(isolated.read()->crystal(8)==0, "Failed claims advanced inventory");
    check(isolated.collect_selected_crystal_drop(1,normal), "Matching normal stack was not collected");
  }
  {
    modern::Store reopened(opt_in, target);
    check(!reopened.collect_selected_crystal_drop(1,normal), "Reopen reissued a spent world key");
    check(reopened.collect_selected_crystal_drop(2,golden), "Reopen lost uncollected key");
    check(!reopened.collect_selected_crystal_drop(2,golden), "Reopened golden stack counted twice");
    auto p = reopened.read().value();
    check(p.crystal(0)==1 && p.crystal(8)==10, "Authoritative quantity or rank changed");
    check(reopened.stage_crystal_drop(3,8), "Unkeyed offline test selection stopped working");
    rejects([&]{ reopened.stage_selected_crystal_drop(3,wrong_key); }, "Unkeyed selection retrofitted a key");
    rejects([&]{ reopened.collect_selected_crystal_drop(3,wrong_key); }, "No bound key was required");
  }
  check(contents(source / modern::Store::cf_filename)==original, "Keyed probe changed source save");
}

void legacy_world_pickup_refused_as_crystal(const fs::path& root) {
  namespace w = florr::world;
  namespace core = florr::core;
  constexpr auto owner = core::AccountId(1);
  constexpr auto connection = core::ConnectionId(1);
  const auto source = private_dir(root / "world-key-v1");
  const auto target = root / "world-key-v2";
  {
    candidate::LocalPreviewSave v1(source);
    (void)v1.authorize("");
    v1.record_progress({});
  }
  modern::Store::migrate_copy(opt_in, source, target);
  modern::Store rehearsal(opt_in, target);
  check(rehearsal.record_scarab_defeat(1,85,0), "Isolated test encounter absent");
  const std::string checkout = WORLD_SOURCE_ROOT;
  const auto data = std::make_shared<const w::WorldCatalog>(w::WorldCatalog::load(checkout + "/data/catalog/catalog.json"));
  w::WorldInstance world(core::WorldInstanceId(1),
      w::GardenMap::load(checkout + "/data/maps/garden.compiled.json"), 42, data);
  world.set_drop_epoch("modern35-key-test");
  world.enqueue_join(owner, connection);
  world.enqueue_fixture("empty");
  world.step(.05);
  const auto* player = world.players().find_account(owner);
  check(player && world.bodies().find(player->body), "Test actor did not enter real Garden authority");
  const auto life = player->life;
  const auto position = world.bodies().find(player->body)->position;

  bool credited_rock = false, control_pickup = false;
  world.set_mob_defeat_handler([&](const w::MobDefeat& event) {
    credited_rock = event.account==owner && event.kind==w::Mob::rock &&
                    event.key.starts_with("modern35-key-test:1:defeat:");
    return true;
  });
  world.set_pickup_handler([&](auto account, const w::DroppedItem& drop) {
    if (account!=owner || drop.owner!=life || drop.kind!=w::Petal::rock || drop.count!=1 ||
        !drop.key.starts_with("modern35-key-test:1:drop:")) return false;
    const modern::SelectedCrystalDrop observed{drop.key,w::client_petal(drop.kind),w::client_rarity(drop.rarity),drop.count};
    try {
      (void)rehearsal.stage_selected_crystal_drop(1,observed);
    } catch (const std::invalid_argument&) {
      control_pickup = true;
      return true;  // Normal Rock can be consumed by this test fixture only.
    }
    return false;
  });
  const auto rock=world.spawn_mob(w::Mob::rock,position+core::Vec2{45,0},35,30);
  world.step(.05);
  check(!world.bodies().find(rock) && world.drops().size()==1, "Real combat did not spawn the control Rock card");
  for (std::uint32_t seq=1; seq<=100 && !control_pickup; ++seq) {
    check(world.enqueue_input(connection,life,{seq,florr::sim::input_baseline_bit,0,100,255,1}),
          "Approach input was rejected");
    world.step(.05);
  }
  check(credited_rock && control_pickup && world.drops().empty(),
        "Real authority did not issue defeat/proximity pickup or allowed Rock to act as Crystal");
  const auto saved = rehearsal.read();
  check(saved && std::ranges::all_of(saved->inventory,[](auto n){ return n==0; }),
        "A real legacy pickup populated copied Crystal inventory");
}

void empty_and_earliest_profiles(const fs::path& root) {
  const auto fresh = private_dir(root / "real-fresh-cf");
  { candidate::LocalPreviewSave unused(fresh); }
  const auto target = root / "fresh-expanded";
  modern::Store::migrate_copy(opt_in, fresh, target);
  modern::Store store(opt_in, target);
  check(!store.read(), "Fresh account state invented inventory");
  rejects([&] { store.record_scarab_defeat(1,85,1); }, "Missing copied account accepted a defeat");
  rejects([&] { store.write(modern::Progress{}); }, "Anonymous scratch store accepted a progress mutation");

  const auto earliest = private_dir(root / "earliest-candidate-v1");
  const auto cf = earliest / modern::Store::cf_filename;
  // Exact original CREATE candidate guest table before progress existed.
  sql_fixture(cf, "CREATE TABLE cf_preview_guest(slot INTEGER PRIMARY KEY CHECK(slot=1),"
                  "digest TEXT NOT NULL CHECK(length(digest)=64),"
                  "actor BLOB CHECK(actor IS NULL OR (typeof(actor)='blob' AND length(actor) BETWEEN 1 AND 2048)));"
                  "PRAGMA application_id=1128679504; PRAGMA user_version=1;"
                  "INSERT INTO cf_preview_guest VALUES(1,printf('%064d',1),NULL);");
  const auto before = contents(cf);
  const auto migrated = root / "earliest-expanded";
  modern::Store::migrate_copy(opt_in, earliest, migrated);
  modern::Store oldest(opt_in, migrated);
  check(!oldest.read(), "Missing historical progress must remain distinct from all zero");
  modern::Progress values;
  values.crystal(0) = 3;
  oldest.write(values);
  check(oldest.read() == values && before == contents(cf), "V1 identity copy or rollback changed");
}

void failures_leave_original_readable(const fs::path& root) {
  const auto broken = private_dir(root / "rollback-source");
  const auto cf = broken / modern::Store::cf_filename;
  {
    candidate::LocalPreviewSave original(broken);
    (void)original.authorize("");
    original.record_progress(candidate::PreviewProgress{});
  }
  // Force failure inside the copied database's transaction, not the initial
  // source checks. The only SQLite database left is the byte-identical source.
  sql_fixture(cf, "CREATE TABLE m28_modern_progress(dummy INTEGER)");
  const auto before = contents(cf);
  const auto destination = root / "aborted";
  rejects([&] { modern::Store::migrate_copy(opt_in, broken, destination); }, "Migration conflict accepted");
  check(!fs::exists(destination) && contents(cf) == before, "Failed copy modified the source or left a usable target");

  const auto malformed = private_dir(root / "invalid-count-source");
  const auto invalid_file = malformed / modern::Store::cf_filename;
  fs::copy_file(cf, invalid_file);
  sql_fixture(invalid_file, "UPDATE cf_preview_progress "
      "SET counts=CAST(X'FFFFFFFF' || substr(counts,5) AS BLOB)");
  const auto bad = contents(invalid_file);
  rejects([&] { modern::Store::migrate_copy(opt_in, malformed, root / "bad-count"); },
          "Well-sized legacy record with invalid count accepted");
  check(contents(invalid_file) == bad && !fs::exists(root / "bad-count"),
        "Invalid input unexpectedly produced or changed a save");

  const auto flagged = private_dir(root / "incomplete-source");
  fs::copy_file(cf, flagged / modern::Store::cf_filename);
  std::ofstream(flagged / (std::string(modern::Store::cf_filename) + "-journal")).put('X');
  rejects([&] { modern::Store::migrate_copy(opt_in, flagged, root / "bad-journal"); },
          "Candidate with a pending rollback journal accepted");
  const auto other = private_dir(root / "wrong-file");
  sql_fixture(other / modern::Store::cf_filename, "CREATE TABLE bogus(x INTEGER)");
  rejects([&] { modern::Store::migrate_copy(opt_in, other, root / "unmarked"); }, "Unmarked database accepted");
}
}  // namespace

int main() try {
  Scratch tmp;
  genuine_profile_copy(tmp.path);
  scarab_pickup_rehearsal(tmp.path);
  selected_pickup_boundary(tmp.path);
  legacy_world_pickup_refused_as_crystal(tmp.path);
  empty_and_earliest_profiles(tmp.path);
  failures_leave_original_readable(tmp.path);
  std::cout << "M28 progress: genuine CF copy, fresh/oldest schema, Scarab defeat/selection, Crystal 1/10 pickup, world-key validation, replay, fault rollback and source isolation passed\n";
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}
