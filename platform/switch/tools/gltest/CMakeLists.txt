# Host check of the Switch OpenGL renderer's HLSL -> GLSL path (gl_shader_test.cpp). Uses the glslang and SPIRV-Cross
# checkouts the Switch build uses (out/deps), at the same tags.
cmake_minimum_required(VERSION 3.25)
project(tcnyc_gl_shader_test CXX C)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

get_filename_component(REPO "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." ABSOLUTE)
set(DEPS "${REPO}/out/deps" CACHE PATH "glslang and SPIRV-Cross checkouts")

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
add_subdirectory("${DEPS}/glslang" glslang EXCLUDE_FROM_ALL)
add_subdirectory("${DEPS}/SPIRV-Cross" spirv-cross EXCLUDE_FROM_ALL)

add_executable(gl_shader_test gl_shader_test.cpp
    "${REPO}/platform/switch/gl_shaders.cpp"
    "${REPO}/sdk/runtime/gpu/shaders.cpp")
target_include_directories(gl_shader_test PRIVATE "${REPO}/platform/switch" "${REPO}/sdk/runtime")
target_link_libraries(gl_shader_test PRIVATE glslang SPIRV glslang-default-resource-limits spirv-cross-glsl
    spirv-cross-core)
