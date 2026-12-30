# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
if(NOT DEFINED PROJECT_VERSION_FULL)
  file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" PROJECT_VERSION_FULL LIMIT_COUNT 1)
endif()
# project() only accepts numeric versions
string(REGEX MATCH "^[0-9]+(\\.[0-9]+)*" _version_numeric "${PROJECT_VERSION_FULL}")
project(jetfighter123 VERSION ${_version_numeric} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(JF2_WITH_SDL "Build the SDL3 window, sound and input" ON)
if(EMSCRIPTEN)
  set(_web ON)
else()
  set(_web OFF)
endif()
option(JF2_GLES "Draw with OpenGL ES unless told otherwise" ${_web})
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "aarch64")
  set(_jit ON)
else()
  set(_jit OFF)
endif()
option(JF2_JIT "Translate the games to the code of 64-bit ARM" ${_jit})
if(EMSCRIPTEN)
  # Errors that the guest gets are C++ exceptions.
  add_compile_options(-fwasm-exceptions)
  add_link_options(-fwasm-exceptions)
endif()
if(WIN32)
  add_compile_definitions(_WIN32_WINNT=0x0A00 __USE_MINGW_ANSI_STDIO=1 _FILE_OFFSET_BITS=64)
  add_link_options(-static-libgcc -static-libstdc++)
endif()
include(CTest)
include(GNUInstallDirs)

# For savestates. Cross builds without packages pass the directory and the library (nix/).
if(NOT ZLIB_LIBRARIES)
  find_package(ZLIB REQUIRED)
  set(ZLIB_LIBRARIES ZLIB::ZLIB)
endif()

add_library(nuked_opl3 STATIC third_party/nuked-opl3/opl3.c)
target_include_directories(nuked_opl3 SYSTEM PUBLIC third_party/nuked-opl3)

# Compilers may not fuse the FPU's operations, so that it calculates the same everywhere.
add_library(jf2_cpu STATIC src/cpu.c src/jit.c)
if(JF2_JIT)
  target_compile_definitions(jf2_cpu PUBLIC JF2_JIT)
endif()
set_target_properties(jf2_cpu PROPERTIES C_STANDARD 17 C_EXTENSIONS ON)
target_compile_options(jf2_cpu PRIVATE -Wall -Wextra -ffp-contract=off)
target_link_libraries(jf2_cpu PRIVATE m)
target_include_directories(jf2_cpu PUBLIC src)

add_library(jf2_machine STATIC
  src/bios.cpp src/dos.cpp src/dpmi.cpp src/drive.cpp src/flight_setup.cpp src/game_search.cpp
  src/controls.cpp src/gamepad.cpp
  src/jetfighter1.cpp src/jetfighter3.cpp src/keyboard.cpp src/machine.cpp
  src/opl.cpp src/pit.cpp src/platform.cpp src/png.cpp src/prefetch.cpp src/savestate.cpp src/settings.cpp src/simulator.cpp
  src/soundblaster.cpp src/vga.cpp)
target_include_directories(jf2_machine PUBLIC src)
target_include_directories(jf2_machine SYSTEM PRIVATE third_party/font8x8 ${ZLIB_INCLUDE_DIRS})
target_compile_options(jf2_machine PRIVATE -Wall -Wextra)
target_link_libraries(jf2_machine PUBLIC jf2_cpu PRIVATE nuked_opl3 ${ZLIB_LIBRARIES})

# The 3D models, read by native code. Rendering needs no GL at build time.
add_library(jf2_models STATIC src/model_data.cpp src/model_draw.cpp src/scene_capture.cpp
  src/world_state.cpp src/building_shapes.cpp src/third_data.cpp src/third_paint.cpp
  src/third_scene.cpp src/third_motion.cpp)
target_compile_options(jf2_models PRIVATE -Wall -Wextra)
target_link_libraries(jf2_models PUBLIC jf2_machine)

