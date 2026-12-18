#include "app/candidate/cf6185d2_local_save.hpp"
#include "app/candidate/modern_progress_store.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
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

void empty_and_earliest_profiles(const fs::path& root) {
  const auto fresh = private_dir(root / "real-fresh-cf");
  { candidate::LocalPreviewSave unused(fresh); }
  const auto target = root / "fresh-expanded";
  modern::Store::migrate_copy(opt_in, fresh, target);
  modern::Store store(opt_in, target);
  check(!store.read(), "Fresh account state invented inventory");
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
  empty_and_earliest_profiles(tmp.path);
  failures_leave_original_readable(tmp.path);
  std::cout << "M28 progress: genuine CF copy, fresh/oldest schema, bounded Crystal/Scarab rows, reopen and rollback passed\n";
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}
