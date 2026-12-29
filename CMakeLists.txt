cmake_minimum_required(VERSION 3.25)

if(CMAKE_SYSTEM_NAME STREQUAL "iOS" AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
  # std::format of floating point needs iOS 16.3+ in Apple's C++ library.
  set(CMAKE_OSX_DEPLOYMENT_TARGET "16.4" CACHE STRING "Minimum iOS version")
endif()

project(spindle VERSION 1.3.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# No C++ modules here. Without this CMake 3.28+ scans every C++20 file for them, and with some
# toolchains (CMake 4 + the Android NDK) it picks a mismatched clang-scan-deps and fails.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Static CRT everywhere (including SDL) so spindle.exe needs no redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Phones (docs/BUILDING.md): Android builds libmain.so for the Gradle project in android/, iOS builds an
# app bundle with the Xcode generator. Neither builds the desktop test runner by default.
if(ANDROID OR IOS)
  set(SPINDLE_MOBILE ON)
else()
  set(SPINDLE_MOBILE OFF)
endif()
if(SPINDLE_MOBILE)
  set(SPINDLE_TESTS_DEFAULT OFF)
else()
  set(SPINDLE_TESTS_DEFAULT ON)
endif()

option(SPINDLE_SYSTEM_SDL3 "Use an installed SDL3 (find_package) instead of the pinned release" OFF)
option(SPINDLE_BUILD_TESTS "Build the spindle_tests unit test executable" ${SPINDLE_TESTS_DEFAULT})
set(SPINDLE_BUNDLE_ID "io.itch.chayce22315.spindle" CACHE STRING "Application id (Android) / bundle identifier (iOS)")
set(SPINDLE_IOS_TEAM_ID "" CACHE STRING "Apple development team id for signed iOS device builds (empty: simulator / unsigned)")
option(SPINDLE_BUILD_GAME "Build the SDL3 platform layer and spindle executable" ON)
option(SPINDLE_WARNINGS_AS_ERRORS "Treat compiler warnings as errors in spindle code" ON)
# Online play (docs/ONLINE.md): the relay server builds on desktop Linux (servers) and Windows (hosting
# from a home PC).
if((CMAKE_SYSTEM_NAME STREQUAL "Linux" OR WIN32) AND NOT SPINDLE_MOBILE)
  set(SPINDLE_RELAY_DEFAULT ON)
else()
  set(SPINDLE_RELAY_DEFAULT OFF)
endif()
option(SPINDLE_BUILD_RELAY "Build the spindle_relay server and the spindle_net_e2e check" ${SPINDLE_RELAY_DEFAULT})
set(SPINDLE_RELAY_ADDRESS "" CACHE STRING
  "The relay built into the game as its default (host, host:port, or a ws:// or wss:// URL); empty: none")
if(SPINDLE_RELAY_ADDRESS AND NOT SPINDLE_RELAY_ADDRESS MATCHES "^((wss?|WSS?)://)?(\\[[0-9A-Fa-f:.]+\\]|[A-Za-z0-9._-]+)(:[0-9]+)?(/[A-Za-z0-9._~/-]*)?$")
  message(FATAL_ERROR "SPINDLE_RELAY_ADDRESS must be host, host:port, or wss://host[:port][/path], got '${SPINDLE_RELAY_ADDRESS}'")
endif()
if(SPINDLE_RELAY_ADDRESS MATCHES "^[A-Za-z0-9._-]+(:[0-9]+)?/")
  message(FATAL_ERROR "SPINDLE_RELAY_ADDRESS: a path needs ws:// or wss:// in front, got '${SPINDLE_RELAY_ADDRESS}'")
endif()
option(SPINDLE_BUILD_FUZZERS "clang only: build the libFuzzer harnesses in fuzz/" OFF)

list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)
include(Determinism)
include(Warnings)
include(EmbedData)

# ---------------------------------------------------------------- SDL3
if(NOT SPINDLE_BUILD_GAME)
  # Core and unit tests only; no SDL needed.
elseif(SPINDLE_SYSTEM_SDL3)
  find_package(SDL3 3.4 REQUIRED CONFIG)
  # SDL's package config marks its headers non-system (SYSTEM 0), so -Werror would trip over warnings
  # inside them (old-style casts in SDL_audio.h). The pinned FetchContent path gets SYSTEM already.
  if(TARGET SDL3::Headers)
    set_property(TARGET SDL3::Headers PROPERTY SYSTEM 1)
  endif()
else()
  include(FetchContent)
  if(ANDROID)
    # Android's Java side (SDLActivity) loads libSDL3.so and libmain.so separately.
    set(SDL_SHARED ON CACHE BOOL "" FORCE)
    set(SDL_STATIC OFF CACHE BOOL "" FORCE)
  else()
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
  endif()
  set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
  set(SDL_TESTS OFF CACHE BOOL "" FORCE)
  set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
  set(SDL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
  # Official SDL release asset, pinned by SHA-256 (release-3.4.20, commit f00dc919ca35b9756316e86c4777392de442f9b2).
  FetchContent_Declare(SDL3
    URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.20/SDL3-3.4.20.tar.gz
    URL_HASH SHA256=f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SYSTEM)
  FetchContent_MakeAvailable(SDL3)
endif()

# ---------------------------------------------------------------- Lua
add_subdirectory(third_party/lua-5.4.7)

# ---------------------------------------------------------------- Mbed TLS (wss:// relays, docs/ONLINE.md)
include(FetchContent)
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
set(USE_SHARED_MBEDTLS_LIBRARY OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MBEDTLS_LIBRARY ON CACHE BOOL "" FORCE)
set(DISABLE_PACKAGE_CONFIG_AND_INSTALL ON CACHE BOOL "" FORCE)
set(GEN_FILES OFF CACHE BOOL "" FORCE)
# Its cmake_minimum_required predates CMP0091; NEW makes it follow CMAKE_MSVC_RUNTIME_LIBRARY (/MT).
set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)
# Official Mbed TLS 3.6 LTS release asset, pinned by SHA-256.
FetchContent_Declare(mbedtls
  URL https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.8/mbedtls-3.6.8.tar.bz2
  URL_HASH SHA256=bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SYSTEM)
FetchContent_MakeAvailable(mbedtls)

# ---------------------------------------------------------------- generated sources
set(SPINDLE_GENERATED_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated)
# The commit goes into the replay build id (replays from another build are not shown). Read at configure
# time; "unknown" outside a git checkout.
set(SPINDLE_GIT_COMMIT "unknown")
find_package(Git QUIET)
if(GIT_FOUND)
  execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse --short=10 HEAD WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE SPINDLE_GIT_COMMIT_OUT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE SPINDLE_GIT_RESULT)
  if(SPINDLE_GIT_RESULT EQUAL 0 AND SPINDLE_GIT_COMMIT_OUT)
    set(SPINDLE_GIT_COMMIT "${SPINDLE_GIT_COMMIT_OUT}")
  endif()
