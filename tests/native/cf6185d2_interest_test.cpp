#include "candidate_garden_interest.hpp"

#include <cmath>
#include <cstdint>
#include <numbers>
#include <iostream>
#include <stdexcept>

namespace {
using namespace florr;
namespace cf=wire::candidate::cf6185d2;
void check(bool ok,const char* note) {if (!ok) throw std::runtime_error(note);}
struct Number {
  std::uint32_t handle;
  std::uint8_t kind;
  float magnitude;
  bool operator==(const Number&) const = default;
};
struct Summary {
  std::vector<Number> numbers;
  std::map<std::uint32_t,std::uint8_t> flashes;
  std::vector<std::uint32_t> deleted;
};
Summary read(const cf::WorldProjection& snapshot,std::uint32_t tick) {
  const auto raw=snapshot.packet();
  wire::Reader packet(raw);
  check(packet.u8()==1 && packet.varuint()==1 && packet.varuint()==tick,"Invalid snapshot identity");
  (void)packet.varuint();
  const auto length=packet.varuint();
  wire::Reader entities(packet.take(length));
  Summary result;
  const auto count=entities.varuint();
  (void)entities.u16();
  for (unsigned i=0;i<count;++i) result.deleted.push_back(entities.u32());
  check(packet.u16()==0,"Commands must start after the extra CF post-list byte");
  while (auto tag=packet.varuint()) {
    check(tag==tick+1,"A native command's tick tag drifted");
    const auto command=packet.varuint(), target=packet.u32();
    if (command==66) result.numbers.push_back({target,packet.u8(),packet.f32()});
    else {
      check(command==39,"unexpected snapshot feedback command");
      check(result.flashes.emplace(target,packet.u8()).second,"duplicate same-tick flash");
    }
  }
  check(packet.u16()==0 && packet.varuint()==0 && packet.empty(),"Invalid command/footer boundary");
  return result;
}

// Exercise more than two complete 15-bit slot ranges on one connection.
// The original projection stopped publishing new entities after slot 32767.
void sustained_interest(const char* root) {
  candidate_test::GardenAuthority garden(root);
  const auto actor=garden.join(core::ConnectionId(10));
  auto& map=garden.world();
  candidate_test::GardenInterest interest;
  const auto anchor=map.spawn_mob(world::Mob::ladybug,actor.position,20,50);
  std::optional<std::uint32_t> pinned;
  std::map<std::uint32_t,std::uint32_t> previous;
  std::vector<std::uint32_t> retire;
  std::uint32_t generation=0;
  for (unsigned i=0;i<1050;++i) {
    std::vector<core::EntityId> shots;
    for (unsigned n=0;n<64;++n) {
      auto shot=map.spawn_entity(world::EntityKind::projectile,"churn",
                                 actor.position+core::Vec2{1,0},5,50);
      map.profile(shot)->petal=world::Petal::missile;
      shots.push_back(shot);
    }
    cf::WorldProjection frame(1,3+i,6);
    interest.append(frame,map,actor);
    const auto packet=read(frame,3+i);
    check(interest.handle(anchor).has_value(),"stable neighbor missing");
    if (!pinned) pinned=interest.handle(anchor);
    check(interest.handle(anchor)==pinned,"live neighbor handle changed");
    std::set<std::uint32_t> live{core::WireHandle(*pinned).slot()};
    for (auto old : retire)
      check(std::ranges::count(packet.deleted,old)==1,"stale projectile not erased exactly once");
    retire.clear();
    for (auto id : shots) {
      const auto projected=interest.handle(id);
      check(projected.has_value(),"projectile disappeared during a long session");
      const auto wire=core::WireHandle(*projected);
      check(wire.slot()>=16 && live.insert(wire.slot()).second,"slot aliases a live or reserved entity");
      check(wire.generation()==previous[wire.slot()]+1,"stale entity generation was reused");
      previous[wire.slot()]=wire.generation();
      generation=std::max(generation,wire.generation());
      retire.push_back(*projected);
      check(map.erase_entity(id),"fixture shot not removed");
    }
  }
  check(generation>=3,"fixture did not exercise two full recycle passes");
  cf::WorldProjection swap(1,1053,6);
  interest.clear(swap);
  check(!interest.handle(anchor),"old map handle survived a clear");
  interest.append(swap,map,actor);
  const auto new_anchor=interest.handle(anchor);
  check(new_anchor && new_anchor!=pinned,"map swap reused the old entity handle");
  check(std::ranges::count(read(swap,1053).deleted,*pinned)==1,"map swap did not erase old generation");
}

// The new compact walk must retain the offscreen reference chain and generate
// exactly the same native bytes as the original full-ID tree, even across
// a boundary move and erasing/reusing a chain's live entity slots.
void segment_walk_native_parity(const char* root) {
  using namespace florr;
  using Walk=world::WorldInstance::InterestSegmentWalk;
  auto map=world::GardenMap::load_from_text(R"MAP({
    "schema":"world.compiled-map/1","mapId":"desert","source":{"sha256":"native-interest"},
    "grid":{"width":16,"height":16,"tileWidth":512},
    "bounds":{"minX":0,"minY":0,"maxX":8192,"maxY":8192},
    "playableRegion":{"minX":0,"minY":0,"maxX":8192,"maxY":8192},"spawn":[4000,4100],
    "collision":[],"checkpoints":[],"warps":[],"respawnAreas":[],"spawnAreas":[]
  })MAP");
  auto catalog=std::make_shared<const world::WorldCatalog>(world::WorldCatalog::load(
      std::filesystem::path(root)/"data/catalog/catalog.json"));
  world::WorldInstance instance(core::WorldInstanceId(81),std::move(map),77,catalog);
  const core::AccountId account(1);
  instance.enqueue_join(account,core::ConnectionId(1));
  instance.step(.05);
  const auto viewer_id=instance.players().find_account(account)->body;
  const auto viewer_position=instance.view(viewer_id)->position;
  const auto head=instance.admin_spawn_mob(world::Mob::centipede_desert,world::Rarity::unusual,
                                          viewer_position+core::Vec2{1460,0});
  const auto neighbor=instance.admin_spawn_mob(world::Mob::centipede_desert,world::Rarity::unusual,
                                              viewer_position+core::Vec2{1450,120});
  check(head.valid() && neighbor.valid(),"could not seed two real desert chains");
  candidate_test::GardenInterest original(Walk::legacy_tree), compact;
  const auto same_packet=[&](std::uint32_t tick) {
    const auto viewer=instance.view(viewer_id).value();
    cf::WorldProjection left(1,tick,5), right(1,tick,5);
    original.append(left,instance,viewer);
    compact.append(right,instance,viewer);
    check(left.packet()==right.packet(),"compact segment walk changed native bytes");
  };
  const auto real_head=instance.view(head).value();
  check((real_head.position-viewer_position).length()>1200+real_head.radius,
        "first head must be offscreen before its tail restores the reference path");
  same_packet(3);
  check(compact.handle(head).has_value() && compact.handle(neighbor).has_value(),
        "tails did not retain both offscreen live parents");
  instance.bodies().find(viewer_id)->position=viewer_position-core::Vec2{180,0};
  instance.step(.05);
  same_packet(4);
  const auto old_handle=compact.handle(head);
  check(old_handle.has_value(),"edge move hid the whole first chain");
  check(instance.admin_remove_mob(head),"could not erase the first chain");
  const auto replacement=instance.admin_spawn_mob(world::Mob::centipede_desert,world::Rarity::unusual,
                                                  viewer_position+core::Vec2{1360,-80});
  check(replacement.valid(),"could not replace the first chain");
  same_packet(5);
  check(!compact.handle(head) && compact.handle(replacement).has_value() &&
            compact.handle(replacement)!=old_handle,
        "old head generation retained or aliased its replacement");
}

