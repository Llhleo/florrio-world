#include "candidate_garden_session.hpp"
#include "net/candidate/gateway_limits.hpp"
#include "net/candidate/admin_controls.hpp"
#include "app/candidate/cf6185d2_local_save.hpp"

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/beast/websocket.hpp>
#include <openssl/crypto.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <deque>
#include <filesystem>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <set>

namespace {
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace ws = beast::websocket;
using tcp = asio::ip::tcp;
using namespace std::chrono_literals;
using florr::app::candidate::LocalPreviewSave;
using florr::candidate_test::GardenAuthority;
using florr::candidate_test::LocalProofSession;
using florr::core::ConnectionId;
namespace limits = florr::net::candidate;

constexpr std::size_t socket_budget = 24, frame_budget = 8192, max_frames_per_second = 240;
constexpr std::string_view game_path = "/world/socket/world-map-0";
constexpr std::string_view latency_path = "/world/socket/world-latency";
constexpr std::string_view control_path = "/internal/admin/control";
constexpr std::string_view control_header = "x-florr-control";
constexpr std::string_view roster_after_header = "x-florr-roster-after";
constexpr std::string_view players_path = "/internal/admin/players";
constexpr std::string_view bulk_path = "/internal/admin/players/unlock";
constexpr std::string_view ids_header = "x-florr-player-ids";
constexpr std::string_view talents_header = "x-florr-fill-talents";
constexpr std::string_view admissions_path = "/internal/admin/admissions";
constexpr std::string_view admissions_open_path = "/internal/admin/admissions/open";
constexpr std::string_view admissions_close_path = "/internal/admin/admissions/close";

struct Asset {
  std::string type;
  std::string bytes;
};

class Gateway : public std::enable_shared_from_this<Gateway> {
 public:
  Gateway(asio::io_context& io, std::filesystem::path root, const std::filesystem::path& stage,
          unsigned short port,const std::filesystem::path& save_directory,
          const std::filesystem::path& guest_directory)
      : listener(io, {asio::ip::address_v4::loopback(), port}), root_(std::move(root)),guest_directory_(guest_directory) {
    const auto* mode=std::getenv("FLORR_PUBLIC_MULTIPLAYER");
    public_multiplayer_=mode && std::string_view(mode)=="1";
    if (public_multiplayer_ && !multiplayer())
      throw std::invalid_argument("Public multiplayer requires a dedicated guest store");
    const auto p = std::to_string(listener.local_endpoint().port());
    host = "localhost:" + p;
    origin = "http://" + host;
    csp = "default-src 'none'; script-src 'self' 'wasm-unsafe-eval'; style-src 'unsafe-inline'; "
          "img-src 'self' data: blob:; font-src 'self'; worker-src 'none'; form-action 'none'; "
          "frame-src 'none'; frame-ancestors 'none'; object-src 'none'; base-uri 'none'; "
          "connect-src 'self' ws://" + host;
    load_asset(stage, "/", "preview.html", "text/html; charset=utf-8", 32768);
    load_asset(stage, "/bootstrap.js", "bootstrap.js", "application/javascript", 32768);
    load_asset(stage, "/client.js", "client.js", "application/javascript", 2 * 1024 * 1024);
    load_asset(stage, "/client.wasm", "client.wasm", "application/wasm", 16 * 1024 * 1024);
    load_asset(stage, "/world/discovery/endpoint/latency/findEach/", "latency.json", "application/json", 16384);
    load_asset(stage, "/world/discovery/server/world-map-0", "server-map-0.json", "application/json", 16384);
    for (int index = 0; index < 10; ++index) {
      const auto n = std::to_string(index);
      load_asset(stage, "/world/discovery/endpoint/florrio-map-" + n + "-green/findEach/",
                 "map-" + n + ".json", "application/json", 16384);
    }
    assets.emplace("/healthz", Asset{"application/json",
      std::string("{\"ok\":true,\"build\":\"cf6185d2\",\"scope\":\"loopback\",\"singleGuest\":")
      +(multiplayer()?"false":"true")+(public_multiplayer_?",\"publicMultiplayer\":true":"")
      +",\"productionReady\":false}"});
    if (const char* raw = std::getenv("FLORR_CANDIDATE_ADMIN_TOKEN"); raw && *raw) {
      const std::string_view token(raw);
      if (token.size() != 64 || token.find_first_not_of("0123456789abcdef") != token.npos)
        throw std::invalid_argument("Invalid candidate admin token format");
      admin_bearer_ = "Bearer " + std::string(token);
    }
    if (multiplayer()) {
      namespace fs=std::filesystem;
      const auto status=fs::symlink_status(guest_directory_);
      if (save_directory.empty() || !fs::is_directory(status) ||
          (status.permissions() & (fs::perms::group_all | fs::perms::others_all)) != fs::perms::none ||
          fs::equivalent(save_directory,guest_directory_))
        throw std::invalid_argument("Multiplayer requires a dedicated private guest directory");
      for (const auto& entry:fs::directory_iterator(guest_directory_)) {
        const auto name=entry.path().filename().string();
        if (name.size()!=64 || name.find_first_not_of("0123456789abcdef")!=name.npos ||
            !fs::is_directory(entry.symlink_status()))
          throw std::invalid_argument("Unsafe candidate guest directory");
        // Existing guests remain readable after switching back to invitations.
        ++guest_count_;
      }
    }
    owner_.garden=std::make_unique<GardenAuthority>(root_,true,true,stage,multiplayer(),
                                                     /*initial_join_protection=*/true);
    using Timer = florr::app::candidate::TimedSuper;
    owner_.garden->shared_world()->timed_super.emplace(
        Timer::Clock::now(), Timer::interval_from(std::getenv("FLORR_CANDIDATE_SUPER_MINUTES")));
    if (!save_directory.empty()) owner_.save=std::make_unique<LocalPreviewSave>(save_directory);
    admin_.initialize(*owner_.garden->shared_world(),owner_.save.get());
    make_session(owner_);
  }

