cmake_minimum_required(VERSION 3.16)
project(FallenDice VERSION 0.1.0 LANGUAGES C CXX)

if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

include(FetchContent)

find_package(SDL2 QUIET)
if(NOT TARGET SDL2::SDL2 AND NOT TARGET SDL2::SDL2-static)
    message(STATUS "SDL2 not found; fetching SDL2 2.30.9")

    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL2_DISABLE_SDL2MAIN ON CACHE BOOL "" FORCE)
    set(SDL2_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
    set(SDL2_DISABLE_UNINSTALL ON CACHE BOOL "" FORCE)

    FetchContent_Declare(
        SDL2
        URL https://github.com/libsdl-org/SDL/releases/download/release-2.30.9/SDL2-2.30.9.tar.gz
        URL_HASH SHA256=24b574f71c87a763f50704bbb630cbe38298d544a1f890f099a4696b1d6beba4
    )
    FetchContent_MakeAvailable(SDL2)
endif()

add_executable(fallendice
    src/main.cpp
    src/CellGrid.cpp
    src/image_to_cells.cpp
    src/SdlRenderer.cpp
    src/audio.cpp
    src/text_box.cpp
    src/grass_layer.cpp
    src/grass_mask_tool.cpp
    src/story.cpp
    src/story_player.cpp
    third_party/stb_vorbis.c
)

target_include_directories(fallendice PRIVATE src third_party)
target_compile_definitions(fallendice PRIVATE SDL_MAIN_HANDLED)

if(TARGET SDL2::SDL2)
    target_link_libraries(fallendice PRIVATE SDL2::SDL2)
elseif(TARGET SDL2::SDL2-static)
    target_link_libraries(fallendice PRIVATE SDL2::SDL2-static)
else()
    message(FATAL_ERROR "No SDL2 CMake target available")
endif()

find_package(Threads REQUIRED)
target_link_libraries(fallendice PRIVATE Threads::Threads ${CMAKE_DL_LIBS})

if(MSVC)
    target_compile_options(fallendice PRIVATE /W4 /permissive-)
else()
    target_compile_options(fallendice PRIVATE -Wall -Wextra -Wpedantic)
endif()