endif()
configure_file(cmake/Version.hpp.in ${SPINDLE_GENERATED_DIR}/spindle/Version.hpp @ONLY)

set(SPINDLE_EMBEDDED_FILES
  scripts/levels.lua
  scripts/bots/bot.lua
  audio/needle_hit.wav
  audio/fail.wav
  audio/clear.wav
  audio/coin.wav
  audio/join.wav
  audio/menu_move.wav
  audio/menu_select.wav
  audio/winner.wav
  audio/round_start.wav
  audio/powerup.wav
  audio/shield.wav
  audio/ignite.wav
  audio/burn.wav
  audio/tally_tick_1.wav
  audio/tally_tick_2.wav
  audio/tally_tick_3.wav
  audio/tally_tick_4.wav
  audio/tally_done.wav
  audio/crown.wav
  audio/letter_shot.wav
  audio/initials_done.wav
  audio/vote_tick.wav
  audio/vote_cast.wav
  audio/wheel_tick.wav
  audio/wheel_stop.wav
  audio/mode_intro.wav
  audio/needle_1.wav
  audio/needle_2.wav
  audio/needle_3.wav
  audio/needle_4.wav
  audio/needle_5.wav
  audio/needle_6.wav
  audio/close_call.wav
  audio/shatter.wav
  audio/fire_whoosh.wav
  audio/ghost_woo.wav
  audio/ring_shield.wav
  audio/ring_skip.wav
  audio/ring_slim.wav
  audio/ring_mend.wav
  audio/ring_heat.wav
  audio/ring_purge.wav
  audio/ring_swift.wav
  audio/ring_gold.wav
  audio/ring_ghost.wav
  audio/count_3.wav
  audio/count_2.wav
  audio/count_1.wav
  audio/count_go.wav
  audio/achievement.wav
  audio/achievement_flip.wav
  audio/achievement_land.wav
  audio/theme_switch.wav
  audio/menu_back.wav
  audio/drumroll.wav
  audio/winner_sting.wav
  audio/rank_up.wav
  audio/rank_down.wav
  audio/spindle.wav
  audio/spindle_end.wav
  audio/ring_magnet.wav
  audio/ring_twin.wav
  audio/boss_round.wav
  audio/pause_open.wav
  audio/pause_close.wav
  audio/ring_present.wav
  audio/sleigh.wav
  audio/room_join.wav
  audio/room_leave.wav
  audio/emote.wav
  art/flame.png
  art/icons/classic.png
  art/icons/midnight.png
  art/icons/paper.png
  art/icons/sunset.png
  art/icons/phosphor.png
  art/icons/festive.png
  art/icons/spindle.png
  art/icons/platinum.png
  art/icons/curtain_call.png
  packs/starter.pack
  packs/advent.pack
  packs/finale.pack
  music/title.song
  music/lobby.song
  music/match_a.song
  music/match_b.song
  music/boss.song
  music/tally.song
  music/results.song
  music/practice.song
  music/festive.song
  music/goodbye.song
  music/spindle.song
  whats_new.txt
  archives.txt
  credits.txt
  determinism/battle.replay
  determinism/teams.replay
  determinism/chaos.replay
  determinism/bounty.replay
  determinism/boss.replay
  determinism/gauntlet.replay
  determinism/infinite.replay
  determinism/bossrush.replay
  determinism/golden.txt
  certs/cacert.pem)
