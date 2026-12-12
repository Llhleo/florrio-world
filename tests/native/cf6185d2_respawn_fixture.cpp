#include "app/candidate/cf6185d2_projection.hpp"
#include "wire/candidate/cf6185d2_scene.hpp"

#include <charconv>
#include <iomanip>
#include <iostream>
#include <set>
#include <tuple>

namespace {
using namespace florr;
using namespace wire::candidate::cf6185d2;

std::uint32_t number(std::string_view p) {
  std::uint32_t value{};
  const auto [end, error] = std::from_chars(p.data(), p.data()+p.size(),value);
  if (error != std::errc{} || end != p.data()+p.size() || value > 8192)
    throw std::invalid_argument("Invalid isolated death fixture number");
  return value;
}

Codec seeded(unsigned snapshots) {
  Codec codec;
  // After the two reliable profile frames and the specified prior world
  // frames, the transform state depends only on opcode class and count.
  for (unsigned i=0;i<2;++i) (void)codec.encode_server(Codec::Bytes{5});
  for (unsigned i=0;i<snapshots;++i) (void)codec.encode_server(Codec::Bytes{1});
  return codec;
}

void emit(const Codec::Bytes& bytes) {
  for (const auto byte:bytes)
    std::cout << std::hex << std::setfill('0') << std::setw(2) << unsigned(byte);
  std::cout << '\n';
}

Codec::Bytes from_hex(const std::string& line) {
  if (line.empty() || line.size()>16384 || line.size()%2) throw std::invalid_argument("Invalid synthetic frame size");
  const auto nibble = [](char v) -> unsigned {
    if (v>='0' && v<='9') return v-'0';
    if (v>='a' && v<='f') return v-'a'+10;
    throw std::invalid_argument("Invalid synthetic frame format");
  };
  Codec::Bytes result;
  for (std::size_t i=0;i<line.size();i+=2)
    result.push_back(static_cast<std::uint8_t>(nibble(line[i])*16+nibble(line[i+1])));
  return result;
}

void describe(unsigned boundary) {
  Codec codec;
  std::string line;
  std::set<std::tuple<unsigned,unsigned,unsigned>> head;
  std::set<std::tuple<unsigned,unsigned,unsigned>> continue_tail;
  std::set<std::tuple<unsigned,unsigned,unsigned>> markers;
  for (unsigned i=0;i<128 && std::getline(std::cin,line);++i) {
    auto decoded=codec.decode_client(from_hex(line));
    if (i<boundary) continue;
    wire::Reader frame(decoded);
    if (frame.u8()!=1 || frame.varuint()!=1) continue;
    const auto blob=frame.take(frame.remaining());
    Codec::Bytes bytes(blob.begin(),blob.end());
    transform_reliable_payload(bytes);
    wire::Reader stream(bytes);
    bool first=true;
    while (!stream.empty()) {
      const auto seq=stream.varuint(), cmd=stream.varuint();
      if (first && (cmd==76 || cmd==56 || cmd==62)) head.emplace(seq,cmd,stream.remaining());
      first=false;
      if (cmd==30) continue;
      if (cmd==83) { (void)stream.take(2); for (int j=0;j<3;++j) (void)stream.cstring(1024); continue; }
      if (cmd==10) { const auto size=stream.varuint(); (void)stream.take(size); (void)stream.u8(); (void)stream.varuint(); (void)stream.take(8); continue; }
      if (cmd==7) { (void)stream.varuint(); (void)stream.take(13); continue; }
      if (cmd==76 || cmd==62) {
        if (cmd==76) continue_tail.emplace(seq,cmd,stream.remaining());
        markers.emplace(seq,cmd,0);
        continue;
      }
      if (cmd==56 || cmd==104) { markers.emplace(seq,cmd,stream.u8()); continue; }
      break;
    }
  }
  for (const auto& [seq,cmd,remaining]:head) std::cout<<"head "<<seq<<' '<<cmd<<' '<<remaining<<'\n';
  for (const auto& [seq,cmd,remaining]:continue_tail) std::cout<<"tail "<<seq<<' '<<cmd<<' '<<remaining<<'\n';
  for (const auto& [seq,cmd,value]:markers) std::cout<<"record "<<seq<<' '<<cmd<<' '<<value<<'\n';
}
}

int main(int argc, char** argv) {
  try {
    if (argc!=3) throw std::invalid_argument("Expected a local death, ACK, lobby, spawn or describe mode with a number");
    const std::string_view action(argv[1]);
    if (action=="--describe") { describe(number(argv[2])); return 0; }
    const auto ack=number(argv[2]);
    if (action=="--death") {
      world::WorldEntityView corpse;
      corpse.kind=world::EntityKind::player;
      corpse.alive=false;
      corpse.health=0;
      corpse.max_health=100;
      emit(seeded(4).encode_server(WorldProjection(1,5,ack).status(fixture_player,corpse).packet()));
    } else if (action=="--ack-continue") {
      emit(seeded(5).encode_server(WorldProjection(1,6,ack).packet()));
    } else if (action=="--ack-exit-status") {
      emit(seeded(6).encode_server(WorldProjection(1,7,ack).packet()));
    } else if (action=="--lobby") {
      emit(seeded(7).encode_server(WorldProjection(1,8,ack).erase(fixture_player)
        .view(fixture_view,0,{20736,24320},1,true).packet()));
    } else if (action=="--respawn") {
      world::WorldEntityView actor;
      actor.kind=world::EntityKind::player;
      actor.radius=25;
      actor.position={20736,24320};
      actor.name="CfGarden";
      actor.alive=true;
      actor.health=actor.max_health=100;
      const auto fresh=fixture_player+32768;
      emit(seeded(8).encode_server(WorldProjection(1,9,ack).entity(fresh,fixture_region,actor)
        .view(fixture_view,fresh,actor.position).packet()));
    } else throw std::invalid_argument("Unknown local death fixture mode");
  } catch(const std::exception& error) {
    std::cerr<<error.what()<<'\n';
    return 1;
  }
}