// Each viewer's native dummy total is accumulated from the numeric commands
// in that connection's snapshots. Nearby teammates should still see hit flashes.
void personal_dummy_numbers(const char* root) {
  candidate_test::GardenAuthority a(root, false, false, std::nullopt, true);
  candidate_test::GardenAuthority b(a.shared_world(), core::AccountId(2));
  candidate_test::GardenAuthority spectator(a.shared_world(), core::AccountId(3));
  auto av = a.join(core::ConnectionId(10));
  auto bv = b.join(core::ConnectionId(11));
  auto sv = spectator.join(core::ConnectionId(12));
  auto& map = a.world();
  map.enqueue_loadout(av.owner, {});
  map.enqueue_loadout(bv.owner, {});
  map.enqueue_loadout(sv.owner, {});
  a.tick();
  map.bodies().find(bv.id)->position = av.position + core::Vec2{0, 85};
  map.bodies().find(sv.id)->position = av.position + core::Vec2{0, 170};
  const auto p = av.position + core::Vec2{115, 0};
  const auto dummy = map.spawn_entity(world::EntityKind::mob, "Dummy", p, 10, 1e8);
  map.profile(dummy)->map_object = world::MapObjectKind::target_dummy;
  candidate_test::GardenInterest first, second, observing;
  unsigned tick = 3;
  const auto project = [&](auto& interest, const auto& viewer) {
    cf::WorldProjection frame(1, tick, 6);
    interest.append(frame, map, viewer, cf::fixture_region, cf::fixture_player, true);
    return read(frame, tick++);
  };
  project(first, a.player().value()); project(second, b.player().value());
  project(observing, spectator.player().value());
  check(first.handle(dummy) && second.handle(dummy) && observing.handle(dummy),
        "Both attackers and the spectator must see the same trainer");
  const auto cursor = map.event_cursor();
  // Real physical projectile contacts, deliberately different amounts per owner.
  for (const auto& [who, amount] : {std::pair{av, 13.}, std::pair{bv, 37.}}) {
    const auto shot = map.spawn_entity(world::EntityKind::projectile, "Training shot", p, 1, 100,
                                       who.owner, who.life);
    auto* hit = map.profile(shot);
    hit->petal = world::Petal::missile;
    hit->damage = amount;
    hit->lifetime = map.elapsed() + .2;
  }
  a.tick();
  const auto check_personal = [&](auto& interest, const auto& viewer, float self, float other) {
    const auto frame = project(interest, viewer);
    const auto target = interest.handle(dummy).value();
    const auto hits = std::count_if(map.events_after(cursor), map.events().end(), [&](const auto& hit) {
      return hit.type == "health-change" && hit.entity == dummy && hit.value < 0 &&
             hit.owner == viewer.owner && hit.hit_damage == self;
    });
    check(hits > 0 && std::ranges::count(frame.numbers, Number{target, 0, self}) == hits &&
              std::ranges::count(frame.numbers, Number{target, 0, other}) == 0,
          "Dummy showed another account's damage or lost the attacker's own hit");
    check(frame.flashes.contains(target), "Shared dummy hit reaction was lost");
    check(project(interest, viewer).numbers.empty(), "Personal dummy totals double-counted a hit");
  };
  check_personal(first, a.player().value(), 13, 37);
  check_personal(second, b.player().value(), 37, 13);
  const auto watch = project(observing, spectator.player().value());
  const auto target = observing.handle(dummy).value();
  check(std::ranges::none_of(watch.numbers, [&](const Number& n){ return n.handle == target; }) &&
            watch.flashes.contains(target), "Spectator should get only the shared dummy hit reaction");
}

