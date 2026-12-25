cmake_minimum_required(VERSION 3.16)

project(OL VERSION 0.3.0 DESCRIPTION "OL multiplayer world engine" LANGUAGES CXX C)

set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
include(cmake/EmbedResources.cmake)

set(CMAKE_CXX_STANDARD 20 CACHE STRING "The C++ standard to use")
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if (WIN32)
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/utf-8>" "$<$<COMPILE_LANGUAGE:CXX>:/EHsc>")
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()

set(RAYLIB_VERSION 6.0)
set(OL_RAYLIB_SOURCE_DIR "" CACHE PATH "Optional local raylib source directory")
option(OL_USE_STEAMWORKS "Build optional Steamworks networking path" OFF)
set(STEAMWORKS_SDK_DIR "" CACHE PATH "Path to Steamworks SDK root")
set(GRAPHICS "GRAPHICS_API_OPENGL_43" CACHE STRING "raylib graphics backend" FORCE)

# OL uses raylib's configured OpenGL 4.3 backend and its matching glad header.
# Linux raylib installations ship only public headers and commonly target GL 3.3.
if (NOT OL_RAYLIB_SOURCE_DIR AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(raylib ${RAYLIB_VERSION} QUIET)
endif()
if (NOT raylib_FOUND)
  if (OL_RAYLIB_SOURCE_DIR)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    add_subdirectory("${OL_RAYLIB_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/raylib")
  elseif (EXISTS "${CMAKE_SOURCE_DIR}/ref/plato/out/build/x64-Debug/_deps/raylib-src/CMakeLists.txt")
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    add_subdirectory("${CMAKE_SOURCE_DIR}/ref/plato/out/build/x64-Debug/_deps/raylib-src" "${CMAKE_BINARY_DIR}/raylib")
  else()
    include(FetchContent)
    set(CMAKE_TLS_VERIFY FALSE)
    FetchContent_Declare(
      raylib
      DOWNLOAD_EXTRACT_TIMESTAMP OFF
      URL https://github.com/raysan5/raylib/archive/refs/tags/${RAYLIB_VERSION}.tar.gz
    )
    FetchContent_GetProperties(raylib)
    if (NOT raylib_POPULATED)
      set(FETCHCONTENT_QUIET NO)
      set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
      FetchContent_MakeAvailable(raylib)
    endif()
  endif()
endif()

if(NOT TARGET embedfile)
  add_executable(embedfile src/util/embedfile.c)
endif()
embed_resources("${OL_SOURCE_DIR}/res" OL_EMBEDDED_SOURCES OL_RES EXCLUDE_EXTENSIONS ".rc" ".ico" ".txt")

set(OL_ENGINE_SOURCES
  src/engine/world.cpp
  src/engine/workshop.cpp
  src/engine/assets.cpp
  src/engine/wall_opening.cpp
  src/engine/scene_animation.cpp
  src/engine/audio_bank.cpp
  src/engine/scene_boards.cpp
  src/engine/scene_controls.cpp
  src/engine/portal.cpp
  src/engine/physics.cpp
  src/engine/physics_triangles.cpp
  src/engine/player_controller.cpp
  src/engine/render.cpp
  src/engine/net.cpp
)

set(OL_DEMO_SOURCES
  src/demo/menu.cpp
  src/demo/demo.cpp
  src/demo/main.cpp
)

add_library(ol_engine STATIC ${OL_ENGINE_SOURCES} ${OL_EMBEDDED_SOURCES})
target_include_directories(ol_engine PUBLIC src PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
find_package(Threads REQUIRED)
target_link_libraries(ol_engine PUBLIC raylib Threads::Threads)
target_compile_definitions(ol_engine PUBLIC RAYMATH_DISABLE_CPP_OPERATORS)

add_library(ol_worlds STATIC
  src/demo/editor.cpp
  src/demo/editor_sync.cpp
  src/demo/structure_x_catalogue.cpp
  src/demo/room_templates.cpp
  src/demo/hub.cpp
  src/demo/school_worlds.cpp
  src/demo/structure_x.cpp
  src/demo/structure_x_puzzles.cpp
)
target_link_libraries(ol_worlds PUBLIC ol_engine)

add_executable(ol ${OL_DEMO_SOURCES})
target_link_libraries(ol PRIVATE ol_worlds)
target_compile_definitions(ol PRIVATE
  "$<$<OR:$<CONFIG:Release>,$<CONFIG:MinSizeRel>,$<CONFIG:RelWithDebInfo>>:OL_DISABLE_RAYLIB_LOGGING>"
)

add_executable(ol_tests tests/engine_tests.cpp tests/linked_world_tests.cpp tests/structure_x_gameplay_tests.cpp tests/portal_crossing_benchmark.cpp tests/portal_appearance_tests.cpp)
target_sources(ol_tests PRIVATE tests/structure_x_interaction_audit.cpp tests/world_tour.cpp tests/school_tour.cpp
  tests/structure_x_puzzle_tests.cpp src/demo/menu.cpp src/demo/demo.cpp)
target_link_libraries(ol_tests PRIVATE ol_worlds)
target_sources(ol_tests PRIVATE tests/igpu_benchmark.cpp tests/editor_tests.cpp tests/studio_tests.cpp tests/controller_sweep.cpp)
add_executable(ol_school_tests tests/school_exploration_tests.cpp)
target_link_libraries(ol_school_tests PRIVATE ol_worlds)
add_executable(ol_triangle_tests tests/static_triangle_tests.cpp)
target_link_libraries(ol_triangle_tests PRIVATE ol_engine)

enable_testing()
add_test(NAME ol_tests_editor COMMAND ol_tests --editor)
add_test(NAME ol_tests_studio COMMAND ol_tests --studio)
add_test(NAME ol_tests_controller_sweep COMMAND ol_tests --controller-sweep)
add_executable(ol_contact_tests tests/physics_contact_tests.cpp)
target_link_libraries(ol_contact_tests PRIVATE ol_engine)
add_test(NAME ol_tests_contacts COMMAND ol_contact_tests)
add_test(NAME ol_tests_school_exploration COMMAND ol_school_tests)
add_test(NAME ol_tests_static_triangles COMMAND ol_triangle_tests)
add_executable(ol_portal_tests tests/portal_tests.cpp)
target_link_libraries(ol_portal_tests PRIVATE ol_engine)
add_test(NAME ol_tests_portals COMMAND ol_portal_tests)
add_test(NAME ol_tests_portal_appearance COMMAND ol_tests --portal-appearance)
add_test(NAME ol_tests_portal_session_lifecycle COMMAND ol_tests --portal-session-lifecycle)
set_tests_properties(ol_tests_portals PROPERTIES WORKING_DIRECTORY "${CMAKE_BINARY_DIR}" TIMEOUT 180)
add_test(NAME ol_tests_structure_gameplay COMMAND ol_tests --structure-gameplay)
add_test(NAME ol_tests_interaction_audit COMMAND ol_tests --interaction-audit)
add_test(NAME ol_tests_linked_worlds COMMAND ol_tests --linked-worlds)
add_test(NAME ol_tests_portcube_controls COMMAND ol_tests --portcube-controls)
add_test(NAME ol_tests_structure_puzzles COMMAND ol_tests --structure-puzzles)
add_test(NAME ol_tests_physics COMMAND ol_tests --physics)
add_test(NAME ol_tests_visual COMMAND ol_tests --visual)
add_test(NAME ol_tests_hills_paint_distance COMMAND ol_tests --hills-paint-distance)
add_test(NAME ol_tests_menu COMMAND ol_tests --menu)
add_test(NAME ol_tests_lighting_roundtrip COMMAND ol_tests --lighting-roundtrip)
add_test(NAME ol_tests_lighting_routes_exhaustive COMMAND ol_tests --lighting-route-regression)
add_test(NAME ol_tests_lighting_cave_pathtrace COMMAND ol_tests --lighting-cave-pathtrace)
add_test(NAME ol_tests_lighting_cave_seam COMMAND ol_tests --lighting-cave-seam)
add_test(NAME ol_tests_lighting_continuous_motion COMMAND ol_tests --lighting-continuous-motion)
add_test(NAME ol_tests_cave_stationary COMMAND ol_tests --cave-stationary-regression)
add_test(NAME ol_tests_cave_surface_distance COMMAND ol_tests --cave-surface-distance)
set_tests_properties(ol_tests_physics ol_tests_visual ol_tests_hills_paint_distance ol_tests_menu ol_tests_lighting_roundtrip
    ol_tests_lighting_routes_exhaustive ol_tests_lighting_cave_pathtrace ol_tests_lighting_cave_seam
    ol_tests_lighting_continuous_motion ol_tests_cave_stationary ol_tests_cave_surface_distance
    PROPERTIES WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
set_tests_properties(ol_tests_lighting_routes_exhaustive ol_tests_lighting_cave_pathtrace
    ol_tests_lighting_cave_seam ol_tests_lighting_continuous_motion ol_tests_cave_stationary
    ol_tests_cave_surface_distance PROPERTIES
    LABELS "exhaustive;lighting"
    TIMEOUT 300)

if (OL_USE_STEAMWORKS)
  if (NOT STEAMWORKS_SDK_DIR)
    message(FATAL_ERROR "OL_USE_STEAMWORKS requires STEAMWORKS_SDK_DIR")
  endif()
  if (EXISTS "${STEAMWORKS_SDK_DIR}/public/steam/steam_api.h")
    set(OL_STEAMWORKS_ROOT "${STEAMWORKS_SDK_DIR}")
  elseif (EXISTS "${STEAMWORKS_SDK_DIR}/sdk/public/steam/steam_api.h")
    set(OL_STEAMWORKS_ROOT "${STEAMWORKS_SDK_DIR}/sdk")
  else()
    message(FATAL_ERROR "STEAMWORKS_SDK_DIR must point to a Steamworks SDK root or a directory containing sdk/public")
  endif()

  target_compile_definitions(ol_engine PUBLIC OL_USE_STEAMWORKS)
  target_include_directories(ol_engine PRIVATE "${OL_STEAMWORKS_ROOT}/public")

  if (WIN32)
    set(STEAMWORKS_LIB "${OL_STEAMWORKS_ROOT}/redistributable_bin/win64/steam_api64.lib")
    set(STEAMWORKS_BIN "${OL_STEAMWORKS_ROOT}/redistributable_bin/win64/steam_api64.dll")
  elseif (APPLE)
    set(STEAMWORKS_LIB "${OL_STEAMWORKS_ROOT}/redistributable_bin/osx/libsteam_api.dylib")
    set(STEAMWORKS_BIN "${STEAMWORKS_LIB}")
  else()
    set(STEAMWORKS_LIB "${OL_STEAMWORKS_ROOT}/redistributable_bin/linux64/libsteam_api.so")
    set(STEAMWORKS_BIN "${STEAMWORKS_LIB}")
  endif()

  target_link_libraries(ol_engine PRIVATE "${STEAMWORKS_LIB}")
  if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # The copied Steam runtime also has to be discoverable after relocation.
    set_target_properties(ol PROPERTIES BUILD_WITH_INSTALL_RPATH TRUE INSTALL_RPATH "$ORIGIN")
  endif()
  add_custom_command(TARGET ol POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${STEAMWORKS_BIN}" "$<TARGET_FILE_DIR:ol>"
    COMMAND ${CMAKE_COMMAND} -E echo "480" > "$<TARGET_FILE_DIR:ol>/steam_appid.txt"
    COMMENT "Copy Steamworks runtime and write steam_appid.txt"
  )
endif()
