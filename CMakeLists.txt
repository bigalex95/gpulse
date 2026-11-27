cmake_minimum_required(VERSION 3.24)

project(gpulse VERSION 0.1.0 LANGUAGES CXX)

set(APP_NAME gpulse CACHE STRING "Application name (binary name and displayed name)")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static MSVC runtime for every target, including fetched dependencies.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# ---------------------------------------------------------------------------
# Dependencies
# ---------------------------------------------------------------------------
include(FetchContent)

set(FTXUI_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(FTXUI_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(FTXUI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(FTXUI_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)

FetchContent_Declare(ftxui
    GIT_REPOSITORY https://github.com/ArthurSonzogni/FTXUI.git
    GIT_TAG v7.0.3
    GIT_SHALLOW TRUE)

set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)

FetchContent_Declare(doctest
    GIT_REPOSITORY https://github.com/doctest/doctest.git
    GIT_TAG v2.5.3
    GIT_SHALLOW TRUE)

FetchContent_MakeAvailable(ftxui doctest)

# ---------------------------------------------------------------------------
# Common compile options (our targets only)
# ---------------------------------------------------------------------------
add_library(gpulse_options INTERFACE)
if(MSVC)
    target_compile_options(gpulse_options INTERFACE /W4 /utf-8 /permissive-)
    target_compile_definitions(gpulse_options INTERFACE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
else()
    target_compile_options(gpulse_options INTERFACE -Wall -Wextra -Wpedantic)
endif()

# ---------------------------------------------------------------------------
# Generated header
# ---------------------------------------------------------------------------
set(GPULSE_GENERATED_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated)
configure_file(src/core/app_info.hpp.in ${GPULSE_GENERATED_DIR}/app_info.hpp @ONLY)

# ---------------------------------------------------------------------------
# gpulse_core: every source under src/ except main.cpp
# ---------------------------------------------------------------------------
file(GLOB_RECURSE GPULSE_CORE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)
list(REMOVE_ITEM GPULSE_CORE_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)
if(NOT WIN32)
    # Windows-only collectors/platform code (files are also #ifdef _WIN32 guarded).
    list(FILTER GPULSE_CORE_SOURCES EXCLUDE REGEX "/src/(collect|platform)/win/|_win\\.cpp$")
endif()

add_library(gpulse_core STATIC ${GPULSE_CORE_SOURCES})
target_include_directories(gpulse_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${GPULSE_GENERATED_DIR})
target_link_libraries(gpulse_core
    PUBLIC ftxui::screen ftxui::dom ftxui::component
    PRIVATE gpulse_options)
if(WIN32)
    target_link_libraries(gpulse_core PUBLIC pdh iphlpapi psapi advapi32 dxgi)
else()
    target_link_libraries(gpulse_core PUBLIC ${CMAKE_DL_LIBS})  # NVML via dlopen
endif()

# ---------------------------------------------------------------------------
# gpulse executable
# ---------------------------------------------------------------------------
add_executable(gpulse src/main.cpp)
target_link_libraries(gpulse PRIVATE gpulse_core gpulse_options)
set_target_properties(gpulse PROPERTIES OUTPUT_NAME ${APP_NAME})

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