void feedback(const char* root) {
  candidate_test::GardenAuthority garden(root);
  auto& map=garden.world();
  const auto first=garden.join(core::ConnectionId(10));
  map.enqueue_loadout(first.owner,{});
  garden.tick();
  // Stable, visible targets plus an offscreen negative control.
  const auto dummy=map.spawn_entity(world::EntityKind::mob,"Dummy",first.position+core::Vec2{80,0},20,1e10);
  auto* trainer=map.profile(dummy);
  trainer->map_object=world::MapObjectKind::target_dummy;
  trainer->damage=0;
  const auto enemy=map.spawn_mob(world::Mob::ladybug,first.position+core::Vec2{190,0},15,100);
  const auto remote=map.spawn_mob(world::Mob::ladybug,first.position+core::Vec2{-4000,0},10,100);
  map.profile(enemy)->damage=0;
  map.profile(enemy)->armor=0;
  const auto projectile=[&](core::EntityId target,world::Petal kind,double damage,bool incoming=false) {
    const auto pos=map.view(target)->position;
    const auto id=map.spawn_entity(world::EntityKind::projectile,"Feedback fixture",pos,1,100,
        incoming?core::AccountId{}:first.owner,incoming?core::LifeId{}:first.life);
    auto* value=map.profile(id);
    value->petal=kind;
    value->hostile=incoming;
    value->damage=damage;
    value->lifetime=.2;
  };
  candidate_test::GardenInterest interest;
  unsigned tick=3;
  const auto project=[&] {
    cf::WorldProjection snapshot(1,tick,6);
    interest.append(snapshot,map,garden.player().value());
    return read(snapshot,tick++);
  };
  check(project().numbers.empty(),"A fresh view replayed old combat");
  const auto target=interest.handle(dummy).value(), mob=interest.handle(enemy).value();
  check(!interest.handle(remote),"offscreen fixture unexpectedly visible");
  projectile(first.id,world::Petal::missile,23,true);
  projectile(dummy,world::Petal::blueberries,31);
  // Status integration goes through the real poison damage settlement.
  for (auto who:{enemy,remote}) {
    auto& status=map.profile(who)->status;
    status.poison_dps=180;
    status.poison_until=map.elapsed()+.05;
    status.poison_life=first.life;
  }
  garden.tick();
  const auto live=project();
  const auto number=[&](std::uint32_t h,std::uint8_t k,float n) {
    return std::ranges::count(live.numbers,Number{h,k,n});
  };
  const auto strikes=std::ranges::count_if(map.events(),[&](const auto& event) {
    return event.type=="health-change" && event.value<0 && event.entity==dummy;
  });
  check(strikes>0 && live.numbers.size()==static_cast<std::size_t>(strikes+2) &&
        number(cf::fixture_player,0,23)==1 && number(target,2,31)==strikes && number(mob,1,9)==1,
        "Incorrect incoming, dummy, poison or offscreen number");
  check(live.flashes.size()==3 && live.flashes.at(target)==0 &&
        live.flashes.at(mob)==22 && live.flashes.at(cf::fixture_player)==29,
        "Incorrect normalized flash strengths");
  check(project().numbers.empty(),"The same world event replayed on an unchanged projection");
  const auto punch=map.spawn_mob(world::Mob::rock,garden.player()->position,18,100);
  map.profile(punch)->armor=0;
  map.profile(punch)->damage=14;
  check(project().numbers.empty(),"A newly introduced target replayed damage");
  const auto punch_handle=interest.handle(punch).value();
  garden.tick();
  const auto contact=project();
  check(std::ranges::find(contact.numbers,Number{cf::fixture_player,0,14})!=contact.numbers.end() &&
        std::ranges::find(contact.numbers,Number{punch_handle,0,25})!=contact.numbers.end(),
        "Flower and mob body contact didn't show both red numbers");
  map.erase_entity(punch);
  projectile(enemy,world::Petal::missile,138);
  garden.tick();
  check(!map.view(enemy),"Lethal test contact did not settle");
  const auto killed=project();
  check(killed.numbers==std::vector<Number>{{mob,0,138}} &&
        std::ranges::find(killed.deleted,mob)==killed.deleted.end() && interest.handle(enemy)==mob,
        "Lethal overkill lost its native anchor or displayed only the clamped HP change");
  for (unsigned i=0;i<7;++i) {
    garden.tick();
    check(project().numbers.empty() && interest.handle(enemy)==mob,
          "Terminal target was retired early or replayed its floating number");
  }
  garden.tick();
  const auto removed=project();
  check(removed.numbers.empty() && std::ranges::find(removed.deleted,mob)!=removed.deleted.end() &&
        !interest.handle(enemy),"A terminal target outlived its 400 ms fade");
}
} // namespace

