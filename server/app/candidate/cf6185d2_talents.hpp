#pragma once

#include "core/talents.hpp"
#include "wire/candidate/cf6185d2_snapshot.hpp"

namespace florr::app::candidate::cf6185d2 {

inline wire::candidate::cf6185d2::CandidateTalentBits talent_bits(const core::TalentSet& selected) {
  wire::candidate::cf6185d2::CandidateTalentBits bits{};
  for (auto id:selected) bits.at(id/8)|=static_cast<std::uint8_t>(1u<<(id%8));
  return bits;
}

// f921: the preview grants no achievement points. Never derive a budget
// from a submitted level, owned gear or the temporary name prompt.
inline std::uint32_t earned_tp(std::uint32_t level) {
  return level>=1 && level<=200 ? level-1+level/5+8*(level/10) : 0;
}

// Operates on the session's scratch set; callers commit the complete chain
// only when all commands validate. The client can send nested dependants in
// separate frames, so purchasing an owned node and refunding an absent one
// must both be idempotent.
inline bool edit_talent(core::TalentSet& selected,
                        wire::candidate::cf6185d2::CandidateTalentObservation request,
                        std::uint32_t level) {
  using Action=wire::candidate::cf6185d2::CandidateTalentObservation::Action;
  if (request.action==Action::reset) {
    selected.clear();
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
    if (spent>earned_tp(level)) return false;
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
