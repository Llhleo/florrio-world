#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace florr::app {

// These seven tags are emitted by the frozen client's native locale resolver.
// Do not retain untrusted locale strings or other client-environment metadata.
enum class GameLocale { en, ja, pt, ru, vi, zh_cn, zh_tw };
inline GameLocale game_locale(std::string_view tag) {
  constexpr std::array<std::string_view, 7> codes{
      "en-US", "ja-JP", "pt-BR", "ru-RU", "vi-VN", "zh-CN", "zh-TW"};
  for (std::size_t i = 0; i < codes.size(); ++i) {
    if (tag == codes[i]) return static_cast<GameLocale>(i);
  }
  return GameLocale::en;
}

inline std::string welcome_line(GameLocale locale, std::size_t count, std::int64_t id) {
  struct Text { const char* online; const char* your_id; const char* unknown; };
  constexpr std::array<Text, 7> messages{{
      {"Online: ", " | Your ID: ", "unavailable"},
      {"オンライン：", "人｜あなたの ID：", "不明"},
      {"Online: ", " | Seu ID: ", "indisponível"},
      {"Онлайн: ", " | Ваш ID: ", "недоступен"},
      {"Đang trực tuyến: ", " | ID của bạn: ", "không khả dụng"},
      {"当前在线：", " 人｜你的 ID：", "暂不可用"},
      {"目前在線：", " 人｜你的 ID：", "暫時無法取得"},
  }};
  const auto& text = messages.at(static_cast<std::size_t>(locale));
  return std::string(text.online) + std::to_string(count) + text.your_id +
         (id > 0 ? "#" + std::to_string(id) : text.unknown);
}
}  // namespace florr::app
