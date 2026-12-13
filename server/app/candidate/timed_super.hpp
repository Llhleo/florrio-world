#pragma once

#include "world/world_instance.hpp"

#include <charconv>
#include <chrono>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>

namespace florr::app::candidate {

// One monotonic schedule per gateway, not one per peer, account or loaded map.
// The gateway owner polls only after the map workers have finished their step.
class TimedSuper {
 public:
  using Clock = std::chrono::steady_clock;
  using Worlds = std::map<std::string, world::WorldInstance*>;
  static constexpr auto default_interval = std::chrono::minutes{30};

  static std::chrono::minutes interval_from(const char* setting) {
    if (!setting) return default_interval;
    const std::string_view raw(setting);
    unsigned value{};
    const auto end = raw.data() + raw.size();
    const auto [ptr, error] = std::from_chars(raw.data(), end, value);
    if (error != std::errc{} || ptr != end || value > 1440)
      throw std::invalid_argument("FLORR_CANDIDATE_SUPER_MINUTES must be 0..1440");
    return std::chrono::minutes{value};
  }

  explicit TimedSuper(Clock::time_point start, std::chrono::minutes interval = default_interval)
      : interval_(interval), next_(start + interval) {}

  core::EntityId poll(Clock::time_point now, const Worlds& worlds) {
    if (interval_.count() <= 0 || now < next_) return {};
    // Consume the due interval, including when a previous bonus is still alive.
    // Schedule relative to *now*, never replay missed intervals on reconnect.
    next_ = now + interval_;
    for (const auto& [_, instance] : worlds) {
      if (instance->has_timed_super()) return {};
    }

    auto it = worlds.upper_bound(last_map_);
    for (std::size_t left = worlds.size(); left > 0; --left) {
      if (it == worlds.end()) it = worlds.begin();
      const auto id = it->second->try_spawn_timed_super();
      if (id.valid()) {
        last_map_ = it->first;
        return id;
      }
      ++it;
    }
    // Idle, blocked or ineligible: retain just one opportunity and back off.
    next_ = now + std::chrono::minutes{1};
    return {};
  }

 private:
  std::chrono::minutes interval_;
  Clock::time_point next_;
  std::string last_map_;
};

}  // namespace florr::app::candidate