  void listen();
  bool multiplayer() const { return !guest_directory_.empty(); }
  bool claimed(ConnectionId connection) const { return games_.contains(connection); }
  LocalProofSession* session(ConnectionId connection) {
    const auto it=games_.find(connection);
    return it==games_.end() || !it->second ? nullptr : it->second->session.get();
  }
  LocalProofSession::Frames open(ConnectionId connection,std::span<const std::uint8_t> hello) {
    namespace cf=florr::wire::candidate::cf6185d2;
    auto& seat=games_.at(connection);
    if (seat) throw std::logic_error("Candidate connection already bound");
    auto* slot=&owner_;
    if (multiplayer()) {
      const auto token=cf::parse_guest_hello(hello).player_id;
      // Never give an unnamed public browser the owner slot, even on an
      // empty installation. Returning owners still use their original token.
      const bool initialize_owner=!public_multiplayer_ && token.empty() && !owner_.save->has_identity();
      if (!initialize_owner && !owner_.save->matches_token(token)) slot=&guest(token);
    }
    if (slot->connection.valid()) throw std::invalid_argument("Candidate account is already connected");
    if (public_multiplayer_ && slot!=&owner_) std::erase(idle_guests_,slot->guest_digest);
    try {
      auto frames=slot->session->open(connection,hello);
      seat=slot;
      slot->connection=connection;
      return frames;
    } catch (...) {
      if (public_multiplayer_ && slot!=&owner_) retire_guest(*slot);
      throw;
    }
  }
  void release(ConnectionId connection) {
    const auto it=games_.find(connection);
    if (it==games_.end()) return;
    auto* slot=it->second;
    // Do not leave a reconnectable half-closed save when a commit throws.
    if (slot) {
      slot->session->close(connection);
      slot->connection={};
    }
    games_.erase(it);
    if (public_multiplayer_ && slot && slot!=&owner_) {
      // Keep a small reconnect window, not one open SQLite database and
      // simulation actor for every historical guest. close() saved first.
      idle_guests_.push_back(slot->guest_digest);
      while (idle_guests_.size()>16) {
        auto idle=std::move(idle_guests_.front());
        idle_guests_.pop_front();
        retire_guest(*guests_.at(idle));
      }
    }
  }
  ConnectionId claim() {
    if (!admissions_open_ || (!public_multiplayer_ && games_.size()>=(multiplayer()?8u:1u)) ||
        next_connection == std::numeric_limits<std::uint32_t>::max()) return {};
    const auto connection=ConnectionId(++next_connection);
    games_.emplace(connection,nullptr);
    return connection;
  }
  bool advances_shared_world(ConnectionId connection) const {
    for (const auto& [id,slot]:games_) if (slot) return id==connection;
    return false;
  }

