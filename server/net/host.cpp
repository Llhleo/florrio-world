#include "app/admin.hpp"
#include "app/performance.hpp"
#include "app/session.hpp"
#include "app/world_router.hpp"
#include "app/startup.hpp"
#include "catalog/build_info.hpp"
#include "core/hash.hpp"
#include "core/json.hpp"
#include "net/dev_routes.hpp"
#include "net/account_routes.hpp"

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <openssl/crypto.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <random>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
using tcp = asio::ip::tcp;

struct Host;
struct Connection : std::enable_shared_from_this<Connection> {
  websocket::stream<beast::tcp_stream> ws;
  beast::flat_buffer buffer;
  http::request_parser<http::string_body> parser;
  http::request<http::string_body> request;
  asio::steady_timer timer;
  asio::steady_timer write_deadline;
  florr::app::Session app;
  Host& host;
  std::deque<florr::app::Bytes> outgoing;
  std::size_t queued_bytes{};
  bool stopped{}, closing{}, latency{}, upgraded{};
  websocket::close_code close_code{websocket::close_code::protocol_error};
  std::uint64_t id;
  Connection(tcp::socket socket, Host& host, std::uint64_t id);
  void start();
  void account_response(unsigned status, std::string body);
  void read();
  void schedule();
  void deliver(florr::app::Result result);
  void write();
  void close();
  void stop();
};
struct Host {
  asio::io_context io{1};
  tcp::acceptor listener;
  florr::store::Guests guests;
  florr::world::WorldInstance world;
  florr::app::WorldRouter router;
  florr::app::Sessions sessions;
  asio::steady_timer world_timer;
  std::optional<florr::app::AdminPerformance> admin_performance;
  const florr::app::StartupIdentity& startup;
  florr::core::Intervals intervals;
  florr::net::DevAccess dev;
  std::set<std::shared_ptr<Connection>> connections;
  std::uint64_t next_id{1}, accepted{}, closed{}, websocket_accepted{}, websocket_closed{};
  std::string origin;
  bool manual_clock{};
  std::int64_t publish_elapsed{};
  std::uint64_t queue_overflows{}, projection_failures{};
  std::size_t maximum_queued_bytes{}, maximum_queued_frames{};
  std::size_t ecology_budget{};
  std::size_t account_requests{};
  std::string account_origin;
  // Only allocate a password worker when this service is explicitly enabled.
  std::unique_ptr<asio::thread_pool> account_workers;
  ~Host() { if (account_workers) account_workers->join(); }
  // Monotonic wall-clock counters separate simulation cost, projection cost,
  // and event-loop scheduling delay on the single-threaded host.
  std::uint64_t measured_steps{}, over_budget_steps{}, simulation_total_us{}, projection_total_us{};
  std::uint64_t max_step_us{}, max_simulation_us{}, max_projection_us{}, max_timer_late_us{};
  static std::uint64_t elapsed_us(std::chrono::steady_clock::duration duration) {
    return static_cast<std::uint64_t>(std::max<std::int64_t>(0,
        std::chrono::duration_cast<std::chrono::microseconds>(duration).count()));
  }
  const bool throttle_idle = env_enabled("WORLD_THROTTLE_IDLE");
  static bool env_enabled(const char* key) {
    const auto* value = std::getenv(key);
    return value && std::string_view(value) == "1";
  }
  Host(unsigned short port, std::filesystem::path database, std::string origin,
       const florr::app::StartupIdentity& startup)
      : listener(io, {asio::ip::address_v4::loopback(), port}), guests(database),
        world(florr::core::WorldInstanceId(1), startup.garden, 1, startup.content),
        router(world, startup.content, startup.simulation_threads),
        sessions(guests, &world, "w2-local-pickup/1:" + startup.rules.identity().sha256, &router,
                 florr::auth::PasskeyConfig::for_origin(origin),
                 env_enabled("WORLD_REQUIRE_PLAYER_ID"), env_enabled("WORLD_QUICK_START_MAPS")),
        world_timer(io), startup(startup), intervals(startup.intervals), origin(std::move(origin)) {
    if (!startup.garden) {
      throw std::runtime_error("The host requires a compiled Garden map");
    }
    if (const auto* value = std::getenv("WORLD_ECOLOGY_BUDGET")) {
      std::size_t consumed{};
      ecology_budget = std::stoul(value, &consumed);
      if (consumed != std::string_view(value).size() || ecology_budget < 512 ||
          ecology_budget > 4096) {
        throw std::runtime_error("WORLD_ECOLOGY_BUDGET must be between 512 and 4096");
      }
      std::cout << "{\"event\":\"ecology-budget\",\"perMap\":" << ecology_budget << "}" << std::endl;
    }
    florr::world::CombatRules combat_rules;
#ifdef WORLD_DEVELOPMENT
    combat_rules.experimental_petal_hitboxes =
        env_enabled("WORLD_PREVIEW_EXPERIMENTAL_PETAL_HITBOXES");
    if (combat_rules.experimental_petal_hitboxes) {
      std::cout << "{\"event\":\"experimental-petal-hitboxes\"}" << std::endl;
    }
#endif
    combat_rules.orbit_speed = startup.rules.numeric_parameter("combat.orbit_speed");
    combat_rules.neutral_radius = startup.rules.numeric_parameter("combat.neutral_radius");
    combat_rules.attack_radius = startup.rules.numeric_parameter("combat.attack_radius");
    combat_rules.defend_radius = startup.rules.numeric_parameter("combat.defend_radius");
    combat_rules.pickup_radius = startup.rules.numeric_parameter("combat.pickup_radius");
    combat_rules.mob_speed = startup.rules.numeric_parameter("combat.mob_speed");
    combat_rules.mob_aggro_radius = startup.rules.numeric_parameter("combat.mob_aggro_radius");
    combat_rules.projectile_speed = startup.rules.numeric_parameter("combat.projectile_speed");
    combat_rules.projectile_lifetime =
        startup.rules.numeric_parameter("combat.projectile_lifetime");
    combat_rules.missile_activation = startup.rules.numeric_parameter("combat.missile_activation");
    combat_rules.rose_activation = startup.rules.numeric_parameter("combat.rose_activation");
    combat_rules.rose_heal = startup.rules.numeric_parameter("combat.rose_heal");
    combat_rules.respawn_protection = startup.rules.numeric_parameter("combat.respawn_protection");
    const auto world_index = startup.map_path.parent_path() / "index.json";
    if (!std::filesystem::exists(world_index)) {
      throw std::runtime_error("The world map index is missing");
    }
    router.load_maps(world_index);
    router.set_initializer([this, combat_rules](florr::world::WorldInstance& instance) {
      configure_instance(instance, combat_rules);
    });
    configure_instance(world, combat_rules);
    if (env_enabled("WORLD_ENABLE_PASSWORD_ACCOUNTS")) {
      const auto* configured = std::getenv("WORLD_ACCOUNT_ORIGIN");
      account_origin = florr::auth::PasskeyConfig::for_origin(configured && *configured
          ? std::string(configured) : this->origin).origin;
      if (account_origin.empty()) throw std::runtime_error("An exact HTTPS account origin is required");
      guests.enable_password_accounts();
      account_workers = std::make_unique<asio::thread_pool>(1);
    }
    configure_dev_access();
    schedule_world(asio::steady_timer::clock_type::now() +
                   std::chrono::nanoseconds(intervals.simulation_step));
  }
  void configure_instance(florr::world::WorldInstance& instance,
                          const florr::world::CombatRules& combat_rules) {
    instance.set_combat_rules(combat_rules);
    // Keep the configured base; only extra high-zone spawns can use this reserve.
    if (ecology_budget) instance.set_ecology_budget(ecology_budget, 768);
    std::random_device entropy;
    std::ostringstream epoch;
    for (int i = 0; i < 4; ++i) {
      epoch << std::hex << std::setw(8) << std::setfill('0') << entropy();
    }
    instance.set_drop_epoch(epoch.str());
    instance.set_base_drop_multiplier_handler([this] { return guests.base_drop_multiplier(); });
    instance.set_high_zone_density_handler([this] { return guests.high_zone_density_percent(); });
    instance.set_pickup_handler(
        [this](auto account, const auto& drop) { return sessions.commit_pickup(account, drop); });
    instance.set_mob_defeat_handler(
        [this](const auto& defeat) { return sessions.commit_mob_defeat(defeat); });
    instance.set_checkpoint_handler([this](auto account, const auto& progress) {
      return sessions.commit_checkpoint(account, progress);
    });
  }
  void configure_dev_access();
  void schedule_world(asio::steady_timer::time_point deadline) {
    world_timer.expires_at(deadline);
    world_timer.async_wait([this, deadline](beast::error_code error) {
      if (error) {
        return;
      }
      if (!manual_clock) {
        max_timer_late_us = std::max(max_timer_late_us,
            elapsed_us(asio::steady_timer::clock_type::now() - deadline));
        advance_world(1);
      }
      const auto interval = std::chrono::nanoseconds(intervals.simulation_step);
      const auto next = deadline + interval;
      const auto now = asio::steady_timer::clock_type::now();
      // Rebase a missed deadline and let the event loop dispatch the next
      // step. A late step does not need another full interval of idle time.
      schedule_world(std::max(next, now));
    });
  }
  void advance_world(std::size_t steps) {
    for (std::size_t step = 0; step < steps; ++step) {
      const auto step_start = std::chrono::steady_clock::now();
      router.step(static_cast<double>(intervals.simulation_step) / 1e9, throttle_idle && !manual_clock);
      const auto simulation_end = std::chrono::steady_clock::now();
      const auto simulation_us = elapsed_us(simulation_end - step_start);
      const auto record_step = [&](std::uint64_t projection_us) {
        ++measured_steps;
        simulation_total_us += simulation_us;
        projection_total_us += projection_us;
        max_simulation_us = std::max(max_simulation_us, simulation_us);
        max_projection_us = std::max(max_projection_us, projection_us);
        const auto end = std::chrono::steady_clock::now();
        const auto step_us = elapsed_us(end - step_start);
        if (admin_performance) admin_performance->ticks.record(end - step_start, end);
        max_step_us = std::max(max_step_us, step_us);
        if (step_us >= elapsed_us(std::chrono::nanoseconds(intervals.simulation_step))) {
          ++over_budget_steps;
        }
      };
      publish_elapsed += intervals.simulation_step;
      if (publish_elapsed < intervals.publish) {
        record_step(0);
        continue;
      }
      publish_elapsed %= intervals.publish;
      const auto snapshot = connections;
      for (const auto& connection : snapshot) {
        if (!connection->upgraded || connection->latency || connection->stopped ||
            connection->closing || !connection->app.publishes()) {
          continue;
        }
        try {
          connection->deliver(connection->app.tick());
          if (!connection->stopped && !connection->closing) connection->deliver(connection->app.drain_chat());
        } catch (const std::exception&) {
          ++projection_failures;
          connection->deliver({{}, true, "World projection failed"});
        }
      }
      record_step(elapsed_us(std::chrono::steady_clock::now() - simulation_end));
    }
  }
  void accept() {
    listener.async_accept([this](beast::error_code error, tcp::socket socket) {
      if (!error) {
        auto connection = std::make_shared<Connection>(std::move(socket), *this, next_id++);
        connections.insert(connection);
        ++accepted;
        connection->start();
      }
      if (listener.is_open()) {
        accept();
      }
    });
  }
  std::string diagnostic_world(const florr::world::WorldInstance& world) {
    std::string value = "{\"mapId\":\"" + world.map().map_id() +
                        "\",\"worldInstance\":" + std::to_string(world.id().value()) +
                        ",\"tick\":" + std::to_string(world.tick()) + ",\"digest\":\"" +
                        florr::core::sha256_hex(world.digest()) +
                        "\",\"manualClock\":" + (manual_clock ? "true" : "false") +
                        ",\"eventCursor\":" + std::to_string(world.event_cursor()) +
                        ",\"committedPickups\":" + std::to_string(guests.pickup_count()) +
                        ",\"entities\":[";
    bool first = true;
    for (const auto& entity : world.visible_entities()) {
      if (!first) {
        value += ',';
      }
      first = false;
      value +=
          "{\"slot\":" + std::to_string(entity.id.slot) +
          ",\"generation\":" + std::to_string(entity.id.generation) +
          ",\"life\":" + std::to_string(entity.life.value()) + ",\"kind\":\"" +
          florr::world::entity_kind_name(entity.kind) + "\",\"type\":" +
          std::to_string(florr::world::client_entity_type(entity.kind, entity.petal, entity.mob,
                                                          entity.map_object)) +
          ",\"rarity\":" + std::to_string(florr::world::client_rarity(entity.rarity)) +
          ",\"x\":" + std::to_string(entity.position.x) +
          ",\"y\":" + std::to_string(entity.position.y) + ",\"blocked\":" +
          std::string(world.map().blocked(entity.position, entity.collision_radius) ? "true"
                                                                                    : "false") +
          ",\"collisionRadius\":" + std::to_string(entity.collision_radius) +
          ",\"radius\":" + std::to_string(entity.radius) +
          ",\"health\":" + std::to_string(entity.health) +
          ",\"maxHealth\":" + std::to_string(entity.max_health) +
          ",\"ownerLife\":" + std::to_string(entity.owner_life.value()) + "}";
    }
    value += "],\"petals\":[";
    first = true;
    for (const auto& petal : world.petal_states()) {
      if (!first) {
        value += ',';
      }
      first = false;
      value += "{\"ownerLife\":" + std::to_string(petal.owner_life.value()) +
               ",\"slot\":" + std::to_string(petal.entity.slot) +
               ",\"generation\":" + std::to_string(petal.entity.generation) +
               ",\"type\":" + std::to_string(florr::world::client_petal(petal.kind)) +
               ",\"phase\":" + std::to_string(petal.phase) +
               ",\"reloadRemaining\":" + std::to_string(petal.reload_remaining) + "}";
    }
    value += "],\"spawnAreas\":[";
    first = true;
    for (const auto& area : world.spawn_area_status()) {
      if (!first) {
        value += ',';
      }
      first = false;
      value += "{\"id\":\"" + area.id + "\",\"capacity\":" + std::to_string(area.capacity) +
               ",\"population\":" + std::to_string(area.population) +
               ",\"nextAttempt\":" + std::to_string(area.next_attempt) +
               ",\"successfulSpawns\":" + std::to_string(area.successful_spawns) +
               ",\"attemptedPositions\":" + std::to_string(area.attempted_positions) +
               ",\"blockedAttempts\":" + std::to_string(area.blocked_attempts) +
               ",\"unsupportedSpawns\":" + std::to_string(area.unsupported_spawns) +
               ",\"rareSpawns\":" + std::to_string(area.rare_spawns) + ",\"blockedPositions\":" +
               std::to_string(area.attempted_positions - area.successful_spawns) + "}";
    }
    value += "],\"events\":[";
    first = true;
    for (const auto& event : world.events()) {
      if (!first) {
        value += ',';
      }
      first = false;
      value += "{\"sequence\":" + std::to_string(event.sequence) +
               ",\"tick\":" + std::to_string(event.tick) + ",\"type\":\"" + event.type +
               "\",\"cause\":\"" + event.cause +
               "\",\"slot\":" + std::to_string(event.entity.slot) +
               ",\"generation\":" + std::to_string(event.entity.generation) +
               ",\"life\":" + std::to_string(event.life.value()) +
               ",\"attackerSlot\":" + std::to_string(event.attacker.slot) +
               ",\"attackerLife\":" + std::to_string(event.attacker_life.value()) +
               ",\"value\":" + std::to_string(event.value) +
               ",\"healthAfter\":" + std::to_string(event.health_after) + "}";
    }
    return value + "]}";
  }
  std::string diagnostic() {
    std::string value =
        "{\"accepted\":" + std::to_string(accepted) + ",\"closed\":" + std::to_string(closed) +
        ",\"websocketAccepted\":" + std::to_string(websocket_accepted) +
        ",\"websocketClosed\":" + std::to_string(websocket_closed) + ",\"connections\":[";
    bool first = true;
    for (const auto& connection : connections) {
      if (!connection->upgraded) {
        continue;
      }
      if (!first) {
        value += ',';
      }
      first = false;
      value += "{\"id\":" + std::to_string(connection->id) + ",\"kind\":\"" +
               (connection->latency ? "latency" : "game") +
               "\",\"session\":" + connection->app.diagnostic() + "}";
    }
    value += "],\"world\":" + diagnostic_world(world) + ",\"worlds\":[";
    bool first_world = true;
    for (const auto& [name, instance] : router.worlds()) {
      (void)name;
      if (!first_world) {
        value += ',';
      }
      first_world = false;
      value += diagnostic_world(*instance);
    }
    value += "],\"transfers\":[";
    bool first_transfer = true;
    for (const auto& [identity, operation] : router.operations()) {
      (void)identity;
      if (!first_transfer) {
        value += ',';
      }
      first_transfer = false;
      value += "{\"operation\":\"" + operation.key + "\",\"source\":\"" + operation.source +
               "\",\"destination\":\"" + operation.destination + "\",\"status\":\"" +
               florr::app::transfer_phase_name(operation.phase) +
               "\",\"sourceLife\":" + std::to_string(operation.source_life.value()) +
               ",\"destinationLife\":" + std::to_string(operation.destination_life.value()) + "}";
    }
    value += "]";
    return value + ",\"transport\":{\"queueOverflows\":" + std::to_string(queue_overflows) +
           ",\"projectionFailures\":" + std::to_string(projection_failures) +
           ",\"maximumQueuedBytes\":" + std::to_string(maximum_queued_bytes) +
           ",\"maximumQueuedFrames\":" + std::to_string(maximum_queued_frames) +
           "},\"performance\":{\"measuredSteps\":" + std::to_string(measured_steps) +
           ",\"overBudgetSteps\":" + std::to_string(over_budget_steps) +
           ",\"simulationTotalUs\":" + std::to_string(simulation_total_us) +
           ",\"projectionTotalUs\":" + std::to_string(projection_total_us) +
           ",\"maxStepUs\":" + std::to_string(max_step_us) +
           ",\"maxSimulationUs\":" + std::to_string(max_simulation_us) +
           ",\"maxProjectionUs\":" + std::to_string(max_projection_us) +
           ",\"maxTimerLateUs\":" + std::to_string(max_timer_late_us) + "}}";
  }
};
Connection::Connection(tcp::socket socket, Host& owner, std::uint64_t connection_id)
    : ws(std::move(socket)), timer(ws.get_executor()), write_deadline(ws.get_executor()),
      app(owner.sessions), host(owner), id(connection_id) {
  // The client receipts and input updates are small and latency-sensitive.
  beast::error_code error;
  ws.next_layer().socket().set_option(tcp::no_delay(true), error);
}
void Host::configure_dev_access() {
  dev.diagnostic = [this] { return diagnostic(); };
  dev.each_game_session = [this](const std::function<bool(florr::net::DevSession&)>& action) {
    const auto snapshot = connections;
    for (const auto& connection : snapshot) {
      if (!connection->upgraded || connection->latency || connection->closing ||
          connection->stopped || !connection->app.publishes()) {
        continue;
      }
      florr::net::DevSession session{connection->app, [connection](florr::app::Result result) {
                                       connection->deliver(std::move(result));
                                     }};
      if (!action(session)) {
        break;
      }
    }
  };
  dev.spawn_world_fixture = [this](std::string_view name) {
    world.enqueue_fixture(std::string(name));
    return std::string("{\"queued\":true}");
  };
  dev.saturate_output = [this]() {
    const auto snapshot = connections;
    for (const auto& connection : snapshot) {
      if (!connection->app.publishes() || connection->latency || connection->stopped) {
        continue;
      }
      for (std::size_t count = 0; count < 130 && !connection->stopped; ++count) {
        connection->deliver(connection->app.notice("W2 bounded transport fixture"));
      }
    }
    return diagnostic();
  };
  dev.clock_control = [this](std::string_view mode, std::size_t steps) {
    if (mode == "manual") {
      manual_clock = true;
    } else if (mode == "realtime") {
      manual_clock = false;
    } else if (manual_clock) {
      advance_world(steps);
    } else {
      return std::string("{\"error\":\"clock-is-realtime\"}");
    }
    return diagnostic();
  };
  dev.kill_world_player = [this]() {
    for (const auto& [account, record] : world.players().records()) {
      (void)account;
      if (record.phase == florr::sim::PlayerPhase::alive) {
        world.enqueue_kill(record.life);
        return std::string("{\"life\":") + std::to_string(record.life.value()) + "}";
      }
    }
    return std::string("{\"error\":\"no-live-player\"}");
  };
  dev.respawn_world_player = [this]() {
    for (const auto& [account, record] : world.players().records()) {
      (void)account;
      if (record.phase == florr::sim::PlayerPhase::dead && record.controller.valid()) {
        world.enqueue_respawn(record.controller, record.life);
        return std::string("{\"life\":") + std::to_string(record.life.value()) + "}";
      }
    }
    return std::string("{\"error\":\"no-dead-player\"}");
  };
  dev.close_game_sockets = [this](std::string_view reason) -> std::size_t {
    const auto snapshot = connections;
    std::size_t count = 0;
    for (const auto& connection : snapshot) {
      if (!connection->upgraded || connection->latency || connection->closing ||
          connection->stopped) {
        continue;
      }
      connection->close_code = websocket::close_code::normal;
      connection->deliver({{}, true, std::string(reason)});
      ++count;
    }
    return count;
  };
}
void Connection::start() {
  beast::get_lowest_layer(ws).expires_after(std::chrono::seconds(10));
  parser.body_limit(8192);
  parser.header_limit(16384);
  http::async_read(
      ws.next_layer(), buffer, parser,
      [self = shared_from_this()](beast::error_code error, std::size_t) {
        if (error) {
          if (error == http::error::body_limit) self->account_response(413, "{\"error\":\"request-too-large\"}");
          else self->stop();
          return;
        }
        self->request = self->parser.release();
        auto& request = self->request;
        const bool latency = request.target() == "/world/socket/world-latency";
        if (websocket::is_upgrade(request) &&
            (request.target() == "/world/socket/world-map-0" || latency) &&
            (self->host.origin.empty() || request[http::field::origin] == self->host.origin)) {
          self->latency = latency;
          beast::get_lowest_layer(self->ws).expires_never();
          self->ws.set_option(websocket::stream_base::timeout::suggested(beast::role_type::server));
          self->ws.read_message_max(1024 * 1024);
          self->ws.binary(true);
          // HTTP may have consumed the first WebSocket frame into buffer. Feed
          // the parsed header and every retained byte through Beast's buffered
          // handshake overload so that no early client message is discarded.
          std::ostringstream header;
          header << request;
          const auto retained = header.str() + beast::buffers_to_string(self->buffer.data());
          self->buffer.consume(self->buffer.size());
          self->ws.async_accept(asio::buffer(retained), [self](beast::error_code error) {
            if (error) {
              self->stop();
              return;
            }
            self->upgraded = true;
            ++self->host.websocket_accepted;
            std::cout << "{\"event\":\"socket-open\",\"connection\":" << self->id << ",\"kind\":\""
                      << (self->latency ? "latency" : "game") << "\"}" << std::endl;
            self->read();
            if (!self->latency) {
              self->schedule();
            }
          });
          return;
        }
        if (self->host.account_workers &&
            florr::net::is_account_route({request.target().data(), request.target().size()})) {
          if (request.method() != http::verb::post) {
            self->account_response(405, "{\"error\":\"method-not-allowed\"}");
          } else if (request[http::field::origin] != self->host.account_origin) {
            self->account_response(403, "{\"error\":\"origin-denied\"}");
          } else if (self->host.account_requests >= 4) {
            self->account_response(429, "{\"error\":\"too-many-requests\"}");
          } else {
            ++self->host.account_requests;
            asio::post(*self->host.account_workers, [self]() {
              florr::net::AccountResponse result;
              try {
                const auto& req = self->request;
                const auto type = req[http::field::content_type];
                result = florr::net::handle_account_request(
                    "POST", {req.target().data(), req.target().size()},
                    {type.data(), type.size()}, req.body(), self->host.guests);
              } catch (const std::exception&) {
                result = {503, "{\"error\":\"account-unavailable\"}"};
              }
              asio::post(self->host.io, [self, result = std::move(result)]() mutable {
                --self->host.account_requests;
                if (!self->stopped) self->account_response(result.status, std::move(result.body));
              });
            });
          }
          return;
        }
        unsigned status = 404;
        std::string body = "{\"error\":\"Unknown local World route\"}";
        if (request.target() == "/world/health" && request.method() == http::verb::get) {
          status = 200;
          body = florr::app::health_record(self->host.startup);
        } else if (request.target() == "/world/client-config" && request.method() == http::verb::get) {
          try {
            const auto authorization = request[http::field::authorization];
            const auto token = authorization.starts_with("Bearer ") && authorization.size() <= 71
                ? std::string(authorization.substr(7)) : std::string{};
            body = "{\"talentLimit\":" + std::to_string(self->host.guests.talent_limit(token)) + "}";
            status = 200;
          } catch (const std::exception&) {
            status = 503;
            body = "{\"error\":\"Client configuration unavailable\"}";
          }
        }
        const std::string_view method(request.method_string().data(),
                                      request.method_string().size());
        const std::string_view target(request.target().data(), request.target().size());
        const auto dev = florr::net::handle_dev_request({method, target}, self->host.dev);
        if (dev.handled) {
          status = dev.status;
          body = dev.body;
        }
        auto response = std::make_shared<http::response<http::string_body>>(http::status(status),
                                                                            request.version());
        response->set(http::field::content_type, "application/json");
        response->set(http::field::cache_control, "no-store");
        if (request.target() == "/world/client-config")
          response->set(http::field::vary, "Authorization");
        response->keep_alive(false);
        response->body() = body;
        response->prepare_payload();
        http::async_write(self->ws.next_layer(), *response,
                          [self, response](beast::error_code, std::size_t) { self->stop(); });
      });
}
void Connection::account_response(unsigned status, std::string body) {
  auto response = std::make_shared<http::response<http::string_body>>(http::status(status), 11);
  response->set(http::field::content_type, "application/json");
  response->set(http::field::cache_control, "no-store");
  response->set("Referrer-Policy", "no-referrer");
  response->set("X-Content-Type-Options", "nosniff");
  response->keep_alive(false);
  response->body() = std::move(body);
  response->prepare_payload();
  http::async_write(ws.next_layer(), *response,
                    [self = shared_from_this(), response](beast::error_code, std::size_t) { self->stop(); });
}
void Connection::read() {
  ws.async_read(buffer, [self = shared_from_this()](beast::error_code error, std::size_t length) {
    if (error) {
      self->stop();
      return;
    }
    if (!self->ws.got_binary()) {
      self->deliver({{}, true, "World requires binary frames"});
      return;
    }
    florr::app::Bytes bytes(length);
    asio::buffer_copy(asio::buffer(bytes), self->buffer.data());
    self->buffer.consume(length);
    if (self->latency) {
      // Region probes are a separate protocol, never a game identification.
      if (bytes.size() == 1 && bytes[0] == 0) {
        self->deliver({{std::move(bytes)}, false, {}});
      } else {
        self->deliver({{}, true, "Unsupported latency probe"});
      }
    } else {
      self->deliver(self->app.receive(bytes));
    }
    if (!self->stopped && !self->closing) {
      self->read();
    }
  });
}
void Connection::schedule() {
  // G2/G3 run one authoritative world timer in the host. Per-connection timers
  // are retained only for the legacy W1 fixture used by native session tests.
  if (host.sessions.world() != nullptr) {
    return;
  }
  timer.expires_after(std::chrono::nanoseconds(host.intervals.simulation_step));
  timer.async_wait([self = shared_from_this()](beast::error_code error) {
    if (error || self->stopped || self->closing) {
      return;
    }
    self->deliver(self->app.tick());
    if (!self->stopped && !self->closing) {
      self->schedule();
    }
  });
}
void Connection::deliver(florr::app::Result result) {
  if (stopped || closing) {
    return;
  }
  if (!result.reason.empty()) {
    // Protocol reasons contain static descriptions and numeric IDs, never
    // credentials or the caller's raw strings.
    std::cout << "{\"event\":\"protocol-result\",\"connection\":" << id
              << ",\"close\":" << (result.close ? "true" : "false") << ",\"reason\":\"";
    for (const auto ch : result.reason) {
      if (ch == '"' || ch == '\\') {
        std::cout << '\\' << ch;
      } else if (static_cast<unsigned char>(ch) >= 32) {
        std::cout << ch;
      }
    }
    std::cout << "\"}" << std::endl;
  }
  const bool idle = outgoing.empty();
  constexpr std::size_t maximum_frame = 1024 * 1024;
  constexpr std::size_t maximum_queue = 4 * 1024 * 1024;
  constexpr std::size_t maximum_frames = 128;
  if (result.frames.size() > maximum_frames - outgoing.size()) {
    ++host.queue_overflows;
    stop();
    return;
  }
  auto total = queued_bytes;
  for (const auto& frame : result.frames) {
    if (frame.size() > maximum_frame || frame.size() > maximum_queue - total) {
      ++host.queue_overflows;
      stop();
      return;
    }
    total += frame.size();
  }
  for (auto& frame : result.frames) {
    outgoing.push_back(std::move(frame));
  }
  queued_bytes = total;
  host.maximum_queued_bytes = std::max(host.maximum_queued_bytes, queued_bytes);
  host.maximum_queued_frames = std::max(host.maximum_queued_frames, outgoing.size());
  if (result.close) {
    closing = true;
    app.disconnect();  // No longer an online player while a close frame drains.
    timer.cancel();
  }
  if (idle && !outgoing.empty()) {
    write();
  } else if (idle && closing) {
    close();
  }
}
void Connection::write() {
  write_deadline.expires_after(std::chrono::seconds(5));
  const auto expires = write_deadline.expiry();
  write_deadline.async_wait([self = shared_from_this(), expires](beast::error_code error) {
    if (!error && self->write_deadline.expiry() == expires) {
      self->stop();
    }
  });
  ws.async_write(asio::buffer(outgoing.front()),
                 [self = shared_from_this()](beast::error_code error, std::size_t) {
                   if (self->stopped) {
                     return;
                   }
                   // Changing the expiry also disarms a handler already queued to run.
                   self->write_deadline.expires_at(std::chrono::steady_clock::time_point::max());
                   if (error) {
                     self->stop();
                     return;
                   }
                   self->queued_bytes -= self->outgoing.front().size();
                   self->outgoing.pop_front();
                   if (!self->outgoing.empty()) {
                     self->write();
                   } else if (self->closing) {
                     self->close();
                   }
                 });
}
void Connection::close() {
  // A non-cooperating peer cannot retain the connection indefinitely.
  timer.expires_after(std::chrono::seconds(2));
  timer.async_wait([self = shared_from_this()](beast::error_code error) {
    if (!error) {
      self->stop();
    }
  });
  ws.async_close(close_code, [self = shared_from_this()](beast::error_code) { self->stop(); });
}
void Connection::stop() {
  if (stopped) {
    return;
  }
  stopped = true;
  timer.cancel();
  write_deadline.cancel();
  app.disconnect();
  beast::error_code ignored;
  beast::get_lowest_layer(ws).socket().shutdown(tcp::socket::shutdown_both, ignored);
  beast::get_lowest_layer(ws).socket().close(ignored);
  ++host.closed;
  if (upgraded) {
    ++host.websocket_closed;
    std::cout << "{\"event\":\"socket-close\",\"connection\":" << id << "}" << std::endl;
  }
  host.connections.erase(shared_from_this());
}

