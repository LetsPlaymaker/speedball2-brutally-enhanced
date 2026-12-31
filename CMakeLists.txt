cmake_minimum_required(VERSION 3.20)
project(speedball2_recomp VERSION 1.0.2 LANGUAGES CXX)
if(WIN32)
  enable_language(RC)
endif()

# Version shown in the launcher, the log and crash reports: "1.0.0 (<commit>)".
set(SB2_COMMIT "local")
find_package(Git QUIET)
if(GIT_FOUND AND EXISTS "${CMAKE_SOURCE_DIR}/.git")
  execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --short=7 HEAD WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
                  OUTPUT_VARIABLE SB2_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(NOT SB2_COMMIT)
    set(SB2_COMMIT "local")
  endif()
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static C runtime: the executables need no Visual C++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(MSVC)
  add_compile_options(/W4 /utf-8 /permissive-)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
  add_compile_options(-Wall -Wextra)
endif()

add_library(sb2core STATIC
  src/core/adf.cpp
  src/core/unpack.cpp
  src/core/gamedata.cpp
)
target_include_directories(sb2core PUBLIC src)

add_executable(sb2extract tools/sb2extract.cpp)
target_link_libraries(sb2extract PRIVATE sb2core)

add_library(m68k STATIC
  src/m68k/decode.cpp
  src/m68k/interp.cpp
)
target_include_directories(m68k PUBLIC src)

# CPU conformance test against SingleStepTests (flat 16 MB memory build).
add_executable(sb2cputest tools/cputest.cpp src/m68k/decode.cpp src/m68k/interp.cpp)
target_include_directories(sb2cputest PRIVATE src)
target_compile_definitions(sb2cputest PRIVATE M68K_FLAT_MEMORY)

add_library(sb2recomp_lib STATIC src/recomp/recomp.cpp)
target_link_libraries(sb2recomp_lib PUBLIC sb2core m68k)

add_executable(sb2recomp tools/sb2recomp.cpp)
target_link_libraries(sb2recomp PRIVATE sb2recomp_lib)

# Amiga machine + dispatcher. The game code itself comes from a separately
# built game module (sb2game.dll / libsb2game.so) loaded at run time.
add_library(sb2runtime STATIC
  src/runtime/amiga.cpp
  src/runtime/video.cpp
  src/runtime/paula.cpp
  src/runtime/runtime.cpp
  src/runtime/game_module.cpp
  src/runtime/state.cpp
  src/runtime/wideview.cpp
)
target_link_libraries(sb2runtime PUBLIC m68k ${CMAKE_DL_LIBS})

# Launcher pipeline: ADF -> recompiled C++ -> game module (compiler found on the machine).
add_library(sb2launcher STATIC src/launcher/builder.cpp src/launcher/process.cpp)
target_link_libraries(sb2launcher PUBLIC sb2recomp_lib sb2runtime sb2core)
if(NOT WIN32)
  find_package(Threads REQUIRED)
  target_link_libraries(sb2launcher PUBLIC Threads::Threads)
endif()

add_executable(sb2run tools/sb2run.cpp)
target_link_libraries(sb2run PRIVATE sb2runtime sb2core sb2career)

add_executable(sb2build tools/sb2build.cpp)
target_link_libraries(sb2build PRIVATE sb2launcher)
# Version information and manifest for the shipped executables (Windows shows them in the
# file's properties; virus scanners' heuristics trust plain, unlabelled executables less).
function(sb2_version_resource target name description)
  if(WIN32)
    set(SB2_RC_NAME "${name}")
    set(SB2_RC_DESCRIPTION "${description}")
    configure_file("${CMAKE_SOURCE_DIR}/src/frontend/version.rc.in" "${CMAKE_BINARY_DIR}/${name}_version.rc" @ONLY)
    target_sources(${target} PRIVATE "${CMAKE_BINARY_DIR}/${name}_version.rc" "${CMAKE_SOURCE_DIR}/src/frontend/app.manifest")
  endif()
endfunction()
sb2_version_resource(sb2build sb2build "Speedball 2 - Brutally Enhanced: game builder (command line)")
if(WIN32)
  target_link_libraries(sb2build PRIVATE shell32) # CommandLineToArgvW
endif()

# Phase A2: typed view of the career data (league, squads, market).
add_library(sb2career STATIC src/career/career.cpp src/career/career_flow.cpp src/career/match_report.cpp)
target_include_directories(sb2career PUBLIC src)
add_executable(sb2career_tool tools/sb2career.cpp)
set_target_properties(sb2career_tool PROPERTIES OUTPUT_NAME sb2career)
target_link_libraries(sb2career_tool PRIVATE sb2career sb2runtime)

# SDK next to the executables: what the launcher needs to compile the game module.
set(SB2_SDK_FILES
  src/m68k/cpu.h src/m68k/decode.h src/m68k/ops.h
  src/runtime/blocks.h src/runtime/game_export.cpp)
add_custom_target(sb2sdk ALL
  COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/sdk/m68k ${CMAKE_BINARY_DIR}/sdk/runtime
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/src/m68k/cpu.h ${CMAKE_SOURCE_DIR}/src/m68k/decode.h
          ${CMAKE_SOURCE_DIR}/src/m68k/ops.h ${CMAKE_BINARY_DIR}/sdk/m68k/
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/src/runtime/blocks.h
          ${CMAKE_SOURCE_DIR}/src/runtime/game_export.cpp ${CMAKE_BINARY_DIR}/sdk/runtime/
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/config/seed_functions.txt ${CMAKE_BINARY_DIR}/sdk/
  COMMENT "Updating SDK folder")

