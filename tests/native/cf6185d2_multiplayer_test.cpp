#include "candidate_garden_authority.hpp"
#include "candidate_garden_interest.hpp"

#include <iostream>
#include <stdexcept>

using namespace florr;
using candidate_test::GardenAuthority;
using app::candidate::PreviewJournal;
using app::candidate::PreviewProgress;

namespace {
void check(bool pass,std::string_view what) {
  if (!pass) throw std::runtime_error(std::string(what));
}
}
int main(int argc,char** argv) {
  if (argc!=2) return 2;
  try {
    GardenAuthority a(argv[1],false,true,std::nullopt,true);
    GardenAuthority b(a.shared_world(),core::AccountId(2));
    a.prepare_persistent_name("Proof_A");
    b.prepare_persistent_name("Proof_B");
    a.join(core::ConnectionId(1));
    b.join(core::ConnectionId(2));
    const auto aa=a.player().value(), bb=b.player().value();
    auto& shared=a.world();
    check(&shared==&b.world() && aa.id!=bb.id && aa.life!=bb.life, "Distinct actors must share one Garden");
    const auto journals=[] {
      return std::pair{std::make_shared<PreviewJournal>(),std::make_shared<PreviewJournal>()};
    };
    auto [ja,jb]=journals();
    unsigned writes_a=0,writes_b=0;
    ja->commit=[&](const auto&){ ++writes_a; };
    jb->commit=[&](const auto&){ ++writes_b; };
    a.bind_journal(ja);
    b.bind_journal(jb);
    auto da=shared.spawn_drop(world::Petal::iris,world::Rarity::rare,aa.position,aa.life);
    auto db=shared.spawn_drop(world::Petal::rose,world::Rarity::rare,bb.position,bb.life);
    check(da.valid() && db.valid(),"Need distinct physical drops");
    for (int i=0;i<30;++i) a.tick();
    const auto iris=PreviewProgress::index(world::Petal::iris,world::Rarity::rare);
    const auto rose=PreviewProgress::index(world::Petal::rose,world::Rarity::rare);
    check(ja->progress.inventory[iris]==1 && ja->progress.inventory[rose]==0 && writes_a==1 &&
          jb->progress.inventory[iris]==0 && jb->progress.inventory[rose]==1 && writes_b==1,
          "One journal must not replace or write into the other");
    const auto* petal_a=shared.bodies().find(shared.petal_states().front().entity);
    check(petal_a!=nullptr,"Player has no real petal");
    const auto mob=shared.spawn_mob(world::Mob::ladybug,petal_a->position,15,100);
    shared.profile(mob)->armor=0;
    a.tick();
    const auto after_a=b.world().view(mob).value().health;
    check(after_a<100,"A's combat must resolve in the shared world");
    // The second player can affect the same damageable entity, not a clone.
    const auto slots=shared.petal_states();
    const auto second_slot=std::find_if(slots.begin(),slots.end(),[&](const auto& p){return p.owner_life==bb.life;});
    check(second_slot!=slots.end(),"Missing B petal");
    auto* target=shared.bodies().find(mob);
    const auto* b_petal=shared.bodies().find(second_slot->entity);
    check(target && b_petal,"Missing shared combat bodies");
    target->position=b_petal->position;
    a.tick();
    check(b.world().view(mob)->health<=after_a,"Inconsistent damage in common Garden");
    a.leave(core::ConnectionId(1));
    check(b.player()->id==bb.id && b.player()->alive,"A leaving changed B");
    const auto resumed=a.join(core::ConnectionId(3));
    check(resumed.life==aa.life && b.player()->life==bb.life,"Rejoin rebound the wrong account");
    a.leave(core::ConnectionId(3));
    a.start_selected(core::ConnectionId(4),3);
    const auto traveler=a.join(core::ConnectionId(4));
    check(traveler.name=="Proof_A" && a.world().map().map_id()=="jungle" &&
          b.world().map().map_id()=="garden" && b.player()->life==bb.life,
          "One client's map selection moved the other");
    std::cout<<"Shared Garden, separate rewards, common combat, and separate reconnect passed\n";
  } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
