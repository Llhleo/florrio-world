#include "app/performance.hpp"
#include "core/json.hpp"

#include <cmath>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace app = florr::app;
using namespace std::chrono_literals;

namespace {
void check(bool condition, const char* message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

void value(std::optional<double> actual, double expected, const char* message) {
  check(actual && std::abs(*actual - expected) < 1e-9, message);
}

void percentiles_and_budget() {
  app::TimingWindow timings;
  const auto now = app::TimingWindow::Clock::time_point(1s);
  const auto empty = timings.summarize(95ms, now);
  check(empty.samples == 0 && !empty.p50_ms && !empty.p95_ms && !empty.p99_ms &&
            !empty.over_budget_percent && empty.budget_ms == 95,
        "empty windows retain the budget and have no invented measurements");
  for (int ms = 100; ms >= 1; --ms) {
    timings.record(std::chrono::milliseconds(ms), now);
  }
  const auto summary = timings.summarize(95ms, now);
  check(summary.samples == 100 && summary.over_budget_samples == 5,
        "only measurements strictly greater than the budget count as overruns");
  value(summary.p50_ms, 50, "p50 uses nearest rank over sorted durations");
  value(summary.p95_ms, 95, "p95 is an observed duration");
  value(summary.p99_ms, 99, "p99 is an observed duration");
  value(summary.over_budget_percent, 5, "overruns use the same window as the percentiles");
}

void expiry_and_capacity() {
  app::TimingWindow timings;
  const auto start = app::TimingWindow::Clock::time_point(1s);
  timings.record(100ms, start);
  check(timings.summarize(30ms, start + 60s - 1ns).samples == 1,
        "a sample remains available just inside the window");
  check(timings.summarize(30ms, start + 60s).samples == 0,
        "reads expire stale samples even when no new ticks run");
  timings.record(2ms, start + 61s);
  value(timings.summarize(30ms, start + 61s).p99_ms, 2,
        "recording after an idle period removes old measurements");

  app::TimingWindow bounded;
  for (std::size_t i = 0; i < app::TimingWindow::sample_limit + 17; ++i) {
    bounded.record(i < 17 ? 100ms : 1ms, start);
  }
  const auto summary = bounded.summarize(30ms, start);
  check(summary.samples == app::TimingWindow::sample_limit && summary.over_budget_samples == 0,
        "a full window evicts the oldest samples and remains bounded");
  value(summary.p99_ms, 1, "evicted measurements do not affect percentiles");
}

void resources() {
  std::istringstream base("cpu  10 0 5 40 2 0 0 0 4 0\ncpu0 1 0 1 1 0 0 0 0\n");
  std::istringstream next("cpu  20 0 10 80 7 0 0 0 6 0\n");
  auto a = app::aggregate_cpu(base), b = app::aggregate_cpu(next);
  check(a && b, "read aggregate CPU before per-core data");
  value(app::cpu_busy_percent(*a, *b), 25, "host percent excludes idle and I/O wait; no double-counting guests");
  check(!app::cpu_busy_percent(*a, *a) && !app::cpu_busy_percent(*b, *a), "zero interval and reset are unknown");
  std::istringstream malformed("cpu0 1 0 1 1\n");
  check(!app::aggregate_cpu(malformed), "no aggregate, no reading");
  std::istringstream mem("MemTotal: 1000 kB\nMemFree: 10 kB\nMemAvailable: 42 kB\n");
  const auto memory = app::available_memory(mem);
  check(memory && memory->total_kib == 1000 && memory->available_kib == 42, "available is not free");
  std::istringstream invalid("MemTotal: 1000 kB\nMemAvailable: 1100 kB\n");
  check(!app::available_memory(invalid), "inconsistent memory rejected");
  app::AdminPerformance stats;
  unsigned dashboard_reads{};
  auto dashboard = [&dashboard_reads] {
    ++dashboard_reads;
    return R"({"superMobs":7})";
  };
  const auto initial = stats.report(40ms, 2, dashboard);
  const auto json = florr::core::parse_json(initial);
  check(json.at("playersInGame").as_integer() == 2 && json.at("hostCpuPercent").is_null() &&
        json.at("tick").at("p95Ms").is_null(), "no invented CPU or tick before first intervals");
  check(json.at("dashboard").at("superMobs").as_integer() == 7, "includes authoritative dashboard");
  stats.ticks.record(3ms);
  check(stats.report(40ms, 3, dashboard) == initial && dashboard_reads == 1,
        "duplicate polls reuse the dashboard without repeating database or world scans");
}
}  // namespace

int main() {
  try {
    percentiles_and_budget();
    expiry_and_capacity();
    resources();
    std::cout << "private admin performance contracts passed\n";
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