  bool admissions_enabled() const { return !admin_bearer_.empty(); }
  bool authenticate_admin(std::string_view supplied) const {
    return admissions_enabled() && supplied.size() == admin_bearer_.size() &&
           CRYPTO_memcmp(supplied.data(),admin_bearer_.data(),supplied.size()) == 0;
  }
  bool admissions_open() const { return admissions_open_; }
  void set_admissions(bool opened) { admissions_open_ = opened; }

  std::string control(std::string_view payload) {
    return admin_.execute(payload,*owner_.garden->shared_world(),owner_.save.get(),
      [this](const std::string& id,auto visit){visit_saves({id},visit);},
      [this](auto apply) {
        for (const auto& [_,member]:games_) if (member) apply(*member->session);
      });
  }

  std::string player_roster(std::string_view after) {
    // A public roster has no 128-guest ceiling. Bound SQLite opens per
    // request and page by opaque public ID, independent of cache lifetime.
    constexpr std::size_t page_size=100;
    std::set<std::string,std::less<>> requested;
    bool more=false;
    auto consider=[&](std::string id) {
      if (id.empty() || id<=after) return;
      requested.insert(std::move(id));
      if (requested.size()>page_size) {requested.erase(std::prev(requested.end())); more=true;}
    };
    if (owner_.save) consider(owner_.save->public_id());
    if (multiplayer()) {
      for (const auto& entry:std::filesystem::directory_iterator(guest_directory_)) {
        const auto key=entry.path().filename().string();
        if (key.size()==64 && key.find_first_not_of("0123456789abcdef")==key.npos &&
            std::filesystem::is_directory(entry.symlink_status()))
          consider("preview-"+key.substr(0,24));
      }
    }
    std::string json="{\"players\":[";
    const auto visit=[&](LocalPreviewSave& data,bool online) {
      const auto state=data.bulk_state();
      if (json.back()!='[') json+=',';
      // display_id and public_id have ASCII allowlists in the save reader.
      json+="{\"id\":\""+data.public_id()+"\",\"name\":\""+data.display_id()+"\",\"level\":"+
        std::to_string(data.actor()->player.level)+",\"online\":"+(online?"true":"false")+
        ",\"state\":\""+(state.pending?"queued":(state.applied || data.has_owner_entitlement())?"unlocked":"ready")+"\"}";
    };
    if (!requested.empty()) visit_saves(requested,visit);
    return json+"],\"next\":"+(more?"\""+*requested.rbegin()+"\"":"null")+"}";
  }
  static std::optional<std::vector<std::string>> bulk_ids(std::string_view input) {
    constexpr auto prefix=std::string_view("preview-");
    if (input.empty() || input.ends_with(',')) return {};
    std::vector<std::string> targets;
    std::set<std::string,std::less<>> seen;
    for (;;) {
      const auto comma=input.find(',');
      const auto part=input.substr(0,comma);
      if (targets.size()>=100 || part.size()!=32 || !part.starts_with(prefix) ||
          part.substr(prefix.size()).find_first_not_of("0123456789abcdef")!=part.npos ||
          !seen.emplace(part).second) return {};
      targets.emplace_back(part);
      if (comma==input.npos) break;
      input.remove_prefix(comma+1);
    }
    return targets;
  }
  std::string queue_bulk(const std::vector<std::string>& targets,bool talents) {
    std::set<std::string,std::less<>> requested(targets.begin(),targets.end());
    std::map<std::string,std::string_view,std::less<>> results;
    visit_saves(requested,[&](LocalPreviewSave& data,bool) {
      try {
        results[data.public_id()]=data.queue_bulk_grant(talents)?"queued":"notFound";
      } catch (const std::exception&) { results[data.public_id()]="unavailable"; }
    });
    std::string json="{\"results\":[";
    for (const auto& id:targets) {
      if (json.back()!='[') json+=',';
      const auto result=results.find(id);
      json+="{\"id\":\""+id+"\",\"state\":\""+
           std::string(result==results.end()?"notFound":result->second)+"\"}";
    }
    return json+"]}";
  }

