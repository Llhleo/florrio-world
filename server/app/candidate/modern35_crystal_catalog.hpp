#pragma once

#include "core/json.hpp"
#include "world/world_catalog.hpp"

#include <stdexcept>

namespace florr::world {

// Scalar gameplay overlay for a private, opt-in 35 WorldInstance only. No
// transport, player entitlement or launcher adopts this catalog implicitly.
struct Modern35CrystalCatalogOverlay {
  static void add_crystal(WorldCatalog& c, const core::JsonValue& manifest) {
    const bool base = c.sha256() == "8ec9c94173d5b7cfbc84f2c8a3f6a875b71c931a74c8f7f3634dba7e8db6c2ad"
                      && c.petal_count() == 118;
    const bool staged = c.sha256() == "c36f5dcd57bbdb160355b30458b0d8abe15fa88b5898741fa8f53788d8506f76"
                        && c.petal_count() == 119 && c.find_petal(preview_fossil.kind);
    if ((!base && !staged) || c.find_petal(trial_crystal_shard.kind) ||
        manifest.at("targetBuild").as_string() != "35adb4f26da97ae97769676c24d3f4136108e638" ||
        manifest.at("canActivate").as_bool())
      throw std::logic_error("Wrong candidate, catalog or scope for Crystal Shard");
    const auto& src = manifest.at("displayCatalog").at("crystalShard");
    if (src.at("id").as_integer() != trial_crystal_shard.client_id ||
        src.at("sid").as_string() != trial_crystal_shard.sid ||
        src.at("name").as_string() != "Crystal Shard" ||
        src.at("bodyType").as_string() != "normal" || src.at("damageType").as_string() != "normal" ||
        src.at("commonHp").as_number() != 5 || src.at("commonDamage").as_number() != 10 ||
        src.at("commonCooldownMs").as_number() != 2500 || src.at("numericRanks").as_integer() != 9 ||
        src.at("hpAndDamageRankMultiplier").as_integer() != 3)
      throw std::logic_error("Unverified Crystal Shard display facts");
    PetalDefinition shard;
    shard.kind = trial_crystal_shard.kind;
    shard.name = src.at("name").as_string();
    double hp = src.at("commonHp").as_number();
    double damage = src.at("commonDamage").as_number();
    const auto scale = src.at("hpAndDamageRankMultiplier").as_number();
    for (std::size_t i = 0; i <= client_rarity(Rarity::eternal); ++i) {
      PetalRarityRules row;
      row.exported = true;
      row.rarity = rarity_registry.at(i).kind;
      row.health = hp;
      row.damage = damage;
      row.reload_seconds = src.at("commonCooldownMs").as_number() / 1000;
      shard.rarities[row.rarity] = std::move(row);
      hp *= scale;
      damage *= scale;
    }
    // Unnumbered Unique row, hitbox, special abilities and loot/shop rules are not inferred.
    c.petal_by_kind_.emplace(shard.kind, c.petals_.size());
    c.petals_.push_back(std::move(shard));
  }
};

}  // namespace florr::world
