# Ultraman Nexus (PlayStation 2), statically recompiled

cmake_minimum_required(VERSION 3.25)
project(UltramanNexus LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Locate SDK: sdk/ here, two folders up inside templates, or checkout beside this repository
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/sdk/cmake/Ps2Recomp.cmake)
    set(SDK ${CMAKE_CURRENT_SOURCE_DIR}/sdk)
elseif(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/Ps2Recomp.cmake)
    set(SDK ${CMAKE_CURRENT_SOURCE_DIR}/../..)
elseif(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/../PS2-ELFRecomp/cmake/Ps2Recomp.cmake)
    set(SDK ${CMAKE_CURRENT_SOURCE_DIR}/../PS2-ELFRecomp)
else()
    message(FATAL_ERROR "PS2-ELFRecomp SDK not found beside repository or in sdk/")
endif()
include(${SDK}/cmake/Ps2Recomp.cmake)

FetchContent_Declare(cgltf
    GIT_REPOSITORY https://github.com/jkuhlmann/cgltf.git
    GIT_TAG v1.15
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR _none_)
FetchContent_Declare(ufbx
    GIT_REPOSITORY https://github.com/ufbx/ufbx.git
    GIT_TAG v0.21.3
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR _none_)
FetchContent_Declare(meshoptimizer
    GIT_REPOSITORY https://github.com/zeux/meshoptimizer.git
    GIT_TAG v1.0
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR _none_)
FetchContent_MakeAvailable(cgltf ufbx meshoptimizer)
file(GLOB MESHOPT_SOURCES ${meshoptimizer_SOURCE_DIR}/src/*.cpp)
add_library(model_libs STATIC ${ufbx_SOURCE_DIR}/ufbx.c ${MESHOPT_SOURCES})
target_include_directories(model_libs SYSTEM PUBLIC
    ${cgltf_SOURCE_DIR} ${ufbx_SOURCE_DIR} ${meshoptimizer_SOURCE_DIR}/src ${PS2_MINIZ_DIR})
target_compile_options(model_libs PRIVATE -O2 -w)

file(GLOB PS2_HOST_SOURCES CONFIGURE_DEPENDS src/*/*.cpp)
list(FILTER PS2_HOST_SOURCES EXCLUDE REGEX "/src/game/")

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS config/game.toml)
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/config/game.toml)
    file(STRINGS config/game.toml GAME_PARTITIONS REGEX "^partitions *=")
    string(REGEX MATCH "[0-9]+" GAME_PARTITIONS "${GAME_PARTITIONS}")
endif()
if(NOT GAME_PARTITIONS)
    set(GAME_PARTITIONS 64)
endif()

add_elf_image(UltramanNexus SLPS_204.20 game.toml ${GAME_PARTITIONS} game)
if(ANDROID)
    target_link_libraries(main PRIVATE model_libs)
else()
    target_link_libraries(UltramanNexus PRIVATE model_libs)
endif()
