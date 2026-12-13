#pragma once

#include "app/candidate/cf6185d2_local_save.hpp"
#include "candidate_garden_session.hpp"
#include "core/high_zone_density.hpp"
#include "core/json.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <iomanip>
#include <set>
#include <sstream>

namespace florr::net::candidate {

// Runs on the candidate's own serialized gateway event loop. In particular,
// this adapter never constructs legacy Guests, Sessions or AdminActions.
class PreviewAdmin {
  using Save=app::candidate::LocalPreviewSave;
  using Shared=candidate_test::GardenAuthority::SharedWorld;
  using Json=core::JsonValue;
  using Clock=std::chrono::steady_clock;
  std::string epoch_;
  Clock::time_point next_notice_{};

  static std::string error(std::string_view code) {
    return "{\"error\":\""+std::string(code)+"\"}";
  }
  static std::uint32_t number(const Json& j,std::uint32_t limit=UINT32_MAX) {
    const auto n=j.as_integer();
    if (n<0 || static_cast<std::uint64_t>(n)>limit) throw core::JsonError("Invalid numeric field");
    return static_cast<std::uint32_t>(n);
  }
  static bool player_id(std::string_view id) {
    return id.size()==32 && id.starts_with("preview-") &&
           id.substr(8).find_first_not_of("0123456789abcdef")==id.npos;
  }
  static bool spawnable(const world::MobDefinition& def) {
    return def.kind!=world::Mob::none && (def.role==world::MobRole::mob || def.role==world::MobRole::boss) &&
           def.status!=world::CatalogStatus::empty && def.status!=world::CatalogStatus::missing;
  }
  static bool manageable(const world::WorldEntityView& e) {
    // Do not tear down map objects, a player's summons, or a single link
    // in a segmented chain. The world removes the entire chain by its head.
    return e.alive && e.kind==world::EntityKind::mob && e.mob!=world::Mob::none &&
           !e.owner.valid() && !e.owner_life.valid() && e.map_object==world::MapObjectKind::none &&
           !(e.segmented && e.segment_leader.valid());
  }
  static void definitions(std::ostream& out,const auto& list) {
    bool first=true;
    out<<'[';
    for (const auto& def:list) {
      std::uint32_t id{};
      std::string_view sid;
      if constexpr (requires {world::mob_sid(def.kind);}) {
        if (!spawnable(def)) continue;
        id=world::client_mob(def.kind);
        sid=world::mob_sid(def.kind);
      } else {
        if (def.kind==world::Petal::none) continue;
        id=world::client_petal(def.kind);
        sid=world::petal_sid(def.kind);
      }
      if (!first) out<<',';
      first=false;
      out<<"{\"id\":"<<id<<",\"name\":"<<std::quoted(def.name)<<",\"sid\":"<<std::quoted(sid)<<",\"rarities\":[";
      bool first_tier=true;
      for (const auto& rank:world::rarity_registry) if (def.rarities[rank.kind]) {
        if (!first_tier) out<<',';
        first_tier=false;
        out<<rank.client_id;
      }
      out<<"]}";
    }
    out<<']';
  }
  std::string catalog(const Shared& shared) const {
    std::ostringstream out;
    out<<"{\"epoch\":"<<std::quoted(epoch_)<<",\"drop\":"<<*shared.drop_multiplier
       <<",\"highZoneDensityPercent\":"<<*shared.high_zone_density
       <<",\"tp\":"<<shared.max_level_tp<<",\"maps\":[";
    bool first=true;
    for (const auto& [map,_]:shared.router->maps()) {
      if (!first) out<<',';
      first=false;
      out<<std::quoted(map);
    }
    out<<"],\"worlds\":[";
    first=true;
    for (const auto& [map,instance]:shared.router->worlds()) {
      if (!first) out<<',';
      first=false;
      out<<"{\"map\":"<<std::quoted(map)<<",\"super\":"<<instance->admin_super_population()
         <<",\"tick\":"<<instance->tick()<<",\"entities\":"<<std::as_const(*instance).bodies().size()<<'}';
    }
    out<<"],\"rarities\":[";
    first=true;
    for (const auto& rank:world::rarity_registry) {
      if (!first) out<<',';
      first=false;
      out<<std::quoted(rank.sid);
    }
    out<<"],\"mobs\":";
    definitions(out,shared.catalog->mobs());
    out<<",\"petals\":";
    definitions(out,shared.catalog->petals());
    out<<'}';
    return out.str();
  }
  static void write_mob(std::ostream& out,const world::WorldInstance& instance,const world::WorldEntityView& e) {
    const auto* p=instance.profile(e.id);
    const auto birth=p?p->birth_position:e.position;
    const auto source=p&&p->spawn_area?"natural":p&&p->admin_spawned?"admin":"other";
    std::string_view area;
    if (p && p->spawn_area) area=instance.map().spawn_areas().at(*p->spawn_area).id;
    out<<"{\"slot\":"<<e.id.slot<<",\"generation\":"<<e.id.generation
       <<",\"type\":"<<world::client_mob(e.mob)<<",\"rarity\":"<<world::client_rarity(e.rarity)
       <<",\"name\":"<<std::quoted(e.name)<<",\"sid\":"<<std::quoted(world::mob_sid(e.mob))
       <<",\"x\":"<<e.position.x<<",\"y\":"<<e.position.y<<",\"source\":"<<std::quoted(source)
       <<",\"area\":"<<std::quoted(area)<<",\"bx\":"<<birth.x<<",\"by\":"<<birth.y<<'}';
  }
  static std::string mobs(const Json& request,const std::string& action,Shared& shared) {
    const auto& map=request.at("map").as_string();
    if (!shared.router->maps().contains(map)) return error("notFound");
    std::ostringstream out;
    if (action=="spawn-mob") {
      if (request.size()!=(request.find("x")?7:5)) return error("invalid");
      const auto kind=world::mob_from_client(number(request.at("type")));
      const auto tier=world::rarity_from_client(number(request.at("rarity"),9));
      const auto* mob=kind ? shared.catalog->find_mob(*kind) : nullptr;
      if (!tier || !mob || !spawnable(*mob) || !mob->rarities[*tier]) return error("invalid");
      std::optional<core::Vec2> position;
      if (const auto* x=request.find("x")) {
        position=core::Vec2{x->as_number(),request.at("y").as_number()};
        if (!position->finite() || std::abs(position->x)>1e7 || std::abs(position->y)>1e7)
          return error("invalid");
      }
      auto* instance=shared.router->open_admin_world(map);
      if (!instance) return error("notFound");
      const auto id=instance->admin_spawn_mob(*kind,*tier,position.value_or(instance->spawn_point()));
      const auto spawned=instance->view(id);
      if (!spawned) return error("occupied");
      out<<"{\"mob\":";
      write_mob(out,*instance,*spawned);
      out<<'}';
      return out.str();
    }
    auto* instance=shared.router->find_world(map);
    if (action=="list-mobs") {
      if (request.size()!=3) return error("invalid");
      if (!instance) return R"({"world":null,"mobs":[]})";
      out<<"{\"world\":\""<<instance->id().value()<<"\",\"mobs\":[";
      auto list=instance->visible_entities();
      std::erase_if(list,[](const auto& e){return !manageable(e);});
      std::stable_sort(list.begin(),list.end(),[](const auto& a,const auto& b) {
        return world::client_rarity(a.rarity)>world::client_rarity(b.rarity);
      });
      bool first=true;
      for (const auto& e:list) {
        if (!first) out<<',';
        first=false;
        write_mob(out,*instance,e);
      }
      out<<"]}";
      return out.str();
    }
    if (action!="remove-mobs" || request.size()!=5) return error("invalid");
    if (!instance || request.at("world").as_string()!=std::to_string(instance->id().value())) return error("stale");
    const auto& targets=request.at("mobs").items();
    if (targets.empty() || targets.size()>100) return error("invalid");
    std::set<core::EntityId> selection;
    for (const auto& target:targets) {
      if (!target.is_array() || target.size()!=2) return error("invalid");
      const core::EntityId id{instance->id(),number(target.at(0)),number(target.at(1))};
      if (!id.valid() || !selection.insert(id).second) return error("invalid");
      auto entity=instance->view(id);
      if (!entity || !manageable(*entity)) return error("stale");
    }
    // All handles, generations, parent links and world IDs pass before
    // the first mutation. No world tick can interleave with this loop.
    std::size_t removed=0;
    for (const auto id:selection) if (instance->admin_remove_mob(id)) ++removed;
    return "{\"removed\":"+std::to_string(removed)+"}";
  }
  static std::string equipment(const Json& request,const std::string& action,
                               const world::WorldCatalog& catalog,Save& save,bool online) {
    if (action=="inventory") {
      if (request.size()!=3) return error("invalid");
      const auto inv=save.admin_inventory(catalog);
      std::ostringstream out;
      out<<"{\"id\":"<<std::quoted(save.public_id())<<",\"revision\":"<<std::quoted(inv.revision)
         <<",\"online\":"<<(online?"true":"false")<<",\"slots\":"<<inv.slots<<",\"equipped\":[";
      bool first=true;
      for (std::size_t i=0;i<inv.equipped.size();++i) {
        const auto item=inv.equipped[i];
        if (item.kind==world::Petal::none) continue;
        if (!first) out<<',';
        first=false;
        out<<'['<<i<<','<<world::client_petal(item.kind)<<','<<world::client_rarity(item.rarity)<<']';
      }
      out<<"],\"items\":[";
      first=true;
      for (std::size_t i=0;i<inv.items.inventory.size();++i) if (const auto count=inv.items.inventory[i]) {
        if (!first) out<<',';
        first=false;
        out<<'['<<i/10<<','<<i%10<<','<<count<<']';
      }
      out<<"]}";
      return out.str();
    }
    if (online) return error("online");
    std::optional<std::uint32_t> slot;
    if (const auto* j=request.find("slot")) slot=number(*j,19);
    std::optional<world::LoadoutPetal> item;
    std::uint32_t count=0;
    if (action=="set-item") {
      if (request.size()!=(slot?8:7)) return error("invalid");
      const auto type=number(request.at("type"),119), rank=number(request.at("rarity"),9);
      const auto kind=app::candidate::cf6185d2::preview_petal_from_client(type,rank);
      const auto tier=world::rarity_from_client(rank);
      if (!kind || !tier) return error("invalid");
      item=world::LoadoutPetal{*kind,*tier};
      count=number(request.at("count"),app::candidate::PreviewProgress::max_owned);
    } else if (action!="clear-slot" || request.size()!=5 || !slot) return error("invalid");
    const auto result=save.admin_edit(catalog,request.at("revision").as_string(),item,count,slot);
    return result.empty()?R"({"ok":true})":error(result);
  }