spindle_embed_files(
  OUTPUT ${SPINDLE_GENERATED_DIR}/spindle/EmbeddedData.cpp
  BASE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/data
  FILES ${SPINDLE_EMBEDDED_FILES})

# ---------------------------------------------------------------- core (SDL-free)
add_library(spindle_core STATIC
  src/engine/Log.cpp
  src/engine/GameServicesIds.cpp
  src/config/IniDocument.cpp
  src/config/AtomicFile.cpp
  src/config/Settings.cpp
  src/config/Numbers.cpp
  src/assets/Sha256.cpp
  src/assets/EmbeddedAssets.cpp
  src/assets/PngInfo.cpp
  ${SPINDLE_GENERATED_DIR}/spindle/EmbeddedData.cpp
  src/audio/Wav.cpp
  src/audio/Song.cpp
  src/audio/Instrument.cpp
  src/audio/SongPlayer.cpp
  src/audio/MusicSynth.cpp
  src/collision/Collision.cpp
  src/scripting/LuaSandbox.cpp
  src/gameplay/Powerups.cpp
  src/gameplay/Rotor.cpp
  src/gameplay/LevelDef.cpp
  src/gameplay/LevelScript.cpp
  src/gameplay/Playfield.cpp
  src/gameplay/AimGuide.cpp
  src/gameplay/MatchRules.cpp
  src/gameplay/Scoring.cpp
  src/gameplay/StyleMeter.cpp
  src/gameplay/LevelPack.cpp
  src/arcade/LevelEditor.cpp
  src/gameplay/Modes.cpp
  src/gameplay/Match.cpp
  src/gameplay/Turf.cpp
  src/gameplay/BigSpindle.cpp
  src/gameplay/StateHash.cpp
  src/gameplay/CachingLevelProvider.cpp
  src/players/PlayerManager.cpp
  src/bots/BotRuntime.cpp
  src/bots/BotController.cpp
  src/arcade/Credits.cpp
  src/arcade/Bookkeeping.cpp
  src/arcade/HighScores.cpp
  src/arcade/Progress.cpp
  src/arcade/Records.cpp
  src/arcade/Replay.cpp
  src/arcade/DeterminismGate.cpp
  src/arcade/DailyCode.cpp
  src/arcade/InitialsEntry.cpp
  src/arcade/VoteBox.cpp
  src/arcade/ArcadeMachine.cpp
  src/arcade/Practice.cpp
  src/arcade/PauseMenu.cpp
  src/arcade/PracticeMenu.cpp
  src/arcade/Events.cpp
  src/arcade/AdventMenu.cpp
  src/arcade/ExtrasMenu.cpp
  src/arcade/PresetsMenu.cpp
  src/arcade/ChampionshipMenu.cpp
  src/arcade/Boards.cpp
  src/arcade/Archives.cpp
  src/arcade/EndCredits.cpp
  src/arcade/PagesMenu.cpp
  src/arcade/Spectate.cpp
  src/arcade/WatchMenu.cpp
  src/arcade/Backup.cpp
  src/arcade/BackupMerge.cpp
  src/arcade/BackupMenu.cpp
  src/arcade/PackLibrary.cpp
  src/arcade/PackBrowser.cpp
  src/arcade/ShareCode.cpp
  src/arcade/Presets.cpp
  src/arcade/Championship.cpp
  src/arcade/Cabinet.cpp
  src/arcade/CabinetEffects.cpp
  src/arcade/ReplayIntegrity.cpp
  src/input/Keybinds.cpp
  src/input/TouchZones.cpp
  src/render/StrokeFont.cpp
  src/render/Theme.cpp
  src/render/AppIcon.cpp
  src/render/StudioLogo.cpp
  src/menus/AchievementAnim.cpp
  src/render/Layout.cpp
  src/menus/MenuModel.cpp
  src/menus/Diagnostics.cpp)
