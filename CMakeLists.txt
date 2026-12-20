cmake_minimum_required(VERSION 3.24)
project(STMB VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal binary")
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ---------------------------------------------------------------------------
# ST Shell: use a sibling checkout (../st-shell) when present, otherwise fetch
# it. Override with -DST_SHELL_DIR=/path/to/st-shell.
# ST MB is drawn in the shell's silk style, which is not on its main branch yet:
# change the tag below to main once claude/silk-redesign is merged there.
# ---------------------------------------------------------------------------
set(ST_SHELL_DIR "" CACHE PATH "Path to a local st-shell checkout")
set(ST_SHELL_TAG "claude/silk-redesign" CACHE STRING "st-shell git ref to fetch")

if(ST_SHELL_DIR STREQUAL "" AND EXISTS "${CMAKE_CURRENT_LIST_DIR}/../st-shell/CMakeLists.txt")
    set(ST_SHELL_DIR "${CMAKE_CURRENT_LIST_DIR}/../st-shell")
endif()

if(NOT ST_SHELL_DIR STREQUAL "" AND NOT EXISTS "${ST_SHELL_DIR}/modules/st_shell/ui/FrostPane.h")
    message(FATAL_ERROR "The st-shell at ${ST_SHELL_DIR} has no silk style. ST MB needs st-shell's branch "
                        "claude/silk-redesign (until it is merged): check it out there, or pass -DST_SHELL_DIR=<a checkout of it>.")
endif()

if(NOT ST_SHELL_DIR STREQUAL "")
    message(STATUS "Using local st-shell at ${ST_SHELL_DIR}")
    add_subdirectory("${ST_SHELL_DIR}" "${CMAKE_BINARY_DIR}/_deps/st-shell-build")
else()
    include(FetchContent)
    FetchContent_Declare(st_shell
        GIT_REPOSITORY https://github.com/davidstokarski/st-shell.git
        GIT_TAG        ${ST_SHELL_TAG}
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(st_shell)
endif()

file(GLOB_RECURSE STMB_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/Source/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Source/*.h")

st_add_plugin(STMB
    PRODUCT_NAME    "ST MB"
    PLUGIN_CODE     Stmb
    VERSION         ${PROJECT_VERSION}
    BUNDLE_SUFFIX   stmb
    VST3_CATEGORIES Fx Dynamics
    SOURCES         ${STMB_SOURCES})

target_include_directories(STMB PRIVATE "${CMAKE_CURRENT_LIST_DIR}/Source")

option(STMB_BUILD_TESTS "Build the whole-plugin test tool" OFF)
if(STMB_BUILD_TESTS)
    add_subdirectory(tests)
endif()
