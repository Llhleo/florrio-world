#include "app/candidate/cf6185d2_projection.hpp"
#include "core/json.hpp"
#include "wire/candidate/cf6185d2_snapshot.hpp"
#include "wire/reader.hpp"
#include "world/world_instance.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace florr;
using wire::Reader;
using namespace wire::candidate::cf6185d2;
constexpr std::uint32_t player = 65537, camera = 32770, map = 32771;
void check(bool ok, const char* why) {
  if (!ok) throw std::runtime_error(why);
}
template <typename F> void rejects(F action) {
  try { action(); } catch (const std::invalid_argument&) { return; }
  throw std::runtime_error("Accepted an invalid candidate projection");
}

Reader block(const Codec::Bytes& packet, std::uint32_t tick, std::uint32_t ack) {
  Reader in(packet);
  check(in.u8() == 1 && in.varuint() == 1 && in.varuint() == tick && in.varuint() == ack,
        "Snapshot envelope");
  const auto length = in.varuint();
  Reader result(in.take(length));
  check(in.u16() == 0 && in.varuint() == 0 && in.u16() == 0 && in.varuint() == 0 && in.empty(),
        "Snapshot block length or trailer");
  return result;
}

void sparse(Reader& in, std::uint32_t handle) {
  check(in.u32() == handle && in.u8() == 156 && in.varuint() == 1,
        "Sparse handle/header/component terminator");
}
void geometry(Reader& in, std::uint32_t handle, std::uint32_t parent, std::uint16_t angle,
              float x, float y, float radius, bool arriving = false) {
  check(in.u32() == handle && in.u8() == (arriving ? 159 : 158), "Full handle/header");
  check(in.varuint() == 3 && in.varuint() == 2 && in.varuint() == 1,
        "Full installs transform 2 and radius 5");
  check(in.u16() == angle && in.u32() == parent && in.f32() == y && in.f32() == x,
        "Full transform order must be angle/parent/Y/X");
  check(in.f32() == radius && in.u8() == 0, "Radius target then flags");
}
void end_block(Reader& in) {
  check(in.u32() == 0 && in.empty(), "Entity sequence must end on the block boundary");
}
void view(Reader& in, std::uint32_t followed, float x, float y, float zoom) {
  sparse(in, camera);
  check(in.varuint() == 73 && in.u8() == (followed ? 0 : 4), "Lobby/simulation flag");
  check(in.varuint() == 0 && in.f32() == y && in.varuint() == 6 && in.u32() == followed &&
        in.varuint() == 0 && in.f32() == x && in.varuint() == 0 && in.f32() == zoom &&
        in.varuint() == 1, "View Y/follow/X/zoom");
}
void lobby() {
  check(WorldProjection(1, 1, 1).packet() == empty_snapshot_packet(1, 1, 1),
        "An empty projection must match the tested native bootstrap");
  constexpr std::array names{"training_grounds", "garden", "desert", "ocean", "jungle",
                             "ant_hell", "hel", "sewers", "factory", "pyramid"};
  constexpr std::array kinds{0U, 1U, 2U, 3U, 4U, 7U, 16U, 17U, 19U, 20U};
  for (std::size_t i = 0; i < names.size(); ++i) {
    WorldProjection entry(1, 2, 2);
    entry.region(map, names[i], 0x81234567).view(camera, 0, {720, 1000}, 1, true);
    const auto data = entry.packet();
    auto in = block(data, 2, 2);
    check(in.varuint() == 0 && in.u16() == 0 && in.u8() == 0, "Deletion and entity prefixes");
    geometry(in, map, 0, 0, 0, 0, 25);
    sparse(in, map);
    check(in.varuint() == 51 && in.varuint() == kinds[i] && in.varuint() == 0x81234567 &&
          in.varuint() == 1, "Resource kind and seed must both be varuint");
    view(in, 0, 720, 1000, 1);
    end_block(in);
  }
}

