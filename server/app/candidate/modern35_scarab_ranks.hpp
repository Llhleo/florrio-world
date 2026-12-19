#pragma once

#include "core/json.hpp"
#include "world/world_catalog.hpp"

#include <filesystem>
#include <stdexcept>

namespace florr::app::candidate::modern35 {

// Only available to the isolated 35 comparison authority. Loading a
// normal WorldCatalog does not run this function or register either mob.
inline world::RarityTable<world::MobRarityRules> load_scarab_combat_ranks(
    const std::filesystem::path& path) {
  const auto input = core::load_json(path);
  const auto& ids = input.at("mobIds").items();
  const auto& columns = input.at("columns").items();
  const auto& rows = input.at("ranks").items();
  const auto end = world::client_rarity(world::Rarity::super);
  if (input.at("schema").as_string() != "m28.modern35.scarab-public-ranks/1" ||
      input.at("clientBuild").as_string() != "35adb4f26da97ae97769676c24d3f4136108e638" ||
      input.at("displayWasmSha256").as_string() !=
          "4bebcfe64deec65a1920bc1e42aa45f7c3bb971c9f712cf671f9e6496e0084d2" ||
      ids.size() != 2 || ids[0].as_integer() != 85 || ids[1].as_integer() != 86 ||
      columns.size() != 4 || columns[0].as_string() != "displaySlot" ||
      columns[1].as_string() != "health" || columns[2].as_string() != "damage" ||
      columns[3].as_string() != "armor" || rows.size() != 9 ||
      input.at("emptyDisplaySlot").as_integer() != 9 ||
      input.at("authorityThroughDisplaySlot").as_integer() != end ||
      input.at("bodyType").as_string() != "armored" || input.at("damageType").as_string() != "normal") {
    throw std::invalid_argument("Unexpected stock 35 Scarab display evidence");
  }
  world::RarityTable<world::MobRarityRules> table;
  for (std::uint32_t slot = 0; slot <= end; ++slot) {
    const auto& cells = rows[slot].items();
    if (cells.size() != 4 || cells[0].as_integer() != slot || cells[1].as_integer() <= 0 ||
        cells[2].as_integer() <= 0 || cells[3].as_integer() < 0) {
      throw std::invalid_argument("Invalid Scarab display rank");
    }
    world::MobRarityRules stats;
    stats.rarity = *world::rarity_from_client(slot);
    stats.exported = true;
    stats.health = cells[1].as_number();
    stats.damage = cells[2].as_number();
    stats.armor = cells[3].as_number();
    table[stats.rarity] = stats;
  }
  // The last numeric display slot stays as provenance, not an authority rank:
  // the stock panel's alternate-rarity relationship is not an observed rule.
  return table;
}

}  // namespace florr::app::candidate::modern35
