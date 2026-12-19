#pragma once

#include "world/catalog_registry.hpp"

#include <cstddef>
#include <optional>
#include <stdexcept>

namespace florr::world {

enum class PetalEffect {
  contact,
  heal,
  projectile
};
enum class MobAI {
  stationary,
  chase
};
enum class MobRole {
  mob,
  segment,
  npc,
  boss,
  object
};
enum class CatalogStatus {
  exported,
  name_only,
  empty,
  missing
};

namespace detail {
template <class Kind, std::size_t Size>
[[nodiscard]] constexpr std::optional<Kind> from_client(
    const std::array<ContentIdentity<Kind>, Size>& registry, std::int64_t id) {
  for (const auto& entry : registry) {
    if (entry.client_id == id) {
      return entry.kind;
    }
  }
  return std::nullopt;
}

template <class Kind, std::size_t Size>
[[nodiscard]] constexpr std::optional<Kind> from_sid(
    const std::array<ContentIdentity<Kind>, Size>& registry, std::string_view sid) {
  for (const auto& entry : registry) {
    if (entry.sid == sid) {
      return entry.kind;
    }
  }
  return std::nullopt;
}

template <class Kind, std::size_t Size>
[[nodiscard]] constexpr const ContentIdentity<Kind>& identity(
    const std::array<ContentIdentity<Kind>, Size>& registry, Kind kind) {
  for (const auto& entry : registry) {
    if (entry.kind == kind) {
      return entry;
    }
  }
  throw std::invalid_argument("Unknown content enum value");
}
}  // namespace detail

// The pinned preview has one additional typed item. Its encoder must work
// for real simulation entities, but the legacy input registry stays closed:
// only the preview's verified catalog and request decoder can create it.
inline constexpr ContentIdentity<Petal> preview_fossil{static_cast<Petal>(119), "fossil", 119};
static_assert(!detail::from_client(petal_registry, preview_fossil.client_id));

// Read-only identity markers for the isolated modern-content rehearsal, not
// entries in the old input/output registry. CF must reject all three.
inline constexpr ContentIdentity<Mob> trial_scarab{static_cast<Mob>(85), "scarab", 85};
inline constexpr ContentIdentity<Mob> trial_scarab_golden{static_cast<Mob>(86), "scarab_golden", 86};
inline constexpr ContentIdentity<Petal> trial_crystal_shard{static_cast<Petal>(120), "crystal", 120};
static_assert(!detail::from_client(mob_registry, trial_scarab.client_id) &&
              !detail::from_client(mob_registry, trial_scarab_golden.client_id) &&
              !detail::from_client(petal_registry, trial_crystal_shard.client_id));

// Only package, persistence and protocol boundaries use raw ids or sids.
[[nodiscard]] constexpr auto petal_from_client(std::int64_t id) {
  return detail::from_client(petal_registry, id);
}
[[nodiscard]] constexpr auto mob_from_client(std::int64_t id) {
  return detail::from_client(mob_registry, id);
}
[[nodiscard]] constexpr auto rarity_from_client(std::int64_t id) {
  return detail::from_client(rarity_registry, id);
}
[[nodiscard]] constexpr auto petal_from_sid(std::string_view sid) {
  return detail::from_sid(petal_registry, sid);
}
[[nodiscard]] constexpr auto mob_from_sid(std::string_view sid) {
  return detail::from_sid(mob_registry, sid);
}
[[nodiscard]] constexpr auto rarity_from_sid(std::string_view sid) {
  return detail::from_sid(rarity_registry, sid);
}
[[nodiscard]] constexpr std::string_view petal_sid(Petal kind) {
  // Catalog/debug labels are not wire IDs. Legacy input and output remain closed.
  if (kind == trial_crystal_shard.kind) return trial_crystal_shard.sid;
  if (kind == preview_fossil.kind) return preview_fossil.sid;
  return detail::identity(petal_registry, kind).sid;
}
[[nodiscard]] constexpr std::string_view mob_sid(Mob kind) {
  return detail::identity(mob_registry, kind).sid;
}
[[nodiscard]] constexpr std::uint32_t client_petal(Petal kind) {
  if (kind == preview_fossil.kind) return preview_fossil.client_id;
  return kind == Petal::none ? 0 : detail::identity(petal_registry, kind).client_id;
}
[[nodiscard]] constexpr std::uint32_t client_mob(Mob kind) {
  return kind == Mob::none ? 0 : detail::identity(mob_registry, kind).client_id;
}
[[nodiscard]] constexpr std::uint32_t client_rarity(Rarity rarity) {
  return detail::identity(rarity_registry, rarity).client_id;
}

inline constexpr std::size_t rarity_count = rarity_registry.size();

// Sparse catalog rows are indexed by Rarity, never by an unvalidated integer.
template <class Row>
class RarityTable {
 public:
  [[nodiscard]] const std::optional<Row>& operator[](Rarity rarity) const {
    return rows_.at(client_rarity(rarity));
  }
  [[nodiscard]] std::optional<Row>& operator[](Rarity rarity) {
    return rows_.at(client_rarity(rarity));
  }

 private:
  std::array<std::optional<Row>, rarity_count> rows_{};
};

}  // namespace florr::world
