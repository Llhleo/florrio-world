#pragma once

#include <string>
#include <string_view>

namespace florr::store { class Guests; }
namespace florr::world { class WorldCatalog; }

namespace florr::app {
class Sessions;
class WorldRouter;

struct AdminReply {
  unsigned status;
  std::string body;
};

class AdminActions {
 public:
  AdminActions(store::Guests& guests, Sessions& sessions, WorldRouter& router,
               const world::WorldCatalog& catalog);
  AdminReply execute(std::string_view payload);

 private:
  store::Guests& guests_;
  Sessions& sessions_;
  WorldRouter& router_;
  const world::WorldCatalog& catalog_;
  std::string epoch_;
};
}  // namespace florr::app
