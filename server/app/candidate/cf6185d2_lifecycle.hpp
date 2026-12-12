#pragma once

#include "world/world_instance.hpp"

namespace florr::app::candidate::cf6185d2 {

// Use only after verified native input. The expected life comes from the
// session's authoritative binding, never from an untrusted client payload.
inline bool queue_bound_respawn(world::WorldInstance& active_world,
                                core::AccountId account,
                                core::ConnectionId controller,
                                core::LifeId expected_life) {
  if (!account.valid() || !controller.valid() || !expected_life.valid()) return false;
  const auto* bound=active_world.players().find_connection(controller);
  if (!bound || bound->account!=account || bound->life!=expected_life ||
      bound->phase!=sim::PlayerPhase::dead) return false;
  active_world.enqueue_respawn(controller,expected_life);
  return true;
}

} // namespace florr::app::candidate::cf6185d2
