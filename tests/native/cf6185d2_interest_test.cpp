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
  std::cout << "Garden live interest: entering/leaving mobs, stable handles and known detached projectiles\n";
}