target_include_directories(spindle_core PUBLIC src ${SPINDLE_GENERATED_DIR})
target_link_libraries(spindle_core PUBLIC spindle_lua)
spindle_set_warnings(spindle_core)

# ---------------------------------------------------------------- online (SDL-free; docs/ONLINE.md)
find_package(Threads REQUIRED)
add_library(spindle_net STATIC
  src/net/Transport.cpp
  src/net/SimNetwork.cpp
  src/net/UdpSocket.cpp
  src/net/Protocol.cpp
  src/net/ReliableChannel.cpp
  src/net/Lobby.cpp
  src/net/RollbackSession.cpp
  src/net/OnlineClient.cpp
  src/net/NetMonitor.cpp
  src/net/WebSocket.cpp
  src/net/RelayAddress.cpp)
target_link_libraries(spindle_net PUBLIC spindle_core Threads::Threads)
if(WIN32)
  target_link_libraries(spindle_net PUBLIC ws2_32)
endif()
spindle_set_warnings(spindle_net)

# A relay over a WebSocket (ws://, or wss:// through Mbed TLS): the transport a Cloudflare relay takes.
add_library(spindle_wss STATIC src/net/WebSocketTransport.cpp src/net/RelayProbe.cpp)
target_link_libraries(spindle_wss PUBLIC spindle_net PRIVATE MbedTLS::mbedtls)
spindle_set_warnings(spindle_wss)

# The relay's room logic, without sockets: the spindle_relay server, the tests and the self-test's
# in-process relay all use it.
add_library(spindle_relay_core STATIC
  server/relay/RelayRooms.cpp
  server/relay/InProcessRelay.cpp)
target_include_directories(spindle_relay_core PUBLIC server)
target_link_libraries(spindle_relay_core PUBLIC spindle_net)
spindle_set_warnings(spindle_relay_core)

# Online play's screens and flow (arcade/OnlinePlay), and its ways to a relay: UDP, a WebSocket, or the
# in-process relay the self-test and the tests play through. Still no SDL.
add_library(spindle_online STATIC
  src/arcade/OnlinePlay.cpp
  src/arcade/OnlineLinks.cpp)
target_link_libraries(spindle_online PUBLIC spindle_relay_core spindle_wss)
spindle_set_warnings(spindle_online)

# ---------------------------------------------------------------- platform shell (SDL)
if(SPINDLE_BUILD_GAME)
add_library(spindle_platform STATIC
  src/engine/Paths.cpp
  src/engine/Boot.cpp
  src/engine/App.cpp
  src/engine/AppPacks.cpp
  src/engine/SelfTest.cpp
  src/assets/Downloader.cpp
  src/assets/ControllerDb.cpp
  src/render/Renderer2D.cpp
  src/render/Textures.cpp
  src/render/DisplaySetup.cpp
  src/input/DeviceRegistry.cpp
  src/input/InputSystem.cpp
  src/audio/AudioSystem.cpp
  src/menus/Screens.cpp
  src/menus/screens/Common.cpp
  src/menus/screens/Field.cpp
  src/menus/screens/Tally.cpp
  src/menus/screens/Initials.cpp
  src/menus/screens/Attract.cpp
  src/menus/screens/AchievementIcons.cpp
  src/menus/screens/Appearance.cpp
  src/menus/screens/Lobby.cpp
  src/menus/screens/Results.cpp
  src/menus/screens/StyleHud.cpp
  src/menus/screens/Pause.cpp
  src/menus/screens/Practice.cpp
  src/menus/screens/Advent.cpp
  src/menus/screens/Extras.cpp
  src/menus/screens/Championship.cpp
  src/menus/screens/Packs.cpp
  src/menus/screens/Pages.cpp
  src/menus/screens/EndCredits.cpp
  src/menus/screens/Turf.cpp
  src/menus/screens/BigSpindle.cpp
  src/menus/screens/NetMonitor.cpp
  src/menus/screens/Spectator.cpp
  src/menus/screens/Online.cpp
  src/menus/ServiceMenu.cpp
  src/menus/ServicePages.cpp
  src/menus/LevelEditorScreen.cpp
  src/engine/Haptics.cpp
  src/engine/Share.cpp
  src/engine/AppIcon.cpp
  src/engine/GameServices.cpp)
