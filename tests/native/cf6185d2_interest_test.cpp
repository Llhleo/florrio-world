#include "candidate_garden_interest.hpp"

#include <iostream>
#include <stdexcept>

int main(int argc,char** argv) {
  using namespace florr;
  namespace cf=wire::candidate::cf6185d2;
  if (argc!=2) return 2;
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
