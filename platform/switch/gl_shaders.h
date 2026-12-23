#pragma once
#include <string>

// The PC renderers' HLSL (sdk/runtime/gpu/shaders.cpp) as GLSL 4.30 for Mesa: glslang's HLSL front end (the one the
// Vulkan renderer runs through shaderc) to SPIR-V, then SPIRV-Cross to GLSL.
//
// The GLSL keeps the Vulkan renderer's conventions, which is what lets the OpenGL renderer store every image the
// same way up: the guest's top row in row 0 of each GL image (Vulkan's y-down clip space lands there in GL's y-up
// one), so uploaded textures and render targets are read alike. Depth goes through fixup_clipspace (0..1 to GL's
// -1..1). Bindings, as the Vulkan renderer's InjectBindings:
//   uniform blocks: 0 the vertex constants c[192] (VC), 1 the draw constants (DC, gpu::DrawConstants)
//   textures: unit i for stage i's tex<i> (combined with smp<i>)
//   vertex inputs: location n is the n-th register the draw supplies, lowest first
namespace gpu::gl {

enum class Stage { Vertex, Fragment };

// empty on failure, with the compiler's message logged (the first few)
std::string HlslToGlsl(const std::string& hlsl, Stage stage, const char* entry = "main");
// how many failures log their message (6 by default)
void SetFailureLogLimit(int n);

}  // namespace gpu::gl