target_link_libraries(spindle_platform PUBLIC spindle_core spindle_net spindle_relay_core spindle_online SDL3::SDL3)
if(IOS)
  # iPhone haptics come from UIKit (SDL has none there); Game Center from GameKit (docs/GAME_CENTER.md).
  enable_language(OBJCXX)
  # The room code's share sheet comes from UIKit too (docs/ONLINE.md "Playing online").
  # The app icon that follows the theme is an alternate icon (docs/RULES.md "Themes and needle skins").
  target_sources(spindle_platform PRIVATE src/engine/ios/HapticsIos.mm src/engine/ios/GameCenterIos.mm src/engine/ios/ShareIos.mm
                                          src/engine/ios/AppIconIos.mm)
  set_source_files_properties(src/engine/ios/HapticsIos.mm src/engine/ios/GameCenterIos.mm src/engine/ios/ShareIos.mm
                              src/engine/ios/AppIconIos.mm
                              PROPERTIES COMPILE_OPTIONS "-fobjc-arc;-Wno-pedantic")
  target_link_libraries(spindle_platform PUBLIC "-framework UIKit" "-framework GameKit")
endif()
if(WIN32)
  target_link_libraries(spindle_platform PUBLIC winhttp)
endif()
spindle_set_warnings(spindle_platform)

# ---------------------------------------------------------------- executable
if(ANDROID)
  # SDLActivity runs SDL_main from libmain.so (see android/).
  add_library(main SHARED src/main.cpp)
  target_link_libraries(main PRIVATE spindle_platform)
  spindle_set_warnings(main)
