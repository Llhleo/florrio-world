#pragma once

#include <string>
#include <string_view>

namespace florr::store {

struct PasswordHash {
  std::string salt, digest;
};

[[nodiscard]] std::string new_password_account_token();
[[nodiscard]] bool valid_password(std::string_view password);
[[nodiscard]] PasswordHash hash_password(std::string_view password);
[[nodiscard]] bool verify_password(std::string_view password, const PasswordHash& stored);

}  // namespace florr::store
