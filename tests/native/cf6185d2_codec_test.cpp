#include "wire/candidate/cf6185d2_codec.hpp"
#include "wire/codec.hpp"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

using florr::wire::candidate::cf6185d2::Codec;

static unsigned byte(std::string_view chars) {
  return static_cast<unsigned>(std::stoul(std::string(chars), nullptr, 16));
}
static Codec::Bytes unhex(std::string_view value) {
  if (value.size() % 2) throw std::runtime_error("Odd fixture length");
  Codec::Bytes bytes;
  for (std::size_t i = 0; i < value.size(); i += 2)
    bytes.push_back(static_cast<std::uint8_t>(byte(value.substr(i, 2))));
  return bytes;
}
static void check(bool pass, const std::string& message) {
  if (!pass) throw std::runtime_error(message);
}
static Codec::Bytes apply(Codec& codec, std::string_view op, const Codec::Bytes& in) {
  if (op == "encode_client") return codec.encode_client(in);
  if (op == "decode_client") return codec.decode_client(in);
  if (op == "decode_server") return codec.decode_server(in);
  if (op == "encode_server") return codec.encode_server(in);
  throw std::runtime_error("Unknown fixture operation");
}
static void fixture(const char* path) {
  Codec codec;
  std::ifstream file(path);
  check(file.good(), "Cannot open candidate codec fixture");
  std::string row, last, last_chain;
  unsigned samples = 0;
  bool client_differs = false, server_differs = false;
  while (std::getline(file, row)) {
    if (row.starts_with('#')) continue;
    std::string op, chain, input, output;
    std::uint32_t tx, rx, next_tx, next_rx;
    std::istringstream fields(row);
    check(bool(fields >> op >> chain >> input >> output >> tx >> rx >> next_tx >> next_rx),
          "Invalid candidate fixture format");
    if (op != last || chain != last_chain || chain != "ordered") codec.reset();
    last = op;
    last_chain = chain;
    check(codec.tx_state() == tx && codec.rx_state() == rx, "Initial state mismatch");
    const auto plain = unhex(input);
    const auto observed = apply(codec, op, plain);
    check(observed == unhex(output), "Candidate WASM output mismatch at sample " + std::to_string(samples));
    check(codec.tx_state() == next_tx && codec.rx_state() == next_rx, "Updated state mismatch");
    if (chain == "length" && plain.size() == 17) {
      florr::wire::Codec old;
      if (op == "encode_client") client_differs = observed != old.encode_client(plain);
      if (op == "encode_server") server_differs = observed != old.encode_server(plain);
    }
    ++samples;
  }
  check(samples == 480, "Missing candidate fixture samples");
  check(client_differs && server_differs, "Old and new transforms unexpectedly matched");
  codec.reset();
  for (const auto& invalid : {Codec::Bytes{}, Codec::Bytes{100, 2}, Codec::Bytes{255}}) {
    try {
      (void)codec.decode_client(invalid);
      throw std::runtime_error("Candidate accepted an invalid frame");
    } catch (const std::invalid_argument&) {}
    check(codec.tx_state() == Codec::tx_initial, "Rejected frame advanced codec");
  }
  std::cout << samples << " exact cf6185d2 WASM codec samples passed\n";
}
int main(int argc, char** argv) {
  try {
    if (argc != 2) throw std::runtime_error("Usage: world_cf6185d2_codec_test fixture.tsv");
    fixture(argv[1]);
  } catch (const std::exception& err) {
    std::cerr << err.what() << '\n';
    return 1;
  }
}
