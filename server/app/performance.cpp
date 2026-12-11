#include "app/performance.hpp"

#include <algorithm>
#include <fstream>
#include <locale>
#include <sstream>
#include <vector>

namespace florr::app {

void TimingWindow::record(Clock::duration elapsed, Clock::time_point now) {
  while (!samples_.empty() &&
         (samples_.front().at <= now - window || samples_.size() >= sample_limit)) {
    samples_.pop_front();
  }
  samples_.push_back({now, elapsed});
}

TimingSummary TimingWindow::summarize(std::chrono::nanoseconds budget,
                                      Clock::time_point now) const {
  TimingSummary result;
  result.budget_ms = std::chrono::duration<double, std::milli>(budget).count();
  std::vector<Clock::duration> durations;
  durations.reserve(samples_.size());
  for (const auto& sample : samples_) {
    if (sample.at <= now - window || sample.at > now) {
      continue;
    }
    durations.push_back(sample.elapsed);
    if (sample.elapsed > budget) {
      ++result.over_budget_samples;
    }
  }
  result.samples = durations.size();
  if (durations.empty()) {
    return result;
  }
  std::sort(durations.begin(), durations.end());
  // Nearest-rank percentiles retain observed values even with very few samples.
  const auto percentile = [&durations](std::size_t percent) {
    const auto index = (durations.size() * percent + 99) / 100 - 1;
    return std::chrono::duration<double, std::milli>(durations[index]).count();
  };
  result.p50_ms = percentile(50);
  result.p95_ms = percentile(95);
  result.p99_ms = percentile(99);
  result.over_budget_percent =
      100.0 * static_cast<double>(result.over_budget_samples) / static_cast<double>(result.samples);
  return result;
}

std::optional<CpuCounters> aggregate_cpu(std::istream& input) {
  std::string first;
  if (!std::getline(input, first)) return {};
  std::istringstream line(first);
  std::string name;
  CpuCounters counters{};
  if (!(line >> name) || name != "cpu") return {};
  for (auto& value : counters) if (!(line >> value)) return {};
  return counters;
}

std::optional<double> cpu_busy_percent(const CpuCounters& previous, const CpuCounters& current) {
  double total{}, idle{};
  for (std::size_t i = 0; i < current.size(); ++i) {
    if (current[i] < previous[i]) return {}; // counter reset/hotplug
    const auto diff = static_cast<double>(current[i] - previous[i]);
    total += diff;
    if (i == 3 || i == 4) idle += diff;
  }
  if (total == 0) return {};
  return 100.0 * (total - idle) / total;
}

std::optional<Memory> available_memory(std::istream& input) {
  std::optional<std::uint64_t> total, available;
  std::string line;
  while (std::getline(input, line)) {
    if (!line.starts_with("MemTotal:") && !line.starts_with("MemAvailable:")) continue;
    std::istringstream fields(line);
    std::string name, unit;
    std::uint64_t value;
    if (!(fields >> name >> value >> unit) || unit != "kB") return {};
    (name == "MemTotal:" ? total : available) = value;
    if (total && available) break;
  }
  if (!total || !*total || !available || *available > *total) return {};
  return Memory{*total, *available};
}

const std::string& AdminPerformance::report(std::chrono::nanoseconds budget, std::size_t players,
                                            const std::function<std::string()>& dashboard) {
  const auto now = TimingWindow::Clock::now();
  if (sampled_ && now - *sampled_ < std::chrono::seconds(2)) return cached_;
  const auto step = ticks.summarize(budget, now);
  std::optional<double> cpu, cpu_window_ms;
  std::optional<Memory> memory;
#if defined(__linux__)
  std::ifstream stat("/proc/stat"), mem("/proc/meminfo");
  const auto current = aggregate_cpu(stat);
  if (sampled_ && now - *sampled_ <= std::chrono::seconds(30) && current && previous_cpu_) {
    cpu = cpu_busy_percent(*previous_cpu_, *current);
    if (cpu) cpu_window_ms = std::chrono::duration<double, std::milli>(now - *sampled_).count();
  }
  previous_cpu_ = current;
  memory = available_memory(mem);
#endif
  const auto number = [](auto value) { return value ? std::to_string(*value) : std::string("null"); };
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << R"({"playersInGame":)" << players
      << R"(,"windowSeconds":)" << TimingWindow::window.count()
      << R"(,"tick":{"budgetMs":)" << step.budget_ms << R"(,"samples":)" << step.samples
      << R"(,"p50Ms":)" << number(step.p50_ms) << R"(,"p95Ms":)" << number(step.p95_ms)
      << R"(,"p99Ms":)" << number(step.p99_ms) << R"(,"overBudget":)" << step.over_budget_samples
      << R"(},"hostCpuPercent":)" << number(cpu) << R"(,"cpuWindowMs":)" << number(cpu_window_ms)
      << R"(,"memoryTotalKiB":)" << (memory ? std::to_string(memory->total_kib) : "null")
      << R"(,"memoryAvailableKiB":)" << (memory ? std::to_string(memory->available_kib) : "null");
  if (dashboard) out << R"(,"dashboard":)" << dashboard();
  out << '}';
  cached_ = out.str();
  sampled_ = now;
  return cached_;
}

}  // namespace florr::app
