#include "wire/candidate/cf6185d2_hello.hpp"
#include "wire/identity.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
using Bytes = std::vector<std::uint8_t>;
using namespace florr::wire;
Bytes synthetic(std::string_view version, std::string_view id, std::string_view resource) {
  return Writer{}.u8(48).cstring(version).cstring(id).cstring(resource).bytes;
}
void check(bool condition, const char* description) {
  if (!condition) throw std::runtime_error(description);
}
template<class Call> void rejects(Call&& run) {
  try { run(); } catch (const std::runtime_error&) { return; }
  throw std::runtime_error("accepted incompatible guest hello");
}
}  // namespace

int main(int argc, char** argv) {
  using namespace florr::wire;
  namespace candidate = florr::wire::candidate::cf6185d2;
  const auto blank = synthetic(candidate::protocol_version, "", candidate::resource_build);
  check(candidate::parse_guest_hello(blank).player_id.empty(), "blank guest");
  const auto test = synthetic(candidate::protocol_version, "fixture", candidate::resource_build);
  check(candidate::parse_guest_hello(test).player_id == "fixture", "known local guest");
  const auto old = synthetic(identity_build, "", identity_build);
  check(parse_guest_hello(old).player_id.empty(), "current production unaffected");
  rejects([&]{ candidate::parse_guest_hello(old); });
  rejects([&]{ parse_guest_hello(blank); });
  rejects([&]{ candidate::parse_guest_hello(synthetic(candidate::resource_build, "", candidate::resource_build)); });
  rejects([&]{ candidate::parse_guest_hello(synthetic(candidate::protocol_version, "", identity_build)); });
  rejects([&]{ candidate::parse_guest_hello(synthetic(candidate::protocol_version, std::string(129, 'a'), candidate::resource_build)); });
  check(candidate::parse_guest_hello(synthetic(candidate::protocol_version, std::string(128, 'a'), candidate::resource_build)).player_id.size() == 128, "retains local bound");
  for (std::size_t n = 0; n < blank.size(); ++n) {
    rejects([&]{ candidate::parse_guest_hello(std::span(blank).first(n)); });
  }
  auto trailing = blank; trailing.push_back(0);
  rejects([&]{ candidate::parse_guest_hello(trailing); });
  auto incorrect = blank; incorrect[0] = 49;
  rejects([&]{ candidate::parse_guest_hello(incorrect); });
  if (argc == 2) {
    std::ifstream f(argv[1], std::ios::binary);
    check(f.good(), "could not open isolated browser's first message");
    const Bytes actual{std::istreambuf_iterator<char>(f), {}};
    check(actual == blank, "original empty guest message differs from the expected layout");
    check(candidate::parse_guest_hello(actual).player_id.empty(), "original greeting did not parse");
  }
  std::cout << "candidate guest hello: bounds, identity, legacy isolation and fixture checks passed\n";
}