  tcp::acceptor listener;
  std::map<std::string, Asset, std::less<>> assets;
  std::string host, origin, csp;
  std::size_t connected{},admitted{};
 private:
  struct Member {
    std::unique_ptr<GardenAuthority> garden;
    std::unique_ptr<LocalPreviewSave> save;
    std::unique_ptr<LocalProofSession> session;
    ConnectionId connection;
    std::string new_token,guest_digest;
    florr::core::AccountId account{1};
  };
  void retire_guest(Member& member) {
    if (member.connection.valid() || member.guest_digest.empty())
      throw std::logic_error("Cannot retire an active or owner guest");
    const auto& shared=member.garden->shared_world();
    shared->router->retire_persisted_account(member.account);
    shared->journals.erase(member.account);
    const auto key=member.guest_digest;
    guests_.erase(key);
  }
  void reserve_registration() {
    // Rate-limit new accounts only. A reconnect never spends a credit.
    const auto now=std::chrono::steady_clock::now();
    registration_credits_=std::min(64.,registration_credits_+
        std::chrono::duration<double>(now-last_registration_).count()/2.);
    last_registration_=now;
    if (registration_credits_<1.) throw std::runtime_error("Candidate registrations are busy");
    // Leave room for existing SQLite saves and journals. Fail closed on
    // filesystems without free-space reporting; never delete a saved guest.
    const auto space=std::filesystem::space(guest_directory_);
    if (space.available==std::uintmax_t(-1) || space.available<512u*1024*1024)
      throw std::runtime_error("Low guest storage");
    registration_credits_-=1.;
  }
  template<typename Visit>
  void visit_saves(const std::set<std::string,std::less<>>& requested,Visit visit) {
    std::set<std::string,std::less<>> seen;
    auto useful=[&](LocalPreviewSave* data,bool online) {
      if (!data || !data->actor() || data->needs_nickname() ||
          (!requested.empty() && !requested.contains(data->public_id())) ||
          !seen.insert(data->public_id()).second) return;
      visit(*data,online);
    };
    useful(owner_.save.get(),owner_.connection.valid());
    for (auto& [key,member]:guests_) useful(member->save.get(),member->connection.valid());
    if (!multiplayer()) return;
    namespace fs=std::filesystem;
    for (const auto& entry:fs::directory_iterator(guest_directory_)) {
      const auto key=entry.path().filename().string();
      if (key.size()!=64 || key.find_first_not_of("0123456789abcdef")!=key.npos ||
          guests_.contains(key) || (!requested.empty() && !requested.contains("preview-"+key.substr(0,24))) ||
          !fs::is_directory(entry.symlink_status()) ||
          !fs::is_regular_file(fs::symlink_status(entry.path()/LocalPreviewSave::database_filename))) continue;
      // Cached accounts are already using this SQLite handle. Offline
      // entries can be opened transiently only under the configured guest root.
      try {
        LocalPreviewSave saved(entry.path());
        if (saved.matches_directory(key)) useful(&saved,false);
      } catch (const std::exception&) {
        // Fail closed for an unreadable or invalid save; don't expose its filesystem path.
      }
    }
  }

