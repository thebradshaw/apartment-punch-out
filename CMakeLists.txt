cmake_minimum_required(VERSION 3.20)
project(ApartmentPunchOut VERSION 1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(APO_BUILD_APP "Build the SDL3 desktop app" ON)

add_library(apo_core STATIC
  src/core/sha1.cpp
  src/core/cart.cpp
  src/core/mapper.cpp
  src/core/cpu6502.cpp
  src/core/ppu.cpp
  src/core/apu.cpp
  src/core/nes.cpp
  src/core/native.cpp
)
target_include_directories(apo_core PUBLIC src)
if(MSVC)
  target_compile_options(apo_core PRIVATE /W4)
else()
  target_compile_options(apo_core PRIVATE -Wall -Wextra -O2)
endif()

target_link_libraries(apo_core PUBLIC ${CMAKE_DL_LIBS})

add_executable(apo_headless src/headless/main.cpp)
target_link_libraries(apo_headless PRIVATE apo_core)

# Online play: WebSocket client, room protocol and a local relay for tests.
find_package(Threads REQUIRED)
add_library(apo_netplay STATIC
  netplay/src/connection.cpp netplay/src/protocol.cpp netplay/src/relay_server.cpp netplay/src/ws_util.cpp)
target_include_directories(apo_netplay PUBLIC netplay/include)
target_link_libraries(apo_netplay PUBLIC Threads::Threads)
if(WIN32)
  target_link_libraries(apo_netplay PUBLIC ws2_32 winhttp iphlpapi)
else()
  # Static mbed TLS for wss://, so the Steam Deck needs nothing installed.
  find_library(MBEDTLS_LIB NAMES libmbedtls.a)
  find_library(MBEDX509_LIB NAMES libmbedx509.a)
  find_library(MBEDCRYPTO_LIB NAMES libmbedcrypto.a)
  if(MBEDTLS_LIB AND MBEDX509_LIB AND MBEDCRYPTO_LIB)
    target_link_libraries(apo_netplay PRIVATE ${MBEDTLS_LIB} ${MBEDX509_LIB} ${MBEDCRYPTO_LIB})
    target_compile_definitions(apo_netplay PRIVATE NETPLAY_HAVE_MBEDTLS=1)
  else()
    message(WARNING "mbed TLS not found (libmbedtls-dev): online play won't work in this build")
  endif()
endif()
add_library(apo_online STATIC src/app/online.cpp src/app/turns.cpp src/app/career.cpp)
target_link_libraries(apo_online PUBLIC apo_core apo_netplay)

if(APO_BUILD_APP)
  find_package(SDL3 CONFIG QUIET)
  if(NOT SDL3_FOUND)
    include(FetchContent)
    FetchContent_Declare(SDL3
      GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
      GIT_TAG release-3.4.22
      GIT_SHALLOW TRUE)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(SDL3)
  endif()
  add_executable(apartment_punch_out WIN32
    src/app/main.cpp src/app/settings.cpp src/app/video.cpp src/app/widescreen.cpp
  src/app/ring.cpp
  src/app/launcher.cpp src/app/player_setup.cpp
  src/app/scene3d.cpp src/app/voxel.cpp
  src/app/look.cpp src/app/models.cpp src/app/pads.cpp)
  target_include_directories(apartment_punch_out PRIVATE src)
  target_compile_definitions(apartment_punch_out PRIVATE APO_VERSION="${PROJECT_VERSION}")
  if(WIN32)
    target_sources(apartment_punch_out PRIVATE assets/app.rc)  # exe icon
  endif()
  target_link_libraries(apartment_punch_out PRIVATE apo_online SDL3::SDL3)
endif()

# Saving and continuing a career. Needs a ROM.
add_executable(apo_career_test tests/career_test.cpp)
target_link_libraries(apo_career_test PRIVATE apo_online)

add_executable(apo_state_test tests/state_test.cpp)
target_link_libraries(apo_state_test PRIVATE apo_core)

add_executable(apo_turns_test tests/turns_test.cpp src/app/turns.cpp)
target_include_directories(apo_turns_test PRIVATE src)

# Native code: translates your own ROMs to C and builds one module per ROM.
#   cmake -S . -B build -DAPO_NATIVE_ROMS="path/one.nes;path/two.nes"
# Put the modules next to the program. The generated files stay in the build
# folder; they contain game code, so never commit or share them.
add_executable(apo_recomp tools/recomp/main.cpp)
target_link_libraries(apo_recomp PRIVATE apo_core)
add_executable(apo_native_test tests/native_test.cpp)
target_link_libraries(apo_native_test PRIVATE apo_core)

set(APO_NATIVE_ROMS "" CACHE STRING "Your ROM files to build native modules for")
set(n 0)
foreach(rom IN LISTS APO_NATIVE_ROMS)
  math(EXPR n "${n} + 1")
  set(c "${CMAKE_BINARY_DIR}/generated/native${n}.c")
  add_custom_command(OUTPUT "${c}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/generated"
    COMMAND apo_recomp "${rom}" "${c}" --config "${CMAKE_SOURCE_DIR}/config" --name "${c}.name"
    DEPENDS apo_recomp "${rom}" VERBATIM)
  add_library(apo_native${n} MODULE "${c}")
  target_include_directories(apo_native${n} PRIVATE src)
  set_target_properties(apo_native${n} PROPERTIES PREFIX "")
  # The file name depends on which game the ROM is.
  add_custom_command(TARGET apo_native${n} POST_BUILD
    COMMAND ${CMAKE_COMMAND} "-DNAME_FILE=${c}.name" "-DMODULE=$<TARGET_FILE:apo_native${n}>"
      "-DOUT=$<TARGET_FILE_DIR:apo_recomp>" -P "${CMAKE_SOURCE_DIR}/tools/recomp/install.cmake" VERBATIM)
endforeach()

# Checks the recompiler on a home-made cartridge (no game data needed).
option(APO_RECOMP_TEST "Build the recompiler self-test" OFF)
if(APO_RECOMP_TEST)
  add_executable(apo_make_test_rom tests/make_test_rom.cpp)
  set(t "${CMAKE_BINARY_DIR}/generated")
  add_custom_command(OUTPUT "${t}/selftest.c" "${t}/selftest.rom"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${t}"
    COMMAND apo_make_test_rom "${t}/selftest.rom"
    COMMAND apo_recomp "${t}/selftest.rom" "${t}/selftest.c"
    DEPENDS apo_recomp apo_make_test_rom VERBATIM)
  add_library(apo_selftest MODULE "${t}/selftest.c")
  target_include_directories(apo_selftest PRIVATE src)
  set_target_properties(apo_selftest PROPERTIES PREFIX "")
  enable_testing()
  add_test(NAME recompiler COMMAND apo_native_test "${t}/selftest.rom" $<TARGET_FILE:apo_selftest> 600)
endif()

# Two copies of the game and a relay in one process. Needs a ROM.
add_executable(apo_online_test tests/online_test.cpp)
target_link_libraries(apo_online_test PRIVATE apo_online)
