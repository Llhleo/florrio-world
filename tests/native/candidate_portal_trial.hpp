#pragma once

// Test-only, bounded local scene setup. No input emulation or world rewriting:
// only an initial staging point outside the real portal and a live test mob.
#include "candidate_garden_session.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <ostream>
#include <stdexcept>

namespace florr::candidate_test {

struct PortalTrial {
  const world::MapWarp* portal{};
  world::WorldInstance* source{};
  core::EntityId departing{};
  core::LifeId initial_life{};
  core::EntityId target{};
  core::Vec2 staged{};
  world::Mob species{};
  bool entered{},transferred{};
  unsigned dwell{};

  void stage(GardenAuthority& garden,std::string_view name,bool pyramid_trial=false,bool crystal_trial=false) {
    if (source || !garden.player() || !garden.player()->alive)
      throw std::invalid_argument("No new approach allowed");
    if (pyramid_trial && name!="pyramid") throw std::invalid_argument("Expected a Pyramid approach");
    if (crystal_trial && name!="crystal_room") throw std::invalid_argument("Expected a Crystal Room approach");
    if (pyramid_trial || crystal_trial) species=world::Mob::none;
    else if (name=="desert") species=world::Mob::cactus;
    else if (name=="ocean") species=world::Mob::starfish;
    else if (name=="jungle") species=world::Mob::leafbug;
    else if (name=="sewers") species=world::Mob::silverfish;
    else if (name=="ant_hell") species=world::Mob::ant_soldier;
    else if (name=="factory") species=world::Mob::spider_mecha;
    else throw std::invalid_argument("Not a directly connected Garden destination");
    source=&garden.world();
    if (source->map().map_id()!=(pyramid_trial?"desert":"garden")) throw std::runtime_error("Wrong origin");
    const auto& portals=source->map().warps();
    const auto found=std::find_if(portals.begin(),portals.end(),[&](const auto& warp) {
      return warp.kind=="warp" && warp.map==name;
    });
    if (found==portals.end()) throw std::runtime_error("Authored portal missing");
    portal=&*found;
    const auto actor=garden.player().value();
    departing=actor.id;
    initial_life=actor.life;
    for (const auto direction:std::array<core::Vec2,4>{{{1,0},{0,1},{-1,0},{0,-1}}}) {
      const auto start=portal->position+direction*155;
      if (std::any_of(portals.begin(),portals.end(),[&](const auto& w) {
           return w.kind=="warp" && w.contains(start);
          })) continue;
      bool clear=true;
      for (unsigned n=0;n<=16;++n)
        clear&=!source->map().blocked(portal->position+direction*(155.*n/16),actor.collision_radius);
      if (!clear) continue;
      staged=start;
      source->bodies().find(departing)->position=staged;
      return;
    }
    throw std::runtime_error("No safe staging point outside the active portal");
  }

  void inspect(GardenAuthority& garden) {
    if (!source || transferred) return;
    const auto actor=garden.player().value();
    if (&garden.world()!=source) {
      if (!entered || dwell<20 || garden.world().map().map_id()!=portal->map ||
          actor.life==initial_life || source->bodies().find(departing) ||
          garden.world().map().blocked(actor.position,actor.collision_radius))
        throw std::runtime_error("Invalid authoritative transfer or early source departure");
      transferred=true;
      return;
    }
    if (portal->contains(actor.position)) {
      if ((actor.position-staged).length()<10) throw std::runtime_error("No movement into portal");
      entered=true;
      ++dwell;
    } else {
      dwell=0;
    }
  }

  void spawn(GardenAuthority& garden, bool mummy = false) {
    if (!transferred || target.valid()) throw std::invalid_argument("Incorrect target state");
    auto& world=garden.world();
    const auto actor=garden.player().value();
    if (!actor.alive || actor.attack) throw std::invalid_argument("Need a neutral living actor");
    for (unsigned ray=0;ray<16;++ray) {
      const double angle=ray*6.283185307179586/16;
      const auto position=actor.position+core::Vec2{std::cos(angle)*150,std::sin(angle)*150};
      if (world.map().blocked(position,18) || world.map().shortcut(position)) continue;
      bool clear=true;
      for (const auto& slot:world.petal_states()) {
        const auto petal=world.view(slot.entity);
        if (petal && petal->alive && (petal->position-position).length()<petal->radius+20)
          clear=false;
      }
      if (!clear) continue;
      if (mummy && world.map().map_id() != "desert")
        throw std::invalid_argument("Wild Mummy proof belongs to Desert");
      if (mummy) {
        // Controlled final exchange. Use the catalog species and real max HP;
        // stage a wounded Mummy just outside the resting orbit, in Desert.
        target=world.spawn_mob_from_catalog(world::Mob::beetle_mummy,world::Rarity::common,position);
        world.profile(target)->health=6;
        world.profile(target)->status.shock_until=world.elapsed()+2;
      } else {
        target=world.spawn_mob(species,position,18,100);
      }
      world.profile(target)->armor=0;
      return;
    }
    throw std::runtime_error("No test mob location outside the resting orbit");
  }

  void dump(GardenAuthority& garden,std::ostream& stream) const {
    const auto actor=garden.player().value();
    stream << ",\"map\":\"" << garden.world().map().map_id() << "\",\"attack\":" << (actor.attack?"true":"false");
    if (portal)
      stream << ",\"entrance\":[" << portal->position.x << ',' << portal->position.y << ']'
             << ",\"inside\":" << (portal->contains(actor.position)&&!transferred?"true":"false")
             << ",\"dwell\":" << dwell;
    if (target.valid()) {
      const auto mob=garden.world().view(target);
      if (mob) stream << ",\"targetHp\":" << mob->health << ",\"targetMaxHp\":" << mob->max_health
                      << ",\"targetEffects\":" << mob->effect_flags;
    }
  }
};

} // namespace florr::candidate_test
