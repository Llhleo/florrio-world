#pragma once

#include "wire/reader.hpp"
#include "wire/writer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <cstdint>
#include <stdexcept>

namespace florr::wire::candidate::cf6185d2 {

inline constexpr std::uint32_t settings_delta_command = 17;
inline constexpr std::uint32_t full_settings_command = 75;
inline constexpr std::uint32_t settings_bool_mask = 0x03ffffe8u; // tags 3 and 5..25

// Track only explicitly chosen native preferences. An absent bit keeps the
// original settings defaults, including damage numbers on and Hide Other Petals off.
struct SettingsPreferences {
  std::uint32_t present{}, enabled{};
  bool operator==(const SettingsPreferences&) const = default;
  [[nodiscard]] constexpr bool valid() const {
    return !(present & ~settings_bool_mask) && !(enabled & ~present);
  }
  void set(std::uint32_t tag, bool value) {
    if (tag>25 || !(settings_bool_mask & (std::uint32_t{1}<<tag)))
      throw std::invalid_argument("Unknown native settings preference");
    const auto bit=std::uint32_t{1}<<tag;
    present|=bit;
    enabled=(enabled & ~bit) | (value ? bit : 0u);
  }
  void apply(const SettingsPreferences& changes) {
    enabled=(enabled & ~changes.present) | changes.enabled;
    present|=changes.present;
  }
};

using CandidateTalentBits=std::array<std::uint8_t,14>;

struct TalentPresetSettings {
  static constexpr std::size_t count=5;
  std::optional<std::uint8_t> active{};
  std::array<std::optional<CandidateTalentBits>,count> saved{};
  bool operator==(const TalentPresetSettings&) const = default;
  [[nodiscard]] bool present() const {
    return active || std::ranges::any_of(saved,[](const auto& value){return value.has_value();});
  }
  void apply(const TalentPresetSettings& changes) {
    if (changes.active) active=changes.active;
    for (std::size_t i=0;i<count;++i)
      if (changes.saved[i]) saved[i]=changes.saved[i];
  }
};

// Saving an equipment preset is remote Settings, not an instruction to equip
// anything. The cf client adds one bounded per-row selector after zoom. Earlier
// clients/fixtures end the row at zoom. Validate a *whole* homogeneous field in
// either layout; interpreting the extra zero as a delta desynchronizes the next
// reliable commands. Receiving metadata alone must not apply a talent tree.
inline bool valid_equipment_presets(Reader rows,bool with_selector) {
  try {
    unsigned previous{};
    for (;;) {
      const auto step=rows.varuint()^1u;
      if (!step) return rows.empty();
      if (step>20-previous) return false;
      previous+=step;
      for (unsigned slot=0;slot<20;++slot) {
        const auto petal=rows.varuint();
        if (petal>119 || (petal && rows.u8()>=10)) return false;
      }
      const auto zoom=rows.f32();
      if (!std::isfinite(zoom) || zoom<0) return false;
      if (with_selector && rows.u8()>=TalentPresetSettings::count) return false;
    }
  } catch (const core::ByteError&) { return false; }
}

inline SettingsPreferences read_settings_preferences(Reader& command,TalentPresetSettings* presets=nullptr) {
  const auto size=command.varuint();
  if (!size || size>4096) throw core::ByteError("Invalid native settings length");
  Reader fields(command.take(size));
  SettingsPreferences preferences;
  std::uint32_t tag{};
  for (;;) {
    const auto delta=fields.varuint()^1u;
    if (!delta) break;
    if (delta>27u-tag) throw core::ByteError("Unknown native settings field");
    tag+=delta;
    const auto size=fields.varuint();
    if (!size || size>4096) throw core::ByteError("Invalid native settings field length");
    Reader value(fields.take(size));
    if (settings_bool_mask & (std::uint32_t{1}<<tag)) {
      const auto enabled=value.u8();
      if (enabled>1) throw core::ByteError("Invalid native settings toggle");
      preferences.set(tag,enabled!=0);
    } else if (tag==1) {
      // Native metadata; the preview does not use it to change a world.
      (void)value.u8();
    } else if (tag==27) {
      const auto active=value.u8();
      if (active>=TalentPresetSettings::count) throw core::ByteError("Invalid native active talent preset");
      if (presets) presets->active=active;
    } else if (tag==4) {
      // f2490's optional version/revision sync, sent immediately after
      // receiving full settings on a fresh client. It is not a preference.
      const auto present=value.u8();
      if (present>1) throw core::ByteError("Invalid native settings sync");
      if (present) (void)value.varuint();
    } else if (tag==2) {
      if (!valid_equipment_presets(value,true) && !valid_equipment_presets(value,false))
        throw core::ByteError("Invalid native saved equipment presets");
      (void)value.take(value.remaining());
    } else if (tag==26) {
      // Native sparse talent preset delta. Saving a preset is separate
      // from applying a tree to the authoritative actor.
      unsigned index{};
      for (;;) {
        const auto step=value.varuint()^1u;
        if (!step) break;
        if (step>TalentPresetSettings::count-index) throw core::ByteError("Invalid native talent preset index");
        index+=step;
        const auto bytes=value.varuint();
        if (bytes!=CandidateTalentBits{}.size()) throw core::ByteError("Invalid native talent preset length");
        const auto mask=value.take(bytes);
        if (presets) std::ranges::copy(mask,presets->saved[index-1].emplace().begin());
      }
    }
    if (!value.empty()) throw core::ByteError("Trailing native settings field bytes");
  }
  if (!fields.empty()) throw core::ByteError("Trailing native settings bytes");
  return preferences;
}

inline Writer settings_preferences_delta(const SettingsPreferences& preferences,
                                         const TalentPresetSettings& presets={}) {
  if (!preferences.valid()) throw std::invalid_argument("Invalid native preferences");
  Writer fields;
  std::uint32_t previous{};
  for (std::uint32_t tag=3;tag<=25;++tag) {
    const auto bit=std::uint32_t{1}<<tag;
    if (!(preferences.present & bit)) continue;
    fields.varuint((tag-previous)^1u).varuint(1).u8((preferences.enabled & bit)!=0);
    previous=tag;
  }
  Writer saved;
  unsigned prior{};
  for (std::size_t i=0;i<presets.saved.size();++i) {
    if (!presets.saved[i]) continue;
    const auto index=static_cast<unsigned>(i+1);
    saved.varuint((index-prior)^1u).varuint(static_cast<std::uint32_t>(presets.saved[i]->size()))
        .append(*presets.saved[i]);
    prior=index;
  }
  if (prior) {
    saved.varuint(1);
    fields.varuint((26u-previous)^1u).varuint(static_cast<std::uint32_t>(saved.size())).append(saved.bytes);
    previous=26;
  }
  if (presets.active) {
    if (*presets.active>=TalentPresetSettings::count) throw std::invalid_argument("Invalid native active talent preset");
    fields.varuint((27u-previous)^1u).varuint(1).u8(*presets.active);
  }
  fields.varuint(1);
  return Writer{}.varuint(static_cast<std::uint32_t>(fields.size())).append(fields.bytes);
}

} // namespace florr::wire::candidate::cf6185d2
