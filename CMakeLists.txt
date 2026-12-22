cmake_minimum_required(VERSION 3.20)
project(ApartmentPunchOut LANGUAGES C CXX)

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
)
target_include_directories(apo_core PUBLIC src)
if(MSVC)
  target_compile_options(apo_core PRIVATE /W4)
else()
  target_compile_options(apo_core PRIVATE -Wall -Wextra -O2)
endif()

add_executable(apo_headless src/headless/main.cpp)
target_link_libraries(apo_headless PRIVATE apo_core)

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
  src/app/turns.cpp src/app/launcher.cpp)
  target_include_directories(apartment_punch_out PRIVATE src)
  if(WIN32)
    target_sources(apartment_punch_out PRIVATE assets/app.rc)  # exe icon
  endif()
  target_link_libraries(apartment_punch_out PRIVATE apo_core SDL3::SDL3)
endif()

add_executable(apo_state_test tests/state_test.cpp)
target_link_libraries(apo_state_test PRIVATE apo_core)

add_executable(apo_turns_test tests/turns_test.cpp src/app/turns.cpp)
target_include_directories(apo_turns_test PRIVATE src)