  void make_session(Member& member) {
    if (!member.save) {
      member.session=std::make_unique<LocalProofSession>(*member.garden,true,
        LocalProofSession::AdmitGuest{},LocalProofSession::SaveActor{},LocalProofSession::Journal::Commit{},
        LocalProofSession::ChooseName{},LocalProofSession::SaveActor{},true);
      return;
    }
    member.session=std::make_unique<LocalProofSession>(*member.garden,true,
      [&member](std::string_view token) {
        auto admission=member.save->authorize(token,member.new_token);
        member.new_token.clear();
        if (member.save->apply_bulk_grant(*member.garden->world().catalog()) || member.save->needs_admin_resume()) {
          member.garden->detach_for_bulk_resume();
          member.save->confirm_admin_resume();
        }
        if (!member.garden->player()) {
          if (const auto& actor=member.save->actor())
            member.garden->prepare_persistent_resume(actor->map,actor->map_hash,actor->player);
          else member.garden->prepare_persistent_name(admission.display_name);
        }
        return LocalProofSession::GuestProfile{std::move(admission.token),std::move(admission.public_id),
          std::move(admission.display_name),member.save->progress(*member.garden->world().catalog()),
          member.save->needs_nickname(),member.save->full_owner_unlock(),member.save->preferences(),
          member.save->talent_presets(),member.save->bulk_state().applied!=0,member.save->equipment_presets()};
      },
      [&member](const auto& world,const auto& actor){member.save->record(world,actor);},
      [&member](const auto& progress){member.save->record_progress(progress);},
      [&member](const auto& name){return member.save->choose_nickname(name);},
      [&member](const auto& world,const auto& actor){member.save->record_death(world,actor);},true,
      [&member](const auto& options){member.save->record_preferences(options);},
      [&member](const auto& presets){member.save->record_talent_presets(presets);},
      [&member](const auto& presets){member.save->record_equipment_presets(presets);});
    if (multiplayer()) member.session->enable_team_play(
      [this,&member](const auto& chat) { relay_chat(member,chat); });
    if (public_multiplayer_) member.session->enable_scheduled_fresh_ready();
  }
  Member& guest(std::string_view token) {
    namespace fs=std::filesystem;
    if (token.empty()) {
      if (public_multiplayer_) reserve_registration();
      else if (guest_count_>=guest_budget) throw std::invalid_argument("Candidate guest limit reached");
    }
    if (!token.empty() && !LocalPreviewSave::valid_guest_token(token))
      throw std::invalid_argument("Unknown candidate guest");
    const auto generated=token.empty() ? LocalPreviewSave::allocate_guest_token() : std::string{};
    const auto digest=florr::core::sha256_hex(token.empty() ? std::string_view(generated) : token);
    if (const auto cached=guests_.find(digest); cached!=guests_.end()) return *cached->second;
    const auto directory=guest_directory_/digest;
    if (token.empty()) {
      if (!fs::create_directory(directory)) throw std::runtime_error("Candidate guest slot already used");
      fs::permissions(directory,fs::perms::owner_all,fs::perm_options::replace);
      ++guest_count_;
    } else if (!fs::is_directory(fs::symlink_status(directory)) ||
               !fs::is_regular_file(fs::symlink_status(directory/LocalPreviewSave::database_filename))) {
      throw std::invalid_argument("Unknown candidate guest");
    }
    auto account=std::make_unique<Member>();
    account->new_token=generated;
    account->save=std::make_unique<LocalPreviewSave>(directory);
    if (!token.empty() && !account->save->matches_token(token)) throw std::invalid_argument("Unknown candidate guest");
    // Guest eviction must never cause two live users to share a game ID.
    // next_connection is itself bounded to uint32_t and advances before open.
    account->account=florr::core::AccountId(++next_account_);
    account->guest_digest=digest;
    account->garden=std::make_unique<GardenAuthority>(owner_.garden->shared_world(),account->account);
    make_session(*account);
    return *guests_.emplace(digest,std::move(account)).first->second;
  }
  void relay_chat(Member& member,const florr::wire::candidate::cf6185d2::CandidateChat& chat) {
    const auto sender=member.garden->player();
    if (!sender || !sender->alive || (chat.channel!=0 && chat.channel!=4) || !chat.target.empty()) return;
    const auto line=std::string(chat.channel==4 ? "[Map] " : "")+sender->name+
      " (#"+member.session->public_chat_tag()+"): "+chat.text;
    for (const auto& [connection,peer]:games_) {
      if (!peer || &peer->garden->world()!=&member.garden->world() || !peer->session->active() ||
          (peer!=&member && !peer->session->receives_room_chat())) continue;
      const auto receiver=peer->garden->player();
      if (!receiver || !receiver->alive || (chat.channel==0 &&
          (sender->position-receiver->position).squared_length()>1800.*1800.)) continue;
      peer->session->inbox_chat(line);
    }
  }

