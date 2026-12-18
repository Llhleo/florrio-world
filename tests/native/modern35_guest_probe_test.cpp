// Build directly: c++ -std=c++20 -Iserver tests/native/modern35_guest_probe_test.cpp -o modern35-guest-test
#include "wire/candidate/cf6185d2_hello.hpp"
#include "wire/candidate/modern35_guest_probe.hpp"
#include <iostream>
#include <vector>
namespace legacy = florr::wire::candidate::cf6185d2;
namespace modern = florr::wire::candidate::modern35;
using Bytes = std::vector<std::uint8_t>;

Bytes fresh(std::string_view protocol, std::string_view resources, std::string_view id = {}) {
  Bytes out{48};
  for (auto field : {protocol, id, resources}) {
    out.insert(out.end(), field.begin(), field.end());
    out.push_back(0);
  }
  return out;
}
template<class F> void require_rejection(F f) {
  try { f(); } catch (const std::runtime_error&) { return; }
  throw std::runtime_error("Unexpected recognition of a different envelope");
}
int main() {
  const auto current = fresh(modern::protocol_version, modern::resource_build);
  modern::check_fresh_guest(current);
  const auto old = fresh(legacy::protocol_version, legacy::resource_build);
  if (!legacy::parse_guest_hello(old).player_id.empty()) return 1;
  require_rejection([&] { legacy::parse_guest_hello(current); });
  require_rejection([&] { modern::check_fresh_guest(old); });
  for (const auto& other : {fresh(legacy::protocol_version,modern::resource_build),
                            fresh(modern::protocol_version,legacy::resource_build),
                            fresh(modern::protocol_version,modern::resource_build,"fixture")})
    require_rejection([&] {modern::check_fresh_guest(other);});
  auto tail = current; tail.push_back(0);
  require_rejection([&] {modern::check_fresh_guest(tail);});
  for (std::size_t i=0;i<current.size();++i) {
    auto edited = current;
    edited[i] ^= 1;
    require_rejection([&] {modern::check_fresh_guest(edited);});
    require_rejection([&] {modern::check_fresh_guest(std::span(current).first(i));});
  }
  std::cout << "modern fresh guest recognized; cross-version, non-fresh, mixed and malformed envelopes rejected\n";
}