class AdminListener {
 public:
  AdminListener(Host& host, unsigned short port, std::string token)
      : host_(host), acceptor_(host.io, {asio::ip::address_v4::loopback(), port}),
        actions_(host.guests, host.sessions, host.router, *host.startup.content),
        bearer_("Bearer " + std::move(token)), html_(florr::core::read_text_file("web/admin.html")),
        localhost_("localhost:" + std::to_string(acceptor_.local_endpoint().port())),
        loopback_("127.0.0.1:" + std::to_string(acceptor_.local_endpoint().port())) {
    host_.admin_performance.emplace();
    accept();
    std::cout << "{\"event\":\"admin-listening\",\"port\":"
              << acceptor_.local_endpoint().port() << "}" << std::endl;
  }

 private:
  struct Request {
    beast::tcp_stream stream;
    beast::flat_buffer buffer;
    http::request_parser<http::string_body> parser;
    http::response<http::string_body> response;

    explicit Request(tcp::socket socket) : stream(std::move(socket)) {
      parser.body_limit(8192);
    }
  };

  void accept() {
    acceptor_.async_accept([this](beast::error_code error, tcp::socket socket) {
      if (!error) read(std::make_shared<Request>(std::move(socket)));
      if (acceptor_.is_open()) accept();
    });
  }

