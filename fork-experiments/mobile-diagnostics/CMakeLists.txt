cmake_minimum_required(VERSION 3.16)
project(SDLDisplayProbe LANGUAGES C CXX)

if(ANDROID OR IOS OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
    message(FATAL_ERROR "This standalone target is desktop-only; mobile packaging is not implemented yet.")
endif()

option(PROBE_USE_SYSTEM_SDL "Use an installed SDL3 package rather than the fork" OFF)
if(PROBE_USE_SYSTEM_SDL)
    find_package(SDL3 CONFIG REQUIRED)
else()
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../.." "${CMAKE_CURRENT_BINARY_DIR}/sdl" EXCLUDE_FROM_ALL)
endif()

add_executable(sdl_display_probe display_probe.c)
target_link_libraries(sdl_display_probe PRIVATE SDL3::SDL3)
target_compile_features(sdl_display_probe PRIVATE c_std_99)
