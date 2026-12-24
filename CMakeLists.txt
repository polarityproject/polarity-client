cmake_minimum_required(VERSION 3.20)
project(Polarity VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static CRT everywhere: the mod must not depend on a VC++ redistributable, and
# GekkoNet's own CMake forces /MT for its static build.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Street Fighter V is x64 only; configure with a 64-bit toolchain.")
endif()

option(SFV_BUILD_MOD "Build the in-game DLL and the version.dll proxy (Windows only)" ON)

include(FetchContent)

# Pinned dependencies. Bump deliberately: GekkoNet's wire protocol changes
# between versions, so both peers must run the same mod build.
FetchContent_Declare(gekkonet
  GIT_REPOSITORY https://github.com/HeatXD/GekkoNet.git
  GIT_TAG 9da2363d7c5a68cc77f8dfe2da7cf51d3afe3bee # 2026-10-25
  # The mod's changes: gekko_confirmed_frame, so saves that can never be
  # loaded skip their copy (src/core/netplay.cpp), and gekko_set_resim_confirmed
  # (online Training's CPU, docs/online-training.md), and input hints
  # (gekko_set_input_hint, src/mod/input_hints.h). The wire protocol is unchanged.
  PATCH_COMMAND ${CMAKE_COMMAND} -DPATCH=${CMAKE_CURRENT_SOURCE_DIR}/third_party/gekkonet.patch
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/apply-patch.cmake
  SOURCE_SUBDIR GekkoLib)
set(NO_ASIO_BUILD ON CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(gekkonet)

if(SFV_BUILD_MOD AND WIN32)
  FetchContent_Declare(minhook
    GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
    GIT_TAG 8af6b4acae5a9388fd742b56fa79ece89d96f823)
  FetchContent_MakeAvailable(minhook)

  # The in-game overlay (src/mod/overlay.cpp): Dear ImGui with its Win32 and
  # Direct3D 11 backends. ImGui has no CMake build of its own.
  FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.92.9b)
  FetchContent_MakeAvailable(imgui)
  add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp)
  target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
  target_link_libraries(imgui PUBLIC d3d11 dxgi d3dcompiler)
  # The overlay feeds the pads itself (from the mod's XInput hook, before the
  # game's copy is made neutral); the backend's own polling would read neutral
  # pads through that same hook.
  target_compile_definitions(imgui PRIVATE IMGUI_IMPL_WIN32_DISABLE_GAMEPAD)

  # Weyvelength: rooms on our server, peer-to-peer links through ICE
  #. Only its client is built into the mod;
  # its own CMake would configure the server and the shared client too, so
  # the targets are defined here. libjuice predates CMP0091: without the
  # default it would ignore the static CRT setting above.
  FetchContent_Declare(weyvelength
    GIT_REPOSITORY https://github.com/HeatXD/Weyvelength.git
    GIT_TAG 4d71aef28b9a59721a98198ab5b81c045cf26930 # 2026-11-07
    # The mod's changes to the client: peer-to-peer links survive losing the
    # server (a match goes on), and a link says whether it is direct or
    # relayed through TURN (plus a relay-only switch for testing).
    PATCH_COMMAND ${CMAKE_COMMAND} -DPATCH=${CMAKE_CURRENT_SOURCE_DIR}/third_party/weyvelength.patch
                  -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/apply-patch.cmake
    SOURCE_SUBDIR none)
  FetchContent_MakeAvailable(weyvelength)
  # A link that is up outlives its member leaving the room (the other player
  # lost the server; the match goes on). Applied here, on every configure,
  # rather than in PATCH_COMMAND, which ran once in builds fetched before it.
  execute_process(COMMAND ${CMAKE_COMMAND} -DPATCH=${CMAKE_CURRENT_SOURCE_DIR}/third_party/weyvelength-departed-links.patch
                          -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/apply-patch.cmake
                  WORKING_DIRECTORY ${weyvelength_SOURCE_DIR} RESULT_VARIABLE departed_links)
  if(NOT departed_links EQUAL 0)
    message(FATAL_ERROR "cannot apply third_party/weyvelength-departed-links.patch")
  endif()
  # weyve_set_port_range: the keeper's links on a fixed UDP range its
  # server's firewall opens (the mod does not call it).
  execute_process(COMMAND ${CMAKE_COMMAND} -DPATCH=${CMAKE_CURRENT_SOURCE_DIR}/third_party/weyvelength-port-range.patch
                          -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/apply-patch.cmake
                  WORKING_DIRECTORY ${weyvelength_SOURCE_DIR} RESULT_VARIABLE port_range)
  if(NOT port_range EQUAL 0)
    message(FATAL_ERROR "cannot apply third_party/weyvelength-port-range.patch")
  endif()
  # weyve_set_link_mux: the keeper's links on one UDP socket (the mod does not
  # call it); a link sends its description only once its socket is bound.
  execute_process(COMMAND ${CMAKE_COMMAND} -DPATCH=${CMAKE_CURRENT_SOURCE_DIR}/third_party/weyvelength-link-mux.patch
                          -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/apply-patch.cmake
                  WORKING_DIRECTORY ${weyvelength_SOURCE_DIR} RESULT_VARIABLE link_mux)
  if(NOT link_mux EQUAL 0)
    message(FATAL_ERROR "cannot apply third_party/weyvelength-link-mux.patch")
  endif()
  set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)
  set(NO_SERVER ON CACHE BOOL "" FORCE)
  set(NO_TESTS ON CACHE BOOL "" FORCE)
  add_subdirectory(${weyvelength_SOURCE_DIR}/Client/thirdparty/libjuice ${CMAKE_BINARY_DIR}/libjuice EXCLUDE_FROM_ALL)
  set(WEYVE_SHARED_INCLUDES ${weyvelength_SOURCE_DIR}/Shared ${weyvelength_SOURCE_DIR}/Shared/thirdparty/asio/include)
  add_library(weyvelength_client STATIC
    ${weyvelength_SOURCE_DIR}/Client/src/client.cpp
    ${weyvelength_SOURCE_DIR}/Client/src/p2p_mesh.cpp
    ${weyvelength_SOURCE_DIR}/Client/src/weyvelength.cpp)
  target_include_directories(weyvelength_client
    PUBLIC ${weyvelength_SOURCE_DIR}/Client/include
    PRIVATE ${weyvelength_SOURCE_DIR}/Client/include/private ${WEYVE_SHARED_INCLUDES})
  target_link_libraries(weyvelength_client PRIVATE juice-static ws2_32 mswsock)
  target_compile_options(weyvelength_client PRIVATE /utf-8)

  # The server, for testing on this PC (scripts/weyve-server.ps1).
  add_executable(weyve_server
    ${weyvelength_SOURCE_DIR}/Server/src/weyvelength_server.cpp
    ${weyvelength_SOURCE_DIR}/Server/src/main.cpp)
  target_include_directories(weyve_server PRIVATE
    ${weyvelength_SOURCE_DIR}/Server/include ${weyvelength_SOURCE_DIR}/Shared/thirdparty/spdlog ${WEYVE_SHARED_INCLUDES})
  target_link_libraries(weyve_server PRIVATE ws2_32 mswsock)
  target_compile_options(weyve_server PRIVATE /utf-8 /bigobj)

  add_executable(weyve_probe src/tools/weyve_probe.cpp)
  target_link_libraries(weyve_probe PRIVATE weyvelength_client)
