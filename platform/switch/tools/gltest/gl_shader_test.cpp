// Host check of the Switch OpenGL renderer's shader path (platform/switch/gl_shaders.cpp), run on the PC: the shared
// generator's HLSL for a spread of draw states goes through HlslToGlsl, and each result is compiled again by glslang
// as desktop GLSL 4.30 and linked as a vertex/pixel pair, as Mesa would. A failure prints the GLSL and its error.
//
//   gl_shader_test [count] [dump_dir]
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include "core/log.h"
#include "gl_shaders.h"
#include "gpu/shaders.h"
#include "gpu/vertex.h"

namespace logx {
void Write(Level, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(stderr, fmt, ap);
    va_end(ap);
    std::fputc('\n', stderr);
}
}  // namespace logx

namespace {

bool CompileGlsl(const std::string& src, EShLanguage lang, glslang::TShader& shader) {
    const char* text = src.c_str();
    shader.setStrings(&text, 1);
    shader.setEnvInput(glslang::EShSourceGlsl, lang, glslang::EShClientOpenGL, 100);
    shader.setEnvClient(glslang::EShClientOpenGL, glslang::EShTargetOpenGL_450);
    return shader.parse(GetDefaultResources(), 430, ECoreProfile, false, false, EShMsgDefault);
}

int g_failures = 0;
std::filesystem::path g_dump;

void Check(const char* name, const std::string& vs_hlsl, const std::string& ps_hlsl) {
    const std::string vs = gpu::gl::HlslToGlsl(vs_hlsl, gpu::gl::Stage::Vertex);
    const std::string ps = gpu::gl::HlslToGlsl(ps_hlsl, gpu::gl::Stage::Fragment);
    if (!g_dump.empty()) {
        std::ofstream(g_dump / (std::string(name) + ".vs.hlsl")) << vs_hlsl;
        std::ofstream(g_dump / (std::string(name) + ".ps.hlsl")) << ps_hlsl;
        std::ofstream(g_dump / (std::string(name) + ".vert")) << vs;
        std::ofstream(g_dump / (std::string(name) + ".frag")) << ps;
    }
    if (vs.empty() || ps.empty()) {
        std::printf("FAIL %s: translation (%s)\n", name, vs.empty() ? "vertex" : "pixel");
        g_failures++;
        return;
    }
    glslang::TShader v(EShLangVertex), f(EShLangFragment);
    const bool vok = CompileGlsl(vs, EShLangVertex, v);
    const bool fok = CompileGlsl(ps, EShLangFragment, f);
    if (!vok || !fok) {
        std::printf("FAIL %s: GLSL %s\n%s\n%s\n", name, vok ? "fragment" : "vertex", vok ? f.getInfoLog() : v.getInfoLog(),
                    vok ? ps.c_str() : vs.c_str());
        g_failures++;
        return;
    }
    glslang::TProgram p;
    p.addShader(&v);
    p.addShader(&f);
    if (!p.link(EShMsgDefault)) {
        std::printf("FAIL %s: link\n%s\n", name, p.getInfoLog());
        g_failures++;
        return;
    }
    std::printf("ok   %s (%zu + %zu bytes of GLSL)\n", name, vs.size(), ps.size());
}

}  // namespace