add_executable(jetfighter123 src/main.cpp src/headset_wear.cpp)
target_compile_definitions(jetfighter123 PRIVATE JF2_VERSION="${PROJECT_VERSION_FULL}")
target_compile_options(jetfighter123 PRIVATE -Wall -Wextra)
target_link_libraries(jetfighter123 PRIVATE jf2_models)
if(JF2_WITH_SDL)
  # Cross builds without packages pass the directory and the library (nix/).
  if(NOT SDL3_LIBRARIES)
    find_package(SDL3 REQUIRED CONFIG)
    set(SDL3_LIBRARIES SDL3::SDL3)
  endif()
  find_package(Threads REQUIRED)
  target_sources(jetfighter123 PRIVATE src/chooser.cpp src/game_data.c src/cockpit.cpp src/cockpit_view.cpp src/gl_presenter.cpp src/gl_view.cpp
    src/menu.cpp src/menu_canvas.cpp src/menu_help.cpp src/sdl_host.cpp src/startup_report.c src/textured_view.cpp src/vr_headset.cpp)
  target_compile_definitions(jetfighter123 PRIVATE JF2_SDL)
  if(JF2_GLES)
    target_compile_definitions(jetfighter123 PRIVATE JF2_GLES)
  endif()
  target_include_directories(jetfighter123 PRIVATE ${SDL3_INCLUDE_DIRS})
  target_link_libraries(jetfighter123 PRIVATE ${SDL3_LIBRARIES} Threads::Threads)
  # OpenXR's structures begin with their type and are zero after that.
  set_source_files_properties(src/vr_headset.cpp PROPERTIES
    COMPILE_OPTIONS -Wno-missing-field-initializers)
  # Headsets (--vr), where the OpenXR loader is installed. Without it there is
  # only the simulated one.
  set(JF2_WITH_OPENXR_DEFAULT OFF)
  if(CMAKE_SYSTEM_NAME MATCHES "Linux|Windows")
    find_package(OpenXR CONFIG QUIET)
    if(OpenXR_FOUND)
      set(JF2_WITH_OPENXR_DEFAULT ON)
    endif()
  endif()
  option(JF2_WITH_OPENXR "Build --vr with OpenXR" ${JF2_WITH_OPENXR_DEFAULT})
  if(JF2_WITH_OPENXR)
    find_package(OpenXR CONFIG REQUIRED)
    target_compile_definitions(jetfighter123 PRIVATE JF2_OPENXR)
    target_link_libraries(jetfighter123 PRIVATE OpenXR::openxr_loader ${CMAKE_DL_LIBS})
    # Whether a headset is worn, where SteamVR's OpenXR does not tell.
    find_path(OPENVR_INCLUDE_DIR NAMES openvr/openvr.h)
    find_library(OPENVR_LIBRARY NAMES openvr_api)
    if(OPENVR_INCLUDE_DIR AND OPENVR_LIBRARY)
      target_include_directories(jetfighter123 SYSTEM PRIVATE ${OPENVR_INCLUDE_DIR})
      target_compile_definitions(jetfighter123 PRIVATE JF2_OPENVR)
      target_link_libraries(jetfighter123 PRIVATE ${OPENVR_LIBRARY})
    endif()
    message(STATUS "OpenVR proximity: ${OPENVR_LIBRARY}")
  endif()
  message(STATUS "OpenXR (--vr): ${JF2_WITH_OPENXR}")
endif()
if(WIN32)
  enable_language(RC)
  configure_file(mk/windows/jetfighter123.rc.in jetfighter123.rc @ONLY)
  target_sources(jetfighter123 PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/jetfighter123.rc)
  # Messages have to be readable in a terminal.
  target_link_options(jetfighter123 PRIVATE -mconsole)
endif()
if(EMSCRIPTEN)
  set_target_properties(jetfighter123 PROPERTIES SUFFIX ".html"
    LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/mk/wasm/shell.html)
  target_link_options(jetfighter123 PRIVATE
    --shell-file ${CMAKE_CURRENT_SOURCE_DIR}/mk/wasm/shell.html
    -sINITIAL_MEMORY=268435456
    -sALLOW_MEMORY_GROWTH=1
    # A resizable buffer, which TextDecoder rejects, is the default.
    -sGROWABLE_ARRAYBUFFERS=0
    -sFORCE_FILESYSTEM=1
    -lidbfs.js
    -sMIN_WEBGL_VERSION=2
    -sMAX_WEBGL_VERSION=2
    -sSTACK_SIZE=1048576
    -sINVOKE_RUN=0
    "-sEXPORTED_RUNTIME_METHODS=FS,ENV,callMain,addRunDependency,removeRunDependency"
    -sENVIRONMENT=web)
  set(_page ${CMAKE_CURRENT_BINARY_DIR}/jetfighter123)
  install(FILES ${_page}.js ${_page}.wasm DESTINATION .)
  install(FILES ${_page}.html DESTINATION . RENAME index.html)