  void load_asset(const std::filesystem::path& stage, std::string route, std::string_view name,
                  std::string type, std::size_t limit) {
    const auto path = stage / name;
    const auto bytes = std::filesystem::file_size(path);
    if (!std::filesystem::is_regular_file(path) || !bytes || bytes > limit)
      throw std::runtime_error("Invalid generated preview asset");
    std::ifstream in(path, std::ios::binary);
    std::string content(static_cast<std::size_t>(bytes), '\0');
    if (!in.read(content.data(), static_cast<std::streamsize>(bytes)) || in.peek() != EOF)
      throw std::runtime_error("Invalid generated preview asset");
    assets.emplace(std::move(route), Asset{std::move(type), std::move(content)});
  }
  std::filesystem::path root_;
  std::filesystem::path guest_directory_;
  static constexpr std::size_t guest_budget=128;
  std::size_t guest_count_{};
  bool public_multiplayer_{};
  std::uint64_t next_account_{1};
  std::deque<std::string> idle_guests_;
  double registration_credits_{64.};
  std::chrono::steady_clock::time_point last_registration_{std::chrono::steady_clock::now()};
  Member owner_;
  std::map<std::string,std::unique_ptr<Member>,std::less<>> guests_;
  std::map<ConnectionId,Member*> games_;
  std::uint32_t next_connection{};
  limits::PreviewAdmin admin_;
  std::string admin_bearer_;
  bool admissions_open_{true};
};

class Peer : public std::enable_shared_from_this<Peer> {
 public:
  Peer(std::shared_ptr<Gateway> gateway, tcp::socket socket)
      : gateway_owner_(std::move(gateway)), gateway_(*gateway_owner_), socket_(std::move(socket)), tick_(socket_.get_executor()) {
    ++gateway_.connected;
    parser_.header_limit(4096);
    parser_.body_limit(0);
  }

  void start() {
    socket_.next_layer().expires_after(5s);
    http::async_read(socket_.next_layer(), read_, parser_,
                     [self = shared_from_this()](beast::error_code ec, std::size_t) {
                       if (ec) self->stop();
                       else self->request();
                     });
  }
  ~Peer() {
    if (!closed_) stop();
  }

 private:
  void request() {
    const auto& request = parser_.get();
    if (request.count(http::field::host) != 1 || request.count(http::field::origin) > 1 ||
        request[http::field::host] != gateway_.host ||
        (request.count(http::field::origin) && request[http::field::origin] != gateway_.origin) ||
        request.version() != 11) {
      return respond(http::status::forbidden);
    }
    const auto target = request.target();
    if (target == admissions_path || target == admissions_open_path || target == admissions_close_path ||
        target==players_path || target==bulk_path || target==control_path) {
      if (!gateway_.admissions_enabled()) return respond(http::status::not_found);
      const auto auth = request[http::field::authorization];
      if (request.count(http::field::origin) || request.count(http::field::upgrade) ||
          request.count(http::field::authorization) != 1 || read_.size() ||
          !gateway_.authenticate_admin(std::string_view(auth.data(),auth.size())))
        return respond(http::status::forbidden);
      const auto expected = target == admissions_path || target==players_path ? http::verb::get : http::verb::post;
      if (request.method() != expected) return respond(http::status::method_not_allowed);
      if (target==control_path) {
        if (request.count(control_header)!=1) return respond(http::status::bad_request);
        try {return respond_json(gateway_.control(request[control_header]));}
        catch (const std::exception&) {return respond(http::status::service_unavailable);}
      }
      if (target==players_path || target==bulk_path) {
        try {
          if (target==players_path) {
            const auto count=request.count(roster_after_header);
            const auto after=request[roster_after_header];
            if (count && (count!=1 || after.size()!=32 || !Gateway::bulk_ids(after)))
              return respond(http::status::bad_request);
            return respond_json(gateway_.player_roster(after));
          }
          if (request.count(ids_header)!=1 || request.count(talents_header)!=1)
            return respond(http::status::bad_request);
          const auto ids=Gateway::bulk_ids(request[ids_header]);
          const auto talents=request[talents_header];
          if (!ids || (talents!="0" && talents!="1")) return respond(http::status::bad_request);
          return respond_json(gateway_.queue_bulk(*ids,talents=="1"));
        } catch (const std::exception&) { return respond(http::status::service_unavailable); }
      }
      if (target != admissions_path) gateway_.set_admissions(target == admissions_open_path);
      static const Asset opened{"application/json", R"({"ok":true,"admissionsOpen":true})"};
      static const Asset closed{"application/json", R"({"ok":true,"admissionsOpen":false})"};
      return respond(http::status::ok,gateway_.admissions_open() ? &opened : &closed);
    }
    if (request.count(http::field::authorization)) return respond(http::status::forbidden);
    if (request.method() != http::verb::get && request.method() != http::verb::head)
      return respond(http::status::method_not_allowed);
    if (ws::is_upgrade(request)) {
      if (request.method() != http::verb::get || request[http::field::origin] != gateway_.origin ||
          request.count(http::field::sec_websocket_protocol) || read_.size())
        return respond(http::status::forbidden);
      if (target == game_path) {
        connection_ = gateway_.claim();
        if (!connection_.valid()) return respond(http::status::service_unavailable);
      } else if (target == latency_path) {
        latency_ = true;
      } else {
        return respond(http::status::not_found);
      }
      socket_.next_layer().expires_never();
      socket_.set_option(ws::stream_base::timeout{5s, limits::pending_idle, false});
      socket_.read_message_max(frame_budget);
      socket_.binary(true);
      socket_.async_accept(request, [self = shared_from_this()](beast::error_code ec) {
        if (ec) self->stop();
        else {
          self->read_frame();
          if (self->connection_.valid()) self->arm_tick();
        }
      });
      return;
    }
    if (request.count(http::field::upgrade)) return respond(http::status::bad_request);
    const auto it = gateway_.assets.find(std::string_view(target.data(), target.size()));
    if (it == gateway_.assets.end()) return respond(http::status::not_found);
    return respond(http::status::ok, &it->second, request.method() == http::verb::head);
  }

