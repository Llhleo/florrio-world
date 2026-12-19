#include "world/combat_types.hpp"

#include <array>
#include <string_view>

namespace florr::world {
namespace {
struct LabelsByRarity {
  std::string_view attack;
  std::string_view body;
};
#include "world/combat_types_data.inc"

std::optional<AttackType> attack_label(char value) {
  switch (value) {
    case 'n': return AttackType::normal;
    case 's': return AttackType::soft;
    case 'b': return AttackType::blunt;
    case 'p': return AttackType::pierce;
    case 'l': return AttackType::lightning;
    default: return std::nullopt;
  }
}
std::optional<BodyType> body_label(char value) {
  switch (value) {
    case 'n': return BodyType::normal;
    case 's': return BodyType::soft;
    case 't': return BodyType::tough;
    case 'a': return BodyType::armored;
    default: return std::nullopt;
  }
}
template <class Kind, std::size_t Size>
CombatTypes lookup(Kind kind, Rarity rarity, const std::array<LabelsByRarity, Size>& rows) {
  const auto id = static_cast<std::size_t>(kind);
  const auto index = client_rarity(rarity);
  if (id >= rows.size()) return {};
  const auto& row = rows[id];
  return {index < row.attack.size() ? attack_label(row.attack[index]) : std::nullopt,
          index < row.body.size() ? body_label(row.body[index]) : std::nullopt};
}
}  // namespace

CombatTypes catalog_combat_types(Petal kind, Rarity rarity) {
  // Both pinned candidate displays label nine numeric tiers normal / normal.
  // Neither item is admitted by the default legacy input registry.
  if ((kind == preview_fossil.kind || kind == trial_crystal_shard.kind) &&
      client_rarity(rarity) <= client_rarity(Rarity::eternal))
    return {AttackType::normal, BodyType::normal};
  return lookup(kind, rarity, petal_labels);
}
CombatTypes catalog_combat_types(Mob kind, Rarity rarity) {
  // These types were observed in every numerical Common..Super stock 35 row.
  // A default server catalog still cannot instantiate either trial identity.
  if (client_rarity(rarity) <= client_rarity(Rarity::super) &&
      (kind == trial_scarab.kind || kind == trial_scarab_golden.kind))
    return {AttackType::normal, BodyType::armored};
  return lookup(kind, rarity, mob_labels);
}

}  // namespace florr::world
