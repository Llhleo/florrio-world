#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <string>
#include <cstddef>
#include <deque>
#include <optional>

namespace florr::app {

struct TimingSummary {
  double budget_ms{};
  std::size_t samples{}, over_budget_samples{};
  std::optional<double> p50_ms, p95_ms, p99_ms, over_budget_percent;
};

// Both recording and reads run on the host event loop. Sort only on inspection,
// keeping measurement overhead independent of the number of retained samples.
class TimingWindow {
 public:
  using Clock = std::chrono::steady_clock;
  static constexpr auto window = std::chrono::seconds(60);
  static constexpr std::size_t sample_limit = 4'096;

  void record(Clock::duration elapsed, Clock::time_point now = Clock::now());
  [[nodiscard]] TimingSummary summarize(std::chrono::nanoseconds budget,
                                        Clock::time_point now = Clock::now()) const;

 private:
  struct Sample {
    Clock::time_point at;
    Clock::duration elapsed;
  };
  std::deque<Sample> samples_;
};

using CpuCounters = std::array<std::uint64_t, 8>;
// Linux aggregate counters only. Guest time is already included in user/nice.
std::optional<CpuCounters> aggregate_cpu(std::istream& input);
std::optional<double> cpu_busy_percent(const CpuCounters& previous, const CpuCounters& current);
struct Memory { std::uint64_t total_kib{}, available_kib{}; };
std::optional<Memory> available_memory(std::istream& input);

// One shared response per two seconds across all admins. No resource reads in
// the simulation loop. Neither CPU samples nor timing windows contain identities.
class AdminPerformance {
 public:
  TimingWindow ticks;
  [[nodiscard]] const std::string& report(std::chrono::nanoseconds budget, std::size_t players,
                                          const std::function<std::string()>& dashboard = {});
 private:
  std::optional<TimingWindow::Clock::time_point> sampled_;
  std::optional<CpuCounters> previous_cpu_;
  std::string cached_;
};

}  // namespace florr::app