void map_seed() {
  const auto resource=[](std::string_view id,std::string_view seed) {
    return world::GardenMap::load_from_text("{\"schema\":\"world.compiled-map/1\",\"mapId\":\""+
      std::string(id)+"\""+std::string(seed)+R"(,"source":{"sha256":"test"},
      "grid":{"width":4,"height":4,"tileWidth":512},
      "bounds":{"minX":0,"minY":0,"maxX":2048,"maxY":2048},
      "playableRegion":{"minX":0,"minY":0,"maxX":2048,"maxY":2048},
      "spawn":[1000,1000],"collision":[],"spawnAreas":[],"checkpoints":[],"warps":[],"respawnAreas":[]})");
  };
  const auto desert=resource("desert","");
  const auto seed0=resource("pyramid",R"(,"pyramidSeed":0)");
  const auto seed77=resource("pyramid",R"(,"pyramidSeed":77)");
  const auto seedMax=resource("pyramid",R"(,"pyramidSeed":4294967295)");
  check(desert.region_seed()==1 && seed0.region_seed()==0 &&
        seed77.region_seed()==77 && seedMax.region_seed()==0xffffffff,
        "compiled seed assignment is not an exact u32");
  for(const auto input:{R"(,"pyramidSeed":-1)",R"(,"pyramidSeed":1.5)",R"(,"pyramidSeed":4294967296)"}) {
    try { (void)resource("pyramid",input); }
    catch(const core::JsonError&) {continue;}
    throw std::runtime_error("Invalid seed accepted");
  }
  try { (void)resource("desert",R"(,"pyramidSeed":77)"); }
  catch(const core::JsonError&) {return;}
  throw std::runtime_error("Unexpected seed on an ordinary fixed map");
}

void native_slot() {
  constexpr std::uint32_t handle=32772;
  const auto packet=WorldProjection(1,5,6).active_petal_slot(handle,4,127,32768,true,4).packet();
  auto in=block(packet,5,6);
  check(in.u32()==0,"HUD status unexpectedly deleted an entity");
  sparse(in,handle);
  check(in.varuint()==(28u^1u) && in.varuint()==5 &&
          in.varuint()==0 && in.varuint()==32768 && in.varuint()==0 && in.u8()==2 &&
          in.varuint()==0 && in.u8()==4 && in.varuint()==0 && in.u8()==127 && in.varuint()==1,
        "CF active HUD tag ordering, active index, counter, recharge or health byte");
  end_block(in);
  rejects([]{WorldProjection(1,5,6).active_petal_slot(handle,10,255,65535,false,{});});
}

void native_death_source() {
  const auto source=std::pair{world::Mob::wasp,world::Rarity::super};
  const auto data=WorldProjection(1,5,6).death_source(camera,source).death_source(camera,{}).packet();
  auto in=block(data,5,6);
  check(in.u32()==0,"Death display must not delete a mob or viewer entity");
  sparse(in,camera);
  check(in.varuint()==(83u^1u) && in.varuint()==1 && in.varuint()==56 && in.u8()==7 &&
        in.varuint()==1,"Death view must use the mob variant with the Super Wasp descriptor");
  sparse(in,camera);
  check(in.varuint()==(83u^1u) && in.varuint()==0 && in.cstring().empty() &&
        in.varuint()==1,"Clear the death view with the original empty text fallback");
  end_block(in);
  rejects([&]{WorldProjection(1,5,6).death_source(camera,std::pair{world::Mob::none,world::Rarity::super});});
}

void spawn_and_move() {
  world::WorldEntityView p;
  p.kind = world::EntityKind::player;
  p.name = "CfGarden";
  p.position = {720.5, 1000};
  p.facing = {0, 1};
  p.radius = 26;
  p.health = 50;
  p.max_health = 100;
  p.shield = 10;
  p.invulnerable = true;
  p.attack = true;
  p.appearance_flags = 34;
  p.orbit_speed = 3;
  p.mana = 5;
  p.max_mana = 20;
  WorldProjection spawn(1, 3, 5);
  spawn.entity(player, map, p).view(camera, player, p.position, 1.25f);
  const auto data = spawn.packet();
  auto in = block(data, 3, 5);
  check(in.u32() == 0, "No deletes plus three prefix bytes");
  geometry(in, player, map, 0, 720.5f, 1000, 26);
  sparse(in, player);
  check(in.varuint() == 0 && in.u8() == 16 && in.varuint() == 0 && in.u8() == 0,
        "Player layer/flags");
  check(in.varuint() == 8 && in.varuint() == 33 && in.varuint() == 0 && in.u8() == 64,
        "Flower attack/defend and independent gaze");
  check(in.varuint() == 2 && in.u8() == 64, "Native CF initial mana at field 15");
  check(in.varuint() == 7 && in.f32() == 3, "Native CF orbit dial field 21");
  check(in.varuint() == 2 && in.u8() == 128 && in.varuint() == 0 && in.u8() == 26 &&
        in.varuint() == 0 && in.u8() == 1, "Normalized health, shield and protection");
  check(in.varuint() == 44 && in.cstring() == p.name && in.varuint() == 1,
        "Only public player display name");
  view(in, player, 720.5f, 1000, 1.25f);
  end_block(in);

  p.position = {751.75, 956.25};
  p.attack = false;
  p.defend = true;
  p.facing = {-1, 0};
  p.orbit_speed = -3;
  WorldProjection motion(1, 517, 321);
  motion.move(player, p).view(camera, player, p.position).erase(32769);
  const auto moved = motion.packet();
  auto delta = block(moved, 517, 321);
  check(delta.varuint() == 1 && delta.u16() == 0 && delta.u32() == 32769 && delta.u8() == 0,
        "Delete previous generation before projecting the new handle");
  sparse(delta, player);
  check(delta.varuint() == 2 && delta.u16() == 0 && delta.varuint() == 3 &&
        delta.f32() == 956.25f && delta.varuint() == 0 && delta.f32() == 751.75f,
        "Movement must preserve Y before X and keep the player upright");
  check(delta.varuint() == 4 && delta.varuint() == 34 && delta.varuint() == 0 &&
        delta.u8() == 128 && delta.varuint() == 8 && delta.f32() == -3 &&
        delta.varuint() == 1, "Movement updates face and signed dial speed without reinstalling geometry");
  view(delta, player, 751.75f, 956.25f, 1);
  end_block(delta);
}

