cmake_minimum_required(VERSION 3.25)
project(cgame LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(CGAME_PUBLIC_BUILD "Build the standalone browser preview" OFF)
option(CGAME_DEV_UI "Enable the native environment inspector" OFF)
if(CGAME_PUBLIC_BUILD)
    if(NOT EMSCRIPTEN OR CGAME_DEV_UI OR NOT CMAKE_BUILD_TYPE STREQUAL "Release")
        message(FATAL_ERROR "The public preview requires an Emscripten Release build with CGAME_DEV_UI=OFF")
    endif()
    set(CUSTOMIZE_BUILD ON CACHE BOOL "" FORCE)
    set(USE_AUDIO ON CACHE BOOL "" FORCE)
    set(SUPPORT_MODULE_RAUDIO ON CACHE BOOL "" FORCE)
    foreach(format MP3 QOA FLAC XM MOD)
        set(SUPPORT_FILEFORMAT_${format} OFF CACHE BOOL "" FORCE)
    endforeach()
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

# raylib build options (see raylib CMakeOptions.txt / cmake/LibraryConfigurations.cmake).
# Desktop on macOS is forced to GRAPHICS_API_OPENGL_33 by raylib itself.
# Web defaults to ES2/WebGL 1; "ES 3.0" selects GRAPHICS_API_OPENGL_ES3 and makes raylib
# add -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 to its public link options.
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
if(EMSCRIPTEN)
    set(PLATFORM "Web" CACHE STRING "" FORCE)
    set(OPENGL_VERSION "ES 3.0" CACHE STRING "" FORCE)
endif()

# Pinned raylib 6.2 (tag commit 02566453880e06bec97f5b8160fa6fe1e98397ca), zlib license.
# The archive is cached in .deps/downloads so native and web build dirs share one download;
# it is fetched only on first configure of a fresh build directory.
include(FetchContent)
FetchContent_Declare(raylib
    URL https://github.com/raysan5/raylib/archive/refs/tags/6.2.tar.gz
    URL_HASH SHA256=df7a13129b1bec9e73a6962efff170beba310ee6eab8f94cd000b7316b4db5ee
    DOWNLOAD_DIR ${CMAKE_SOURCE_DIR}/.deps/downloads
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SYSTEM
)
FetchContent_MakeAvailable(raylib)

add_executable(cgame src/main.cpp src/landscape.cpp src/camera_pipeline.cpp src/environment_audio.cpp)
target_link_libraries(cgame PRIVATE raylib)
target_compile_options(cgame PRIVATE -Wall -Wextra)

if(CGAME_PUBLIC_BUILD)
    target_compile_definitions(cgame PRIVATE CGAME_PUBLIC_BUILD)
endif()

if(CGAME_DEV_UI)
    if(EMSCRIPTEN)
        message(FATAL_ERROR "CGAME_DEV_UI is native-only")
    endif()
    target_sources(cgame PRIVATE src/dev/environment_inspector.cpp src/dev/raygui_impl.cpp)
    target_include_directories(cgame PRIVATE src)
    target_include_directories(cgame SYSTEM PRIVATE third_party/raygui)
    target_compile_definitions(cgame PRIVATE CGAME_DEV_UI)
endif()

if(EMSCRIPTEN)
    set_target_properties(cgame PROPERTIES
        OUTPUT_NAME index
        SUFFIX ".html"
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/public
    )
    set(runtime_assets "${CMAKE_SOURCE_DIR}/assets/runtime")
    target_link_options(cgame PRIVATE
        "SHELL:--preload-file '${runtime_assets}@/assets/runtime'"
        --shell-file ${CMAKE_SOURCE_DIR}/web/shell.html
        -sENVIRONMENT=web
        # A look switch briefly holds both the original and replacement meshes.
        -sALLOW_MEMORY_GROWTH=1
        -sMAXIMUM_MEMORY=134217728
    )
    set_property(TARGET cgame APPEND PROPERTY LINK_DEPENDS
        "${CMAKE_SOURCE_DIR}/web/shell.html"
        "${runtime_assets}/meadow.png"
        "${runtime_assets}/ground.png"
        "${runtime_assets}/trees.png"
        "${runtime_assets}/foliage.png"
        "${runtime_assets}/grass.png"
        "${runtime_assets}/bark.png"
        "${runtime_assets}/terrain005-height.raw"
        "${runtime_assets}/terrain005-bake.png"
        "${runtime_assets}/terrain001-height.raw"
        "${runtime_assets}/terrain001-bake.png"
        "${runtime_assets}/terrain005-snow.png"
        "${runtime_assets}/litter.png"
        "${runtime_assets}/gravel.png"
        "${runtime_assets}/stone.png"
        "${runtime_assets}/ridge-material.png"
        "${runtime_assets}/cirrus-mask.png")
endif()