void functional_petals(const std::filesystem::path& root) {
  using namespace florr;
  namespace cf=wire::candidate::cf6185d2;
  using world::Petal;
  using world::Rarity;
  candidate_test::GardenAuthority game(root);
  auto actor=game.join(core::ConnectionId(10));
  auto& map=game.world();
  const auto wear=[&](const world::Loadout& loadout) {
    map.enqueue_loadout(actor.owner,loadout);
    game.tick();
    actor=*game.player();
  };
  const auto near=[](double a,double b) {return std::abs(a-b)<1e-6;};
  world::Loadout loadout{};
  loadout[0]={Petal::moon,Rarity::ultra};
  wear(loadout);
  const auto probe=map.spawn_mob(world::Mob::ladybug,actor.position+core::Vec2{-1850,0},15,100);
  candidate_test::GardenInterest interest;
  unsigned tick=3;
  const auto publish=[&] {
    cf::WorldProjection view(1,tick++,6);
    interest.append(view,map,actor);
    return interest.handle(probe).has_value();
  };
  check(!publish(),"Plain viewport projected the remote marker");
  check(near(candidate_test::authoritative_view_zoom(map,actor),1),"Plain viewport zoom is not restored");
  const auto recharge=[&] {return map.petal_slot_status(actor.life)[0].recharge_progress;};
  const auto started=recharge();
  const auto ordinary_orbit=actor.orbit_speed;
  loadout[1]={Petal::antennae,Rarity::ultra};
  loadout[2]={Petal::golden_leaf,Rarity::ultra};
  loadout[3]={Petal::faster,Rarity::common};
  wear(loadout);
  check(near(candidate_test::authoritative_view_zoom(map,actor),
             1/(1+map.player_stats(actor.life).vision_delta)) &&
            candidate_test::authoritative_view_zoom(map,actor)<.5 &&
            (actor.appearance_flags&4),"Ultra Antennae scale or native wear bit is missing");
  check(publish(),"Ultra Antennae enlarged camera without projecting the newly visible mob");
  check(near(actor.orbit_speed,ordinary_orbit+.5),"Faster did not increase authoritative orbit rate");
  const auto boosted=recharge();
  check(near(boosted-started,.05/(100*.825)),
        "Golden Leaf did not physically accelerate the already recharging Moon");
  loadout[1]={Petal::mecha_antennae,Rarity::ultra};
  wear(loadout);
  check(candidate_test::authoritative_view_zoom(map,actor)<.6 &&
            (actor.appearance_flags&16384) && !(actor.appearance_flags&4),
        "Mecha Antennae swap did not replace the visual and camera effects");
  loadout[1]={};
  loadout[2]={};
  loadout[3]={};
  wear(loadout);
  check(near(actor.orbit_speed,ordinary_orbit),"Removing Faster left a stale orbit boost");
  check(near(candidate_test::authoritative_view_zoom(map,actor),1) && !publish() &&
            !(actor.appearance_flags&(4|16384)),
        "Unequip leaves stale vision, wearer effect or offscreen entities");
  check(near(recharge()-boosted,.05/(100*.825)+.05/100),
        "Removing Golden Leaf changed prior progress rather than restoring the rate");
}