void mana_changes() {
  world::WorldEntityView p;
  p.kind = world::EntityKind::player;
  p.max_mana = 20;
  for (const auto amount : {20, 10, 0, -1}) {
    p.mana = std::max(0, amount);
    if (amount == -1) p.max_mana = 0;  // Removing all sources hides the bar.
    const auto packet = WorldProjection(1, 3, 5).status(player, p).packet();
    auto in = block(packet, 3, 5);
    check(in.u32() == 0, "Unexpected mana snapshot deletions");
    sparse(in, player);
    check(in.varuint() == 0 && in.u8() == 16 && in.varuint() == (14u ^ 1u) &&
              in.u8() == (amount == 20 ? 255 : amount == 10 ? 128 : amount == 0 ? 1 : 0),
          "Field 15 must distinguish full, half, empty-capacity and hidden mana");
    check(in.varuint() == (9u ^ 1u) && in.u8() == 255 && in.varuint() == 0 &&
              in.u8() == 0 && in.varuint() == 0 && in.u8() == 0 &&
              in.varuint() == (25u ^ 1u) && in.u16() == 0 && in.varuint() == 1,
          "Mana updates must not desynchronize later fields");
    end_block(in);
  }
}

void combat() {
  world::WorldEntityView mob;
  mob.mob = world::Mob::ladybug;
  mob.position = {715, 889};
  mob.facing = {0, 1};
  mob.health = 1;
  mob.max_health = 1000;
  mob.rarity = world::Rarity::ultra;
  mob.mob_state = 9;
  world::WorldEntityView petal;
  petal.kind = world::EntityKind::petal;
  petal.petal = world::Petal::basic;
  petal.position = {703, 900};
  petal.radius = 9;
  petal.petal_flags = 2;
  WorldProjection frame(1, 4, 5);
  frame.entity(32772, map, mob).entity(32773, map, petal, player);
  const auto data = frame.packet();
  auto in = block(data, 4, 5);
  check(in.u32() == 0, "No deletes");
  geometry(in, 32772, map, 16384, 715, 889, 25);
  sparse(in, 32772);
  check(in.varuint() == 0 && in.u8() == 12 && in.varuint() == 0 && in.u8() == 0 &&
        in.varuint() == 23 && in.u8() == 1 && in.varuint() == 0 && in.u8() == 0 &&
        in.varuint() == 0 && in.u8() == 2, "Mob layer and live fractional HP never zero");
  check(in.varuint() == 58 && in.u8() == 0 && in.varuint() == 0 &&
        in.varuint() == 3 && in.u8() == 6 && in.varuint() == 5 && in.u8() == 9 &&
        in.varuint() == 1, "Mob descriptor after flags, not a player nameplate");
  geometry(in, 32773, map, 0, 703, 900, 9);
  sparse(in, 32773);
  check(in.varuint() == 0 && in.u8() == 15 && in.varuint() == 0 && in.u8() == 0 &&
        in.varuint() == 4 && in.varuint() == 1 && in.u8() == 0 && in.varuint() == 0 &&
        in.u8() == 2, "Basic petal on the correct layer");
  check(in.varuint() == 17 && in.u8() == 255 && in.varuint() == 0 && in.u8() == 0 &&
        in.varuint() == 0 && in.u8() == 0 && in.varuint() == 42 && in.u32() == player &&
        in.varuint() == 1, "Petal health and full owner handle");
  end_block(in);
}