 public:
  void initialize(Shared& shared,Save* owner) {
    if (owner) {
      const auto [rate,limit]=owner->admin_tuning();
      *shared.drop_multiplier=rate;
      *shared.high_zone_density=owner->high_zone_density_percent();
      shared.max_level_tp=limit;
    }
    std::array<unsigned char,32> entropy{};
    if (RAND_bytes(entropy.data(),static_cast<int>(entropy.size()))!=1)
      throw std::runtime_error("Cannot start candidate administration");
    epoch_=core::sha256_hex(std::string_view(reinterpret_cast<const char*>(entropy.data()),entropy.size()));
  }
  std::string execute(std::string_view payload,Shared& shared,Save* owner,auto&& visit,auto&& each_session) {
    try {
      if (payload.empty() || payload.size()>3400 || !shared.router || epoch_.empty()) return error("invalid");
      const auto request=core::parse_json(payload);
      const auto& action=request.at("action").as_string();
      if (action=="catalog" && request.size()==1) return catalog(shared);
      if (request.at("epoch").as_string()!=epoch_) return error("stale");
      if (action=="list-mobs" || action=="spawn-mob" || action=="remove-mobs")
        return mobs(request,action,shared);
      if (action=="inventory" || action=="set-item" || action=="clear-slot") {
        const auto& id=request.at("id").as_string();
        if (!player_id(id)) return error("invalid");
        std::string result=error("notFound");
        visit(id,[&](Save& save,bool online) {
          if (save.public_id()==id) result=equipment(request,action,*shared.catalog,save,online);
        });
        return result;
      }
      if (action=="broadcast-notice") {
        if (request.size()!=4) return error("invalid");
        const auto& text=request.at("message").as_string();
        const auto& color=request.at("color").as_string();
        if (!candidate_test::LocalProofSession::valid_notice(text) || color.size()!=7 || color[0]!='#')
          return error("invalid");
        std::uint32_t rgb{};
        const auto [end,status]=std::from_chars(color.data()+1,color.data()+7,rgb,16);
        if (status!=std::errc{} || end!=color.data()+7) return error("invalid");
        const auto now=Clock::now();
        if (now<next_notice_) return error("cooldown");
        std::size_t count=0;
        each_session([&](auto& session) {
          if (session.active()) {session.inbox_chat("[公告] "+text,rgb); ++count;}
        });
        next_notice_=now+std::chrono::seconds(5);
        return "{\"recipients\":"+std::to_string(count)+"}";
      }
      if (action=="set-high-zone-density") {
        if (!owner) return error("unavailable");
        if (request.size()!=4) return error("invalid");
        const auto expected=number(request.at("expected")), value=number(request.at("value"));
        if (!core::valid_high_zone_density_percent(expected) || !core::valid_high_zone_density_percent(value))
          return error("invalid");
        if (expected!=*shared.high_zone_density) return error("stale");
        // One serialized loop owns this database. Never publish before SQLite commits.
        owner->store_high_zone_density_percent(value);
        *shared.high_zone_density=value;
        return "{\"value\":"+std::to_string(value)+"}";
      }
      if (action=="set-talent-limit" || action=="set-drop-multiplier") {
        if (!owner) return error("unavailable");
        if (request.size()!=4) return error("invalid");
        auto rate=*shared.drop_multiplier, tp=shared.max_level_tp;
        auto& setting=action=="set-talent-limit" ? tp : rate;
        if (setting!=number(request.at("expected"))) return error("stale");
        setting=number(request.at("value"));
        if (!rate || rate>app::candidate::PreviewProgress::max_owned || tp<399 || tp>993) return error("invalid");
        owner->store_admin_tuning(rate,tp);
        *shared.drop_multiplier=rate;
        if (shared.max_level_tp!=tp) {
          shared.max_level_tp=tp;
          each_session([](auto& session){session.refresh_admin_talents();});
        }
        return "{\"value\":"+std::to_string(setting)+"}";
      }
      return error("invalid");
    } catch (const core::JsonError&) { return error("invalid"); }
  }
};
}  // namespace florr::net::candidate
