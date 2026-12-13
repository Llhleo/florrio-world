#pragma once

#include "core/talents.hpp"
#include "wire/candidate/cf6185d2_snapshot.hpp"

#include <numeric>

namespace florr::app::candidate::cf6185d2 {

inline wire::candidate::cf6185d2::CandidateTalentBits talent_bits(const core::TalentSet& selected) {
  wire::candidate::cf6185d2::CandidateTalentBits bits{};
  for (auto id:selected) bits.at(id/8)|=static_cast<std::uint8_t>(1u<<(id%8));
  return bits;
}

// f921 base budget, independent of gear and achievement progress. Never
// derive it from a submitted level or the temporary name prompt.
inline std::uint32_t earned_tp(std::uint32_t level) {
  return level>=1 && level<=200 ? level-1+level/5+8*(level/10) : 0;
}

inline std::uint32_t full_tree_tp() {
  const auto& definitions=core::talent_definitions();
  return std::accumulate(definitions.begin(),definitions.end(),0u,
    [](auto total,const auto& node){return total+node.cost;});
}

inline std::uint32_t owner_bonus_tp(std::uint32_t level,bool unlocked,std::uint32_t max_level_tp=399) {
  if (level!=200) return 0;
  const auto earned=earned_tp(level);
  // The native profile can grant a nonnegative bonus; it cannot subtract
  // earned TP. Keep the previous full-tree guarantee for unlocked accounts.
  return (unlocked ? full_tree_tp() : std::clamp(max_level_tp,earned,full_tree_tp()))-earned;
}

// A saved mask and a whole-tree switch share the same authority checks
// as individual upgrades, including the owner's existing bonus (not client TP).
inline std::optional<core::TalentSet> validated_talent_bits(
    const wire::candidate::cf6185d2::CandidateTalentBits& bits,
    std::uint32_t level,bool owner_unlocked,std::uint32_t max_level_tp=399) {
  core::TalentSet selected;
  std::uint32_t spent{};
  for (std::size_t id=0;id<bits.size()*8;++id) {
    if (!(bits[id/8]&(1u<<(id%8)))) continue;
    const auto* def=core::talent_definition(static_cast<std::uint32_t>(id));
    if (!def) return {};
    selected.insert(def->id);
    spent+=def->cost;
  }
  if (spent>earned_tp(level)+owner_bonus_tp(level,owner_unlocked,max_level_tp)) return {};
  for (const auto id:selected) {
    const auto& deps=core::talent_definition(id)->deps;
    if (!std::ranges::all_of(deps,[&](auto parent){return selected.contains(parent);})) return {};
  }
  return selected;
}

// Operates on the session's scratch set; callers commit the complete chain
// only when all commands validate. The client can send nested dependants in
// separate frames, so purchasing an owned node and refunding an absent one
// must both be idempotent.
inline bool edit_talent(core::TalentSet& selected,
                        wire::candidate::cf6185d2::CandidateTalentObservation request,
                        std::uint32_t level,bool owner_unlocked=false,std::uint32_t max_level_tp=399) {
  using Action=wire::candidate::cf6185d2::CandidateTalentObservation::Action;
  if (request.action==Action::reset) {
    selected.clear();
    return true;
  }
  if (request.action==Action::replace) {
    auto replace=validated_talent_bits(request.bits,level,owner_unlocked,max_level_tp);
    if (!replace) return false;
    selected=std::move(*replace);
    return true;
  }
  const auto* node=core::talent_definition(request.id);
  if (!node) return false;
  const auto eligible=[&](const core::TalentDefinition& def) {
    return std::ranges::all_of(def.deps,[&](auto parent){return selected.contains(parent);});
  };
  if (request.action==Action::purchase) {
    if (!eligible(*node)) return false;
    if (selected.contains(request.id)) return true;
    auto spent=node->cost;
    for (auto id:selected) spent+=core::talent_definition(id)->cost;
    if (spent>earned_tp(level)+owner_bonus_tp(level,owner_unlocked,max_level_tp)) return false;
    selected.insert(request.id);
  } else {
    selected.erase(request.id);
    // A direct refund cannot leave an orphaned slot or descendant effect.
    bool changed;
    do {
      changed=false;
      for (const auto& def:core::talent_definitions()) {
        if (selected.contains(def.id) && !eligible(def)) {
          selected.erase(def.id);
          changed=true;
        }
      }
    } while (changed);
  }
  return true;
}

}  // namespace florr::app::candidate::cf6185d2
