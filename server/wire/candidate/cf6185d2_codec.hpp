#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace florr::wire::candidate::cf6185d2 {

// Socket-local transport only. This is not authentication and is not selected
// by the production host. See docs/protocol/candidates/cf6185d2-transport.md.
class Codec {
 public:
  using Bytes = std::vector<std::uint8_t>;
  static constexpr std::uint32_t tx_initial = 1243639170U;
  static constexpr std::uint32_t rx_initial = 2282157121U;

  void reset() {
    tx_ = tx_initial;
    rx_ = rx_initial;
  }
  std::uint32_t tx_state() const { return tx_; }
  std::uint32_t rx_state() const { return rx_; }
  Bytes decode_client(std::span<const std::uint8_t> frame) {
    return transform(frame, tx_, client_table(), true, 7, client_reserved);
  }
  Bytes encode_server(std::span<const std::uint8_t> frame) {
    return transform(frame, rx_, server_table(), false, 2, server_reserved);
  }

  // Counterparts exercised against the original, on isolated test state only.
  Bytes encode_client(std::span<const std::uint8_t> frame) {
    return transform(frame, tx_, client_table(), false, 7, client_reserved);
  }
  Bytes decode_server(std::span<const std::uint8_t> frame) {
    return transform(frame, rx_, server_table(), true, 2, server_reserved);
  }

 private:
  using Table = std::array<std::uint8_t, 100>;
  static constexpr std::array<std::uint8_t, 6> client_reserved{3, 66, 64, 65, 67, 48};
  static constexpr std::array<std::uint8_t, 3> server_reserved{0, 64, 4};
  std::uint32_t tx_ = tx_initial;
  std::uint32_t rx_ = rx_initial;

  static std::uint32_t next(std::uint32_t& state) {
    return state = static_cast<std::uint32_t>((std::uint64_t(state) * 128380U + 1365U) % 2147483456U);
  }
  static Table permutation(std::uint32_t state, std::span<const std::uint8_t> reserved) {
    Table table{};
    for (unsigned i = 0; i < table.size(); ++i) table[i] = static_cast<std::uint8_t>(i);
    for (unsigned i = 99; i > 0; --i) std::swap(table[i], table[next(state) % (i + 1)]);
    for (const auto value : reserved)
      std::iter_swap(std::find(table.begin(), table.end(), value), table.begin() + value);
    return table;
  }
  static const Table& client_table() {
    static const auto table = permutation(64225727U, client_reserved);
    return table;
  }
  static const Table& server_table() {
    static const auto table = permutation(3320675072U, server_reserved);
    return table;
  }
  static Bytes transform(std::span<const std::uint8_t> frame, std::uint32_t& state,
                         const Table& permutation, bool inverse, unsigned rounds_modulus,
                         std::span<const std::uint8_t> reserved) {
    if (frame.empty() || frame.front() >= permutation.size())
      throw std::invalid_argument("Invalid cf6185d2 outer frame opcode");
    Bytes bytes(frame.begin(), frame.end());
    if (std::find(reserved.begin(), reserved.end(), bytes[0]) != reserved.end()) return bytes;

    auto candidate = state;
    const auto rounds = next(candidate) % rounds_modulus + 1;
    Table table = permutation;
    if (inverse) {
      for (unsigned i = 0; i < table.size(); ++i) table[permutation[i]] = static_cast<std::uint8_t>(i);
    }
    for (unsigned i = 0; i < rounds; ++i) bytes[0] = table[bytes[0]];
    std::array<std::uint8_t, 5> key{};
    for (auto& byte : key) byte = static_cast<std::uint8_t>(next(candidate));
    for (std::size_t i = 1; i < bytes.size(); ++i) bytes[i] ^= key[i % key.size()];
    state = candidate;
    return bytes;
  }
};

}  // namespace florr::wire::candidate::cf6185d2
