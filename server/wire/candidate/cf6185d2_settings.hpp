#pragma once

#include "wire/equipment_projection.hpp"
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

struct EquipmentPreset {
  Equipment items{};
  float zoom{};
  std::uint8_t talent{};
  bool operator==(const EquipmentPreset&) const = default;
};
struct EquipmentPresets {
  static constexpr std::size_t count=20;
  static constexpr std::size_t max_encoded_size=count*(1+20*2+4+1)+1;
  std::array<std::optional<EquipmentPreset>,count> saved{};
  // The applied page is a flower entity field, not a Settings field.
  std::optional<std::uint8_t> active{};
  bool operator==(const EquipmentPresets&) const = default;
  [[nodiscard]] bool present() const {
    return std::ranges::any_of(saved,[](const auto& value){return value.has_value();});
  }
  void apply(const EquipmentPresets& updates) {
    for (std::size_t i=0;i<saved.size();++i)
      if (updates.saved[i]) saved[i]=updates.saved[i];
  }
};

// Settings save a description; they confer neither ownership nor talents.
inline std::optional<EquipmentPresets> read_equipment_presets(Reader rows,bool with_selector) {
  EquipmentPresets result;
  try {
    unsigned previous{};
    for (;;) {
      const auto step=rows.varuint()^1u;
      if (!step) return rows.empty() ? std::optional{std::move(result)} : std::nullopt;
      if (step>EquipmentPresets::count-previous) return {};
      previous+=step;
      auto& preset=result.saved[previous-1].emplace();
      for (auto& item:preset.items) {
        item.type=rows.varuint();
        if (item.type>119 || (item.type && (item.rarity=rows.u8())>=10)) return {};
      }
      preset.zoom=rows.f32();
      if (!std::isfinite(preset.zoom) || preset.zoom<0) return {};
      if (with_selector && (preset.talent=rows.u8())>=TalentPresetSettings::count) return {};
    }
  } catch (const core::ByteError&) { return {}; }
}
inline Writer equipment_presets_body(const EquipmentPresets& presets) {
  Writer rows;
  unsigned prior{};
  for (std::size_t i=0;i<presets.saved.size();++i) {
    if (!presets.saved[i]) continue;
    const auto& preset=*presets.saved[i];
    if (!std::isfinite(preset.zoom) || preset.zoom<0 || preset.talent>=TalentPresetSettings::count)
      throw std::invalid_argument("Invalid native equipment preset");
    const auto index=static_cast<unsigned>(i+1);
    rows.varuint((index-prior)^1u);
    for (const auto& item:preset.items) {
      if (item.type>119 || item.rarity>=10 || (!item.type && item.rarity))
        throw std::invalid_argument("Invalid native equipment preset petal");
      rows.varuint(item.type);
      if (item.type) rows.u8(item.rarity);
    }
    rows.f32(preset.zoom).u8(preset.talent);
    prior=index;
  }
  return rows.varuint(1);
}
inline SettingsPreferences read_settings_preferences(Reader& command,TalentPresetSettings* presets=nullptr,
                                                    EquipmentPresets* equipment=nullptr) {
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
      const auto native=read_equipment_presets(value,true);
      if (native) {
        if (equipment) *equipment=*native;
      } else if (!read_equipment_presets(value,false))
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
                                         const TalentPresetSettings& presets={},
                                         const EquipmentPresets& equipment={}) {
  if (!preferences.valid()) throw std::invalid_argument("Invalid native preferences");
  Writer fields;
  std::uint32_t previous{};
  if (equipment.present()) {
    const auto rows=equipment_presets_body(equipment);
    fields.varuint(3).varuint(static_cast<std::uint32_t>(rows.size())).append(rows.bytes);
    previous=2;
  }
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