int main(int argc, char** argv) {
    const int fuzz = argc > 1 ? std::atoi(argv[1]) : 64;
    if (argc > 2) {
        g_dump = argv[2];
        std::filesystem::create_directories(g_dump);
    }
    glslang::InitializeProcess();
    gpu::gl::SetFailureLogLimit(1000);
    using namespace gpu;

    // fixed function: pretransformed 2D (position, colour, one texture), lit 3D, two texture stages
    PixelKey modulate{};
    modulate.ff[0][0] = 4;  // D3DTOP_MODULATE
    modulate.ff[0][1] = 2;  // D3DTA_TEXTURE
    modulate.ff[0][2] = 0;  // D3DTA_DIFFUSE
    modulate.ff[0][4] = 4;
    modulate.ff[0][5] = 2;
    modulate.ff[0][6] = 0;
    modulate.ff[1][0] = 1;  // stage 1 off
    modulate.ff[1][4] = 1;
    modulate.tex[0].kind = kTex2D;
    Check("ff_2d", FixedVertexHlsl(0x0209, true), PixelHlsl(modulate));
    FixedKey lit{};
    lit.light = 1 | 2;
    lit.types = 3 | (1 << 2);
    Check("ff_lit", FixedVertexHlsl(0x020B, false, 0, lit), PixelHlsl(modulate));
    PixelKey quad = modulate;
    quad.quad = 1;
    Check("ff_quad", QuadHlsl(FixedVertexHlsl(0x0209, true)), PixelHlsl(quad));
    // raw guest vertices: short position (int), packed normal, colour, a W1 texcoord
    const uint64_t raw_decode = uint64_t(kDecodeIntW1) | uint64_t(kDecodePacked) << 8 | uint64_t(kDecodeW1) << 36;
    Check("ff_raw", FixedVertexHlsl(0x020D, false, raw_decode, lit), PixelHlsl(modulate));
    Check("vp_raw", VertexProgramHlsl({}, 0x0209, raw_decode | uint64_t(kDecodeInt) << 12), PixelHlsl(modulate));
    PixelKey alpha = modulate;
    alpha.alphatest = 1;
    alpha.alphakill = 1;
    Check("ff_alphatest", FixedVertexHlsl(0x0209, true), PixelHlsl(alpha));
    PixelKey shadow = modulate;
    shadow.tex[1].kind = kTex2D;
    shadow.tex[1].shadow = 1;
    shadow.ff[1][0] = 4;
    shadow.ff[1][1] = 2;
    shadow.ff[1][2] = 1;  // D3DTA_CURRENT
    shadow.ff[1][4] = 2;
    shadow.ff[1][5] = 1;
    Check("ff_shadow", FixedVertexHlsl(0x0309, true), PixelHlsl(shadow));
    PixelKey cube = modulate;
    cube.tex[0].kind = kTexCube;
    Check("ff_cube", FixedVertexHlsl(0x0209, false), PixelHlsl(cube));

    // vertex programs: an empty one (prologue and epilogue only) and random microcode
    std::mt19937 rng(1234);
    Check("vp_empty", VertexProgramHlsl({}, 0x0009), PixelHlsl(modulate));
    // register combiners with random but valid inputs and outputs (PS_REGISTER_*, PS_INPUTMAPPING_*, PS_COMBINEROUTPUT_*)
    static const uint32_t kIn[] = {0, 1, 2, 3, 4, 5, 8, 9, 10, 11, 12, 13};
    static const uint32_t kOut[] = {0, 4, 5, 8, 9, 10, 11, 12, 13};
    auto input = [&] {
        uint32_t v = 0;
        for (int b = 0; b < 4; b++)
            v |= (kIn[rng() % 12] | (rng() & 0x10) | ((rng() % 8) << 5)) << (b * 8);
        return v;
    };
    auto output = [&] {
        return kOut[rng() % 9] | kOut[rng() % 9] << 4 | (rng() % 2 ? 0u : kOut[rng() % 9] << 8) | (rng() & 0x3F) << 12;
    };
    for (int n = 0; n < fuzz; n++) {
        PixelKey pk{};
        pk.programmable = 1;
        pk.count = 1 + rng() % 8;
        for (uint32_t i = 0; i < pk.count; i++) {
            pk.rgb_in[i] = input();
            pk.a_in[i] = input();
            pk.rgb_out[i] = output();
            pk.a_out[i] = output() & ~0x3000u;  // no dot products into alpha
        }
        pk.final_abcd = input();
        pk.final_efg = input() & 0x00FFFFFFu;
        pk.tex_modes = 0x8421;  // projective 2D on every stage (mode 1)
        for (int t = 0; t < 4; t++) pk.tex[t].kind = kTex2D;
        char name[32];
        std::snprintf(name, sizeof(name), "fuzz_%03d", n);
        Check(name, FixedVertexHlsl(0x0F09, false), PixelHlsl(pk));
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
