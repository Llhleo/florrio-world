#include "candidate_garden_session.hpp"
#include "net/candidate/gateway_limits.hpp"
#include "app/candidate/cf6185d2_local_save.hpp"

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/beast/websocket.hpp>
#include <openssl/crypto.h>

#include <charconv>
#include <filesystem>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <string_view>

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
          unsigned short port,const std::filesystem::path& save_directory)
      : listener(io, {asio::ip::address_v4::loopback(), port}), root_(std::move(root)) {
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
      "{\"ok\":true,\"build\":\"cf6185d2\",\"scope\":\"loopback\","
      "\"singleGuest\":true,\"productionReady\":false}"});
    if (const char* raw = std::getenv("FLORR_CANDIDATE_ADMIN_TOKEN"); raw && *raw) {
      const std::string_view token(raw);
      if (token.size() != 64 || token.find_first_not_of("0123456789abcdef") != token.npos)
        throw std::invalid_argument("Invalid candidate admin token format");
      admin_bearer_ = "Bearer " + std::string(token);
    }
    // Test data only. Fail at startup rather than take a WebSocket that cannot play.
    garden_ = std::make_unique<GardenAuthority>(root_,true,true,stage);
    if (save_directory.empty()) session_=std::make_unique<LocalProofSession>(*garden_,true,
        LocalProofSession::AdmitGuest{},LocalProofSession::SaveActor{},LocalProofSession::Journal::Commit{},
        LocalProofSession::ChooseName{},LocalProofSession::SaveActor{},true);
    else {
      save_=std::make_unique<LocalPreviewSave>(save_directory);
      session_=std::make_unique<LocalProofSession>(*garden_,true,
        [this](std::string_view guest) {
          auto admission=save_->authorize(guest);
          if (!garden_->player()) {
            if (const auto& actor=save_->actor())
              garden_->prepare_persistent_resume(actor->map,actor->map_hash,actor->player);
            else garden_->prepare_persistent_name(admission.display_name);
          }
          return LocalProofSession::GuestProfile{std::move(admission.token),std::move(admission.public_id),
                                                  std::move(admission.display_name),
                                                  save_->progress(*garden_->world().catalog()),
                                                  save_->needs_nickname(),save_->full_owner_unlock(),save_->preferences(),save_->talent_presets()};
        },
        [this](const auto& world,const auto& actor){save_->record(world,actor);},
        [this](const auto& progress){save_->record_progress(progress);},
        [this](const auto& name){return save_->choose_nickname(name);},
        [this](const auto& world,const auto& actor){save_->record_death(world,actor);},true,
        [this](const auto& options){save_->record_preferences(options);},
        [this](const auto& presets){save_->record_talent_presets(presets);});
    }
  }

  void listen();

  void release(ConnectionId connection) {
    if (connection != game) return;
    session_->close(connection);
    game = {};
  }
  LocalProofSession& session() { return *session_; }
  ConnectionId claim() {
    if (!admissions_open_ || game.valid() || next_connection == std::numeric_limits<std::uint32_t>::max())
      return {};
    game = ConnectionId(++next_connection);
    return game;
  }

  bool admissions_enabled() const { return !admin_bearer_.empty(); }
  bool authenticate_admin(std::string_view supplied) const {
    return admissions_enabled() && supplied.size() == admin_bearer_.size() &&
           CRYPTO_memcmp(supplied.data(),admin_bearer_.data(),supplied.size()) == 0;
  }
  bool admissions_open() const { return admissions_open_; }
  void set_admissions(bool opened) { admissions_open_ = opened; }

  tcp::acceptor listener;
  std::map<std::string, Asset, std::less<>> assets;
  std::string host, origin, csp;
  std::size_t connected{};
  ConnectionId game;
 private:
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
  std::unique_ptr<GardenAuthority> garden_;
  std::unique_ptr<LocalPreviewSave> save_;
  std::unique_ptr<LocalProofSession> session_;
  std::uint32_t next_connection{};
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
    if (target == admissions_path || target == admissions_open_path || target == admissions_close_path) {
      if (!gateway_.admissions_enabled()) return respond(http::status::not_found);
      const auto auth = request[http::field::authorization];
      if (request.count(http::field::origin) || request.count(http::field::upgrade) ||
          request.count(http::field::authorization) != 1 || read_.size() ||
          !gateway_.authenticate_admin(std::string_view(auth.data(),auth.size())))
        return respond(http::status::forbidden);
      const auto expected = target == admissions_path ? http::verb::get : http::verb::post;
      if (request.method() != expected) return respond(http::status::method_not_allowed);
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
    if (closed_ || (!latency_ && connection_ != gateway_.game)) return stop();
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
        frames = gateway_.session().open(connection_, frame);
        // Give mobile handoffs one ping interval of grace. Silent clients
        // still release the slot; latency sockets never reach this branch.
        socket_.set_option(ws::stream_base::timeout{5s, limits::game_idle, true});
        exchanged_hello_ = true;
      } else {
        frames = gateway_.session().receive(connection_, frame);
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

  void arm_tick() {
    if (closed_) return;
    tick_.expires_after(50ms);
    tick_.async_wait([self=shared_from_this()](beast::error_code ec){
      if (ec || self->closed_) return;
      try {
        if (self->gateway_.game!=self->connection_ ||
            limits::age_expired(self->exchanged_hello_, std::chrono::steady_clock::now()-self->created_))
          return self->stop();
        if (self->exchanged_hello_ && !self->send_frames(self->gateway_.session().advance())) return;
        self->arm_tick();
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
  std::size_t rate_{};
  bool writing_{};
  const std::chrono::steady_clock::time_point created_ = std::chrono::steady_clock::now();
  std::chrono::steady_clock::time_point second_ = created_;
  bool exchanged_hello_{}, closed_{}, latency_{};
};

void Gateway::listen() {
  listener.async_accept([self = shared_from_this()](beast::error_code ec, tcp::socket socket) {
    if (!ec) {
      if (self->connected < socket_budget) std::make_shared<Peer>(self, std::move(socket))->start();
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
      "usage: world_cf6185d2_local_gateway REPO_ROOT GENERATED_ASSETS PORT [PRIVATE_SAVE_DIRECTORY]\n"
      "Development only; listen on 127.0.0.1. PORT=0 chooses a free port.\n"
      "Start using tools/candidate/local-gateway.mjs to verify browser assets.\n";
  if (argc == 2 && std::string_view(argv[1]) == "--help") {
    std::cout << help;
    return 0;
  }
  if (argc != 4 && argc != 5) { std::cerr << help; return 2; }
  try {
    asio::io_context context(1);
    auto gateway = std::make_shared<Gateway>(context, argv[1], argv[2], port_from(argv[3]), argc==5 ? argv[4] : "");
    gateway->listen();
    // All callbacks run on the one world thread. No proxy and no external connections.
    std::cout << gateway->origin << std::endl;
    context.run();
  } catch (const std::exception& error) {
    std::cerr << "Candidate local gateway: " << error.what() << '\n';
    return 1;
  }
}