  void respond_json(std::string json) {
    json_response_=Asset{"application/json",std::move(json)};
    respond(http::status::ok,&json_response_);
  }
  void respond(http::status status, const Asset* asset = nullptr, bool head = false) {
    const auto make_headers = [&](auto& res) {
      res.set(http::field::cache_control, "no-store");
      res.set("Content-Security-Policy", gateway_.csp);
      res.set("X-Content-Type-Options", "nosniff");
      res.set("Referrer-Policy", "no-referrer");
      res.set("Cross-Origin-Resource-Policy", "same-origin");
      res.keep_alive(false);
    };
    if (!asset || head) {
      auto response = std::make_shared<http::response<http::empty_body>>(status, 11);
      make_headers(*response);
      if (asset) response->set(http::field::content_type, asset->type);
      response->content_length(asset ? asset->bytes.size() : 0);
      http::async_write(socket_.next_layer(), *response,
                        [self = shared_from_this(), response](beast::error_code, std::size_t) {
                          self->stop();
                        });
      return;
    }
    auto response = std::make_shared<http::response<http::buffer_body>>(status, 11);
    make_headers(*response);
    response->set(http::field::content_type, asset->type);
    response->content_length(asset->bytes.size());
    response->body().data = const_cast<char*>(asset->bytes.data());  // Beast's non-owning write view.
    response->body().size = asset->bytes.size();
    response->body().more = false;
    http::async_write(socket_.next_layer(), *response,
                      [self = shared_from_this(), response](beast::error_code, std::size_t) {
                        self->stop();
                      });
  }

  void read_frame() {
    socket_.async_read(read_, [self = shared_from_this()](beast::error_code ec, std::size_t) {
      if (ec) self->stop();
      else self->frame();
    });
  }

  void frame() {
    // A read completion may already be queued when a write or timer closes
    // this peer. Never let it open or feed the replacement guest's session.
    if (closed_ || (!latency_ && !gateway_.claimed(connection_))) return stop();
    try {
      if (!socket_.got_binary() || read_.size() < 1 || read_.size() > frame_budget)
        return stop();
      const auto now = std::chrono::steady_clock::now();
      if (now - second_ >= 1s) {
        second_ = now;
        rate_ = 0;
      }
      if (++rate_ > max_frames_per_second || limits::age_expired(exchanged_hello_, now - created_))
        return stop();
      const auto* data = static_cast<const std::uint8_t*>(read_.data().data());
      const std::span<const std::uint8_t> frame(data, read_.size());
      LocalProofSession::Frames frames;
      if (latency_) {
        if (frame.size() != 1 || frame[0] != 0) return stop();
        frames = {{0}};
      } else if (!exchanged_hello_) {
        frames = gateway_.open(connection_, frame);
        // Give mobile handoffs one ping interval of grace. Silent clients
        // still release the slot; latency sockets never reach this branch.
        socket_.set_option(ws::stream_base::timeout{5s, limits::game_idle, true});
        exchanged_hello_ = true;
        ++gateway_.admitted;
      } else {
        frames = gateway_.session(connection_)->receive(connection_, frame);
      }
      read_.consume(read_.size());
      if (send_frames(std::move(frames))) read_frame();
    } catch (const std::exception&) {
      // Request data and identity never enter logs.
      stop();
    }
  }

  bool send_frames(LocalProofSession::Frames frames) {
    if (closed_) return false;
    if (!output_.append(std::move(frames), exchanged_hello_)) {
      stop();
      return false;
    }
    if (!writing_ && !output_.empty()) write_frame();
    return true;
  }