  static constexpr std::int64_t session_seconds = 30 * 24 * 60 * 60;
  static constexpr std::string_view cookie_name = "florr_admin_session=";

  static std::int64_t now_seconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
  }

  std::string sign_session(std::string_view payload) const {
    std::array<unsigned char, 32> signature{};
    unsigned size{};
    if (!HMAC(EVP_sha256(), bearer_.data(), static_cast<int>(bearer_.size()),
              reinterpret_cast<const unsigned char*>(payload.data()), payload.size(),
              signature.data(), &size) || size != signature.size()) {
      throw std::runtime_error("Admin session signing failed");
    }
    return florr::core::hex_encode(signature);
  }

  static std::string cookie(std::string value, std::int64_t seconds) {
    // Use the browser's default path: /admin on the public proxy, / on loopback.
    return std::string(cookie_name) + value + "; Max-Age=" + std::to_string(seconds) +
           "; Secure; HttpOnly; SameSite=Strict";
  }

  std::string new_session_cookie() const {
    std::array<unsigned char, 16> nonce{};
    if (RAND_bytes(nonce.data(), static_cast<int>(nonce.size())) != 1) {
      throw std::runtime_error("Admin session randomness unavailable");
    }
    const auto payload = std::to_string(now_seconds() + session_seconds) + "." +
                         florr::core::hex_encode(nonce);
    return cookie(payload + "." + sign_session(payload), session_seconds);
  }

  bool valid_session(std::string_view cookies) const {
    while (!cookies.empty()) {
      const auto separator = cookies.find(';');
      auto pair = cookies.substr(0, separator);
      if (pair.starts_with(cookie_name)) {
        pair.remove_prefix(cookie_name.size());
        const auto first = pair.find('.');
        const auto last = pair.rfind('.');
        if (first == pair.npos || first > 14 || last - first != 33 ||
            pair.size() - last != 65) return false;
        std::int64_t expiry{};
        const auto end = pair.data() + first;
        const auto parsed = std::from_chars(pair.data(), end, expiry);
        const auto now = now_seconds();
        if (parsed.ec != std::errc{} || parsed.ptr != end || expiry <= now ||
            expiry > now + session_seconds) return false;
        const auto expected = sign_session(pair.substr(0, last));
        return CRYPTO_memcmp(expected.data(), pair.data() + last + 1, expected.size()) == 0;
      }
      if (separator == cookies.npos) return false;
      cookies.remove_prefix(separator + 1);
      const auto start = cookies.find_first_not_of(" \t");
      if (start == cookies.npos) return false;
      cookies.remove_prefix(start);
    }
    return false;
  }

  florr::app::AdminReply post(const http::request<http::string_body>& request,
                              std::string& set_cookie) {
    const auto supplied = request[http::field::authorization];
    const bool bearer_ok = supplied.size() == bearer_.size() &&
                           CRYPTO_memcmp(supplied.data(), bearer_.data(), bearer_.size()) == 0;
    const bool same_origin = !request[http::field::origin].empty();
    if (!bearer_ok &&
        (!supplied.empty() || !same_origin || !valid_session(request[http::field::cookie]))) {
      return {401, "{\"error\":\"authentication-required\"}"};
    }
    if (request[http::field::content_type] != "application/json") {
      return {415, "{\"error\":\"json-required\"}"};
    }
    const auto json = florr::core::parse_json(request.body());
    const auto& action = json.at("action").as_string();
    if (action == "login") {
      if (!bearer_ok || !same_origin) return {401, "{\"error\":\"authentication-required\"}"};
      set_cookie = new_session_cookie();
      return {200, "{\"ok\":true}"};
    }
    if (action == "logout") {
      if (!same_origin) return {401, "{\"error\":\"authentication-required\"}"};
      set_cookie = cookie("", 0);
      return {200, "{\"ok\":true}"};
    }
    if (action == "performance") {
      const auto players = host_.sessions.online_players();
      return {200, host_.admin_performance->report(
          std::chrono::nanoseconds(host_.intervals.simulation_step), players,
          [this] { return actions_.dashboard_json(); })};
    }
    return actions_.execute(request.body());
  }

  void read(std::shared_ptr<Request> client) {
    client->stream.expires_after(std::chrono::seconds(5));
    http::async_read(client->stream, client->buffer, client->parser,
      [this, client](beast::error_code error, std::size_t) {
        if (error) return;
        const auto& request = client->parser.get();
        const auto host = request[http::field::host];
        const auto origin = request[http::field::origin];
        auto reply = florr::app::AdminReply{404, "{\"error\":\"not-found\"}"};
        bool html{};
        std::string set_cookie;
        if ((host == localhost_ || host == loopback_) &&
            (origin.empty() || origin == "http://" + std::string(host))) {
          if (request.method() == http::verb::get && request.target() == "/") {
            reply = {200, html_};
            html = true;
          } else if (request.method() == http::verb::post && request.target() == "/api") {
            try {
              reply = post(request, set_cookie);
            } catch (const florr::core::JsonError&) {
              reply = {400, "{\"error\":\"invalid-request\"}"};
            } catch (const std::exception&) {
              reply = {500, "{\"error\":\"admin-operation-failed\"}"};
            }
          }
        }
        auto& response = client->response;
        response.version(request.version());
        response.result(reply.status);
        if (!set_cookie.empty()) response.set(http::field::set_cookie, set_cookie);
        response.keep_alive(false);
        response.set(http::field::cache_control, "no-store");
        response.set(http::field::content_type, html ? "text/html; charset=utf-8" : "application/json");
        response.set("X-Content-Type-Options", "nosniff");
        response.set("Content-Security-Policy", "default-src 'none'; connect-src 'self'; "
                     "script-src 'unsafe-inline'; style-src 'unsafe-inline'; frame-ancestors 'none'; "
                     "base-uri 'none'; form-action 'none'");
        response.body() = std::move(reply.body);
        response.prepare_payload();
        http::async_write(client->stream, response, [client](beast::error_code, std::size_t) {});
      });
  }

  Host& host_;
  tcp::acceptor acceptor_;
  florr::app::AdminActions actions_;
  const std::string bearer_, html_, localhost_, loopback_;
};

