#pragma once

#include "world/catalog_types.hpp"

#include <array>

namespace florr::world {

// Common..Super Target Dummy wire radii / common radius 25. See
// docs/protocol/evidence/target-dummy-radii.json. Species' common radii remain
// local catalog values; sharing these measured ratios is a simulation policy.
inline constexpr std::array<double, 8> recorded_radius_multipliers{1.0, 1.2, 1.5, 1.9,
                                                                   3.0, 5.0, 8.0, 13.0};

[[nodiscard]] inline double radius_for_rarity(double common_radius, Rarity rarity) {
  const auto tier = client_rarity(rarity);
  if (tier < recorded_radius_multipliers.size()) {
    return common_radius * recorded_radius_multipliers[tier];
  }
  if (rarity == Rarity::eternal) {
    // Local extrapolation: continue the measured Ultra-to-Super step
    // (8 to 13, approximately 1.6x) beyond the last captured tier.
    return common_radius * 21.0;
  }
  return common_radius * (1.0 + 0.15 * tier);
}

// Random-size species use a separate conservative high-tier growth curve.
// The low-tier recorded range remains unchanged; above Mythic the dummy's
// much steeper radius growth is damped rather than multiplying the entire
// random size spread into enormous collision discs. This is local tuning,
// not a claimed original-server measurement.
[[nodiscard]] inline double mob_radius_for_rarity(Mob kind, double common_radius, Rarity rarity) {
  const double base = radius_for_rarity(common_radius, rarity);
  if (kind != Mob::rock && kind != Mob::bubble && kind != Mob::sponge && kind != Mob::bush) return base;
  const double mythic = common_radius * 5.0;
  return base > mythic ? mythic + (base - mythic) * 0.5 : base;
}

// Ant-Hell records Ultra allied Soldier Ants at radius 40 and Beetles at 80,
// a quarter of the corresponding wild radii. Retain those anchors, and keep
// petal-owned bodies compact even at Super/Eternal. The Ultra cap, the Storm
// scale and the extension to related species are local tuning, not wire fits.
[[nodiscard]] inline double summoned_mob_radius_scale(Mob kind, Rarity rarity) {
  const bool compact = kind == Mob::ant_soldier || kind == Mob::termite_soldier ||
                       kind == Mob::beetle || kind == Mob::beetle_hel ||
                       kind == Mob::beetle_mummy || kind == Mob::sandstorm;
  if (!compact) return 1.0;
  const double wild = radius_for_rarity(1.0, rarity);
  return 0.25 * (wild > 8.0 ? 8.0 / wild : 1.0);
}

}  // namespace florr::world