endif()

if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

# The strings table (data/strings.tsv): polarity_strings checks it and writes
# strings_table.h, which core/text.h includes (docs/strings.md).
add_executable(polarity_strings src/tools/strings_gen.cpp)
set(SFV_STRINGS_FILE ${CMAKE_SOURCE_DIR}/data/strings.tsv)
set(SFV_STRINGS_HEADER ${CMAKE_BINARY_DIR}/generated/text/strings_table.h)
add_custom_command(OUTPUT ${SFV_STRINGS_HEADER}
  COMMAND polarity_strings ${SFV_STRINGS_FILE} ${SFV_STRINGS_HEADER}
  DEPENDS polarity_strings ${SFV_STRINGS_FILE}
  COMMENT "Checking data/strings.tsv")

# Core: game-agnostic netplay driver, replay format, recorder and verifier.
add_library(sfvcore STATIC
  ${SFV_STRINGS_HEADER}
  src/core/text.cpp
  src/core/state.cpp
  src/core/compress.cpp
  src/core/json.cpp
  src/core/update_info.cpp
  src/core/texture_package.cpp
  src/core/key_names.cpp
  src/core/input_hints_model.cpp
  src/core/look.cpp
  src/core/pick_check.cpp
  src/core/bad_pick.cpp
  src/core/battle_log.cpp
  src/core/display_name.cpp
  src/core/rules.cpp
  src/core/extra_battles.cpp
  src/core/pak_index.cpp
  src/core/match_ticket.cpp
  src/core/keeper_protocol.cpp
  src/core/keeper_words.cpp
  src/core/country_flags.cpp
  src/keeper/sign.cpp
  src/core/replay_file.cpp
  src/core/file_open.cpp
  src/core/recorder.cpp
  src/core/verifier.cpp
  src/core/replay_diff.cpp
  src/core/netplay.cpp
  src/core/gekko_bridge.cpp
  src/core/lobby.cpp
  src/core/match_code.cpp
  src/core/mux.cpp
  src/core/spectate.cpp
  src/core/spectate_relay.cpp
  src/core/png.cpp)