# Playable front end with built-in launcher (SDL3).
file(GLOB SB2_SDL_DIRS "${CMAKE_SOURCE_DIR}/third_party/SDL3-*")
if(SB2_SDL_DIRS)
  list(GET SB2_SDL_DIRS 0 SB2_SDL_DIR)
  set(SDL3_DIR "${SB2_SDL_DIR}/cmake")
endif()
find_package(SDL3 CONFIG)
if(SDL3_FOUND)
  add_executable(speedball2 WIN32 src/frontend/main.cpp src/frontend/launcher_ui.cpp src/frontend/highlights.cpp src/frontend/report_screen.cpp src/frontend/armor.cpp src/frontend/diag.cpp)
  # Shown in the launcher: "1.0" for x.y.0, "1.0.1" for a hotfix.
  set(SB2_VERSION_SHORT "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}")
  if(NOT PROJECT_VERSION_PATCH EQUAL 0)
    set(SB2_VERSION_SHORT "${PROJECT_VERSION}")
  endif()
  target_compile_definitions(speedball2 PRIVATE SB2_VERSION="${PROJECT_VERSION}" SB2_COMMIT="${SB2_COMMIT}"
                             SB2_VERSION_SHORT="${SB2_VERSION_SHORT}")
  target_link_libraries(speedball2 PRIVATE sb2launcher sb2career SDL3::SDL3)
  sb2_version_resource(speedball2 speedball2 "Speedball 2 - Brutally Enhanced")
  # The Enhanced mode is always there; its career features (endless league, budget,
  # contracts, tactics) are set aside for v1.0 - -DSB2_ENHANCED=ON brings them back.
  option(SB2_ENHANCED "Offer the career features in the Enhanced mode" OFF)
  target_compile_definitions(speedball2 PRIVATE SB2_WITH_ENHANCED=$<BOOL:${SB2_ENHANCED}>)
  if(WIN32)
    target_link_libraries(speedball2 PRIVATE shell32) # CommandLineToArgvW
  endif()
  add_dependencies(speedball2 sb2sdk)
  add_custom_command(TARGET speedball2 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL3::SDL3> $<TARGET_FILE_DIR:speedball2>)
endif()

# Developer shortcut: game module from sb2recomp output in gamedata/gen
# (players get theirs from the launcher instead).
set(SB2_GEN_DIR "${CMAKE_SOURCE_DIR}/gamedata/gen" CACHE PATH "Directory with sb2recomp output")
file(GLOB SB2_GEN_SOURCES CONFIGURE_DEPENDS "${SB2_GEN_DIR}/*.cpp")
if(SB2_GEN_SOURCES)
  add_library(sb2game SHARED ${SB2_GEN_SOURCES} src/runtime/game_export.cpp)
  target_include_directories(sb2game PRIVATE src)
  set_target_properties(sb2game PROPERTIES CXX_VISIBILITY_PRESET hidden)
  if(MSVC)
    target_compile_options(sb2game PRIVATE /bigobj /W0)
  endif()
endif()

# ---- Player package: cmake --install build --prefix <dir> ----------------------
# Contains no game data: the launcher builds the game from the player's disk.
if(SDL3_FOUND)
  install(TARGETS speedball2 sb2build RUNTIME DESTINATION .)
  install(FILES $<TARGET_FILE:SDL3::SDL3> DESTINATION .)
  install(FILES src/m68k/cpu.h src/m68k/decode.h src/m68k/ops.h DESTINATION sdk/m68k)
  install(FILES src/runtime/blocks.h src/runtime/game_export.cpp DESTINATION sdk/runtime)
  install(FILES config/seed_functions.txt DESTINATION sdk)
  install(FILES docs/GUIDE.md DESTINATION . RENAME README.md)
  install(FILES docs/PLAYER.md DESTINATION . RENAME LIESMICH.md)
  install(FILES LICENSE NOTICE.md THIRD-PARTY-NOTICES.md CHANGELOG.md DESTINATION .)
  file(GLOB SB2_SDL_LICENSE "${CMAKE_SOURCE_DIR}/third_party/SDL3-*/LICENSE.txt")
  if(SB2_SDL_LICENSE)
    list(GET SB2_SDL_LICENSE 0 SB2_SDL_LICENSE)
    install(FILES "${SB2_SDL_LICENSE}" DESTINATION licenses RENAME SDL3-LICENSE.txt)
  endif()
  # The compiler (zig, MIT) comes with the package: the unpacked third_party/zigdl/zig-*.
  # (A download at the first start looked like a malware dropper to virus scanners.)
  option(SB2_BUNDLE_ZIG "Put the zig compiler into the player package" ON)
  install(FILES docs/disks-readme.txt DESTINATION disks RENAME README.txt)
  if(SB2_BUNDLE_ZIG)
    file(GLOB SB2_ZIG_DIRS LIST_DIRECTORIES true "${CMAKE_SOURCE_DIR}/third_party/zigdl/zig-*")
    foreach(z ${SB2_ZIG_DIRS})
      if(IS_DIRECTORY "${z}")
        get_filename_component(zn "${z}" NAME)
        install(DIRECTORY "${z}/" DESTINATION "toolchain/${zn}" USE_SOURCE_PERMISSIONS)
        install(FILES "${z}/LICENSE" DESTINATION licenses RENAME zig-LICENSE.txt)
      endif()
    endforeach()
  endif()
endif()
