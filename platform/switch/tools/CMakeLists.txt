# Host tools for the Switch port: the x86 -> C++ recompiler and the grid fix, without the Windows game build.
# Configure with any host C++20 compiler; then run platform/switch/generate.cmake (see README-SWITCH.md).
cmake_minimum_required(VERSION 3.25)
project(tcnyc_switch_tools CXX C)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

get_filename_component(REPO "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(SDK "${REPO}/sdk")

include(FetchContent)
set(ZYDIS_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_DOXYGEN OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_SHARED_LIB OFF CACHE BOOL "" FORCE)
FetchContent_Declare(zydis GIT_REPOSITORY https://github.com/zyantific/zydis.git GIT_TAG v4.1.1 GIT_SHALLOW TRUE)
FetchContent_Declare(tomlplusplus GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git GIT_TAG v3.4.0 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(zydis tomlplusplus)

file(GLOB RECOMP_SOURCES "${SDK}/tools/recomp/*.cpp")
add_executable(xbe_recomp ${RECOMP_SOURCES})
target_include_directories(xbe_recomp PRIVATE "${SDK}/runtime" "${SDK}/tools/recomp")
target_compile_definitions(xbe_recomp PRIVATE _CRT_SECURE_NO_WARNINGS)
if(CYGWIN OR MSYS)
    # msys2/cygwin compilers: toml++ would pick its wide-path Windows API, which this libstdc++ lacks
    target_include_directories(xbe_recomp BEFORE PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/compat")
endif()
target_link_libraries(xbe_recomp PRIVATE Zydis tomlplusplus::tomlplusplus)

# the grid fix's guest addresses differ per disc: one tool per region, as XbeRecomp.cmake builds it
foreach(region IN ITEMS ntsc pal pal-eu pal-de)
    string(REPLACE "-" "_" suffix "${region}")
    add_executable(grid_patch_${suffix} "${SDK}/tools/grid_patch/main.cpp")
    target_include_directories(grid_patch_${suffix} PRIVATE "${SDK}/runtime")
    if(NOT region STREQUAL "ntsc")
        target_compile_definitions(grid_patch_${suffix} PRIVATE TCNYC_PAL=1)
    endif()
    if(region STREQUAL "pal-eu")
        target_compile_definitions(grid_patch_${suffix} PRIVATE TCNYC_PAL_EU=1)
    elseif(region STREQUAL "pal-de")
        target_compile_definitions(grid_patch_${suffix} PRIVATE TCNYC_PAL_DE=1)
    endif()
endforeach()