// Track one physical Basic through wrap-around, row edits, Q/E and reverse.
// Comparing the phase accumulator to a second call of the same speed formula
// would miss a clock or motion bug. Read tag 21 and both actual XY transforms.
void orbit_motion(const std::filesystem::path& root) {
  using namespace florr;
  using world::Petal;
  using world::Rarity;
  const core::ConnectionId connection(10);
  candidate_test::GardenAuthority garden(root);
  const auto owner=garden.join(connection);
  auto& map=garden.world();
  world::Loadout row{};
  row[0]={Petal::basic,Rarity::common};
  map.enqueue_loadout(owner.owner,row);
  unsigned sequence=0;
  const auto measure=[&](std::uint8_t buttons,std::uint8_t dial,double expected) {
    check(garden.accept(connection,{++sequence,buttons,0,0,dial,1}),"Rejected rotation input");
    for (int i=0;i<100;++i) garden.tick();  // Let row reloads and the orbit spring settle.
    const auto tracked=map.petal_states().front().entity;
    const auto basic=map.view(tracked);
    check(basic && basic->petal==Petal::basic,"Missing physical Basic");
    double previous{},travel{};
    const double start=map.elapsed();
    for (int i=0;i<=80;++i) {
      if (i) garden.tick();
      constexpr std::uint32_t body=32769,petal=32784;
      const auto packet=cf::WorldProjection(1,3+i,6)
        .move(body,*garden.player()).move(petal,map.view(tracked).value()).packet();
      wire::Reader envelope(packet);
      check(envelope.u8()==1 && envelope.varuint()==1 && envelope.varuint()==3u+i &&
            envelope.varuint()==6,"Wrong orbit frame");
      const auto size=envelope.varuint();
      wire::Reader frame(envelope.take(size));
      check(frame.u32()==0,"Unexpected deletion");
      const auto xy=[&](std::uint32_t handle) {
        check(frame.u32()==handle && frame.u8()==156 && frame.varuint()==1 &&
              frame.varuint()==2,"Missing orbit transform");
        (void)frame.u16();
        check(frame.varuint()==3,"Missing orbit Y");
        const auto y=frame.f32();
        check(frame.varuint()==0,"Missing orbit X");
        return core::Vec2{frame.f32(),y};
      };
      const auto center=xy(body);
      check(frame.varuint()==4,"Missing flower appearance");
      (void)frame.varuint();
      check(frame.varuint()==0,"Missing facing");
      (void)frame.u8();
      check(frame.varuint()==8 && std::abs(frame.f32()-expected)<.0001 &&
            frame.varuint()==1,"Native signed dial lost its rotation rate");
      const auto delta=xy(petal)-center;
      const auto angle=std::atan2(delta.y,delta.x);
      if (i) travel+=std::remainder(angle-previous,2*std::numbers::pi);
      previous=angle;
    }
    check(std::abs(travel/(map.elapsed()-start)-expected)<.01,
          "Actual petal transform rate differs from the native dial");
  };
  measure(0,255,2.5);
  measure(sim::input_defend_bit,0,.75);
  map.enqueue_talents(owner.owner,{52,53,54,55,56});
  row[1]={Petal::faster,Rarity::common};
  row[2]={Petal::faster,Rarity::eternal};
  map.enqueue_loadout(owner.owner,row);
  measure(sim::input_attack_bit,255,8.1);
  row[3]={Petal::yin_yang,Rarity::rare};
  map.enqueue_loadout(owner.owner,row);
  measure(0,128,-8.1*(.3+.7*128/255));
  std::swap(row[2],row[12]);
  map.enqueue_loadout(owner.owner,row);
  measure(sim::input_defend_bit,255,-6.);
}

