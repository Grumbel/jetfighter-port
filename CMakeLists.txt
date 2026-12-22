# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
project(jetfighter_port VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(JF2_WITH_SDL "Build the SDL3 window, sound and input" ON)
include(CTest)
include(GNUInstallDirs)
find_package(PkgConfig REQUIRED)
pkg_check_modules(UNICORN REQUIRED IMPORTED_TARGET unicorn)

add_library(nuked_opl3 STATIC third_party/nuked-opl3/opl3.c)
target_include_directories(nuked_opl3 SYSTEM PUBLIC third_party/nuked-opl3)

add_library(jf2_machine STATIC
  src/bios.cpp src/dos.cpp src/drive.cpp src/gamepad.cpp src/keyboard.cpp src/machine.cpp
  src/opl.cpp src/pit.cpp src/png.cpp src/vga.cpp)
target_include_directories(jf2_machine PUBLIC src)
target_include_directories(jf2_machine SYSTEM PRIVATE third_party/font8x8)
target_compile_options(jf2_machine PRIVATE -Wall -Wextra)
target_link_libraries(jf2_machine PUBLIC PkgConfig::UNICORN PRIVATE nuked_opl3)

add_executable(jetfighter-port src/main.cpp)
target_compile_options(jetfighter-port PRIVATE -Wall -Wextra)
target_link_libraries(jetfighter-port PRIVATE jf2_machine)
if(JF2_WITH_SDL)
  find_package(SDL3 REQUIRED CONFIG)
  target_sources(jetfighter-port PRIVATE src/sdl_host.cpp)
  target_compile_definitions(jetfighter-port PRIVATE JF2_SDL)
  target_link_libraries(jetfighter-port PRIVATE SDL3::SDL3)
endif()
install(TARGETS jetfighter-port RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

if(BUILD_TESTING AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/machine_tests.cpp)
  add_executable(machine-tests tests/machine_tests.cpp)
  target_compile_options(machine-tests PRIVATE -Wall -Wextra)
  target_link_libraries(machine-tests PRIVATE jf2_machine)
  add_test(NAME machine COMMAND machine-tests)
endif()