void status_and_loot() {
  world::WorldEntityView ladybug;
  ladybug.mob = world::Mob::ladybug;
  ladybug.health = 91;
  ladybug.max_health = 100;
  ladybug.effect_flags = 8;
  world::WorldEntityView loot;
  loot.kind = world::EntityKind::drop;
  loot.petal = world::Petal::basic;
  loot.drop_count = 340;
  loot.position = {12, 17};
  WorldProjection frame(1, 7, 6);
  frame.status(32772, ladybug).entity(32774, map, loot);
  const auto packet = frame.packet();
  auto in = block(packet, 7, 6);
  check(in.u32() == 0, "Unexpected deletion");
  sparse(in, 32772);
  check(in.varuint() == 0 && in.u8() == 12 && in.varuint() == 22 && in.u8() == 232 &&
        in.varuint() == 0 && in.u8() == 0 && in.varuint() == 0 && in.u8() == 2 &&
        in.varuint() == 24 && in.u16() == 8 && in.varuint() == 38 && in.u8() == 0 &&
        in.varuint() == 1, "Damage, effects and mob state without a second full");
  geometry(in, 32774, map, 0, 12, 17, 25, true);
  sparse(in, 32774);
  check(in.varuint() == 0 && in.u8() == 10 && in.varuint() == 0 && in.u8() == 0 &&
        in.varuint() == 23 && in.u8() == 255 && in.varuint() == 0 && in.u8() == 0 &&
        in.varuint() == 0 && in.u8() == 0, "Drop appearance and health");
  check(in.varuint() == 6 && in.u8() == 0 && in.varuint() == 0 && in.varuint() == 340 &&
        in.varuint() == 0 && in.varuint() == 0 && in.varuint() == 1 && in.u8() == 0 &&
        in.varuint() == 1, "Drop flags, count, petal variant and descriptor");
  end_block(in);
}

void leech_shared_health() {
  world::WorldEntityView part;
  part.mob = world::Mob::leech_body;
  part.segmented = true;
  part.health = 100;
  part.max_health = 100;
  WorldProjection frame(1, 7, 6);
  frame.entity(32775, map, part, 0, 32774);
  part.health = 50;
  frame.status(32775, part, 32774);
  const auto packet = frame.packet();
  auto in = block(packet, 7, 6);
  check(in.u32() == 0, "No deletes before Leech");
  geometry(in, 32775, map, 0, 0, 0, 25);
  sparse(in, 32775);
  check(in.varuint() == 0 && in.u8() == 12 && in.varuint() == 0 && in.u8() == 0 &&
        in.varuint() == 23 && in.u8() == 255 && in.varuint() == 0 && in.u8() == 0 &&
        in.varuint() == 0 && in.u8() == 4, "Shared HP Leech body must not install a second health bar");
  check(in.varuint() == 58 && in.u8() == 0 && in.varuint() == 0 && in.varuint() == 35 &&
        in.u8() == 0 && in.varuint() == 16 && in.u32() == 32774 && in.varuint() == 1,
        "Leech body keeps its descriptor and preceding segment");
  sparse(in, 32775);
  check(in.varuint() == 0 && in.u8() == 12 && in.varuint() == 22 && in.u8() == 128 &&
        in.varuint() == 0 && in.u8() == 0 && in.varuint() == 0 && in.u8() == 4 &&
        in.varuint() == 24 && in.u16() == 0 && in.varuint() == 53 && in.u32() == 32774 &&
        in.varuint() == 1, "A half-health Leech body must not regain its health bar");
  end_block(in);
}

void invalid() {
  rejects([]{ (void)WorldProjection(0, 1, 0); });
  rejects([]{ (void)WorldProjection(1, 0, 0); });
  WorldProjection frame(1, 1, 1);
  rejects([&]{ frame.region(map, "unknown"); });
  rejects([&]{ frame.erase(0); });
  rejects([&]{ frame.erase(2); });
  rejects([&]{ frame.view(camera, player, {}, 1, true); });
  rejects([&]{ frame.view(camera, player, {}, 0); });
  rejects([&]{ frame.view(camera, player, {std::numeric_limits<double>::max(), 0}); });
  world::WorldEntityView p;
  p.kind = world::EntityKind::player;
  rejects([&]{ frame.entity(player, player, p); });
  p.radius = 0;
  rejects([&]{ frame.entity(player, map, p); });
  p.radius = 25;
  p.facing.x = std::numeric_limits<double>::quiet_NaN();
  rejects([&]{ frame.move(player, p); });
  p.facing = {};
  p.name = std::string("bad\0name", 8);
  rejects([&]{ frame.entity(player, map, p); });
  p.name.clear();
  p.health = 2;
  rejects([&]{ frame.entity(player, map, p); });
  check(frame.packet() == empty_snapshot_packet(1, 1, 1),
        "Rejected record left a partial native projection");
}
}  // namespace

int main() {
  lobby();
  map_seed();
  spawn_and_move();
  native_slot();
  native_death_source();
  mana_changes();
  combat();
  status_and_loot();
  leech_shared_health();
  invalid();
  std::cout << "Candidate projection: maps, actor, motion, combat and invalid input passed\n";
}
