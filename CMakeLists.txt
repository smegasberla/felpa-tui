# felpa - CMake build. Works for Linux, macOS, BSDs, Windows (MSVC/MinGW),
# Android (NDK toolchain file) and iOS (-DCMAKE_SYSTEM_NAME=iOS).
cmake_minimum_required(VERSION 3.13)
project(felpa VERSION 1.1.0 LANGUAGES C)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
option(FELPA_BUILD_EXAMPLES "Build the showcase demo" ON)
option(FELPA_BUILD_TESTS "Build the test suite" ON)
option(FELPA_SANITIZE "Enable AddressSanitizer/UBSan" OFF)

if(WIN32)
  set(FP_PLATFORM_SRC src/platform/win32.c)
else()
  set(FP_PLATFORM_SRC src/platform/posix.c)
endif()

file(GLOB FP_CORE_SRC CONFIGURE_DEPENDS src/core/*.c)
add_library(felpa STATIC ${FP_CORE_SRC} ${FP_PLATFORM_SRC})
target_include_directories(felpa PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_include_directories(felpa PRIVATE src)
if(MSVC)
  target_compile_options(felpa PRIVATE /W4)
else()
  target_compile_options(felpa PRIVATE -Wall -Wextra -Wpedantic)
  if(NOT WIN32)
    target_link_libraries(felpa PUBLIC m)
    find_package(Threads REQUIRED)
    target_link_libraries(felpa PUBLIC Threads::Threads)
  endif()
endif()
if(FELPA_SANITIZE AND NOT MSVC)
  target_compile_options(felpa PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(felpa PUBLIC -fsanitize=address,undefined)
endif()

if(FELPA_BUILD_EXAMPLES)
  add_executable(demo examples/demo.c)
  target_link_libraries(demo PRIVATE felpa)
  add_executable(opencode examples/opencode.c)
  target_link_libraries(opencode PRIVATE felpa)
  add_executable(felpa_editor examples/felpa.c)
  set_target_properties(felpa_editor PROPERTIES OUTPUT_NAME felpa)
  target_link_libraries(felpa_editor PRIVATE felpa)
endif()

# ---- installation and package config ----------------------------------------
install(TARGETS felpa EXPORT felpaTargets
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY include/felpa DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT felpaTargets NAMESPACE felpa:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/felpa)
configure_package_config_file(packaging/felpaConfig.cmake.in
  ${CMAKE_CURRENT_BINARY_DIR}/felpaConfig.cmake
  INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/felpa)
write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/felpaConfigVersion.cmake
  COMPATIBILITY SameMajorVersion)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/felpaConfig.cmake
  ${CMAKE_CURRENT_BINARY_DIR}/felpaConfigVersion.cmake
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/felpa)
set(FELPA_PC_LIBS "-lm -lpthread")
if(WIN32)
  set(FELPA_PC_LIBS "")
endif()
set(PREFIX "${CMAKE_INSTALL_PREFIX}")
set(LIBS "${FELPA_PC_LIBS}")
configure_file(packaging/felpa.pc.in ${CMAKE_CURRENT_BINARY_DIR}/felpa.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/felpa.pc DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)

if(FELPA_BUILD_TESTS)
  enable_testing()
  add_executable(test_felpa tests/test_felpa.c)
  target_link_libraries(test_felpa PRIVATE felpa)
  add_test(NAME unit COMMAND test_felpa)
  add_executable(test_ext tests/test_ext.c)
  target_link_libraries(test_ext PRIVATE felpa)
  add_test(NAME ext COMMAND test_ext)
  add_executable(test_snapshot tests/test_snapshot.c)
  target_link_libraries(test_snapshot PRIVATE felpa)
  target_compile_definitions(test_snapshot PRIVATE FELPA_SRC_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME snapshot COMMAND test_snapshot)
  if(NOT WIN32)
    # iOS backend, exercised on any POSIX host with a simulated host surface.
    add_executable(test_ios tests/test_ios.c ${FP_CORE_SRC} src/platform/ios.c)
    target_include_directories(test_ios PRIVATE include src)
    target_link_libraries(test_ios PRIVATE m Threads::Threads)
    add_test(NAME ios COMMAND test_ios)
  endif()
endif()
