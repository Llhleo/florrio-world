# Isolated owned web lab; not part of a default/live Florr build.
cmake_minimum_required(VERSION 3.20)
project(m28_owned_lab LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
get_filename_component(root ../.. ABSOLUTE)
find_package(Threads REQUIRED)
add_executable(m28_owned_authority authority.cpp)
target_include_directories(m28_owned_authority PRIVATE "${root}/server")
target_link_libraries(m28_owned_authority PRIVATE Threads::Threads)
target_compile_options(m28_owned_authority PRIVATE -Wall -Wextra -Wpedantic)
target_sources(m28_owned_authority PRIVATE
  ${root}/server/app/world_router.cpp
  ${root}/server/core/clock.cpp ${root}/server/core/hash.cpp ${root}/server/core/json.cpp
  ${root}/server/core/rng.cpp ${root}/server/core/spatial.cpp
  ${root}/server/sim/authority.cpp ${root}/server/sim/entity_store.cpp ${root}/server/sim/replay.cpp
  ${root}/server/sim/state_digest.cpp ${root}/server/sim/player_session.cpp
  ${root}/server/world/instances.cpp ${root}/server/world/garden_map.cpp
  ${root}/server/world/world_instance.cpp ${root}/server/world/world_catalog.cpp
  ${root}/server/world/behavior_types.cpp ${root}/server/world/combat.cpp
  ${root}/server/world/combat_types.cpp ${root}/server/world/petal_hitboxes.cpp
  ${root}/server/world/mob_ai.cpp ${root}/server/world/petal_abilities.cpp
  ${root}/server/world/spatial_constraints.cpp)