int main(int argc,char** argv) {
  using namespace florr;
  namespace cf=wire::candidate::cf6185d2;
  if (argc!=2) return 2;
  orbit_motion(argv[1]);
  personal_dummy_numbers(argv[1]);
  feedback(argv[1]);
  sustained_interest(argv[1]);
  segment_walk_native_parity(argv[1]);
  functional_petals(argv[1]);
  const auto fail=[](bool ok,const char* note){if (!ok) throw std::runtime_error(note);};
  candidate_test::GardenAuthority garden(argv[1]);
  const auto actor=garden.join(core::ConnectionId(10));
  const auto mob=garden.world().spawn_mob(world::Mob::ladybug,actor.position+core::Vec2{90,0},20,50);
  candidate_test::GardenInterest projection;
  cf::WorldProjection layer(1,3,5);
  projection.append(layer,garden.world(),actor);
  const auto existing=projection.handle(mob);
  fail(existing.has_value() && layer.packet().size()>25,"local actor or mob was not projected");
  cf::WorldProjection delta(1,4,6);
  projection.append(delta,garden.world(),actor);
  fail(projection.handle(mob)==existing,"an existing mob handle was replaced");
  fail(garden.world().erase_entity(mob),"fixture mob wasn't removed");
  cf::WorldProjection gone(1,5,6);
  projection.append(gone,garden.world(),actor);
  fail(!projection.handle(mob),"removed mob was retained");
  const auto next=garden.world().spawn_mob(world::Mob::ladybug,actor.position+core::Vec2{90,0},20,50);
  cf::WorldProjection replacement(1,6,6);
  projection.append(replacement,garden.world(),actor);
  fail(projection.handle(next).has_value() && projection.handle(next)!=existing,"reused a stale native handle");
  const auto position=actor.position+core::Vec2{60,10};
  auto spawn_projectile=[&]{return garden.world().spawn_entity(world::EntityKind::projectile,"interest-test",position,5,50);};
  const auto stinger=spawn_projectile();
  auto* needle=garden.world().profile(stinger);
  needle->hostile=true;
  needle->native_projectile_type=2;
  const auto missile=spawn_projectile();
  garden.world().profile(missile)->petal=world::Petal::missile;
  const auto unknown=spawn_projectile();
  garden.world().profile(unknown)->native_projectile_type=255;
  cf::WorldProjection flight(1,7,6);
  projection.append(flight,garden.world(),actor);
  const auto threat=projection.handle(stinger);
  fail(threat.has_value(),"known detached enemy stinger was not projected");
  fail(projection.handle(missile).has_value(),"known detached petal projectile was not projected");
  fail(!projection.handle(unknown),"undescribed projectile was projected");
  cf::WorldProjection continued_flight(1,8,6);
  projection.append(continued_flight,garden.world(),actor);
  fail(projection.handle(stinger)==threat,"detached projectile replaced its handle mid-flight");
  fail(garden.world().erase_entity(stinger),"projectile could not be erased");
  cf::WorldProjection impact(1,9,6);
  projection.append(impact,garden.world(),actor);
  fail(!projection.handle(stinger),"removed projectile was retained");
  for (const auto kind : {world::Mob::centipede, world::Mob::leech}) {
    const auto head = garden.world().spawn_mob_from_catalog(kind, world::Rarity::common,
                                                           actor.position + core::Vec2{250, 0});
    fail(head.valid(),"could not seed segmented mob");
    cf::WorldProjection appear(1,10,6);
    projection.append(appear,garden.world(),actor);
    fail(projection.handle(head).has_value(),"missing a segmented mob head in the live projection");
    std::size_t links = 0;
    for (const auto& segment : garden.world().entities_in_interest(actor.position,1200)) {
      if (!segment.segmented || !segment.segment_leader.valid()) continue;
      ++links;
      fail(projection.handle(segment.id).has_value() && projection.handle(segment.segment_leader).has_value(),
           "visible segment and preceding leader must both have a native handle");
    }
    fail(links > 0,"the fixture needs body segments");
    fail(garden.world().admin_remove_mob(head),"could not remove a segmented mob");
    cf::WorldProjection leave(1,11,6);
    projection.append(leave,garden.world(),actor);
    fail(!projection.handle(head),"removed chain retained stale handles");
  }
  const auto dummy=garden.world().spawn_entity(world::EntityKind::mob,"Dummy",actor.position+core::Vec2{90,0},25,1e10);
  garden.world().profile(dummy)->map_object=world::MapObjectKind::target_dummy;
  cf::WorldProjection training(1,12,6);
  projection.append(training,garden.world(),actor);
  fail(projection.handle(dummy).has_value(),"training dummy is missing from the native scene");
  // Captured from the native serializer. An absent bit shares its byte
  // with subsequent absent flags, but each present value byte-aligns it.
  const auto decode=[](cf::Codec::Bytes parameters) {
    cf::Codec::Bytes payload{7,1};
    payload.insert(payload.end(),parameters.begin(),parameters.end());
    cf::transform_reliable_payload(payload);
    return cf::decode_candidate_observations(
        wire::Writer{}.u8(1).varuint(1).append(payload).bytes,true,true);
  };
  const auto all=decode({1,35,1,17,1,5,1,3});
  fail(all.complete && all.records.size()==1 && all.records[0].dummy.has_value(),
       "native dummy settings command was not handled");
  const auto edit=*all.records[0].dummy;
  fail(edit.damage==35 && edit.armor==17 && edit.attack==5 && edit.body==3,
       "dummy controls lost field ordering");
  for (const auto& bytes : {cf::Codec::Bytes{1,35,0}, cf::Codec::Bytes{2,17,0},
                            cf::Codec::Bytes{4,5,0}, cf::Codec::Bytes{8,3},
                            cf::Codec::Bytes{2,0,0}, cf::Codec::Bytes{8,0}})
    fail(decode(bytes).complete,"valid partial dummy command was rejected");
  for (const auto& bytes : {cf::Codec::Bytes{0}, cf::Codec::Bytes{1,0,0}, cf::Codec::Bytes{2,51,0},
                            cf::Codec::Bytes{4,6,0}, cf::Codec::Bytes{8,4}, cf::Codec::Bytes{16},
                            cf::Codec::Bytes{3,35,0}, cf::Codec::Bytes{1,35}})
    fail(!decode(bytes).complete,"invalid dummy command was accepted");
  std::cout << "Garden live interest: entering/leaving mobs, stable handles and known detached projectiles\n";
}