  void write_frame() {
    if (closed_ || output_.empty()) return;
    writing_=true;
    socket_.async_write(asio::buffer(output_.front()),
                        [self=shared_from_this()](beast::error_code ec,std::size_t) {
                          if (ec) {self->stop();return;}
                          self->output_.pop_front();
                          self->writing_=false;
                          self->write_frame();
                        });
  }

  void arm_tick(std::chrono::steady_clock::time_point previous = std::chrono::steady_clock::now()) {
    if (closed_) return;
    tick_.expires_at(limits::next_tick(previous, std::chrono::steady_clock::now()));
    tick_.async_wait([self=shared_from_this()](beast::error_code ec){
      if (ec || self->closed_) return;
      try {
        if (!self->gateway_.claimed(self->connection_) ||
            limits::age_expired(self->exchanged_hello_, std::chrono::steady_clock::now()-self->created_))
          return self->stop();
        if (self->exchanged_hello_ && !self->send_frames(self->gateway_.session(self->connection_)->advance(
            self->gateway_.advances_shared_world(self->connection_)))) return;
        self->arm_tick(self->tick_.expiry());
      } catch (const std::exception&) {self->stop();}
    });
  }

  void stop() noexcept {
    if (closed_) return;
    closed_ = true;
    if (connection_.valid()) {
      try {
        gateway_.release(connection_);
      } catch (...) {
        // Leave the slot unavailable following a simulation error.
      }
    }
    if (exchanged_hello_) --gateway_.admitted;
    --gateway_.connected;
    beast::error_code ignored;
    tick_.cancel(ignored);
    socket_.next_layer().socket().close(ignored);
  }

  std::shared_ptr<Gateway> gateway_owner_;
  Gateway& gateway_;
  ws::stream<beast::tcp_stream> socket_;
  asio::steady_timer tick_;
  beast::flat_buffer read_{frame_budget};
  http::request_parser<http::empty_body> parser_;
  ConnectionId connection_;
  limits::Outbox output_;
  Asset json_response_;
  std::size_t rate_{};
  bool writing_{};
  const std::chrono::steady_clock::time_point created_ = std::chrono::steady_clock::now();
  std::chrono::steady_clock::time_point second_ = created_;
  bool exchanged_hello_{}, closed_{}, latency_{};
};

void Gateway::listen() {
  listener.async_accept([self = shared_from_this()](beast::error_code ec, tcp::socket socket) {
    if (!ec) {
      // Bound HTTP, latency probes and greetings independently of admitted
      // players. The game idle, frame, rate and output budgets remain active.
      const auto transient=self->connected-(self->public_multiplayer_ ? self->admitted : 0);
      if (transient < socket_budget) std::make_shared<Peer>(self, std::move(socket))->start();
    }
    if (self->listener.is_open()) self->listen();
  });
}

unsigned short port_from(std::string_view text) {
  unsigned value = 0;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc{} || end != text.data() + text.size() || value > 65535)
    throw std::invalid_argument("Invalid loopback port");
  return static_cast<unsigned short>(value);
}
}  // namespace

int main(int argc, char** argv) {
  constexpr std::string_view help =
      "usage: world_cf6185d2_local_gateway REPO_ROOT GENERATED_ASSETS PORT [PRIVATE_SAVE_DIRECTORY [PRIVATE_GUEST_DIRECTORY]]\n"
      "Development only; listen on 127.0.0.1. PORT=0 chooses a free port.\n"
      "Start using tools/candidate/local-gateway.mjs to verify browser assets.\n";
  if (argc == 2 && std::string_view(argv[1]) == "--help") {
    std::cout << help;
    return 0;
  }
  if (argc < 4 || argc > 6) { std::cerr << help; return 2; }
  try {
    asio::io_context context(1);
    auto gateway = std::make_shared<Gateway>(context, argv[1], argv[2], port_from(argv[3]), argc>=5 ? argv[4] : "", argc==6 ? argv[5] : "");
    gateway->listen();
    // All callbacks run on the one world thread. No proxy and no external connections.
    std::cout << gateway->origin << std::endl;
    context.run();
  } catch (const std::exception& error) {
    std::cerr << "Candidate local gateway: " << error.what() << '\n';
    return 1;
  }
}
