# Nintendo Switch homebrew build (NRO) of the recompiled game, with devkitPro's devkitA64 + libnx.
#
#   cmake -S platform/switch -B out/switch -G Ninja -DCMAKE_TOOLCHAIN_FILE=C:/devkitPro/cmake/Switch.cmake \
#         -DTCNYC_PAL_EU=ON
#   cmake --build out/switch
#
# The generated guest code must exist first (platform/switch/generate.ps1 runs xbe_recomp on your default.xbe).
# See README-SWITCH.md.
cmake_minimum_required(VERSION 3.25)
project(TrueCrimeNYCSwitch C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT NINTENDO_SWITCH)
    message(FATAL_ERROR "Configure with -DCMAKE_TOOLCHAIN_FILE=<devkitPro>/cmake/Switch.cmake")
endif()

get_filename_component(REPO "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)

option(TCNYC_PAL "Build for the European (PAL) XBE" OFF)
option(TCNYC_PAL_EU "Build for the second European PAL disc revision (Fr/Es/It)" OFF)
option(TCNYC_PAL_DE "Build for the German PAL disc revision" OFF)
if(TCNYC_PAL_DE)
    set(TCNYC_PAL ON)
    set(GEN "${REPO}/generated/game-pal-de")
    set(GAME_CONFIG game-pal-de.toml)
    set(NRO_NAME TrueCrimeNYCPALDE)
    set(IMAGE_SHA1 3b3e9ff60c8b0b8422c862b9c9bc352c4c6fe900)
elseif(TCNYC_PAL_EU)
    set(TCNYC_PAL ON)
    set(GEN "${REPO}/generated/game-pal-eu")
    set(GAME_CONFIG game-pal-eu.toml)
    set(NRO_NAME TrueCrimeNYCPALEU)
    set(IMAGE_SHA1 569ddfb481d929f55a4e37f0322b4f6f59baadff)
elseif(TCNYC_PAL)
    set(GEN "${REPO}/generated/game-pal")
    set(GAME_CONFIG game-pal.toml)
    set(NRO_NAME TrueCrimeNYCPAL)
    set(IMAGE_SHA1 bd30774d7048a9129b1776e626c75480658d84d8)
else()
    set(GEN "${REPO}/generated/game")
    set(GAME_CONFIG game.toml)
    set(NRO_NAME TrueCrimeNYC)
    set(IMAGE_SHA1 0ca011f37a49a6f372012c4a5103951ff955af66)
endif()

file(STRINGS "${REPO}/config/${GAME_CONFIG}" partition_setting REGEX "^partitions *=")
string(REGEX MATCH "[0-9]+" GAME_PARTITIONS "${partition_setting}")
set(GEN_SRC "${GEN}/x86_func_mapping.cpp")
math(EXPR last "${GAME_PARTITIONS} - 1")
foreach(i RANGE 0 ${last})
    list(APPEND GEN_SRC "${GEN}/x86_recomp.${i}.cpp")
endforeach()
foreach(f IN LISTS GEN_SRC ITEMS "${GEN}/image_symbols.h" "${GEN}/hook_exports.h" "${GEN}/x86_recomp_shared.h")
    if(NOT EXISTS "${f}")
        message(FATAL_ERROR "Generated guest code is missing (${f}). Run platform/switch/generate.ps1 first.")
    endif()
endforeach()

# the SDK runtime, without the Windows app shell, the PC GPU backends, SDL input and the sampling profiler
file(GLOB RT_SRC "${REPO}/sdk/runtime/*/*.cpp")
list(FILTER RT_SRC EXCLUDE REGEX
    "/app/|/gpu/d3d12\\.cpp$|/gpu/vulkan\\.cpp$|/gpu/texturedumper(_vk)?\\.cpp$|/audio/xaudio2\\.cpp$|/core/input\\.cpp$|/core/sampler\\.cpp$")
list(APPEND RT_SRC "${REPO}/sdk/runtime/app/game_files.cpp" "${REPO}/sdk/runtime/app/settings_store.cpp")

# the game's hooks; no ImGui Graphics menu (its stub is in src/linux) and no developer tools
file(GLOB GAME_SRC CONFIGURE_DEPENDS "${REPO}/src/*/*.cpp")
list(FILTER GAME_SRC EXCLUDE REGEX "/src/dev/|/linux/app_stub\\.cpp$|/linux/input_stub\\.cpp$|/common/graphics_options\\.cpp$")

set(HOST
    "${CMAKE_CURRENT_SOURCE_DIR}/main_switch.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/app_switch.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/settings_switch.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/audio_switch.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/input_switch.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/switch_memory.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/posix_switch.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/backend_select.cpp"
    "${REPO}/platform/linux/backend_sw.cpp"
    "${REPO}/sdk/harness/reference_renderer.cpp")

# OpenGL renderer (Mesa/nouveau from devkitPro's switch-mesa, GL 4.3 core through glad). The renderer builds the
# title's shaders as HLSL like the PC renderers; glslang compiles that HLSL to SPIR-V (the same front end the Vulkan
# renderer reaches through shaderc) and SPIRV-Cross writes GLSL 4.30 for Mesa. Both are pinned to the Vulkan SDK
# release the PC build uses. A local checkout in TCNYC_SWITCH_DEPS (out/deps by default) is used when present.
option(TCNYC_SWITCH_GL "OpenGL renderer (renderer = 0 in the settings file, the default)" ON)
if(TCNYC_SWITCH_GL)
    include(FetchContent)
    set(TCNYC_SWITCH_DEPS "${REPO}/out/deps" CACHE PATH "local checkouts of glslang and SPIRV-Cross")
    if(EXISTS "${TCNYC_SWITCH_DEPS}/glslang/CMakeLists.txt")
        set(FETCHCONTENT_SOURCE_DIR_GLSLANG "${TCNYC_SWITCH_DEPS}/glslang")
    endif()
    if(EXISTS "${TCNYC_SWITCH_DEPS}/SPIRV-Cross/CMakeLists.txt")
        set(FETCHCONTENT_SOURCE_DIR_SPIRV_CROSS "${TCNYC_SWITCH_DEPS}/SPIRV-Cross")
    endif()
    FetchContent_Declare(glslang GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git
        GIT_TAG vulkan-sdk-1.4.321.0 GIT_SHALLOW TRUE)
    FetchContent_Declare(spirv_cross GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Cross.git
        GIT_TAG vulkan-sdk-1.4.321.0 GIT_SHALLOW TRUE)
    set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
    set(ENABLE_HLSL ON CACHE BOOL "" FORCE)
    set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
    set(ENABLE_SPVREMAPPER OFF CACHE BOOL "" FORCE)
    set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
    set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
    set(BUILD_EXTERNAL OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_CLI OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_SHARED OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_STATIC ON CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_SKIP_INSTALL ON CACHE BOOL "" FORCE)
    foreach(part HLSL MSL CPP REFLECT C_API UTIL)
        set(SPIRV_CROSS_ENABLE_${part} OFF CACHE BOOL "" FORCE)
    endforeach()
    set(SPIRV_CROSS_ENABLE_GLSL ON CACHE BOOL "" FORCE)
    # glslang's precompiled header names its source by an msys path, which devkitA64's GCC cannot open
    set(CMAKE_DISABLE_PRECOMPILE_HEADERS ON)
    FetchContent_MakeAvailable(glslang spirv_cross)
    set(CMAKE_DISABLE_PRECOMPILE_HEADERS OFF)
endif()

set(XBE_HASH "${CMAKE_CURRENT_BINARY_DIR}/image_sha1.cpp")
file(CONFIGURE OUTPUT "${XBE_HASH}" CONTENT "extern const char kImageSha1[] = \"${IMAGE_SHA1}\";\n")

add_executable(${NRO_NAME} ${GEN_SRC} ${RT_SRC} ${GAME_SRC} ${HOST} ${XBE_HASH})
target_include_directories(${NRO_NAME} PRIVATE
    "${REPO}/platform/linux/third_party"   # toml++, stb
    "${REPO}/src"
    "${REPO}/sdk/runtime"
    "${GEN}"
    "${REPO}/sdk/harness"
    "${REPO}/sdk/harness/compat")
target_compile_definitions(${NRO_NAME} PRIVATE XBE_RAW_VERTICES=1 XBE_RENDER_THREAD=1 TOML_EXCEPTIONS=1)
if(TCNYC_PAL)
    target_compile_definitions(${NRO_NAME} PRIVATE TCNYC_PAL=1)
endif()
if(TCNYC_PAL_EU)
    target_compile_definitions(${NRO_NAME} PRIVATE TCNYC_PAL_EU=1)
endif()
if(TCNYC_PAL_DE)
    target_compile_definitions(${NRO_NAME} PRIVATE TCNYC_PAL_DE=1)
endif()
# Hardware bring-up: log every level and flush each line (sdk/runtime/core/log.cpp). Turn off for speed later.
option(TCNYC_SWITCH_VERBOSE_LOG "verbose, line-flushed log for testing on the console" ON)
if(TCNYC_SWITCH_VERBOSE_LOG)
    target_compile_definitions(${NRO_NAME} PRIVATE TCNYC_FORCE_VERBOSE_LOG=1)
    # frame pointers for the crash handler's backtrace (main_switch.cpp)
    target_compile_options(${NRO_NAME} PRIVATE -fno-omit-frame-pointer)
endif()
# Guest host stack size per thread in MB (sdk/runtime/kernel/threads.cpp)
set(TCNYC_GUEST_HOST_STACK_MB 8 CACHE STRING "host stack per guest thread, MB")
target_compile_definitions(${NRO_NAME} PRIVATE TCNYC_GUEST_HOST_STACK_MB=${TCNYC_GUEST_HOST_STACK_MB})
# -ffp-contract=off: GCC would otherwise fuse the guest's separate SSE/x87 multiplies and adds into FMAs on AArch64
# and change float results the game depends on (physics, the matrix override in src/game/matrix_mul.cpp).
target_compile_options(${NRO_NAME} PRIVATE -O2 -fno-strict-aliasing -ffp-contract=off -w
    "-ffile-prefix-map=${REPO}=.")
target_link_options(${NRO_NAME} PRIVATE -Wl,--no-warn-rwx-segments)
# The renderer's own files are a library of their own: the GL headers and the glslang/SPIRV-Cross include paths
# stay off the game's command lines, so turning the renderer on or off does not recompile the generated code.
if(TCNYC_SWITCH_GL)
    if(NOT DEVKITPRO)
        set(DEVKITPRO "$ENV{DEVKITPRO}")
    endif()
    if(NOT DEVKITPRO)
        set(DEVKITPRO "/opt/devkitpro")
    endif()
    add_library(tcnyc_switch_gl STATIC
        "${CMAKE_CURRENT_SOURCE_DIR}/gl_shaders.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/backend_gl.cpp")
    target_include_directories(tcnyc_switch_gl PRIVATE
        "${REPO}/platform/linux/third_party"
        "${REPO}/sdk/runtime"
        "${REPO}/sdk/harness"
        "${REPO}/sdk/harness/compat"
        "${DEVKITPRO}/portlibs/switch/include")
    target_compile_definitions(tcnyc_switch_gl PRIVATE TCNYC_SWITCH_GL=1 EGL_NO_X11 TOML_EXCEPTIONS=1)
    target_compile_options(tcnyc_switch_gl PRIVATE -O2 -fno-strict-aliasing -w "-ffile-prefix-map=${REPO}=.")
    target_link_libraries(tcnyc_switch_gl PRIVATE glslang SPIRV glslang-default-resource-limits spirv-cross-glsl
        spirv-cross-core)
    target_link_libraries(tcnyc_switch_gl PUBLIC "${DEVKITPRO}/portlibs/switch/lib/libglad.a"
        "${DEVKITPRO}/portlibs/switch/lib/libEGL.a" "${DEVKITPRO}/portlibs/switch/lib/libglapi.a"
        "${DEVKITPRO}/portlibs/switch/lib/libdrm_nouveau.a")
    target_link_libraries(${NRO_NAME} PRIVATE tcnyc_switch_gl)
    # the two host files that choose the renderer and the display
    set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/app_switch.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/backend_select.cpp" PROPERTIES COMPILE_DEFINITIONS TCNYC_SWITCH_GL=1)
endif()

nx_generate_nacp(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${NRO_NAME}.nacp"
    NAME "True Crime: NYC (REEDux)" AUTHOR "NYC REEDux contributors, Switch port" VERSION "1.0.5-switch")
set(ICON_ARG)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/icon.jpg")
    set(ICON_ARG ICON "${CMAKE_CURRENT_SOURCE_DIR}/icon.jpg")
endif()
nx_create_nro(${NRO_NAME} NACP "${CMAKE_CURRENT_BINARY_DIR}/${NRO_NAME}.nacp" ${ICON_ARG})