target_include_directories(sfvcore PUBLIC src ${CMAKE_BINARY_DIR}/generated/text)
target_link_libraries(sfvcore PUBLIC GekkoNet PRIVATE bcrypt) # bcrypt: update signatures (the codec, compress.cpp, is looked up at run time)

# Deterministic toy fighter and in-memory network used to exercise the core
# without the game.
add_library(sfvtestbed STATIC
  src/testbed/mock_game.cpp
  src/testbed/loopback.cpp
  src/testbed/match_runner.cpp)
target_link_libraries(sfvtestbed PUBLIC sfvcore)

# The command-line tool, polarity.exe (its PDB named apart from polarity.dll's).
add_executable(polarity_cli src/tools/polarity.cpp)
set_target_properties(polarity_cli PROPERTIES OUTPUT_NAME polarity PDB_NAME polarity_cli)
target_link_libraries(polarity_cli PRIVATE sfvcore sfvtestbed)

enable_testing()
# src/mod/migrate.cpp: the move from SFVR's file names, tested on temporary folders.
add_executable(sfvtests tests/tests.cpp tests/test_assets.cpp tests/test_files.cpp tests/test_keeper.cpp tests/test_netplay.cpp tests/test_recording.cpp tests/test_hints.cpp $<$<BOOL:${WIN32}>:src/mod/migrate.cpp>)
target_link_libraries(sfvtests PRIVATE sfvcore sfvtestbed bcrypt)
# The hint tests drive GekkoNet's InputBuffer, a private header.
target_include_directories(sfvtests PRIVATE ${gekkonet_SOURCE_DIR}/GekkoLib/include/private)
add_test(NAME sfvtests COMMAND sfvtests WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
# The strings table check: the good table passes, each bad one fails.
add_test(NAME strings_good COMMAND polarity_strings ${CMAKE_SOURCE_DIR}/tests/strings/good.tsv ${CMAKE_BINARY_DIR}/strings_good.h)
foreach(bad bad_order duplicate_key bad_key bad_percent)
  add_test(NAME strings_${bad} COMMAND polarity_strings ${CMAKE_SOURCE_DIR}/tests/strings/${bad}.tsv ${CMAKE_BINARY_DIR}/strings_${bad}.h)
  set_tests_properties(strings_${bad} PROPERTIES WILL_FAIL TRUE)
endforeach()

if(SFV_BUILD_MOD AND WIN32)
  # polarity-keeper (src/keeper/keeper.h): hosts the lobby channel and the custom
  # rooms. Built here for local tests; the server builds it on Linux
  # (scripts/keeper-bundle.ps1 copies its sources into polarity-server).
  add_executable(polarity_keeper src/keeper/main.cpp src/keeper/keeper.cpp src/keeper/keeper_listing.cpp src/keeper/keeper_relay.cpp src/keeper/keeper_rooms.cpp src/keeper/keeper_tables.cpp)
  set_target_properties(polarity_keeper PROPERTIES OUTPUT_NAME polarity-keeper)
  target_link_libraries(polarity_keeper PRIVATE sfvcore weyvelength_client bcrypt ws2_32)
  # polarity-bot: a headless rooms player for tests (src/tools/polarity_bot.cpp).
  add_executable(polarity_bot src/tools/polarity_bot.cpp)
  set_target_properties(polarity_bot PROPERTIES OUTPUT_NAME polarity-bot)
  target_link_libraries(polarity_bot PRIVATE sfvcore weyvelength_client bcrypt ws2_32)
endif()

if(SFV_BUILD_MOD AND WIN32)
  # The mod, polarity.dll.
  add_library(polarity SHARED
    src/mod/dllmain.cpp
    src/mod/log.cpp
    src/mod/memscan.cpp
    src/mod/battle_driver.cpp
    src/mod/battle_phases.cpp
    src/mod/battle_random.cpp
    src/mod/battle_regions.cpp
    src/mod/battle_sound.cpp
    src/mod/battle_trace.cpp
    src/mod/battle_setup.cpp
    src/mod/boot.cpp
    src/mod/files.cpp
    src/mod/game_restart.cpp
    src/mod/cfn_mode.cpp
    src/mod/migrate.cpp
    src/mod/updater.cpp
    src/mod/pak_textures.cpp
    src/mod/pak_hide.cpp
    src/mod/window_wait.cpp
    src/mod/audio_devices.cpp
    src/mod/profile.cpp
    src/mod/report_upload.cpp
    src/mod/crash_report.cpp
    src/mod/flow.cpp
    src/mod/flow_jump.cpp
    src/mod/flow_preload.cpp
    src/mod/flow_research.cpp
    src/mod/flow_rounds.cpp
    src/mod/flow_specs.cpp
    src/mod/flow_tables.cpp
    src/mod/flow_tasks.cpp
    src/mod/hitch.cpp
    src/mod/pacing.cpp
    src/mod/outside_probe.cpp
    src/mod/overlay.cpp
    src/mod/overlay_look.cpp
    src/mod/overlay_choices.cpp
    src/mod/overlay_select.cpp
    src/mod/overlay_hud.cpp
    src/mod/overlay_hub.cpp
    src/mod/overlay_settings.cpp
    src/mod/overlay_benchmark.cpp
    src/mod/overlay_my_character.cpp
    src/mod/overlay_frame.cpp
    src/mod/overlay_shots.cpp
    src/mod/select_screen.cpp
    src/mod/select_parts.cpp
    src/mod/select_preview.cpp
    src/mod/select_stages.cpp
    src/mod/textures.cpp
    src/mod/ue4.cpp
    src/mod/config.cpp
    src/mod/control.cpp
    src/mod/image.cpp
    src/mod/probes.cpp
    src/mod/sfv_game.cpp
    src/mod/sfv_game_camera.cpp
    src/mod/sfv_game_regions.cpp
    src/mod/status.cpp
    src/mod/replay_checks.cpp
    src/mod/replay_driver.cpp
    src/mod/replay_runs.cpp
    src/mod/replay_takeover.cpp
    src/mod/replay_viewer.cpp
    src/mod/hitbox_display.cpp
    src/mod/frame_meter.cpp
    src/mod/game_options.cpp
    src/mod/camera_rollback.cpp
    src/mod/hud_marks.cpp
    src/mod/hud_step.cpp
    src/mod/kab_actors.cpp
    src/mod/stress_driver.cpp
    src/mod/synctest.cpp
    src/mod/tracer.cpp
    src/mod/watch.cpp
    src/mod/entitlements.cpp
    src/mod/mod_main.cpp
    src/mod/netplay_driver.cpp
    src/mod/netplay_lobby.cpp
    src/mod/netplay_course.cpp
    src/mod/netplay_jump.cpp
    src/mod/netplay_match.cpp
    src/mod/local_input.cpp
    src/mod/input_hints.cpp
    src/mod/commands_session.cpp
    src/mod/commands_objects.cpp
    src/mod/commands_battle.cpp
    src/mod/udp_transport.cpp
    src/mod/rooms_client.cpp
    src/mod/rooms_events.cpp
    src/mod/rooms_listing.cpp
    src/mod/rooms_tables.cpp
    src/mod/ui_kit.cpp
    src/mod/ui_sound.cpp
    src/mod/training_game.cpp
    src/mod/training_menu.cpp
    src/mod/command_list.cpp
    src/mod/training_extras.cpp
    src/mod/training_pages.cpp
    src/mod/training_commands.cpp
    src/mod/training_preview.cpp
    src/mod/training_select.cpp
    src/mod/training_hud.cpp
    src/mod/training_records.cpp
    src/mod/training_net.cpp
    src/mod/hub_screen.cpp
    src/mod/battle_log_screen.cpp
    src/mod/battle_log_stripe.cpp
    src/mod/benchmark.cpp
    src/mod/battle_data.cpp
    src/mod/rooms_screen.cpp
    src/mod/room_screen.cpp
    src/mod/room_modals.cpp
    src/mod/extra_battle.cpp
    src/mod/extra_battles_screen.cpp
    src/mod/room_parts.cpp
    src/mod/watch_chat.cpp
    src/mod/watch_panel.cpp
    src/mod/fight_ui.cpp
    src/mod/settings_screen.cpp
    src/mod/weyve_service.cpp
    src/mod/fonts.rc)
  target_link_libraries(polarity PRIVATE sfvcore minhook imgui weyvelength_client ws2_32 iphlpapi shell32 winhttp dbghelp ole32)

  # The bundled CJK font for names (third_party/fonts/README.md): too large
  # for the repository or the DLL, so downloaded once by its tag and checked;
  # releases ship it as Polarity/fonts/NotoSansCJK-Medium.ttc (package.ps1).
  set(SFV_CJK_FONT ${CMAKE_BINARY_DIR}/fonts/NotoSansCJK-Medium.ttc)
  file(DOWNLOAD https://github.com/notofonts/noto-cjk/raw/Sans2.004/Sans/OTC/NotoSansCJK-Medium.ttc ${SFV_CJK_FONT}
       EXPECTED_HASH SHA256=197d5e1e019faca33a4d55931c7d68b8056f3b97cb862049f5cb8de9efdfb8ce)
  set_property(SOURCE src/mod/fonts.rc APPEND PROPERTY OBJECT_DEPENDS
    ${CMAKE_SOURCE_DIR}/third_party/fonts/Barlow-Regular.ttf ${CMAKE_SOURCE_DIR}/third_party/fonts/Barlow-SemiBold.ttf
    ${CMAKE_SOURCE_DIR}/third_party/fonts/Barlow-Bold.ttf ${CMAKE_SOURCE_DIR}/third_party/fonts/Barlow-BoldItalic.ttf
    ${CMAKE_SOURCE_DIR}/third_party/fonts/ArchivoBlack-Regular.ttf)

  # The noise mask goes into the DLL (every copy of a build masks the same
  # words), as bytes: MSVC caps string literals at 16 KB.
  set(SFV_NOISE_FILE ${CMAKE_SOURCE_DIR}/data/sfv_noise.txt)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${SFV_NOISE_FILE})
  file(READ ${SFV_NOISE_FILE} SFV_NOISE_HEX HEX)
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," SFV_NOISE_BYTES "${SFV_NOISE_HEX}")
  file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/generated/builtin_noise.h
       CONTENT "#pragma once\n// Generated from data/sfv_noise.txt by CMakeLists.txt.\nnamespace sfv::mod {\ninline constexpr unsigned char kBuiltinNoise[] = {${SFV_NOISE_BYTES}};\n}\n")
  # The benchmark's round (data/benchmark.sfvr, made with `polarity cut`), the same
  # way; a build without the file has an empty one (the benchmark says so).
  set(SFV_BENCH_FILE ${CMAKE_SOURCE_DIR}/data/benchmark.sfvr)
  if(EXISTS ${SFV_BENCH_FILE})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${SFV_BENCH_FILE})
    file(READ ${SFV_BENCH_FILE} SFV_BENCH_HEX HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," SFV_BENCH_BYTES "${SFV_BENCH_HEX}")
  else()
    set(SFV_BENCH_BYTES "0")
  endif()
  file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/generated/builtin_benchmark.h
       CONTENT "#pragma once\n// Generated from data/benchmark.sfvr by CMakeLists.txt.\nnamespace sfv::mod {\ninline constexpr unsigned char kBenchmarkRound[] = {${SFV_BENCH_BYTES}};\n}\n")
  # The game's own move data hashes (data/battle_data.txt, from a stock
  # install with `battledata dump`), the same way; none: the check says so.
  set(SFV_BATTLE_DATA_FILE ${CMAKE_SOURCE_DIR}/data/battle_data.txt)
  if(EXISTS ${SFV_BATTLE_DATA_FILE})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${SFV_BATTLE_DATA_FILE})
    file(READ ${SFV_BATTLE_DATA_FILE} SFV_BATTLE_DATA_HEX HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," SFV_BATTLE_DATA_BYTES "${SFV_BATTLE_DATA_HEX}")
  else()
    set(SFV_BATTLE_DATA_BYTES "0")
  endif()
  file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/generated/builtin_battle_data.h
       CONTENT "#pragma once\n// Generated from data/battle_data.txt by CMakeLists.txt.\nnamespace sfv::mod {\ninline constexpr unsigned char kStockBattleData[] = {${SFV_BATTLE_DATA_BYTES}};\n}\n")
  # The Steam app -> entitlement code table (data/steam_grants.txt), the same way.
  set(SFV_GRANTS_FILE ${CMAKE_SOURCE_DIR}/data/steam_grants.txt)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${SFV_GRANTS_FILE})
  file(READ ${SFV_GRANTS_FILE} SFV_GRANTS_HEX HEX)
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," SFV_GRANTS_BYTES "${SFV_GRANTS_HEX}")
  file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/generated/builtin_steam_grants.h
       CONTENT "#pragma once\n// Generated from data/steam_grants.txt by CMakeLists.txt.\nnamespace sfv::mod {\ninline constexpr unsigned char kSteamGrants[] = {${SFV_GRANTS_BYTES}};\n}\n")
  target_include_directories(polarity PRIVATE ${CMAKE_BINARY_DIR}/generated)
  if(MSVC)
    # Symbols for crash stacks (scripts/symbolize.py); the code stays optimised.
    target_compile_options(polarity PRIVATE /Zi)
    target_link_options(polarity PRIVATE /DEBUG /OPT:REF /OPT:ICF)
  endif()

  # The loader. See src/proxy/xinput_proxy.cpp.
  add_library(xinput_proxy SHARED src/proxy/xinput_proxy.cpp)
  target_include_directories(xinput_proxy PRIVATE src)
  set_target_properties(xinput_proxy PROPERTIES OUTPUT_NAME "xinput1_3")

  add_library(version_proxy SHARED src/proxy/version_proxy.cpp)
  target_include_directories(version_proxy PRIVATE src)
  set_target_properties(version_proxy PROPERTIES OUTPUT_NAME "version")
endif()
