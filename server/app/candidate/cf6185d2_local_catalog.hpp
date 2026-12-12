#pragma once

#include "world/world_catalog.hpp"

#include <array>
#include <filesystem>
#include <stdexcept>

namespace florr::world {

// A separate in-memory extension, never a rewrite of the legacy 118 rows.
// Only the pinned staged package may acquire this identity. No drop, shop,
// crafting recipe, starter gear or player entitlement is inferred.
struct Cf6185d2CatalogOverlay {
  static void add_fossil(WorldCatalog& catalog) {
    if (catalog.sha256() != "0dd5faa96fc49cf055947fa582e944b260753aa96b55dfdf567f0f23f7475f84" ||
        !catalog.has_behaviors() || catalog.petal_count() != 118)
      throw std::runtime_error("Unexpected candidate catalog identity or missing behavior package");

    // cf6185d2 fossil.json, independently checked against the native tooltip.
    // Reload is inherited from the first exported tier. Collision radius
    // remains the private contact-petal default, not an official measurement.
    constexpr std::array armor{3.2, 9.6, 28.8, 86.4, 259.2, 777.6, 2332.8, 6998.3999, 20995.2012};
    PetalDefinition item;
    item.kind = preview_fossil.kind;
    item.name = "Fossil";
    for (std::size_t i = 0, scale = 1; i < armor.size(); ++i, scale *= 3) {
      PetalRarityRules row;
      row.rarity = rarity_registry.at(i).kind;
      row.exported = true;
      row.health = 102 * scale;
      row.damage = 5 * scale;
      row.attributes.emplace("armor", armor[i]);
      row.reload_seconds = 10;
      item.rarities[row.rarity] = std::move(row);
    }
    PetalBehavior behavior;
    behavior.defined = true;
    behavior.ability = PetalAbility::armor;
    catalog.petal_by_kind_.emplace(item.kind, catalog.petals_.size());
    catalog.petal_behaviors_.emplace(item.kind, std::move(behavior));
    catalog.petals_.push_back(std::move(item));
  }
};

}  // namespace florr::world

namespace florr::app::candidate::cf6185d2 {

inline std::optional<world::Petal> preview_petal_from_client(std::uint32_t id, std::uint32_t rank) {
  if (id == world::preview_fossil.client_id && rank <= world::client_rarity(world::Rarity::eternal))
    return world::preview_fossil.kind;
  return world::petal_from_client(id);
}

// The launcher generates this exact package in its private disposable stage
// from the two pinned inputs in tools/candidate/runtime-catalog.mjs. Check
// the digest of the bytes WorldCatalog actually parsed, not a second read.
inline world::WorldCatalog load_staged_catalog(const std::filesystem::path& root,
                                               const std::filesystem::path& stage) {
  auto result = world::WorldCatalog::load(stage / "candidate-catalog.json",
                                         root / "data/behaviors/behaviors.json");
  world::Cf6185d2CatalogOverlay::add_fossil(result);
  return result;
}

}  // namespace florr::app::candidate::cf6185d2
