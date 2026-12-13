#include "net/candidate/gateway_limits.hpp"
#include "wire/candidate/cf6185d2_codec.hpp"

#include <iostream>
#include <stdexcept>

namespace {
using namespace std::chrono_literals;
using namespace florr::net::candidate;
using Codec = florr::wire::candidate::cf6185d2::Codec;

void check(bool value, const char* reason) {
  if (!value) throw std::runtime_error(reason);
}

static_assert(pending_idle == 25s && game_idle == 60s);
static_assert(!age_expired(false, 30min - 1ms) && age_expired(false, 30min));
static_assert(!age_expired(true, 30min) && !age_expired(true, 2h));

void orbit_wall_clock() {
  using Clock = std::chrono::steady_clock;
  const auto start = Clock::time_point{};
  auto due = next_tick(start, start);
  for (unsigned i = 1; i <= 200; ++i) {
    check(due == start + i * 50ms, "world processing cost slowed the petal orbit clock");
    const auto finish = due + (i % 3 == 0 ? 16ms : 8ms);
    due = next_tick(due, finish);
  }
  const auto late = next_tick(due, due + 75ms);
  check(late == due + 50ms && next_tick(late, due + 79ms) == due + 100ms,
        "one short stall permanently displaced the simulation clock");
  const auto resumed = next_tick(due, due + 3s);
  check(resumed == due + 3050ms && next_tick(resumed, resumed + 12ms) == due + 3100ms,
        "stale tick backlog after a long pause");
}

void ordered_stall() {
  Codec encoder, decoder;
  Outbox queue;
  for (std::uint8_t n = 0; n < 64; ++n) {
    // A few seconds of undelivered 20 Hz snapshots must resume in order.
    const Codec::Bytes frame{1, 1, n};
    check(queue.append({encoder.encode_server(frame)}, true), "short stall disconnected the game");
  }
  check(!queue.append({{1}}, true), "unbounded queue");
  for (std::uint8_t n = 0; n < 64; ++n) {
    check(!queue.empty() && decoder.decode_server(queue.front()) == Codec::Bytes{1, 1, n},
          "dropped or reordered a rolling-codec frame");
    queue.pop_front();
  }
  check(queue.empty() && encoder.rx_state() == decoder.rx_state(), "codec desynchronization");
}

void hard_bounds() {
  Outbox queue;
  check(!queue.append({{1}, {}}, true) && queue.empty(), "accepted partial batch");
  check(!queue.append({Codec::Bytes(65537)}, true), "oversize frame");
  check(queue.append(std::vector<Codec::Bytes>(24, {0}), false), "latency bound reduced");
  check(!queue.append({{0}}, false), "latency got game queue privileges");
  while (!queue.empty()) queue.pop_front();
  check(queue.append(std::vector<Codec::Bytes>(24, Codec::Bytes(65536)), true), "byte budget reduced");
  check(!queue.append({{1}}, true), "exceeded aggregate payload budget");
  queue.pop_front();
  check(!queue.append({{1}, Codec::Bytes(65536)}, true), "partial over-budget batch accepted");
  check(queue.append({Codec::Bytes(65536)}, true), "failed to reclaim bytes or partial write leaked");
}
}  // namespace

int main() {
  orbit_wall_clock();
  ordered_stall();
  hard_bounds();
  std::cout << "Candidate game/latency age, idle, lossless stall and queue limits passed\n";
}
