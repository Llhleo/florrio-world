#pragma once

#include "wire/candidate/cf6185d2_reliable.hpp"
#include "world/world_instance.hpp"

#include <algorithm>
#include <functional>
#include <memory>

namespace florr::app::candidate {

// Ownership includes equipped copies. Keep the two tables independent:
// a mob type is not a petal type, and only 8 ranks fit in a Gallery mask.
struct PreviewProgress {
  using Profile=wire::candidate::cf6185d2::FreshProfile;
  decltype(Profile::inventory) inventory{};
  decltype(Profile::mob_defeats) mob_defeats{};
  static constexpr std::size_t item_rarities=10;
  // With three bytes per inventory count even a full Gallery of 32-bit
  // counters fits the 8192-byte bound on a v12 profile.
  static constexpr std::uint32_t max_owned=(1u<<21)-1;

  static std::size_t index(world::Petal kind,world::Rarity rarity) {
    return world::client_petal(kind)*item_rarities+world::client_rarity(rarity);
  }

  static PreviewProgress initial(const world::WorldCatalog& catalog) {
    PreviewProgress result;
    const auto& starters=catalog.starting_petals();
    const auto count=std::min(starters.size(),world::TalentEffects{}.slots);
    for (std::size_t i=0;i<count;++i)
      ++result.inventory.at(index(starters[i],world::Rarity::common));
    return result;
  }

  // Only for migration of a server-owned actor saved before the inventory
  // table existed. Never call this with equipment supplied by a client.
  void include_saved_loadout(const world::Loadout& loadout) {
    decltype(inventory) equipped{};
    for (const auto& item:loadout) if (item.kind!=world::Petal::none) {
      const auto i=index(item.kind,item.rarity);
      inventory.at(i)=std::max(inventory.at(i),++equipped.at(i));
    }
  }

  bool operator==(const PreviewProgress&) const=default;
};

// World callbacks run synchronously and the simulation removes a drop or
// dequeues a kill only on success. Persist first, then publish to the player.
// A failed commit leaves both counters and the pending world event intact.
struct PreviewJournal {
  using Commit=std::function<void(const PreviewProgress&)>;
  PreviewProgress progress;
  Commit commit;
  bool dirty{};

  bool update(PreviewProgress next) {
    try {
      if (commit) commit(next);
    } catch (const std::exception&) {
      return false;
    }
    progress=std::move(next);
    dirty=true;
    return true;
  }

  bool pickup(const world::DroppedItem& drop) {
    if (!drop.count || drop.kind==world::Petal::none) return false;
    auto next=progress;
    auto& owned=next.inventory.at(PreviewProgress::index(drop.kind,drop.rarity));
    if (drop.count>PreviewProgress::max_owned-owned) return false;
    owned+=static_cast<std::uint32_t>(drop.count);
    return update(std::move(next));
  }

  bool defeat(const world::MobDefeat& event) {
    using namespace wire::candidate::cf6185d2;
    const auto type=world::client_mob(event.kind), rarity=world::client_rarity(event.rarity);
    // Unsupported ranks must never wrap into the next species or stall
    // the world's ordered defeat queue.
    if (!type || type>=gallery_species || rarity>=gallery_rarities) return true;
    auto next=progress;
    auto& count=next.mob_defeats.at(type*gallery_rarities+rarity);
    if (count==UINT32_MAX) return true;
    ++count;
    return update(std::move(next));
  }

  static void bind(world::WorldInstance& map,core::AccountId owner,
                   std::weak_ptr<PreviewJournal> journal) {
    map.set_pickup_handler([owner,journal](core::AccountId account,const world::DroppedItem& item) {
      auto active=journal.lock();
      return active && account==owner && active->pickup(item);
    });
    map.set_mob_defeat_handler([owner,journal](const world::MobDefeat& event) {
      auto active=journal.lock();
      return active && event.account==owner && active->defeat(event);
    });
  }
};

}  // namespace florr::app::candidate
