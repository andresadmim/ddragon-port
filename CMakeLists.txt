cmake_minimum_required(VERSION 3.20)
project(ddragon_port VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(DDRAGON_BIN_DIR ${CMAKE_SOURCE_DIR}/build/bin)
foreach(config IN ITEMS "" _DEBUG _RELEASE _RELWITHDEBINFO _MINSIZEREL)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY${config} ${DDRAGON_BIN_DIR})
endforeach()

if(MSVC)
    add_compile_options(/W3 /utf-8)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)
endif()

# Reuse the SDL3 3.4.20 source tarball from ../build/downloads/sdl3-source if available
set(DDRAGON_SDL_VERSION 3.4.20)
set(DDRAGON_SDL_SHA256 f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f)
set(DDRAGON_SDL_ARCHIVE SDL3-${DDRAGON_SDL_VERSION}.tar.gz)
set(DDRAGON_SDL_URL
    https://github.com/libsdl-org/SDL/releases/download/release-${DDRAGON_SDL_VERSION}/${DDRAGON_SDL_ARCHIVE})

if(EXISTS ${CMAKE_SOURCE_DIR}/build/downloads/sdl3-source/${DDRAGON_SDL_ARCHIVE})
    set(DDRAGON_SDL_URL ${CMAKE_SOURCE_DIR}/build/downloads/sdl3-source/${DDRAGON_SDL_ARCHIVE})
elseif(EXISTS ${CMAKE_SOURCE_DIR}/../build/downloads/sdl3-source/${DDRAGON_SDL_ARCHIVE})
    set(DDRAGON_SDL_URL ${CMAKE_SOURCE_DIR}/../build/downloads/sdl3-source/${DDRAGON_SDL_ARCHIVE})
endif()

include(FetchContent)
FetchContent_Declare(SDL3 URL ${DDRAGON_SDL_URL} URL_HASH SHA256=${DDRAGON_SDL_SHA256})
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(SDL3)

# Core runtime: ZIP/ROM loader, GFX decoder, 6809/6309 + 63701 CPUs, YM2151 + MSM5205 sound, video
add_library(ddragon_runtime STATIC
    runtime/src/inflate.c
    runtime/src/rom_set.c
    runtime/src/gfx.c
    runtime/src/cpu6309.c
    runtime/src/cpu63701.c
    runtime/src/sound.c
    runtime/src/ym2151.c
    runtime/src/machine.c
    runtime/src/video.c
)
target_include_directories(ddragon_runtime PUBLIC runtime/include)

if(EXISTS ${CMAKE_SOURCE_DIR}/build/generated/generated_main.c)
    target_sources(ddragon_runtime PRIVATE ${CMAKE_SOURCE_DIR}/build/generated/generated_main.c)
    target_compile_definitions(ddragon_runtime PUBLIC DDRAGON_HAS_RECOMP=1)
endif()

# CLI tool: inspect ddragon.zip, verify ROMs, dump decoded tile/sprite sheets & reset vectors
add_executable(ddragon_inspect
    tools/ddragon_inspect.c
)
target_link_libraries(ddragon_inspect PRIVATE ddragon_runtime)

# SDL3 native port prototype: runs 6809/6309 + video framebuffer AND interactive GFX/ROM viewer
add_executable(ddragon_port WIN32
    ports/sdl/main.c
)
target_link_libraries(ddragon_port PRIVATE ddragon_runtime SDL3::SDL3-static)
if(NOT MSVC)
    target_link_libraries(ddragon_port PRIVATE m)
endif()
set_target_properties(ddragon_port PROPERTIES OUTPUT_NAME "DoubleDragon")
