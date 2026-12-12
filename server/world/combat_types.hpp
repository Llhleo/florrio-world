#pragma once

#include "world/catalog_types.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>

namespace florr::world {

// These are the current client's display classifications, not DamageKind
// (which drives status effects and the older wire feedback).
enum class AttackType : std::uint8_t { normal, soft, blunt, pierce, lightning, poison };
enum class BodyType : std::uint8_t { normal, soft, tough, armored };

struct CombatTypes {
  std::optional<AttackType> attack;
  std::optional<BodyType> body;
};

[[nodiscard]] CombatTypes catalog_combat_types(Petal kind, Rarity rarity);
[[nodiscard]] CombatTypes catalog_combat_types(Mob kind, Rarity rarity);

// Empty cells mean "not verified", not "the official value is 1×". No cells
// are supplied by production. A controlled local replay can explicitly inject
// coefficients through CombatRules; no HTTP/CLI/database route sets them.
class MatchupMultipliers {
 public:
  [[nodiscard]] std::optional<double> get(AttackType attack, BodyType body) const {
    return cells_.at(static_cast<std::size_t>(attack)).at(static_cast<std::size_t>(body));
  }
  void set(AttackType attack, BodyType body, double multiplier) {
    if (!std::isfinite(multiplier) || multiplier < 0 || multiplier > 100)
      throw std::invalid_argument("Invalid local type multiplier");
    cells_.at(static_cast<std::size_t>(attack)).at(static_cast<std::size_t>(body)) = multiplier;
  }

 private:
  std::array<std::array<std::optional<double>, 4>, 6> cells_{};
};

}  // namespace florr::world
