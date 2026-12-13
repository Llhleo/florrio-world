#include "app/admin.hpp"

#include "app/session.hpp"
#include "app/world_router.hpp"
#include "core/hash.hpp"
#include "core/high_zone_density.hpp"
#include "core/json.hpp"
#include "store/guests.hpp"

#include <openssl/rand.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>

namespace florr::app {
namespace {
void quote(std::ostream& out, std::string_view value) {
  constexpr std::string_view hex = "0123456789abcdef";
  out << '"';
  for (const unsigned char character : value) {
    if (character < 32) {
      out << "\\u00" << hex[character >> 4] << hex[character & 15];
    } else {
      if (character == '"' || character == '\\') out << '\\';
      out << static_cast<char>(character);
    }
  }
  out << '"';
}

AdminReply error(unsigned status, std::string_view message) {
  std::ostringstream out;
  out << "{\"error\":";
  quote(out, message);
  out << '}';
  return {status, out.str()};
}

std::int64_t player_number(const core::JsonValue& value) {
  const auto& text = value.as_string();
  std::int64_t result{};
  const auto [end, status] = std::from_chars(text.data(), text.data() + text.size(), result);
  if (status != std::errc{} || end != text.data() + text.size() || result < 0) {
    throw core::JsonError("Invalid player number");
  }
  return result;
}

std::uint32_t unsigned_field(const core::JsonValue& value) {
  const auto number = value.as_number();
  if (!(number >= 0 && number <= std::numeric_limits<std::uint32_t>::max()) ||
      std::trunc(number) != number) {
    throw core::JsonError("Unsigned field out of range");
  }
  return static_cast<std::uint32_t>(number);
}

bool spawnable(const world::MobDefinition& mob) {
  return mob.kind != world::Mob::none &&
         (mob.role == world::MobRole::mob || mob.role == world::MobRole::boss) &&
         mob.status != world::CatalogStatus::empty && mob.status != world::CatalogStatus::missing;
}

template <class Definitions, class Include, class Id>
void definitions_json(std::ostream& out, const Definitions& definitions, Include include, Id id) {
  out << '[';
  bool first = true;
  for (const auto& definition : definitions) {
    if (!include(definition)) continue;
    if (!first) out << ',';
    first = false;
    out << "{\"id\":" << id(definition.kind) << ",\"name\":";
    quote(out, definition.name);
    if constexpr (requires { world::mob_sid(definition.kind); }) {
      out << ",\"sid\":";
      quote(out, world::mob_sid(definition.kind));
    }
    out << ",\"rarities\":[";
    bool first_rarity = true;
    for (const auto& rarity : world::rarity_registry) {
      if (!definition.rarities[rarity.kind]) continue;
      if (!first_rarity) out << ',';
      first_rarity = false;
      out << rarity.client_id;
    }
    out << "]}";
  }
  out << ']';
}

void mob_json(std::ostream& out, const world::WorldEntityView& entity,
              const world::WorldInstance& instance) {
  out << "{\"world\":\"" << entity.id.world.value() << "\",\"slot\":" << entity.id.slot
      << ",\"generation\":" << entity.id.generation
      << ",\"type\":" << world::client_mob(entity.mob)
      << ",\"rarity\":" << world::client_rarity(entity.rarity) << ",\"name\":";
  quote(out, entity.name);
  out << ",\"sid\":";
  quote(out, entity.mob == world::Mob::none ? std::string_view{"map-object"} : world::mob_sid(entity.mob));
  out << ",\"x\":" << entity.position.x << ",\"y\":" << entity.position.y;
  if (const auto* profile = instance.profile(entity.id)) {
    out << ",\"birth\":{\"source\":";
    quote(out, profile->spawn_area ? "natural" : profile->admin_spawned ? "admin" : "other");
    out << ",\"x\":" << profile->birth_position.x << ",\"y\":" << profile->birth_position.y;
    if (profile->spawn_area) {
      out << ",\"area\":";
      quote(out, instance.map().spawn_areas().at(*profile->spawn_area).id);
    }
    out << '}';
  }
  out << '}';
}
}  // namespace

AdminActions::AdminActions(store::Guests& guests, Sessions& sessions, WorldRouter& router,
                           const world::WorldCatalog& catalog)
    : guests_(guests), sessions_(sessions), router_(router), catalog_(catalog) {
  std::array<unsigned char, 24> entropy{};
  if (RAND_bytes(entropy.data(), static_cast<int>(entropy.size())) != 1) {
    throw std::runtime_error("World admin could not initialize its session");
  }
  epoch_ = core::sha256_hex(std::string_view(reinterpret_cast<const char*>(entropy.data()),
                                            entropy.size()));
}

std::string AdminActions::dashboard_json() const {
  const auto roster = guests_.admin_roster_counts();
  std::ostringstream out;
  out << R"({"totalPlayers":)" << roster.total << R"(,"unlockedPlayers":)" << roster.unlocked
      << R"(,"lockedPlayers":)" << roster.total - roster.unlocked << R"(,"superByMap":[)";
  std::size_t total{};
  bool first = true;
  for (const auto& [map, instance] : router_.worlds()) {
    if (!first) out << ',';
    first = false;
    const auto count = instance->admin_super_population();
    total += count;
    out << R"({"map":)";
    quote(out, map);
    out << R"(,"count":)" << count << '}';
  }
  out << R"(],"superMobs":)" << total << '}';
  return out.str();
}

AdminReply AdminActions::execute(std::string_view payload) {
  try {
    const auto request = core::parse_json(payload);
    const auto& action = request.at("action").as_string();
    std::ostringstream out;
    if (action == "catalog") {
      out << "{\"epoch\":";
      quote(out, epoch_);
      out << ",\"baseDropMultiplier\":" << guests_.base_drop_multiplier();
      out << ",\"highZoneDensityPercent\":" << guests_.high_zone_density_percent();
      out << ",\"talentLimit\":" << guests_.talent_limit() << ",\"maps\":[";
      bool first = true;
      for (const auto& [id, map] : router_.maps()) {
        (void)map;
        if (!first) out << ',';
        first = false;
        quote(out, id);
      }
      out << "],\"petals\":";
      definitions_json(out, catalog_.petals(),
                       [](const auto& petal) { return petal.kind != world::Petal::none; },
                       world::client_petal);
      out << ",\"mobs\":";
      definitions_json(out, catalog_.mobs(), spawnable, world::client_mob);
      out << ",\"rarities\":[";
      for (std::size_t index = 0; index < world::rarity_registry.size(); ++index) {
        if (index) out << ',';
        quote(out, world::rarity_registry[index].sid);
      }
      out << "]}";
      return {200, out.str()};
    }
    if (action == "players" || action == "locked-players") {
      const auto players = guests_.admin_players(player_number(request.at("after")), action == "locked-players");
      out << '[';
      bool first = true;
      for (const auto& player : players) {
        if (!first) out << ',';
        first = false;
        out << "{\"id\":\"" << player.id << "\",\"name\":";
        quote(out, player.name);
        out << '}';
      }
      out << ']';
      return {200, out.str()};
    }
    if (request.at("epoch").as_string() != epoch_) return error(409, "reload-admin");
    if (action == "set-drop-multiplier") {
      const auto value = unsigned_field(request.at("value"));
      const auto expected = unsigned_field(request.at("expected"));
      if (!value || !expected) return error(400, "invalid-drop-multiplier");
      if (!guests_.set_base_drop_multiplier(expected, value)) return error(409, "stale-drop-multiplier");
      return {200, "{\"baseDropMultiplier\":" + std::to_string(value) + "}"};
    }
    if (action == "set-high-zone-density") {
      const auto value = unsigned_field(request.at("value"));
      const auto expected = unsigned_field(request.at("expected"));
      if (request.size() != 4 || !core::valid_high_zone_density_percent(value) ||
          !core::valid_high_zone_density_percent(expected)) return error(400, "invalid-high-zone-density");
      if (!guests_.set_high_zone_density_percent(expected, value)) return error(409, "stale-high-zone-density");
      return {200, "{\"highZoneDensityPercent\":" + std::to_string(value) + "}"};
    }
    if (action == "set-talent-limit") {
      const auto limit = request.at("limit").as_number();
      if (!(limit >= 45 && limit <= 10000) || limit != static_cast<std::uint32_t>(limit) ||
          !guests_.set_talent_limit(static_cast<std::uint32_t>(limit))) return error(400, "invalid-talent-limit");
      out << "{\"talentLimit\":" << guests_.talent_limit() << '}';
      return {200, out.str()};
    }
    if (action == "broadcast-notice") {
      const auto& message = request.at("message").as_string();
      const auto& color = request.at("color").as_string();
      if (color.size() != 7 || color.front() != '#') return error(400, "invalid-notice-color");
      std::uint32_t rgb{};
      const auto [end, ec] = std::from_chars(color.data() + 1, color.data() + color.size(), rgb, 16);
      if (ec != std::errc{} || end != color.data() + color.size()) return error(400, "invalid-notice-color");
      const auto now = std::chrono::steady_clock::now();
      if (now < next_notice_at_) return error(429, "notice-cooldown");
      const auto count = sessions_.broadcast_notice(message, {static_cast<std::uint8_t>(rgb >> 16),
          static_cast<std::uint8_t>(rgb >> 8), static_cast<std::uint8_t>(rgb)});
      if (!count) return error(400, "invalid-notice");
      next_notice_at_ = now + std::chrono::seconds(5);
      return {200, "{\"recipients\":" + std::to_string(*count) + "}"};
    }
    if (action == "unlock-players" || action == "unlock-all-talents") {
      const auto& selected = request.at("players").items();
      if (selected.empty() || selected.size() > 100) return error(400, "invalid-player-selection");
      std::set<std::int64_t> ids;
      for (const auto& value : selected) ids.insert(player_number(value));
      std::vector<std::string> players;
      for (const auto id : ids) {
        const auto identity = guests_.admin_player_token(id);
        if (!identity) return error(404, "player-not-found");
        players.push_back(*identity);
      }
      std::vector<store::InventoryEntry> items;
      for (const auto& petal : catalog_.petals()) {
        if (petal.kind == world::Petal::none) continue;
        for (const auto& tier : world::rarity_registry) {
          const auto& row = petal.rarities[tier.kind];
          if (row && row->exported)
            items.push_back({world::client_petal(petal.kind), static_cast<int>(tier.client_id), 20});
        }
      }
      const auto adjusted = guests_.admin_unlock_players(players, items, action == "unlock-all-talents");
      if (!adjusted) return error(404, "player-not-found");
      for (const auto& identity : players) sessions_.refresh_admin_equipment(identity, true);
      out << "{\"players\":" << players.size() << ",\"variants\":" << items.size()
          << ",\"adjustedTalents\":" << *adjusted << '}';
      return {200, out.str()};
    }
    if (action == "player" || action == "set-item" || action == "clear-slot") {
      const auto identity = guests_.admin_player_token(player_number(request.at("player")));
      if (!identity) return error(404, "player-not-found");
      if (action == "player") {
        out << "{\"slots\":" << 2 * core::talent_effects(guests_.talents(*identity)).slots
            << ",\"talentLimit\":" << guests_.talent_limit(*identity) << ",\"equipment\":[";
        bool first = true;
        for (const auto& item : guests_.equipment(*identity)) {
          if (!first) out << ',';
          first = false;
          out << "{\"slot\":" << item.slot << ",\"type\":" << item.type
              << ",\"rarity\":" << item.rarity << '}';
        }
        out << "],\"inventory\":[";
        first = true;
        for (const auto& item : guests_.inventory(*identity)) {
          if (item.count == 0) continue;
          if (!first) out << ',';
          first = false;
          out << "{\"type\":" << item.type << ",\"rarity\":" << item.rarity
              << ",\"count\":" << item.count << '}';
        }
        out << "]}";
        return {200, out.str()};
      }
      std::optional<std::uint32_t> slot;
      if (const auto* value = request.find("slot")) slot = unsigned_field(*value);
      std::uint32_t type{}, rarity_id{}, count{};
      if (action == "set-item") {
        type = unsigned_field(request.at("type"));
        rarity_id = unsigned_field(request.at("rarity"));
        count = unsigned_field(request.at("count"));
        const auto kind = world::petal_from_client(type);
        const auto rarity = world::rarity_from_client(rarity_id);
        const auto* petal = kind ? catalog_.find_petal(*kind) : nullptr;
        if (!petal || !rarity || !petal->rarities[*rarity]) return error(400, "unknown-petal-tier");
      }
      if (!guests_.ensure_starter(*identity)) return error(409, "player-unavailable");
      const auto result = guests_.admin_set_item(*identity, request.at("requestId").as_string(),
                                                 type, static_cast<int>(rarity_id), count, slot);
      if (!result.success) return error(409, result.error);
      sessions_.refresh_admin_equipment(*identity);
      return {200, "{\"ok\":true}"};
    }
    if (action != "list-mobs" && action != "spawn-mob" && action != "remove-mob" &&
        action != "remove-mobs") {
      return error(400, "unknown-action");
    }
    const auto& map = request.at("map").as_string();
    auto* instance = action == "spawn-mob" ? router_.open_admin_world(map) : router_.find_world(map);
    if (action == "list-mobs") {
      if (!instance) {
        return router_.maps().contains(map) ? AdminReply{200, "[]"} : error(404, "map-not-found");
      }
      auto entities = instance->visible_entities();
      std::erase_if(entities, [](const auto& entity) {
        return !entity.alive || entity.kind != world::EntityKind::mob ||
               (entity.segmented && entity.segment_leader.valid());
      });
      std::stable_sort(entities.begin(), entities.end(), [](const auto& first, const auto& second) {
        return world::client_rarity(first.rarity) > world::client_rarity(second.rarity);
      });
      out << '[';
      bool first = true;
      for (const auto& entity : entities) {
        if (!first) out << ',';
        first = false;
        mob_json(out, entity, *instance);
      }
      out << ']';
      return {200, out.str()};
    }
    if (!instance) return error(404, "map-not-loaded");
    if (action == "remove-mob") {
      const core::EntityId entity{instance->id(), unsigned_field(request.at("slot")),
                                  unsigned_field(request.at("generation"))};
      if (!instance->admin_remove_mob(entity)) return error(404, "mob-not-found");
      return {200, "{\"ok\":true}"};
    }
    if (action == "remove-mobs") {
      constexpr std::size_t maximum_selection = 100;
      const auto& selection = request.at("mobs").items();
      if (selection.empty() || selection.size() > maximum_selection) {
        return error(400, "invalid-mob-selection");
      }
      if (request.at("world").as_string() != std::to_string(instance->id().value())) {
        return error(409, "stale-mob-world");
      }
      std::set<core::EntityId> selected;
      for (const auto& entry : selection) {
        const core::EntityId entity{instance->id(), unsigned_field(entry.at("slot")),
                                    unsigned_field(entry.at("generation"))};
        if (!entity.valid() || !selected.insert(entity).second) {
          return error(400, "invalid-mob-selection");
        }
      }
      // Validate the entire selection before touching the world. Admin
      // actions and simulation steps run on the same host event loop.
      for (const auto entity : selected) {
        const auto mob = instance->view(entity);
        if (!mob || !mob->alive || mob->kind != world::EntityKind::mob ||
            (mob->segmented && mob->segment_leader.valid())) {
          return error(409, "stale-mob-selection");
        }
      }
      std::size_t removed{};
      for (const auto entity : selected) {
        if (instance->admin_remove_mob(entity)) ++removed;
      }
      out << "{\"removed\":" << removed << '}';
      return {200, out.str()};
    }
    const auto kind = world::mob_from_client(unsigned_field(request.at("type")));
    const auto rarity = world::rarity_from_client(unsigned_field(request.at("rarity")));
    const auto* mob = kind ? catalog_.find_mob(*kind) : nullptr;
    if (!mob || !rarity || !spawnable(*mob) || !mob->rarities[*rarity]) {
      return error(400, "unknown-mob-tier");
    }
    auto position = instance->spawn_point();
    if (const auto* x = request.find("x")) {
      position = {x->as_number(), request.at("y").as_number()};
    } else if (request.find("y")) {
      return error(400, "both-coordinates-required");
    }
    const auto entity = instance->view(instance->admin_spawn_mob(*kind, *rarity, position));
    if (!entity) return error(409, "unsafe-or-occupied-spawn");
    mob_json(out, *entity, *instance);
    return {201, out.str()};
  } catch (const core::JsonError&) {
    return error(400, "invalid-request");
  }
}
}  // namespace florr::app