elseif(IOS)
  set(SPINDLE_IOS_ASSETS ${CMAKE_CURRENT_SOURCE_DIR}/ios/Assets.xcassets)
  add_executable(spindle MACOSX_BUNDLE src/main.cpp ${SPINDLE_IOS_ASSETS})
  set_source_files_properties(${SPINDLE_IOS_ASSETS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  target_link_libraries(spindle PRIVATE spindle_platform)
  spindle_set_warnings(spindle)
  set_target_properties(spindle PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/ios/Info.plist.in
    MACOSX_BUNDLE_BUNDLE_NAME spindle
    MACOSX_BUNDLE_GUI_IDENTIFIER ${SPINDLE_BUNDLE_ID}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER ${SPINDLE_BUNDLE_ID}
    XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon
    # Every theme's AppIcon-<theme> set goes in the app as an alternate icon (actool lists them in Info.plist).
    XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_INCLUDE_ALL_APPICON_ASSETS YES
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
    XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET ${CMAKE_OSX_DEPLOYMENT_TARGET}
    XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${SPINDLE_IOS_TEAM_ID}"
    XCODE_ATTRIBUTE_CODE_SIGN_STYLE Automatic)
  if(NOT SPINDLE_IOS_TEAM_ID STREQUAL "")
    # Signed builds carry the Game Center capability; unsigned ones (CI) build without entitlements.
    set_target_properties(spindle PROPERTIES XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS ${CMAKE_CURRENT_SOURCE_DIR}/ios/spindle.entitlements)
  endif()
else()
  add_executable(spindle WIN32 src/main.cpp)
  target_link_libraries(spindle PRIVATE spindle_platform)
  spindle_set_warnings(spindle)
  if(MINGW)
    target_link_options(spindle PRIVATE -static -static-libgcc -static-libstdc++)
  endif()
endif()
endif()

# ---------------------------------------------------------------- tests
if(SPINDLE_BUILD_TESTS)
  enable_testing()
  add_executable(spindle_tests
    tests/TestMain.cpp
    tests/TestSha256.cpp
    tests/TestIni.cpp
    tests/TestSettings.cpp
    tests/TestKeybinds.cpp
    tests/TestCollision.cpp
    tests/TestDetMath.cpp
    tests/TestRotor.cpp
    tests/TestLevels.cpp
    tests/TestPlayfield.cpp
    tests/TestPowerups.cpp
    tests/TestFire.cpp
    tests/TestMobile.cpp
    tests/TestMatchRules.cpp
    tests/TestMatch.cpp
    tests/TestScoring.cpp
    tests/TestStyle.cpp
    tests/TestEffects.cpp
    tests/TestLevelPack.cpp
    tests/TestEditor.cpp
    tests/TestHighScores.cpp
    tests/TestProgress.cpp
    tests/TestRecords.cpp
    tests/TestTheme.cpp
    tests/TestAppIcon.cpp
    tests/TestAchievementAnim.cpp
    tests/TestMusic.cpp
    tests/TestReplay.cpp
    tests/TestDeterminism.cpp
    tests/TestDailyCode.cpp
    tests/TestInitials.cpp
    tests/TestModes.cpp
    tests/TestVote.cpp
    tests/TestPlayerManager.cpp
    tests/TestBots.cpp
    tests/TestCredits.cpp
    tests/TestArcade.cpp
    tests/TestWav.cpp
    tests/TestStrokeFont.cpp
    tests/TestMenuModel.cpp
    tests/TestGameServices.cpp
    tests/TestMatchNet.cpp
    tests/TestNetProtocol.cpp
    tests/TestWebSocket.cpp
    tests/TestRelay.cpp
    tests/TestLobby.cpp
    tests/TestNetMonitor.cpp
    tests/TestRollback.cpp
    tests/TestOnline.cpp
    tests/TestOnlinePlay.cpp
    tests/TestAimGuide.cpp
    tests/TestPractice.cpp
    tests/TestPause.cpp
    tests/TestEvents.cpp
    tests/TestBackup.cpp
    tests/TestShareCode.cpp
    tests/TestPresets.cpp
    tests/TestChampionship.cpp
    tests/TestExtras.cpp
    tests/TestTurf.cpp
    tests/TestBigSpindle.cpp
    tests/TestPresetsMenu.cpp
    tests/TestChampionshipMenu.cpp
    tests/TestPackLibrary.cpp
    tests/TestBackupMerge.cpp
    tests/TestPackBrowser.cpp
    tests/TestBoards.cpp
    tests/TestArchives.cpp
    tests/TestPagesMenu.cpp
    tests/TestCabinet.cpp
    tests/TestDiagnostics.cpp
    tests/TestSpectate.cpp
    tests/TestStudioLogo.cpp
    tests/TestEndCredits.cpp)
  target_link_libraries(spindle_tests PRIVATE spindle_core spindle_net spindle_relay_core spindle_wss spindle_online)
  spindle_set_warnings(spindle_tests)
  if(MINGW)
    target_link_options(spindle_tests PRIVATE -static -static-libgcc -static-libstdc++)
  endif()
  add_test(NAME spindle_tests COMMAND spindle_tests)

  # Renders WAV previews of every song (docs/MUSIC.md).
  add_executable(spindle_music_preview tools/music_preview.cpp)
  target_link_libraries(spindle_music_preview PRIVATE spindle_core)
  spindle_set_warnings(spindle_music_preview)
  if(MINGW)
    target_link_options(spindle_music_preview PRIVATE -static -static-libgcc -static-libstdc++)
  endif()
endif()

if(SPINDLE_BUILD_FUZZERS)
  add_subdirectory(fuzz)
endif()

# ---------------------------------------------------------------- relay server (docs/ONLINE.md)
if(SPINDLE_BUILD_RELAY)
  add_executable(spindle_relay server/relay/main.cpp)
  target_link_libraries(spindle_relay PRIVATE spindle_relay_core)
  spindle_set_warnings(spindle_relay)
  # Real sockets end to end: players in one process play a match through a running relay.
  add_executable(spindle_net_e2e server/relay/NetE2e.cpp)
  target_link_libraries(spindle_net_e2e PRIVATE spindle_relay_core spindle_wss)
  spindle_set_warnings(spindle_net_e2e)
  if(WIN32)
    target_link_libraries(spindle_relay PRIVATE bcrypt) # BCryptGenRandom for room codes and tokens
  endif()
  if(MINGW)
    # One .exe with no DLLs beside it (MSVC builds use the static runtime already).
    target_link_options(spindle_relay PRIVATE -static -static-libgcc -static-libstdc++)
    target_link_options(spindle_net_e2e PRIVATE -static -static-libgcc -static-libstdc++)
  endif()
endif()
