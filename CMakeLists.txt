# CMakeLists.txt -- foo_input_gzwav (gzip WAV decoder for foobar2000)
#
# Builds the component DLL by compiling our sources together with the minimal
# set of foobar2000 SDK + PFC + component_client sources. No prebuilt SDK libs
# required -- only the SDK source tree.
#
# Usage (from a Visual Studio "x64 Native Tools" prompt):
#
#   cmake -B build -A x64 -DFB2K_SDK_DIR="C:/path/to/foobar2000_SDK"
#   cmake --build build --config Release
#
# Output: build/Release/foo_input_gzwav.dll
# Install: copy the DLL to  %APPDATA%\foobar2000-v2\user-components-x64\foo_input_gzwav\
# (or use foobar2000 > File > Preferences > Components > Install...).
#
# FB2K_SDK_DIR must point at the SDK root, i.e. the folder that contains the
# "foobar2000" and "pfc" subdirectories.

cmake_minimum_required(VERSION 3.20)
project(foo_input_gzwav CXX C)

if(NOT WIN32)
    message(FATAL_ERROR
        "foobar2000 components are Windows DLLs; configure on Windows with MSVC.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Default to the SDK bundled in-tree at src/foobar2000_SDK; override with
# -DFB2K_SDK_DIR=... to point at an SDK installed elsewhere.
if(NOT DEFINED FB2K_SDK_DIR)
    set(FB2K_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/foobar2000_SDK")
endif()
if(NOT EXISTS "${FB2K_SDK_DIR}/foobar2000/SDK/foobar2000.h")
    message(FATAL_ERROR
        "FB2K_SDK_DIR='${FB2K_SDK_DIR}' does not look like an SDK root "
        "(missing foobar2000/SDK/foobar2000.h).")
endif()

# --- Minimal SDK source set needed by a non-UI input component -------------
# pfc + SDK core + the component_client DLL entry point. Intentionally omits
# foobar2000/helpers (only needed for UI/extra helpers, and pulls in ATL).
file(GLOB PFC_SRC          "${FB2K_SDK_DIR}/pfc/*.cpp")
# pfc-fb2k-hooks.cpp provides "suppressed" stub hooks (crashHook /
# winFormatSystemErrorMessageHook) that collide with the real definitions in
# foobar2000/SDK/utility.cpp when all sources compile into one target. Keep
# utility.cpp's; drop the stubs.
list(FILTER PFC_SRC EXCLUDE REGEX "pfc-fb2k-hooks\\.cpp$")
file(GLOB SDK_SRC          "${FB2K_SDK_DIR}/foobar2000/SDK/*.cpp")
set(HELPERS_SRC            "")
set(CLIENT_SRC             "${FB2K_SDK_DIR}/foobar2000/foobar2000_component_client/component_client.cpp")

# --- Our component ---------------------------------------------------------
set(COMPONENT_SRC
    src/foo_input_gzwav.cpp
    src/gzip_reader.cpp
    src/wav_parser.cpp
    src/miniz.c)          # compiled as C by MSVC (.c extension)

add_library(foo_input_gzwav SHARED
    ${COMPONENT_SRC}
    ${PFC_SRC}
    ${SDK_SRC}
    ${HELPERS_SRC}
    ${CLIENT_SRC})

set_target_properties(foo_input_gzwav PROPERTIES
    PREFIX ""               # no "lib" prefix
    OUTPUT_NAME "foo_input_gzwav")

target_include_directories(foo_input_gzwav PRIVATE
    "${FB2K_SDK_DIR}"               # resolves "foobar2000/SDK/foobar2000.h"
    "${FB2K_SDK_DIR}/foobar2000"    # resolves component_client's <SDK/foobar2000.h>
    "${CMAKE_CURRENT_SOURCE_DIR}/src")

target_compile_definitions(foo_input_gzwav PRIVATE
    WIN32 _WINDOWS UNICODE _UNICODE
    _CRT_SECURE_NO_WARNINGS NOMINMAX)

# foobar2000 SDK links the static CRT (/MT, /MTd) -- match it.
set_property(TARGET foo_input_gzwav PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# shared.dll import library (provides foobar2000 host bridge).
set(FB2K_SHARED_DIR "${FB2K_SDK_DIR}/foobar2000/shared")
target_link_libraries(foo_input_gzwav PRIVATE
    "${FB2K_SHARED_DIR}/shared-x64.lib"
    shlwapi.lib)            # used by SDK/pfc path helpers

message(STATUS "foo_input_gzwav: SDK at ${FB2K_SDK_DIR}")
