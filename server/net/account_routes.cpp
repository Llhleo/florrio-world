#include "net/account_routes.hpp"

#include "core/json.hpp"

namespace florr::net {
namespace {
AccountResponse error(unsigned status, const std::string& code) {
  return {status, "{\"error\":\"" + code + "\"}"};
}
}  // namespace

bool is_account_route(std::string_view target) {
  return target == "/world/accounts/register" || target == "/world/accounts/token";
}

AccountResponse handle_account_request(std::string_view method, std::string_view target,
                                       std::string_view content_type, std::string_view body,
                                       store::Guests& guests) {
  if (!is_account_route(target)) {
    return error(404, "unknown-route");
  }
  if (method != "POST") {
    return error(405, "method-not-allowed");
  }
  if (body.size() > 4096) {
    return error(413, "request-too-large");
  }
  if (content_type != "application/json" && !content_type.starts_with("application/json;")) {
    return error(415, "json-required");
  }
  core::JsonValue input;
  try {
    input = core::parse_json(body);
  } catch (const core::JsonError&) {
    return error(400, "invalid-request");
  }
  if (!input.is_object()) {
    return error(400, "invalid-request");
  }
  const auto* name = input.find("username");
  const auto* password = input.find("password");
  if (!name || !name->is_string() || !password || !password->is_string()) {
    return error(400, "invalid-request");
  }
  const bool registration = target == "/world/accounts/register";
  const auto account = registration
                           ? guests.register_account(name->as_string(), password->as_string())
                           : guests.account_token(name->as_string(), password->as_string());
  if (!account.success) {
    return error(account.error == "name-taken"            ? 409
                 : account.error == "invalid-credentials" ? 401
                                                          : 400,
                 account.error);
  }
  // Never issue a URL containing the game bearer. Only the credentialed JSON
  // exchange delivers it, never cookies, query strings, or redirect headers.
  return {registration ? 201U : 200U, "{\"username\":\"" + account.name + "\",\"token\":\"" +
                                          account.token + "\"}"};
}
}  // namespace florr::net
