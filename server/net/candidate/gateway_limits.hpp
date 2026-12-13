#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <utility>
#include <vector>

namespace florr::net::candidate {

inline constexpr auto pending_idle = std::chrono::seconds(25);
inline constexpr auto game_idle = std::chrono::seconds(60);

// GardenAuthority advances 50 ms per simulation step. The native orbit dial
// runs on wall time: adding a fresh 50 ms *after* each world update and
// snapshot would slow the petals (and the world) by the processing time.
inline constexpr auto simulation_period = std::chrono::milliseconds(50);
constexpr std::chrono::steady_clock::time_point next_tick(
    std::chrono::steady_clock::time_point previous, std::chrono::steady_clock::time_point now) {
  const auto next = previous + simulation_period;
  // Allow one late edge, never a long burst of obsolete snapshots after a
  // suspended process. Schedule each edge separately rather than spinning.
  return now >= next + simulation_period ? now + simulation_period : next;
}

// A successful session.open is the only transition that can remove the
// age cap. The outer private-beta cookie and its expiry remain independent.
constexpr bool age_expired(bool admitted, std::chrono::steady_clock::duration age) {
  return !admitted && age >= std::chrono::minutes(30);
}

// Encoded snapshots use a rolling codec: neither dropping old frames nor
// admitting a batch partially is safe. Allow a short stall on the single
// admitted game, without increasing the previous 24 * 64 KiB byte budget.
class Outbox {
 public:
  using Frame = std::vector<std::uint8_t>;
  bool append(std::vector<Frame>&& batch, bool admitted) {
    const std::size_t limit = admitted ? 64 : 24;
    if (frames_.size() > limit || batch.size() > limit - frames_.size()) return false;
    auto bytes = bytes_;
    for (const auto& frame : batch) {
      if (frame.empty() || frame.size() > max_frame || frame.size() > max_bytes - bytes)
        return false;
      bytes += frame.size();
    }
    for (auto& frame : batch) frames_.push_back(std::move(frame));
    bytes_ = bytes;
    return true;
  }

  bool empty() const { return frames_.empty(); }
  const Frame& front() const { return frames_.front(); }
  void pop_front() {
    bytes_ -= frames_.front().size();
    frames_.pop_front();
  }
 private:
  static constexpr std::size_t max_frame = 65536, max_bytes = 24 * max_frame;
  std::deque<Frame> frames_;
  std::size_t bytes_{};
};

}  // namespace florr::net::candidate
