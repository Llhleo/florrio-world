cmake_minimum_required(VERSION 3.20)
project(florrio_world LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

include(cmake/Dependencies.cmake)
include(cmake/BuildIdentity.cmake)

find_package(Threads REQUIRED)
find_package(SQLite3 REQUIRED)
find_package(OpenSSL 3.0 REQUIRED COMPONENTS Crypto)

# world_core: deterministic simulation primitives. It must never include a wire
# header, a Boost networking header or a browser/UI object (the world_layering
# test enforces the include rule against server/core and server/sim).
add_library(
  world_core STATIC
  server/core/clock.cpp
  server/core/hash.cpp
  server/core/json.cpp
  server/core/rng.cpp
  server/core/spatial.cpp
  server/sim/authority.cpp
  server/sim/entity_store.cpp
  server/sim/replay.cpp
  server/sim/state_digest.cpp
  server/sim/player_session.cpp
  server/world/instances.cpp
  server/world/garden_map.cpp
  server/world/world_instance.cpp
  server/world/world_catalog.cpp
  server/world/behavior_types.cpp
  server/world/combat.cpp
  server/world/combat_types.cpp
  server/world/petal_hitboxes.cpp
  server/world/mob_ai.cpp
  server/world/petal_abilities.cpp
  server/world/spatial_constraints.cpp
)
target_include_directories(world_core PUBLIC server)
target_compile_features(world_core PUBLIC cxx_std_20)
if(MSVC)
  target_compile_options(world_core PRIVATE /W4 /permissive-)
else()
  target_compile_options(world_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion)
endif()

# world_app: package identity, catalog loading and session/protocol application
# logic. This is where the wire layer becomes visible.
add_library(
  world_server STATIC
  server/auth/passkey.cpp
  server/app/admin.cpp
  server/app/performance.cpp
  server/app/session.cpp
  server/app/world_router.cpp
  server/app/startup.cpp
  server/catalog/package.cpp
  server/store/guests.cpp
  server/store/password.cpp
  server/net/account_routes.cpp
  "${WORLD_BUILD_INFO_SOURCE}"
)
add_dependencies(world_server world_build_identity)
target_link_libraries(
  world_server
  PUBLIC world_core SQLite::SQLite3 Threads::Threads OpenSSL::Crypto
)
if(MSVC)
  target_compile_options(world_server PRIVATE /W4 /permissive-)
else()
  target_compile_options(world_server PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
endif()

# world_host: production host. It links the disabled development-route unit, so
# no /world/test/* handler exists in the binary at all.
add_executable(world_host server/net/host.cpp server/net/dev_routes_disabled.cpp)
target_link_libraries(world_host PRIVATE world_server world_boost_headers)

# world_host_dev: the same host plus the development routes. This is the only
# binary that may step, disconnect or force a projection.
add_executable(
  world_host_dev server/net/host.cpp server/net/dev_routes_enabled.cpp
)
target_compile_definitions(world_host_dev PRIVATE WORLD_DEVELOPMENT=1)
target_link_libraries(world_host_dev PRIVATE world_server world_boost_headers)

# Explicit opt-in developer executable. No production route or target references it.
option(WORLD_ENABLE_CF6185D2_LOCAL_GATEWAY "Build the loopback-only candidate preview" OFF)
if(WORLD_ENABLE_CF6185D2_LOCAL_GATEWAY)
  add_executable(world_cf6185d2_local_gateway server/net/candidate/local_gateway.cpp)
  target_include_directories(world_cf6185d2_local_gateway PRIVATE tests/native)
  target_link_libraries(world_cf6185d2_local_gateway PRIVATE world_server world_boost_headers Threads::Threads)
endif()

include(CTest)
if(BUILD_TESTING)
  add_executable(world_parallel_test tests/native/world_parallel_test.cpp)
  target_link_libraries(world_parallel_test PRIVATE world_server)
  target_compile_definitions(world_parallel_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME world_parallel COMMAND world_parallel_test)
  set_tests_properties(world_parallel PROPERTIES TIMEOUT 45)

  add_executable(world_admin_performance_test tests/native/admin_performance_test.cpp)
  target_link_libraries(world_admin_performance_test PRIVATE world_server)
  add_test(NAME world_admin_performance COMMAND world_admin_performance_test)

  add_executable(world_core_test tests/native/core_test.cpp)
  target_link_libraries(world_core_test PRIVATE world_core)
  target_compile_definitions(
    world_core_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  add_test(NAME world_core COMMAND world_core_test)

  add_executable(world_simulation_test tests/native/simulation_test.cpp)
  target_link_libraries(world_simulation_test PRIVATE world_core)
  target_compile_definitions(
    world_simulation_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  add_test(NAME world_simulation COMMAND world_simulation_test)

  add_executable(world_catalog_test tests/native/catalog_test.cpp)
  target_link_libraries(world_catalog_test PRIVATE world_server)
  target_compile_definitions(
    world_catalog_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  add_test(NAME world_catalog COMMAND world_catalog_test)

  add_executable(world_cf6185d2_projection_test tests/native/cf6185d2_projection_test.cpp)
  target_link_libraries(world_cf6185d2_projection_test PRIVATE world_core)
  add_test(NAME world_cf6185d2_projection COMMAND world_cf6185d2_projection_test)

  add_executable(world_wire_test tests/native/wire_test.cpp)
  target_link_libraries(world_wire_test PRIVATE world_core)
  target_compile_definitions(
    world_wire_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  add_test(NAME world_wire COMMAND world_wire_test)

  # Candidate greeting conformance only; deliberately not a world_host route.
  add_executable(world_cf6185d2_hello_test tests/native/cf6185d2_hello_test.cpp)
  target_include_directories(world_cf6185d2_hello_test PRIVATE server)
  add_test(NAME world_cf6185d2_hello COMMAND world_cf6185d2_hello_test
           "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/cf6185d2-empty-guest.bin")
  add_executable(world_cf6185d2_codec_test tests/native/cf6185d2_codec_test.cpp)
  target_include_directories(world_cf6185d2_codec_test PRIVATE server)
  add_test(NAME world_cf6185d2_codec COMMAND world_cf6185d2_codec_test
           "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/cf6185d2-codec.tsv")
  # Only synthetic fixture payloads; never linked into a host.
  add_executable(world_cf6185d2_bootstrap_fixture tests/native/cf6185d2_bootstrap_fixture.cpp)
  target_include_directories(world_cf6185d2_bootstrap_fixture PRIVATE server)
  add_test(NAME world_cf6185d2_bootstrap COMMAND world_cf6185d2_bootstrap_fixture --check)

  # Local QA only: receives transient wall collision data, never linked into a server.
  add_executable(world_m28_pyramid_walk_fixture tests/native/m28_pyramid_walk_fixture.cpp)
  target_link_libraries(world_m28_pyramid_walk_fixture PRIVATE world_core)
  add_executable(world_m28_pyramid_transfer_fixture tests/native/m28_pyramid_transfer_fixture.cpp)
  target_link_libraries(world_m28_pyramid_transfer_fixture PRIVATE world_server)
  add_executable(world_m28_pyramid_resume_fixture tests/native/m28_pyramid_resume_fixture.cpp)
  target_link_libraries(world_m28_pyramid_resume_fixture PRIVATE world_server)

  add_executable(world_cf6185d2_garden_authority_test tests/native/cf6185d2_garden_authority_test.cpp)
  target_link_libraries(world_cf6185d2_garden_authority_test PRIVATE world_server)
  add_test(NAME world_cf6185d2_garden_authority
           COMMAND world_cf6185d2_garden_authority_test "${CMAKE_CURRENT_SOURCE_DIR}")

  add_executable(world_cf6185d2_lifecycle_test tests/native/cf6185d2_lifecycle_test.cpp)
  target_link_libraries(world_cf6185d2_lifecycle_test PRIVATE world_server)
  add_test(NAME world_cf6185d2_lifecycle
           COMMAND world_cf6185d2_lifecycle_test "${CMAKE_CURRENT_SOURCE_DIR}")

  add_executable(world_cf6185d2_multiplayer_test tests/native/cf6185d2_multiplayer_test.cpp)
  target_link_libraries(world_cf6185d2_multiplayer_test PRIVATE world_server)
  add_test(NAME world_cf6185d2_multiplayer
           COMMAND world_cf6185d2_multiplayer_test "${CMAKE_CURRENT_SOURCE_DIR}")

  add_executable(world_cf6185d2_multimap_test tests/native/cf6185d2_multimap_test.cpp)
  target_link_libraries(world_cf6185d2_multimap_test PRIVATE world_server)
  add_test(NAME world_cf6185d2_multimap
           COMMAND world_cf6185d2_multimap_test "${CMAKE_CURRENT_SOURCE_DIR}")

  add_executable(world_cf6185d2_fossil_replay tests/native/cf6185d2_fossil_replay.cpp)
  target_link_libraries(world_cf6185d2_fossil_replay PRIVATE world_server)
  add_test(NAME world_cf6185d2_fossil_replay
           COMMAND world_cf6185d2_fossil_replay "${CMAKE_CURRENT_SOURCE_DIR}" --check)

  add_executable(world_cf6185d2_local_save_test tests/native/cf6185d2_local_save_test.cpp)
  target_link_libraries(world_cf6185d2_local_save_test PRIVATE world_server)
  add_test(NAME world_cf6185d2_local_save
           COMMAND world_cf6185d2_local_save_test "${CMAKE_CURRENT_SOURCE_DIR}")

  add_executable(world_m28_modern_progress_test tests/native/m28_modern_progress_test.cpp)
  target_link_libraries(world_m28_modern_progress_test PRIVATE world_server)
  target_compile_definitions(
    world_m28_modern_progress_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  add_test(NAME world_m28_modern_progress COMMAND world_m28_modern_progress_test)

  add_executable(world_m28_scarab_world_test tests/native/m28_scarab_world_test.cpp)
  target_link_libraries(world_m28_scarab_world_test PRIVATE world_server)
  add_test(NAME world_m28_scarab_world COMMAND world_m28_scarab_world_test "${CMAKE_CURRENT_SOURCE_DIR}")

  add_executable(world_cf6185d2_combat_replay tests/native/cf6185d2_combat_replay.cpp)
  target_link_libraries(world_cf6185d2_combat_replay PRIVATE world_server)
  add_test(NAME world_cf6185d2_combat_replay
           COMMAND world_cf6185d2_combat_replay "${CMAKE_CURRENT_SOURCE_DIR}" --check)

  add_executable(world_cf6185d2_authority_replay tests/native/cf6185d2_authority_replay.cpp)
  target_link_libraries(world_cf6185d2_authority_replay PRIVATE world_server)
  add_test(NAME world_cf6185d2_authority_replay
           COMMAND world_cf6185d2_authority_replay "${CMAKE_CURRENT_SOURCE_DIR}" --check)
  add_test(NAME world_cf6185d2_stateful_rehearsal
           COMMAND world_cf6185d2_authority_replay "${CMAKE_CURRENT_SOURCE_DIR}" --session-check)
  add_test(NAME world_cf6185d2_clocked_rehearsal
           COMMAND world_cf6185d2_authority_replay "${CMAKE_CURRENT_SOURCE_DIR}" --clock-check)

  add_executable(world_cf6185d2_gateway_limits_test tests/native/cf6185d2_gateway_limits_test.cpp)
  target_include_directories(world_cf6185d2_gateway_limits_test PRIVATE server)
  add_test(NAME world_cf6185d2_gateway_limits COMMAND world_cf6185d2_gateway_limits_test)

  add_executable(world_cf6185d2_loopback_test tests/native/cf6185d2_loopback_test.cpp)
  target_link_libraries(world_cf6185d2_loopback_test PRIVATE world_server world_boost_headers Threads::Threads)
  add_test(NAME world_cf6185d2_loopback
           COMMAND world_cf6185d2_loopback_test "${CMAKE_CURRENT_SOURCE_DIR}")
  set_tests_properties(world_cf6185d2_loopback PROPERTIES TIMEOUT 20)

  add_executable(world_cf6185d2_bubble_test tests/native/cf6185d2_bubble_test.cpp)
  target_link_libraries(world_cf6185d2_bubble_test PRIVATE world_server)
  add_test(NAME world_cf6185d2_bubble
           COMMAND world_cf6185d2_bubble_test "${CMAKE_CURRENT_SOURCE_DIR}")

  add_executable(world_cf6185d2_interest_test tests/native/cf6185d2_interest_test.cpp)
  target_link_libraries(world_cf6185d2_interest_test PRIVATE world_server)
  add_test(NAME world_cf6185d2_interest
           COMMAND world_cf6185d2_interest_test "${CMAKE_CURRENT_SOURCE_DIR}")

  add_executable(world_store_test tests/native/store_test.cpp)
  target_link_libraries(world_store_test PRIVATE world_server)
  add_test(NAME world_store COMMAND world_store_test)

  add_executable(world_passkey_test tests/native/passkey_test.cpp)
  target_link_libraries(world_passkey_test PRIVATE world_server)
  add_test(NAME world_passkey COMMAND world_passkey_test)

  add_executable(world_session_test tests/native/session_test.cpp)
  target_link_libraries(world_session_test PRIVATE world_server)
  add_test(NAME world_session COMMAND world_session_test)

  add_executable(world_world_session_test tests/native/world_session_test.cpp)
  target_link_libraries(world_world_session_test PRIVATE world_server)
  target_compile_definitions(world_world_session_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME world_world_session COMMAND world_world_session_test)

  add_executable(world_world_test tests/native/world_test.cpp)
  target_link_libraries(world_world_test PRIVATE world_core)
  target_compile_definitions(
    world_world_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  add_test(NAME world_world COMMAND world_world_test)

  add_executable(world_ecology_test tests/native/ecology_test.cpp)
  target_link_libraries(world_ecology_test PRIVATE world_core)
  target_compile_definitions(
    world_ecology_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  add_test(NAME world_ecology COMMAND world_ecology_test)

  add_executable(world_spawn_safety_test tests/native/spawn_safety_test.cpp)
  target_link_libraries(world_spawn_safety_test PRIVATE world_core)
  target_compile_definitions(world_spawn_safety_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME world_spawn_safety COMMAND world_spawn_safety_test)

  add_executable(world_timed_super_test tests/native/timed_super_test.cpp)
  target_link_libraries(world_timed_super_test PRIVATE world_server)
  target_compile_definitions(world_timed_super_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME world_timed_super COMMAND world_timed_super_test)

  add_executable(world_combat_test tests/native/combat_test.cpp)
  target_link_libraries(world_combat_test PRIVATE world_core)
  target_compile_definitions(world_combat_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME world_combat COMMAND world_combat_test)
  add_executable(world_allegiance_test tests/native/allegiance_test.cpp)
  target_link_libraries(world_allegiance_test PRIVATE world_core)
  target_compile_definitions(world_allegiance_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME world_allegiance COMMAND world_allegiance_test)

  add_executable(world_cf6185d2_mechanics_test tests/native/cf6185d2_mechanics_test.cpp)
  target_link_libraries(world_cf6185d2_mechanics_test PRIVATE world_server)
  target_compile_definitions(
    world_cf6185d2_mechanics_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  add_test(NAME world_cf6185d2_mechanics COMMAND world_cf6185d2_mechanics_test)
  add_executable(world_m28_healing_lifecycle_test tests/native/m28_healing_lifecycle_test.cpp)
  target_link_libraries(world_m28_healing_lifecycle_test PRIVATE world_core)
  add_test(NAME world_m28_healing_lifecycle
           COMMAND world_m28_healing_lifecycle_test "${CMAKE_CURRENT_SOURCE_DIR}")

  add_executable(world_talents_test tests/native/talents_test.cpp)
  target_link_libraries(world_talents_test PRIVATE world_core)
  target_compile_definitions(world_talents_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME world_talents COMMAND world_talents_test)

  add_executable(world_behavior_test tests/native/behavior_test.cpp)
  target_link_libraries(world_behavior_test PRIVATE world_core)
  target_compile_definitions(
    world_behavior_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  add_test(NAME world_behavior COMMAND world_behavior_test)

  add_executable(world_magic_mimic_test tests/native/magic_mimic_test.cpp)
  target_link_libraries(world_magic_mimic_test PRIVATE world_core)
  target_compile_definitions(
    world_magic_mimic_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  add_test(NAME world_magic_mimic COMMAND world_magic_mimic_test)

  add_executable(world_petal_recording_test tests/native/petal_recording_test.cpp)
  target_link_libraries(world_petal_recording_test PRIVATE world_core)
  target_compile_definitions(
    world_petal_recording_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  add_test(NAME world_petal_recording COMMAND world_petal_recording_test)

  add_executable(world_petal_hitboxes_test tests/native/petal_hitboxes_test.cpp)
  target_link_libraries(world_petal_hitboxes_test PRIVATE world_core)
  target_compile_definitions(
    world_petal_hitboxes_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  add_test(NAME world_petal_hitboxes COMMAND world_petal_hitboxes_test)

  add_executable(world_recording_combat_test tests/native/recording_combat_test.cpp)
  target_link_libraries(world_recording_combat_test PRIVATE world_core)
  target_compile_definitions(
    world_recording_combat_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  add_test(NAME world_recording_combat COMMAND world_recording_combat_test)

  add_executable(world_ocean_jungle_behavior_test tests/native/ocean_jungle_behavior_test.cpp)
  target_link_libraries(world_ocean_jungle_behavior_test PRIVATE world_core)
  target_compile_definitions(
    world_ocean_jungle_behavior_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  add_test(NAME world_ocean_jungle_behavior COMMAND world_ocean_jungle_behavior_test)

  foreach(jungle_case IN ITEMS calibration petal shooter)
    add_executable(world_jungle_${jungle_case}_test tests/native/jungle_${jungle_case}_test.cpp)
    target_link_libraries(world_jungle_${jungle_case}_test PRIVATE world_core)
    target_compile_definitions(
      world_jungle_${jungle_case}_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
    )
    add_test(NAME world_jungle_${jungle_case} COMMAND world_jungle_${jungle_case}_test)
  endforeach()

  add_executable(world_sewers_behavior_test tests/native/sewers_behavior_test.cpp)
  target_link_libraries(world_sewers_behavior_test PRIVATE world_core)
  target_compile_definitions(
    world_sewers_behavior_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  add_test(NAME world_sewers_behavior COMMAND world_sewers_behavior_test)

  foreach(world_case IN ITEMS continuity transfer route_session spatial_constraints)
    add_executable(world_${world_case}_test tests/native/world_${world_case}_test.cpp)
    target_link_libraries(world_${world_case}_test PRIVATE world_server)
    target_compile_definitions(
      world_${world_case}_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
    )
    add_test(NAME world_${world_case} COMMAND world_${world_case}_test)
  endforeach()

  add_executable(world_layering_test tests/native/layering_test.cpp)
  target_link_libraries(world_layering_test PRIVATE world_core)
  target_compile_definitions(
    world_layering_test PRIVATE WORLD_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  add_test(NAME world_layering COMMAND world_layering_test)

  add_test(
    NAME world_standalone_paths
    COMMAND
      "${CMAKE_COMMAND}" -DSOURCE_ROOT=${CMAKE_CURRENT_SOURCE_DIR} -P
      "${CMAKE_CURRENT_SOURCE_DIR}/cmake/StandaloneCheck.cmake"
  )
endif()

# Standalone export: a source-only tree that must not reference the sibling
# checkouts. `cmake --build . --target world_standalone_check` fails when a
# forbidden path appears outside documentation.
add_custom_target(
  world_standalone_check
  COMMAND
    "${CMAKE_COMMAND}" -DSOURCE_ROOT=${CMAKE_CURRENT_SOURCE_DIR}
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/StandaloneCheck.cmake"
  COMMENT "Checking that the build does not read sibling repositories"
)
