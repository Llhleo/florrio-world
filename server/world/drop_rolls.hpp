#pragma once

#include "core/rng.hpp"
#include "world/world_catalog.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <random>
#include <utility>
#include <vector>

namespace florr::world {
using DropKey = std::pair<Petal, Rarity>;
using DropBatch = std::vector<std::pair<DropKey, std::uint64_t>>;

// Normal rates retain the independent, replayable per-attempt RNG path. At extreme
// rates a multinomial draw has the same count distribution, without blocking the
// simulation thread on up to billions of unsuccessful attempts per table entry.
template <typename Loot>
DropBatch roll_drop_batch(core::RngStreams& rng, const Loot& loot, Rarity mob,
                          std::optional<Rarity> orb_cap, std::uint64_t attempts) {
  DropBatch result;
  if (attempts <= 1024) {
    for (std::uint64_t i = 0; i < attempts; ++i) {
      const auto sample = rng.unit(core::RngStream::effects);
      std::optional<DropKey> reward;
      if constexpr (requires { loot.reward(mob, sample, orb_cap); }) {
        reward = loot.reward(mob, sample, orb_cap);
      } else if (auto tier = loot.roll(mob, sample)) {
        reward = DropKey{loot.petal, *tier};
      }
      if (!reward) continue;
      auto existing = std::find_if(result.begin(), result.end(),
          [&](const auto& entry) { return entry.first == *reward; });
      if (existing == result.end()) result.emplace_back(*reward, 1); else ++existing->second;
    }
    return result;
  }

  struct EffectBits {
    using result_type = std::uint64_t;
    core::RngStreams& source;
    static constexpr result_type min() { return 0; }
    static constexpr result_type max() { return std::numeric_limits<result_type>::max(); }
    result_type operator()() { return source.uniform_u64(core::RngStream::effects); }
  } bits{rng};

  auto bands = [&] {
    if constexpr (requires { loot.reward_bands(mob, orb_cap); }) {
      return loot.reward_bands(mob, orb_cap);
    } else {
      std::vector<std::pair<DropKey, double>> normal;
      for (const auto& tier : rarity_registry) {
        const auto p = loot.chances[client_rarity(mob)][tier.client_id];
        if (p > 0) normal.push_back({{loot.petal, tier.kind}, p});
      }
      return normal;
    }
  }();
  long double remaining_mass = 1;
  std::uint64_t remaining = attempts, successes = 0;
  DropBatch sampled;
  for (const auto& [key, probability] : bands) {
    if (!remaining || remaining_mass <= 0) break;
    if (!(probability > 0)) continue;
    const auto p = std::clamp(static_cast<double>(probability / remaining_mass), 0.0, 1.0);
    const auto count = p >= 1 ? remaining : static_cast<std::uint64_t>(
        std::binomial_distribution<std::int64_t>(static_cast<std::int64_t>(remaining), p)(bits));
    if (count) sampled.push_back({key, count});
    remaining_mass -= probability;
    remaining -= count;
    successes += count;
  }
  // Given the counts, the first-appearance order equals sampling distinct bands
  // without replacement, weighted by the unseen copies. Misses do not affect it.
  while (successes) {
    auto index = rng.below(core::RngStream::effects, successes);
    for (auto it = sampled.begin(); it != sampled.end(); ++it) {
      if (index < it->second) {
        successes -= it->second;
        result.push_back(*it);
        sampled.erase(it);
        break;
      }
      index -= it->second;
    }
  }
  return result;
}
}  // namespace florr::world