else()
  install(TARGETS jetfighter123 RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(JF2_WITH_SDL AND NOT JF2_GLES)
  add_executable(jetfighter-viewer src/viewer.cpp src/third_viewer.cpp src/gl_view.cpp
    src/textured_view.cpp)
  target_compile_options(jetfighter-viewer PRIVATE -Wall -Wextra)
  target_link_libraries(jetfighter-viewer PRIVATE jf2_models ${SDL3_LIBRARIES})
  install(TARGETS jetfighter-viewer RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(BUILD_TESTING AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/machine_tests.cpp)
  add_executable(machine-tests tests/machine_tests.cpp)
  target_compile_options(machine-tests PRIVATE -Wall -Wextra)
  target_link_libraries(machine-tests PRIVATE jf2_machine)
  add_test(NAME machine COMMAND machine-tests)

  add_executable(model-tests tests/model_tests.cpp)
  target_compile_options(model-tests PRIVATE -Wall -Wextra)
  target_link_libraries(model-tests PRIVATE jf2_models)
  add_test(NAME models COMMAND model-tests)
  add_executable(third-tests tests/third_tests.cpp)
  target_compile_options(third-tests PRIVATE -Wall -Wextra)
  target_link_libraries(third-tests PRIVATE jf2_models)
  add_test(NAME third COMMAND third-tests)
  add_executable(motion-tests tests/motion_tests.cpp)
  target_compile_options(motion-tests PRIVATE -Wall -Wextra)
  target_link_libraries(motion-tests PRIVATE jf2_models)
  add_test(NAME motion COMMAND motion-tests)
  add_executable(pilot-tests tests/pilot_tests.cpp)
  target_compile_options(pilot-tests PRIVATE -Wall -Wextra)
  target_link_libraries(pilot-tests PRIVATE jf2_models)
  add_test(NAME pilot COMMAND pilot-tests)
  add_executable(vr-tests tests/vr_tests.cpp src/cockpit.cpp src/gl_view.cpp)
  target_compile_options(vr-tests PRIVATE -Wall -Wextra)
  target_link_libraries(vr-tests PRIVATE jf2_models)
  add_test(NAME vr COMMAND vr-tests)
  add_executable(scene-tests tests/scene_tests.cpp)
  target_compile_options(scene-tests PRIVATE -Wall -Wextra)
  target_link_libraries(scene-tests PRIVATE jf2_models)
  # Needs the game, which is not part of the repository.
  set(JF2_GAME_DIR "" CACHE PATH "Unpacked v1.05wp, to compare models with the original code")
  set(JF3_GAME_DIR "" CACHE PATH "The unpacked CD of JetFighter III, to decode all of it")
  if(JF3_GAME_DIR AND TARGET jetfighter-viewer)
    add_test(NAME third-files COMMAND jetfighter-viewer --check ${JF3_GAME_DIR})
  endif()
  if(JF3_GAME_DIR)
    # From the first start through roster and ship into a free flight.
    set(state ${CMAKE_CURRENT_BINARY_DIR}/third-flight)
    add_test(NAME third-flight-clean COMMAND ${CMAKE_COMMAND} -E rm -rf ${state})
    add_test(NAME third-flight COMMAND jetfighter123 --headless --run-ms 28000
      --state-dir ${state} --scene-stats --key 1500:Escape --key 4000:Escape --key 6500:Escape
      --click 9000:53,123 --key 11000:Escape --key 13000:Escape --click 18000:215,98
      --click 20000:215,95 --click 23000:70,322 ${JF3_GAME_DIR})
    set_tests_properties(third-flight-clean PROPERTIES FIXTURES_SETUP third-state)
    set_tests_properties(third-flight PROPERTIES FIXTURES_REQUIRED third-state
      PASS_REGULAR_EXPRESSION "[0-9][0-9][0-9][0-9] triangles" FAIL_REGULAR_EXPRESSION "problem:")
  endif()
  set(FB_GAME_DIR "" CACHE PATH "The unpacked CDs of JetFighter: Full Burn, to decode the first")
  if(FB_GAME_DIR AND TARGET jetfighter-viewer)
    add_test(NAME full-burn-files COMMAND jetfighter-viewer --check ${FB_GAME_DIR})
  endif()
  if(FB_GAME_DIR)
    # The first training mission of both sides. The second one needs another CD.
    foreach(side us russian)
      set(state ${CMAKE_CURRENT_BINARY_DIR}/full-burn-${side})
      set(choice "")
      if(side STREQUAL russian)
        set(choice --click 2700:84,150)
      endif()
      add_test(NAME full-burn-${side}-clean COMMAND ${CMAKE_COMMAND} -E rm -rf ${state})
      add_test(NAME full-burn-${side} COMMAND jetfighter123 --headless --run-ms 16000
        --state-dir ${state} --scene-stats --click 1500:440,444 ${choice} --click 3500:110,425
        --click 7000:516,403 --click 8500:417,447 ${FB_GAME_DIR})
      set_tests_properties(full-burn-${side}-clean PROPERTIES FIXTURES_SETUP full-burn-${side})
      set_tests_properties(full-burn-${side} PROPERTIES FIXTURES_REQUIRED full-burn-${side}
        PASS_REGULAR_EXPRESSION "[0-9][0-9][0-9][0-9] triangles" FAIL_REGULAR_EXPRESSION "problem:")
    endforeach()
  endif()
  set(JF1_GAME_DIR "" CACHE PATH "JetFighter I, to compare its scenes with the original code")
  if(JF1_GAME_DIR)
    foreach(flight approach carrier city zoom weapons map)
      add_test(NAME first-${flight} COMMAND scene-tests ${JF1_GAME_DIR} first-${flight})
    endforeach()
  endif()
  if(JF2_GAME_DIR)
    foreach(part RANGE 1 4)
      add_test(NAME models-original-${part} COMMAND model-tests ${JF2_GAME_DIR} ${part}/4)
    endforeach()
    foreach(flight ahead city zoom outside map low night dusk)
      add_test(NAME scene-${flight} COMMAND scene-tests ${JF2_GAME_DIR} ${flight})
    endforeach()
  endif()
endif()