int main(int argc, char** argv) {
  try {
    unsigned port = 8491;
    std::string database;
    std::string data = "data";
    std::string origin;
    std::optional<std::int64_t> tick_ms, publish_ms, world_threads;
    for (int i = 1; i < argc; ++i) {
      const std::string argument = argv[i];
      if (i + 1 >= argc) {
        throw std::runtime_error("Missing option value");
      }
      if (argument == "--port") {
        port = std::stoul(argv[++i]);
      } else if (argument == "--database") {
        database = argv[++i];
      } else if (argument == "--data") {
        data = argv[++i];
      } else if (argument == "--origin") {
        origin = argv[++i];
      } else if (argument == "--tick-ms" || argument == "--publish-ms" ||
                 argument == "--world-threads") {
        // WorldInstance::step accepts at most one second. Publish is quantized
        // to a simulation tick and may be configured independently.
        const auto max = argument == "--tick-ms" ? 1'000 : argument == "--publish-ms" ? 86'400'000 : 64;
        auto& destination = argument == "--tick-ms" ? tick_ms : argument == "--publish-ms" ? publish_ms : world_threads;
        if (destination) throw std::runtime_error("Duplicate option: " + argument);
        std::string_view raw = argv[++i];
        std::int64_t number{};
        const auto [end, err] = std::from_chars(raw.data(), raw.data() + raw.size(), number);
        if (err != std::errc{} || end != raw.data() + raw.size() || number < 1 || number > max) {
          throw std::runtime_error(argument + " must be a decimal integer in 1.." + std::to_string(max));
        }
        destination = number;
      } else {
        throw std::runtime_error("Unknown host option");
      }
    }
    if (port > 65535) {
      throw std::runtime_error("Invalid port");
    }
    const std::filesystem::path data_root = data;
    auto identity = florr::app::load_identity(data_root);
    if (tick_ms) identity.intervals.simulation_step = florr::core::milliseconds(*tick_ms);
    if (publish_ms) identity.intervals.publish = florr::core::milliseconds(*publish_ms);
    if (world_threads) identity.simulation_threads = static_cast<std::size_t>(*world_threads);
    if (identity.intervals.simulation_step > florr::core::milliseconds(1'000)) {
      throw std::runtime_error("World simulation step exceeds one second");
    }
    (void)florr::core::FixedScheduler(identity.intervals, identity.max_catch_up_steps);
    if (database.empty()) {
      database = (data_root / "local" / "guests.sqlite").string();
    }
    std::cout << florr::app::startup_record(identity) << std::endl;
    Host host(static_cast<unsigned short>(port), database, origin, identity);
    std::optional<AdminListener> admin;
    if (const auto* admin_port = std::getenv("WORLD_ADMIN_PORT")) {
      std::size_t consumed{};
      const auto selected = std::stoul(admin_port, &consumed);
      const auto* secret = std::getenv("WORLD_ADMIN_TOKEN");
      const std::string token = secret ? secret : "";
      if (consumed != std::string_view(admin_port).size() || selected > 65535 || token.size() != 64 ||
          token.find_first_not_of("0123456789abcdef") != std::string::npos) {
        throw std::runtime_error("World admin requires a valid port and a 64-character hex token");
      }
      admin.emplace(host, static_cast<unsigned short>(selected), token);
    }
    asio::signal_set signals(host.io, SIGINT, SIGTERM);
    signals.async_wait([&host](beast::error_code, int) { host.io.stop(); });
    host.accept();
    std::cout << "{\"event\":\"listening\",\"port\":" << host.listener.local_endpoint().port()
              << ",\"build\":\"" << identity.client.build << "\",\"revision\":\""
              << florr::catalog::build_info().revision << "\"}" << std::endl;
    host.io.run();
  } catch (const std::exception& error) {
    std::cerr << error.what() << std::endl;
    return 1;
  }
}
