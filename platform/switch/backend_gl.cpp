// Nintendo Switch: the OpenGL renderer, on devkitPro's Mesa (nouveau, GL 4.3 core through EGL).
//
// It follows the Vulkan renderer (sdk/runtime/gpu/vulkan.cpp) on a smaller scale: the shared HLSL generator writes
// the shaders (gl_shaders.cpp turns them into GLSL), guest render targets become GL textures drawn at the output
// resolution, and guest textures are decoded with the shared texture code. What the PC renderers add on top (AO,
// TAA, upscalers, the frame's post effects) is left out.
//
// Images are stored the same way up everywhere: the guest's top row is row 0 of the GL image. The shaders keep the
// Vulkan renderer's y-down clip space for that (see gl_shaders.h), so only the final blit to the window flips.
//
// Resolution: every target is drawn at the output's size relative to the back buffer, as RenderScale and
// RenderStretch give it. The title's 640x480 back buffer (anamorphic 16:9: the console is told the TV is
// widescreen) becomes a 1280x720 image, 2x across and 1.5x down, so the 3D scene, the HUD and the menus are drawn at
// 720p rather than stretched from 640x480.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <glad/glad.h>
#include <switch.h>

#include <algorithm>
#include <atomic>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <mutex>
#include <deque>
#include <condition_variable>
#include <vector>

#include "app/app.h"
#include "core/log.h"
#include "gl_shaders.h"
#include "gpu/backend.h"
#include "gpu/shaders.h"
#include "gpu/texture.h"
#include "gpu/vertex.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "reference_renderer.h"

// EXT_texture_compression_s3tc, which devkitPro's glad leaves out
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1
#define GL_COMPRESSED_RGBA_S3TC_DXT3_EXT 0x83F2
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3
#endif

namespace gpu {

namespace {

// ---------------------------------------------------------------------------------------------
// small helpers, as vulkan.cpp has them

float Bits(uint32_t v) {
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}

void Color(uint32_t argb, float* o) {
    o[0] = ((argb >> 16) & 255) / 255.0f;
    o[1] = ((argb >> 8) & 255) / 255.0f;
    o[2] = (argb & 255) / 255.0f;
    o[3] = (argb >> 24) / 255.0f;
}

uint32_t CompareOpIndex(uint32_t v) { return v >= 0x200 && v <= 0x207 ? v - 0x200 : 7; }
// GL's comparison enums are the console's: GL_NEVER 0x200 .. GL_ALWAYS 0x207
GLenum CompareFunc(uint32_t v) { return GLenum(0x200 + CompareOpIndex(v)); }
uint32_t ReverseCompare(uint32_t v) {
    static const uint8_t reverse[8] = {0, 4, 2, 6, 1, 5, 3, 7};
    return 0x200 + reverse[CompareOpIndex(v)];
}

constexpr uint32_t kCullCw = 0x900;
constexpr uint32_t kTexfLinear = 2;
constexpr uint32_t kTexfAnisotropic = 3;
constexpr uint32_t kZUseW = 2;
constexpr uint32_t kFogTableNone = 0;
constexpr float kFogTableLinear = 3.0f;
constexpr float kAlphaTestAlways = 7.0f;

GLenum BlendFactor(uint32_t v) {
    switch (v) {
        case 0: return GL_ZERO;
        case 1: return GL_ONE;
        // the console's D3DBLEND values are GL's
        case 0x300: case 0x301: case 0x302: case 0x303: case 0x304: case 0x305: case 0x306: case 0x307:
        case 0x308: case 0x8001: case 0x8002: case 0x8003: case 0x8004: return GLenum(v);
        default: return GL_ONE;
    }
}

GLenum BlendEquation(uint32_t v) {
    switch (v) {
        case 0x800A: return GL_FUNC_SUBTRACT;
        case 0x800B: return GL_FUNC_REVERSE_SUBTRACT;
        case 0x8007: return GL_MIN;
        case 0x8008: return GL_MAX;
        default: return GL_FUNC_ADD;
    }
}

GLenum StencilOp(uint32_t v) {
    switch (v) {
        case 0: return GL_ZERO;
        case 0x1E01: return GL_REPLACE;
        case 0x1E02: return GL_INCR;
        case 0x1E03: return GL_DECR;
        case 0x150A: return GL_INVERT;
        case 0x8507: return GL_INCR_WRAP;
        case 0x8508: return GL_DECR_WRAP;
        default: return GL_KEEP;
    }
}

GLenum AddressMode(uint32_t v) {
    switch (v) {
        case 2: return GL_MIRRORED_REPEAT;
        case 3: case 5: return GL_CLAMP_TO_EDGE;
        case 4: return GL_CLAMP_TO_BORDER;
        default: return GL_REPEAT;
    }
}

void MatMul(const float* a, const float* b, float* o) {
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) {
            float v = 0;
            for (int k = 0; k < 4; k++) v += a[r * 4 + k] * b[k * 4 + c];
            o[r * 4 + c] = v;
        }
}

void Transpose(const float* a, float* o) {
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) o[c * 4 + r] = a[r * 4 + c];
}

void InverseTranspose3x3(const float* m, float* o) {
    const float a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], i = m[10];
    const float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
    const float D = -(b * i - c * h), E = a * i - c * g, F = -(a * h - b * g);
    const float G = b * f - c * e, H = -(a * f - c * d), I = a * e - b * d;
    const float det = a * A + b * B + c * C;
    const float inv = std::fabs(det) > 1e-20f ? 1.0f / det : 0.0f;
    std::fill(o, o + 16, 0.0f);
    o[0] = A * inv;
    o[1] = B * inv;
    o[2] = C * inv;
    o[4] = D * inv;
    o[5] = E * inv;
    o[6] = F * inv;
    o[8] = G * inv;
    o[9] = H * inv;
    o[10] = I * inv;
    o[15] = 1;
}

uint32_t SwizzleOffset(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    uint32_t xb = 0, yb = 0;
    while ((1u << xb) < w) xb++;
    while ((1u << yb) < h) yb++;
    uint32_t out = 0, at = 0;
    for (uint32_t i = 0; i < xb || i < yb; i++) {
        if (i < xb) out |= ((x >> i) & 1) << at++;
        if (i < yb) out |= ((y >> i) & 1) << at++;
    }
    return out;
}

// a content signature: small surfaces whole, large ones as evenly spaced samples
uint64_t MemSig(uint32_t data, uint32_t total) {
    if (!total || !mem::IsCommitted(data) || !mem::IsCommitted(data + total - 1)) return 0;
    const uint8_t* p = static_cast<const uint8_t*>(kernel::HostPtr(data));
    constexpr uint32_t kWhole = 65536, kSamples = 64, kSampleBytes = 64;
    uint64_t sig = Hash(&total, sizeof(total));
    if (total <= kWhole) return Hash(p, total, sig);
    for (uint32_t i = 0; i < kSamples; i++)
        sig = Hash(p + uint64_t(total - kSampleBytes) * i / (kSamples - 1), kSampleBytes, sig);
    return sig;
}

// the dirty-lock bookkeeping of vulkan.cpp's DirtySince/RecordEpoch
struct Epoch {
    uint32_t data = 0;
    uint64_t epoch = 0, epoch_gen = 0;
};
bool DirtySince(Epoch& t) {
    const uint64_t generation = DirtyGeneration();
    if (generation == t.epoch_gen) return false;
    t.epoch_gen = generation;
    return DirtyEpoch(t.data) != t.epoch;
}
void RecordEpoch(Epoch& t) {
    t.epoch_gen = DirtyGeneration();
    t.epoch = DirtyEpoch(t.data);
}

// BC1/2/3 to RGBA8, for a driver without S3TC (vulkan.cpp DecodeBcLevel)
void Expand565(uint16_t c, uint8_t& r, uint8_t& g, uint8_t& b) {
    const uint32_t r5 = (c >> 11) & 31, g6 = (c >> 5) & 63, b5 = c & 31;
    r = uint8_t((r5 << 3) | (r5 >> 2));
    g = uint8_t((g6 << 2) | (g6 >> 4));
    b = uint8_t((b5 << 3) | (b5 >> 2));
}

void DecodeColourBlock(const uint8_t* src, bool bc1, uint8_t px[16][4]) {
    const uint16_t c0 = uint16_t(src[0] | src[1] << 8);
    const uint16_t c1 = uint16_t(src[2] | src[3] << 8);
    uint8_t r[4], g[4], b[4], a[4] = {255, 255, 255, 255};
    Expand565(c0, r[0], g[0], b[0]);
    Expand565(c1, r[1], g[1], b[1]);
    if (!bc1 || c0 > c1) {
        r[2] = uint8_t((2 * r[0] + r[1]) / 3);
        g[2] = uint8_t((2 * g[0] + g[1]) / 3);
        b[2] = uint8_t((2 * b[0] + b[1]) / 3);
        r[3] = uint8_t((r[0] + 2 * r[1]) / 3);
        g[3] = uint8_t((g[0] + 2 * g[1]) / 3);
        b[3] = uint8_t((b[0] + 2 * b[1]) / 3);
    } else {
        r[2] = uint8_t((r[0] + r[1]) / 2);
        g[2] = uint8_t((g[0] + g[1]) / 2);
        b[2] = uint8_t((b[0] + b[1]) / 2);
        r[3] = g[3] = b[3] = 0;
        a[3] = 0;
    }
    for (int i = 0; i < 16; i++) {
        const int index = (src[4 + i / 4] >> ((i % 4) * 2)) & 3;
        px[i][0] = r[index];
        px[i][1] = g[index];
        px[i][2] = b[index];
        px[i][3] = a[index];
    }
}

void DecodeBc(const uint8_t* src, uint32_t w, uint32_t h, Host host, std::vector<uint8_t>& out) {
    out.assign(size_t(w) * h * 4, 0);
    const uint32_t blocks_x = (w + 3) / 4, blocks_y = (h + 3) / 4;
    const bool bc1 = host == Host::BC1;
    const uint32_t stride = bc1 ? 8 : 16;
    for (uint32_t by = 0; by < blocks_y; by++)
        for (uint32_t bx = 0; bx < blocks_x; bx++) {
            const uint8_t* block = src + (size_t(by) * blocks_x + bx) * stride;
            uint8_t px[16][4];
            if (bc1) {
                DecodeColourBlock(block, true, px);
            } else {
                uint8_t alpha[16];
                if (host == Host::BC2) {
                    for (int i = 0; i < 16; i++) alpha[i] = uint8_t(((block[i / 2] >> ((i & 1) * 4)) & 0xF) * 17);
                } else {
                    uint8_t pal[8] = {block[0], block[1], 0, 0, 0, 0, 0, 255};
                    if (pal[0] > pal[1]) {
                        for (int i = 1; i < 7; i++) pal[i + 1] = uint8_t(((7 - i) * pal[0] + i * pal[1]) / 7);
                    } else {
                        for (int i = 1; i < 5; i++) pal[i + 1] = uint8_t(((5 - i) * pal[0] + i * pal[1]) / 5);
                        pal[6] = 0;
                        pal[7] = 255;
                    }
                    uint64_t bits = 0;
                    for (int i = 0; i < 6; i++) bits |= uint64_t(block[2 + i]) << (8 * i);
                    for (int i = 0; i < 16; i++) alpha[i] = pal[(bits >> (3 * i)) & 7];
                }
                DecodeColourBlock(block + 8, false, px);
                for (int i = 0; i < 16; i++) px[i][3] = alpha[i];
            }
            for (int i = 0; i < 16; i++) {
                const uint32_t x = bx * 4 + (i & 3), y = by * 4 + (i >> 2);
                if (x < w && y < h) std::memcpy(&out[(size_t(y) * w + x) * 4], px[i], 4);
            }
        }
}

// BGRA host rows into a guest surface, nearest-scaled; swizzled and 16-bit as the surface is (vulkan.cpp)
void WriteGuestSurface(uint32_t data, uint32_t size, const uint8_t* src, uint32_t src_w, uint32_t src_h,
                       uint32_t src_pitch, uint32_t gw, uint32_t gh, uint32_t guest_pitch, bool swizzled,
                       uint32_t bytes) {
    if (!data || !size || !src || !gw || !gh || !mem::IsCommitted(data)) return;
    const uint64_t span = swizzled ? uint64_t(gw) * gh * bytes : uint64_t(gh) * guest_pitch;
    if (span > uint64_t(size) + 4096 || !mem::IsCommitted(uint32_t(data + span - 1))) return;
    uint8_t* guest = static_cast<uint8_t*>(kernel::HostPtr(data));
    for (uint32_t y = 0; y < gh; y++) {
        const uint32_t sy = std::min(src_h - 1, uint32_t(uint64_t(y) * src_h / gh));
        for (uint32_t x = 0; x < gw; x++) {
            const uint32_t sx = std::min(src_w - 1, uint32_t(uint64_t(x) * src_w / gw));
            const uint32_t off = swizzled ? SwizzleOffset(x, y, gw, gh) * bytes : y * guest_pitch + x * bytes;
            const uint8_t* s = src + size_t(sy) * src_pitch + sx * 4;
            if (bytes >= 4) {
                std::memcpy(guest + off, s, 4);
            } else if (bytes == 2) {
                const uint16_t c = uint16_t((s[2] >> 3) << 11 | (s[1] >> 2) << 5 | (s[0] >> 3));
                std::memcpy(guest + off, &c, 2);
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------
// resources

struct Target : Epoch {
    uint32_t size = 0, header = 0, gw = 0, gh = 0, pitch = 0, guest_format = 0, bytes = 4, mem_bytes = 0;
    bool linear = false, swizzled = false, depth = false;
    uint32_t w = 0, h = 0;  // host pixels
    float scale = 1, stretch = 1;
    GLuint tex = 0;
    bool drawn = false;           // the GL image holds pixels guest memory does not have yet
    bool upload_pending = false;  // guest memory holds pixels the GL image does not have yet
    uint64_t sig = 0, last_use = 0;
};

struct TargetKey {
    uint32_t data, gw, gh, format, pitch, flags;
    bool operator==(const TargetKey& o) const { return std::memcmp(this, &o, sizeof(*this)) == 0; }
};
struct KeyHash {
    template <typename T>
    size_t operator()(const T& k) const { return size_t(Hash(&k, sizeof(k))); }
};

struct Tex : Epoch {
    GLuint id = 0;
    GLenum target = GL_TEXTURE_2D;
    uint32_t total = 0, levels = 1;
    uint64_t sig = 0, palette = 0, last_use = 0;
    bool stale = false;
};

struct TexKey {
    uint32_t data, format, width, height, depth, levels, pitch, flags;
    uint64_t palette;
    bool operator==(const TexKey& o) const { return std::memcmp(this, &o, sizeof(*this)) == 0; }
};

struct SamplerKey {
    uint32_t mag, min, mip, addr_u, addr_v, addr_w, maxmip, aniso, lodbias, border, shadow, compare, levels;
    bool operator==(const SamplerKey& o) const { return std::memcmp(this, &o, sizeof(*this)) == 0; }
};

struct Program {
    GLuint id = 0;
    GLint attr[16];
};

struct ProgramJob {
    uint64_t key = 0, vkey = 0, pkey = 0;
    std::string vs, ps;
};

// GL state as last set, so a draw sends only what changed (each call costs Mesa a dirty flag and a revalidation)
struct GlState {
    int8_t cap[6];  // blend, depth test, stencil test, cull, polygon offset, scissor; -1 unknown
    GLenum blend_src = 0, blend_dst = 0, blend_eq = 0;
    float blend_color[4];
    uint32_t color_mask = ~0u;
    GLenum depth_func = 0;
    int depth_mask = -1;
    GLenum stencil_func = 0, sfail = 0, zfail = 0, zpass = 0;
    GLint stencil_ref = -1;
    GLuint stencil_mask = ~0u, stencil_write = ~0u;
    GLenum front_face = 0, polygon_mode = 0;
    float offset_factor = NAN;
    GLint scissor[4], viewport[4];
    GLuint program = ~0u;
    GLenum tex_target[8];
    GLuint tex[8], sampler[8];
    GLenum active = 0;
    GlState() { Forget(); }
    void Forget() {
        std::fill(std::begin(cap), std::end(cap), int8_t(-1));
        blend_src = blend_dst = blend_eq = 0;
        std::fill(std::begin(blend_color), std::end(blend_color), NAN);
        color_mask = ~0u;
        depth_func = 0;
        depth_mask = -1;
        stencil_func = sfail = zfail = zpass = 0;
        stencil_ref = -1;
        stencil_mask = stencil_write = ~0u;
        front_face = polygon_mode = 0;
        offset_factor = NAN;
        std::fill(std::begin(scissor), std::end(scissor), -1);
        std::fill(std::begin(viewport), std::end(viewport), -1);
        program = ~0u;
        ForgetTextures();
        std::fill(std::begin(sampler), std::end(sampler), ~0u);
    }
    void ForgetTextures() {
        std::fill(std::begin(tex_target), std::end(tex_target), GLenum(0));
        std::fill(std::begin(tex), std::end(tex), ~0u);
        active = 0;  // unknown: the next bind selects its unit
    }
    void Cap(int i, GLenum which, bool on) {
        if (cap[i] == int8_t(on)) return;
        cap[i] = int8_t(on);
        if (on) glEnable(which);
        else glDisable(which);
    }
    void Texture(int unit, GLenum target, GLuint id) {
        if (tex[unit] == id && tex_target[unit] == target) return;
        Active(unit);
        glBindTexture(target, id);
        tex[unit] = id;
        tex_target[unit] = target;
    }
    void Active(int unit) {
        if (active == GLenum(GL_TEXTURE0 + unit)) return;
        active = GLenum(GL_TEXTURE0 + unit);
        glActiveTexture(active);
    }
    void Sampler(int unit, GLuint id) {
        if (sampler[unit] == id) return;
        sampler[unit] = id;
        glBindSampler(GLuint(unit), id);
    }
};

// a host vertex element (Assemble's DXGI format) as glVertexAttrib(I)Pointer takes it
struct AttribFormat {
    GLint size = 0;
    GLenum type = 0;
    bool normalized = false, integer = false;
};
AttribFormat AttribOf(uint8_t dxgi) {
    switch (dxgi) {
        case 2: return {4, GL_FLOAT};                       // R32G32B32A32_FLOAT
        case 6: return {3, GL_FLOAT};                       // R32G32B32_FLOAT
        case 16: return {2, GL_FLOAT};                      // R32G32_FLOAT
        case 41: return {1, GL_FLOAT};                      // R32_FLOAT
        case 87: return {GL_BGRA, GL_UNSIGNED_BYTE, true};  // B8G8R8A8_UNORM, D3DCOLOR
        case 28: return {4, GL_UNSIGNED_BYTE, true};        // R8G8B8A8_UNORM
        case 49: return {2, GL_UNSIGNED_BYTE, true};        // R8G8_UNORM
        case 61: return {1, GL_UNSIGNED_BYTE, true};        // R8_UNORM
        case 13: return {4, GL_SHORT, true};                // R16G16B16A16_SNORM
        case 37: return {2, GL_SHORT, true};                // R16G16_SNORM
        case 58: return {1, GL_SHORT, true};                // R16_SNORM
        case 14: return {4, GL_SHORT, false, true};         // R16G16B16A16_SINT
        case 38: return {2, GL_SHORT, false, true};         // R16G16_SINT
        case 59: return {1, GL_SHORT, false, true};         // R16_SINT
        case 42: return {1, GL_UNSIGNED_INT, false, true};  // R32_UINT, NORMPACKED3
        case 36: return {2, GL_UNSIGNED_SHORT, false, true};// R16G16_UINT
        default: return {};
    }
}

// time spent per 300 frames, logged with the frame count
struct GlPerf {
    uint64_t draw_ns = 0, assemble_ns = 0, upload_ns = 0, swap_ns = 0, readback_ns = 0, texture_ns = 0;
    uint64_t readbacks = 0, textures = 0, target_uploads = 0, converted = 0, raw = 0, bytes = 0, ubo_reused = 0;
    uint64_t tex_ns = 0, target_ns = 0, shader_ns = 0, state_ns = 0, gl_ns = 0, links = 0, layout_reused = 0;
    uint64_t skipped = 0, compile_wait_ns = 0;
};
inline uint64_t NowNs() {
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now().time_since_epoch())
                        .count());
}

// one stage's binding for a draw
struct Bound {
    GLuint id = 0;
    GLenum target = GL_TEXTURE_2D;
    uint32_t levels = 1;
    bool depth = false;
};

// a growing GL buffer written front to back and orphaned when full: what was written before the wrap stays with
// the draws that read it
struct Stream {
    GLenum kind = GL_ARRAY_BUFFER;
    GLuint id = 0;
    size_t size = 0, at = 0;
    uint64_t generation = 0;  // counts the orphanings: an offset from an older generation is gone
    void Init(GLenum k, size_t bytes) {
        kind = k;
        size = bytes;
        glGenBuffers(1, &id);
        glBindBuffer(kind, id);
        glBufferData(kind, GLsizeiptr(size), nullptr, GL_STREAM_DRAW);
    }
    // the offset the bytes landed at; reserve: room left after them that the GPU may read (a 3-component element
    // read as 4). The ring is only rewritten after an orphaning, so the range is written unsynchronised: no copy
    // and no wait for the draws still reading the earlier part.
    size_t Put(const void* p, size_t bytes, size_t align, size_t reserve = 0) {
        at = (at + align - 1) / align * align;
        if (kind != GL_ELEMENT_ARRAY_BUFFER) glBindBuffer(kind, id);  // the index buffer is VAO state, bound once
        const size_t need = bytes + reserve;
        if (need > size || at + need > size) {
            while (size < need) size *= 2;
            glBufferData(kind, GLsizeiptr(size), nullptr, GL_STREAM_DRAW);
            at = 0;
            generation++;
        }
        if (void* dst = glMapBufferRange(kind, GLintptr(at), GLsizeiptr(bytes),
                                         GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT | GL_MAP_INVALIDATE_RANGE_BIT)) {
            std::memcpy(dst, p, bytes);
            glUnmapBuffer(kind);
        } else {
            glBufferSubData(kind, GLintptr(at), GLsizeiptr(bytes), p);
        }
        const size_t off = at;
        at += need;
        return off;
    }
};

std::string HexKey(uint64_t k) {
    char s[17];
    std::snprintf(s, sizeof(s), "%016llx", (unsigned long long)k);
    return s;
}

const char* kPresentVs =
    "#version 430 core\n"
    "out vec2 uv;\n"
    "uniform vec4 rect;\n"  // source u, v, width, height
    "void main() {\n"
    "    vec2 p = vec2(float((gl_VertexID & 1) << 2), float((gl_VertexID & 2) << 1));\n"
    "    gl_Position = vec4(p - 1.0, 0.0, 1.0);\n"
    // window y runs up, the image's rows run down from its top: flip v
    "    uv = rect.xy + vec2(p.x * 0.5, 1.0 - p.y * 0.5) * rect.zw;\n"
    "}\n";
const char* kPresentFs =
    "#version 430 core\n"
    "in vec2 uv;\n"
    "out vec4 o;\n"
    "layout(binding = 0) uniform sampler2D img;\n"
    "layout(binding = 1) uniform sampler2D ramp;\n"
    "uniform int gamma;\n"
    "void main() {\n"
    "    vec3 c = texture(img, uv).rgb;\n"
    "    if (gamma != 0) c = vec3(texture(ramp, vec2(c.r * (255.0 / 256.0) + 0.5 / 256.0, 0.5)).r,\n"
    "                             texture(ramp, vec2(c.g * (255.0 / 256.0) + 0.5 / 256.0, 0.5)).g,\n"
    "                             texture(ramp, vec2(c.b * (255.0 / 256.0) + 0.5 / 256.0, 0.5)).b);\n"
    "    o = vec4(c, 1.0);\n"
    "}\n";

// ---------------------------------------------------------------------------------------------

class GlBackend final : public Backend {
public:
    ~GlBackend() override { Shutdown(); }

    bool Init(uint32_t width, uint32_t height) override;
    void Clear(const State& s, uint32_t count, const uint8_t* rects, uint32_t flags, uint32_t color, float z,
               uint32_t stencil) override;
    void Draw(const State& s, uint32_t prim, uint32_t start, uint32_t count, const uint8_t* indices) override;
    void Copy(const Surface& src, const Surface& dst, uint32_t count, uint32_t rects, uint32_t points) override;
    void Present(const Surface& front) override;
    void InvalidateMemory(uint32_t va, uint32_t size) override;
    void Sync(uint32_t data, uint32_t size) override;
    void SyncLate(uint32_t data) override { Sync(data, 0); }
    void Flush() override {
        if (Current()) glFlush();
    }
    void SetGamma(const uint8_t* ramp) override {
        std::memcpy(gamma_, ramp, sizeof(gamma_));
        gamma_dirty_ = true;
        gamma_on_ = false;
        for (int c = 0; c < 3; c++)
            for (int i = 0; i < 256; i++)
                if (std::abs(int(gamma_[c * 256 + i]) - i) > 1) gamma_on_ = true;
    }
    bool ClearPicturesInGuestMemory() const override { return true; }
    bool PicturesAtSurfaceBase() const override { return true; }

private:
    bool Current();
    void Shutdown();
    void UpdateScale();
    void SizeTarget(Target* t) const;
    bool CreateTargetTexture(Target* t);
    void DestroyTarget(Target* t);
    Target* EnsureTarget(const Surface& s, bool depth);
    Target* TargetAt(uint32_t data, bool depth);
    Target* SampledTarget(uint32_t data, bool depth, uint32_t w, uint32_t h);
    bool TargetCpuModified(Target& t);
    void UploadTarget(Target* t);
    bool ReadTarget(Target* t);
    bool BindTargets(const State& s, Target*& rt, Target*& ds);
    GLuint Framebuffer(GLuint color, GLuint depth);
    void InvalidateTextures(uint32_t va, uint32_t size);
    const uint32_t* ReadStagePalette(const State& s, int stage, const TextureDesc& d, uint64_t& hash);
    bool EnsureTexture(const State& s, int stage, const TextureDesc& d, Bound& out, Target*& target);
    bool UploadTexture(Tex* t, const TextureDesc& d, const uint32_t* palette);
    GLuint Sampler(const State& s, int stage, const TexInfo& info, uint32_t levels, bool raw);
    GLuint FeedbackCopy(Target* t, int stage);
    uint64_t VertexKey(const State& s, const Assembled& a, bool prog, bool quad) const;
    std::string VertexSource(const State& s, const Assembled& a, bool prog, bool quad) const;
    GLuint CompileStage(const std::string& hlsl, gl::Stage stage);
    Program BuildProgram(const ProgramJob& job);
    void CompileLoop();
    void DrainCompiled();
    const Program* GetProgram(const State& s, const Assembled& a, bool prog, bool quad, const PixelKey& pk,
                              bool may_skip);
    void DeleteTexture(GLuint& id) {
        glDeleteTextures(1, &id);
        id = 0;
        gs_.ForgetTextures();  // a deleted id may come back for another texture
    }
    void FillConstants(const State& s, const std::array<TexInfo, 4>& info, bool prog, bool fixed_transform,
                       uint32_t gw, uint32_t gh, DrawConstants& c) const;
    void Sweep();

    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLContext context_ = EGL_NO_CONTEXT;
    EGLSurface surface_ = EGL_NO_SURFACE;
    std::thread::id owner_{};
    bool failed_ = false;
    bool s3tc_ = false;
    bool binary_cache_ = false;
    GLint ubo_align_ = 256;
    uint32_t width_ = 640, height_ = 480;  // the title's back buffer
    uint32_t out_w_ = 1280, out_h_ = 720;  // the window
    float scale_ = 1, stretch_ = 1;
    uint64_t frames_ = 0, draws_ = 0;
    std::filesystem::path cache_dir_;

    std::unordered_map<TargetKey, Target*, KeyHash> targets_;
    std::unordered_map<uint64_t, GLuint> fbos_;
    std::unordered_map<TexKey, Tex*, KeyHash> textures_;
    std::unordered_map<SamplerKey, GLuint, KeyHash> samplers_;
    std::unordered_map<uint64_t, GLuint> vs_cache_, ps_cache_;
    std::unordered_map<uint64_t, Program> programs_;
    struct PaletteMemo {
        uint32_t address = 0;
        size_t bytes = 0;
        uint64_t hash = 0;
        std::array<uint32_t, 256> colours{};
    };
    std::array<PaletteMemo, 4> palettes_{};
    std::array<GLuint, 4> feedback_{};
    std::array<uint32_t, 4> feedback_w_{}, feedback_h_{};
    std::array<GLenum, 4> feedback_fmt_{};

    GLuint vao_ = 0;
    Stream vertices_, indices_, uniforms_;
    uint32_t attribs_on_ = 0;  // vertex attribute arrays enabled in vao_
    uint64_t layout_key_ = 0;  // the attribute pointers set last (one buffer, offsets from its start), 0: unknown
    // the last constants written and where: a draw with the same ones reads them again
    std::array<float, 192 * 4> last_vc_{};
    size_t last_vc_off_ = SIZE_MAX, last_dc_off_ = SIZE_MAX, bound_vc_off_ = SIZE_MAX, bound_dc_off_ = SIZE_MAX;
    uint64_t last_vc_gen_ = UINT64_MAX, last_dc_gen_ = UINT64_MAX;
    DrawConstants last_dc_{};
    GlPerf perf_{};
    uint64_t perf_since_ = 0;
    GlState gs_;
    // the shader thread: its own context, sharing objects with context_
    EGLContext worker_ctx_ = EGL_NO_CONTEXT;
    std::thread worker_;
    std::mutex job_lock_;
    std::condition_variable job_cv_, done_cv_;
    std::deque<ProgramJob> jobs_;
    std::vector<std::pair<uint64_t, Program>> done_;
    std::unordered_set<uint64_t> pending_;  // render thread only
    uint64_t compile_ns_ = 0;               // under job_lock_
    int worker_state_ = 0;                  // under job_lock_: 1 running, -1 failed
    bool stop_ = false, async_ = false;
    GLuint white_[3] = {};  // 2D, cube, 3D
    GLuint present_prog_ = 0, frame_tex_ = 0, ramp_tex_ = 0, present_sampler_ = 0;
    GLint present_rect_ = -1, present_gamma_ = -1;
    uint32_t frame_w_ = 0, frame_h_ = 0;
    std::vector<uint8_t> frame_, scratch_;
    uint8_t gamma_[768];
    bool gamma_dirty_ = false, gamma_on_ = false;
    Assembled assembled_;
};

// ---------------------------------------------------------------------------------------------
// context

bool GlBackend::Init(uint32_t width, uint32_t height) {
    width_ = width ? width : 640;
    height_ = height ? height : 480;
    for (int i = 0; i < 256; i++) gamma_[i] = gamma_[256 + i] = gamma_[512 + i] = uint8_t(i);
    const app::Mode out = app::Output();
    out_w_ = out.width ? out.width : 1280;
    out_h_ = out.height ? out.height : 720;
    NWindow* win = nwindowGetDefault();
    nwindowSetDimensions(win, out_w_, out_h_);

    display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display_ == EGL_NO_DISPLAY || !eglInitialize(display_, nullptr, nullptr)) {
        LOGE("gl: eglInitialize failed: %04X", eglGetError());
        return false;
    }
    // No EGL_ANDROID_blob_cache here: libEGL exports eglSetBlobCacheFuncsANDROID, but the Switch platform driver
    // leaves the hook empty and the call jumps to address 0. Mesa compiles every program again each run.
    if (!eglBindAPI(EGL_OPENGL_API)) {
        LOGE("gl: eglBindAPI(OpenGL) failed: %04X", eglGetError());
        Shutdown();
        return false;
    }
    static const EGLint config_attrs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                                          EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 0, EGL_STENCIL_SIZE, 0,
                                          EGL_NONE};
    EGLConfig config;
    EGLint configs = 0;
    if (!eglChooseConfig(display_, config_attrs, &config, 1, &configs) || !configs) {
        LOGE("gl: no RGBA8 EGL config: %04X", eglGetError());
        Shutdown();
        return false;
    }
    surface_ = eglCreateWindowSurface(display_, config, win, nullptr);
    if (surface_ == EGL_NO_SURFACE) {
        LOGE("gl: eglCreateWindowSurface failed: %04X", eglGetError());
        Shutdown();
        return false;
    }
    static const EGLint context_attrs[] = {EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR,
                                           EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR,
                                           EGL_CONTEXT_MAJOR_VERSION_KHR, 4,
                                           EGL_CONTEXT_MINOR_VERSION_KHR, 3,
                                           EGL_NONE};
    context_ = eglCreateContext(display_, config, EGL_NO_CONTEXT, context_attrs);
    if (context_ == EGL_NO_CONTEXT) {
        LOGE("gl: no OpenGL 4.3 core context: %04X", eglGetError());
        Shutdown();
        return false;
    }
    if (!eglMakeCurrent(display_, surface_, surface_, context_)) {
        LOGE("gl: eglMakeCurrent failed: %04X", eglGetError());
        Shutdown();
        return false;
    }
    if (!gladLoadGL()) {
        LOGE("gl: gladLoadGL failed");
        Shutdown();
        return false;
    }
    LOGR("gl: %s, %s, GL %s", reinterpret_cast<const char*>(glGetString(GL_VENDOR)),
         reinterpret_cast<const char*>(glGetString(GL_RENDERER)),
         reinterpret_cast<const char*>(glGetString(GL_VERSION)));
    GLint extensions = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &extensions);
    for (GLint i = 0; i < extensions; i++) {
        const char* e = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, GLuint(i)));
        if (e && (!std::strcmp(e, "GL_EXT_texture_compression_s3tc") || !std::strcmp(e, "GL_NV_texture_compression_s3tc")))
            s3tc_ = true;
    }
    GLint binary_formats = 0;
    glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &binary_formats);
    binary_cache_ = binary_formats > 0;
    glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &ubo_align_);
    if (ubo_align_ <= 0) ubo_align_ = 256;
    LOGR("gl: S3TC %s, program binaries %s, uniform alignment %d", s3tc_ ? "yes" : "no (decoded on the CPU)",
         binary_cache_ ? "yes" : "no", ubo_align_);

    cache_dir_ = app::ExeDir() / "cache" / "gl";
    std::error_code ec;
    std::filesystem::create_directories(cache_dir_, ec);

    // a second context sharing this one's objects, for the shader thread: a new program is translated, compiled
    // and linked there while the frames go on
    worker_ctx_ = eglCreateContext(display_, config, context_, context_attrs);
    if (worker_ctx_ != EGL_NO_CONTEXT) {
        worker_ = std::thread([this] { CompileLoop(); });
        std::unique_lock lock(job_lock_);
        done_cv_.wait(lock, [&] { return worker_state_ != 0; });
        async_ = worker_state_ == 1;
    }
    LOGR("gl: shaders compile %s", async_ ? "on their own thread" : "on the render thread");

    glGenVertexArrays(1, &vao_);
    glBindVertexArray(vao_);
    vertices_.Init(GL_ARRAY_BUFFER, 16u << 20);
    indices_.Init(GL_ELEMENT_ARRAY_BUFFER, 4u << 20);  // bound into vao_, which stays bound
    uniforms_.Init(GL_UNIFORM_BUFFER, 8u << 20);

    // stand-ins for a stage whose texture cannot be read
    const uint32_t white = 0xFFFFFFFFu;
    glGenTextures(3, white_);
    glBindTexture(GL_TEXTURE_2D, white_[0]);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &white);
    glBindTexture(GL_TEXTURE_CUBE_MAP, white_[1]);
    for (int f = 0; f < 6; f++)
        glTexImage2D(GLenum(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f), 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &white);
    glBindTexture(GL_TEXTURE_3D, white_[2]);
    glTexImage3D(GL_TEXTURE_3D, 0, GL_RGBA8, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &white);

    // the window blit
    auto stage = [](GLenum kind, const char* src) {
        const GLuint sh = glCreateShader(kind);
        glShaderSource(sh, 1, &src, nullptr);
        glCompileShader(sh);
        GLint ok = 0;
        glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[1024] = {};
            glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
            LOGE("gl: present shader: %s", log);
        }
        return sh;
    };
    const GLuint pvs = stage(GL_VERTEX_SHADER, kPresentVs), pfs = stage(GL_FRAGMENT_SHADER, kPresentFs);
    present_prog_ = glCreateProgram();
    glAttachShader(present_prog_, pvs);
    glAttachShader(present_prog_, pfs);
    glLinkProgram(present_prog_);
    glDeleteShader(pvs);
    glDeleteShader(pfs);
    GLint linked = 0;
    glGetProgramiv(present_prog_, GL_LINK_STATUS, &linked);
    if (!linked) {
        LOGE("gl: the present program did not link");
        Shutdown();
        return false;
    }
    present_rect_ = glGetUniformLocation(present_prog_, "rect");
    present_gamma_ = glGetUniformLocation(present_prog_, "gamma");
    glGenTextures(1, &ramp_tex_);
    glBindTexture(GL_TEXTURE_2D, ramp_tex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glGenSamplers(1, &present_sampler_);
    glSamplerParameteri(present_sampler_, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glSamplerParameteri(present_sampler_, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glSamplerParameteri(present_sampler_, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(present_sampler_, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glProvokingVertex(GL_FIRST_VERTEX_CONVENTION);  // flat shading takes the first vertex, as D3D does
    glEnable(GL_CLIP_DISTANCE0);  // the user clip planes and the z clip, every draw (no other pass turns them off)
    glEnable(GL_CLIP_DISTANCE1);
    glCullFace(GL_BACK);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    eglSwapInterval(display_, 1);

    // a black first frame, so the applet's last picture does not linger while the game boots
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    eglSwapBuffers(display_, surface_);

    UpdateScale();
    LOGR("gl: back buffer %ux%u drawn at %ux%u (scale %.3f, stretch %.3f), output %ux%u", width_, height_,
         uint32_t(std::lround(width_ * scale_ * stretch_)), uint32_t(std::lround(height_ * scale_)), scale_, stretch_,
         out_w_, out_h_);

    // the draws come from the render thread: hand the context over
    eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    owner_ = {};
    return true;
}

bool GlBackend::Current() {
    if (failed_ || context_ == EGL_NO_CONTEXT) return false;
    const auto me = std::this_thread::get_id();
    if (owner_ == me) return true;
    if (!eglMakeCurrent(display_, surface_, surface_, context_)) {
        LOG_FIRST(4, "gl: eglMakeCurrent on a new thread failed: %04X", eglGetError());
        return false;
    }
    owner_ = me;
    return true;
}

void GlBackend::Shutdown() {
    if (display_ == EGL_NO_DISPLAY) return;
    if (worker_.joinable()) {
        {
            std::lock_guard lock(job_lock_);
            stop_ = true;
        }
        job_cv_.notify_all();
        worker_.join();
    }
    async_ = false;
    if (worker_ctx_ != EGL_NO_CONTEXT) {
        eglDestroyContext(display_, worker_ctx_);
        worker_ctx_ = EGL_NO_CONTEXT;
    }
    if (context_ != EGL_NO_CONTEXT) {
        eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroyContext(display_, context_);
        context_ = EGL_NO_CONTEXT;
    }
    if (surface_ != EGL_NO_SURFACE) {
        eglDestroySurface(display_, surface_);
        surface_ = EGL_NO_SURFACE;
    }
    eglTerminate(display_);
    display_ = EGL_NO_DISPLAY;
}

void GlBackend::UpdateScale() {
    scale_ = app::RenderScale(height_);
    stretch_ = app::RenderStretch(width_, height_);
}

// ---------------------------------------------------------------------------------------------
// render targets

void GlBackend::SizeTarget(Target* t) const {
    t->w = std::clamp(uint32_t(std::lround(double(t->gw) * t->scale * t->stretch)), 1u, 4096u);
    t->h = std::clamp(uint32_t(std::lround(double(t->gh) * t->scale)), 1u, 4096u);
}

bool GlBackend::CreateTargetTexture(Target* t) {
    while (glGetError() != GL_NO_ERROR) {
    }  // only this allocation's error below
    glGenTextures(1, &t->tex);
    glBindTexture(GL_TEXTURE_2D, t->tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, t->depth ? GL_DEPTH24_STENCIL8 : GL_RGBA8, GLsizei(t->w), GLsizei(t->h));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    if (glGetError() != GL_NO_ERROR) {
        LOGE("gl: could not make a %ux%u %s target", t->w, t->h, t->depth ? "depth" : "colour");
        DeleteTexture(t->tex);
        t->tex = 0;
        return false;
    }
    return true;
}

void GlBackend::DestroyTarget(Target* t) {
    for (auto it = fbos_.begin(); it != fbos_.end();) {
        if (GLuint(it->first >> 32) == t->tex || GLuint(it->first & 0xFFFFFFFFu) == t->tex) {
            glDeleteFramebuffers(1, &it->second);
            it = fbos_.erase(it);
        } else {
            ++it;
        }
    }
    if (t->tex) DeleteTexture(t->tex);
    delete t;
}

Target* GlBackend::EnsureTarget(const Surface& s, bool depth) {
    TextureDesc d;
    if (!DescribeSurface(s, d) || !d.width || !d.height || d.width > 4096 || d.height > 4096) return nullptr;
    TargetKey key{d.data, d.width, d.height, d.format, d.pitch, uint32_t(depth) | uint32_t(d.linear) << 1};
    if (auto it = targets_.find(key); it != targets_.end()) {
        Target* t = it->second;
        if (t->scale != scale_ || t->stretch != stretch_) {
            // the output's size changed: draw this target at the new one, its contents are gone
            GLuint old = t->tex;
            t->tex = 0;
            for (auto f = fbos_.begin(); f != fbos_.end();) {
                if (GLuint(f->first >> 32) == old || GLuint(f->first & 0xFFFFFFFFu) == old) {
                    glDeleteFramebuffers(1, &f->second);
                    f = fbos_.erase(f);
                } else {
                    ++f;
                }
            }
            DeleteTexture(old);
            t->scale = scale_;
            t->stretch = stretch_;
            SizeTarget(t);
            if (!CreateTargetTexture(t)) {
                targets_.erase(it);
                delete t;
                return nullptr;
            }
            t->drawn = false;
            t->upload_pending = !depth;
        }
        t->header = s.header;
        t->size = s.size;
        t->last_use = frames_ + 1;
        if (!depth && (t->upload_pending || TargetCpuModified(*t))) {
            UploadTarget(t);
            t->upload_pending = false;
        }
        return t;
    }
    Target* t = new Target();
    t->data = d.data;
    t->size = s.size;
    t->header = s.header;
    t->guest_format = d.format;
    t->gw = d.width;
    t->gh = d.height;
    t->pitch = d.pitch;
    t->linear = d.linear;
    t->swizzled = !d.linear;
    t->depth = depth;
    t->bytes = std::max<uint32_t>(1u, Format(d.format).bits / 8);
    t->mem_bytes = uint32_t(std::min<uint64_t>(LevelSize(d, 0), UINT32_MAX));
    t->scale = scale_;
    t->stretch = stretch_;
    t->last_use = frames_ + 1;
    SizeTarget(t);
    if (!CreateTargetTexture(t)) {
        delete t;
        return nullptr;
    }
    targets_[key] = t;
    RecordEpoch(*t);
    t->sig = t->mem_bytes ? MemSig(t->data, t->mem_bytes) : 0;
    LOG_FIRST(64, "gl: %s target %08X %ux%u fmt %02X drawn at %ux%u", depth ? "depth" : "colour", t->data, t->gw,
              t->gh, t->guest_format, t->w, t->h);
    // guest memory may already hold the picture (a CPU-written front buffer): start from it
    if (!depth) UploadTarget(t);
    return t;
}

Target* GlBackend::TargetAt(uint32_t data, bool depth) {
    Target* best = nullptr;
    for (auto& [key, t] : targets_)
        if (t->data == data && t->depth == depth && (!best || t->last_use > best->last_use)) best = t;
    return best;
}

Target* GlBackend::SampledTarget(uint32_t data, bool depth, uint32_t w, uint32_t h) {
    Target* best = nullptr;
    for (auto& [key, t] : targets_)
        if (t->data == data && t->depth == depth && t->gw == w && t->gh == h && (!best || t->last_use > best->last_use))
            best = t;
    return best;
}

bool GlBackend::TargetCpuModified(Target& t) {
    if (!DirtySince(t)) return false;
    if (!t.depth && t.mem_bytes > 0 && t.mem_bytes <= (8u << 20)) {
        const uint64_t cur = MemSig(t.data, t.mem_bytes);
        if (cur == t.sig) {
            RecordEpoch(t);
            return false;
        }
        t.sig = cur;
    }
    return true;
}

// guest pixels into the GL image, nearest-scaled to the host size (vulkan.cpp UploadTarget)
void GlBackend::UploadTarget(Target* t) {
    if (!t || t->depth || !t->tex) return;
    const bool valid = t->data && t->size && mem::IsCommitted(t->data);
    const uint64_t span = t->swizzled ? uint64_t(t->gw) * t->gh * t->bytes : uint64_t(t->gh) * t->pitch;
    if (!valid || span > uint64_t(t->size) + 4096 || !mem::IsCommitted(uint32_t(t->data + span - 1))) return;
    const uint8_t* guest = static_cast<const uint8_t*>(kernel::HostPtr(t->data));
    const uint32_t gw = t->gw, gh = t->gh;
    perf_.target_uploads++;
    std::vector<uint8_t> src(size_t(gw) * gh * 4, 0);
    for (uint32_t y = 0; y < gh; y++)
        for (uint32_t x = 0; x < gw; x++) {
            const uint32_t off = t->swizzled ? SwizzleOffset(x, y, gw, gh) * t->bytes : y * t->pitch + x * t->bytes;
            uint8_t* o = &src[(size_t(y) * gw + x) * 4];
            if (t->bytes >= 4) {
                std::memcpy(o, guest + off, 4);
            } else if (t->bytes == 2) {
                uint16_t c;
                std::memcpy(&c, guest + off, 2);
                o[0] = uint8_t((c & 31) * 255 / 31);
                o[1] = uint8_t(((c >> 5) & 63) * 255 / 63);
                o[2] = uint8_t(((c >> 11) & 31) * 255 / 31);
                o[3] = 255;
            }
        }
    scratch_.resize(size_t(t->w) * t->h * 4);
    std::vector<uint32_t> sx(t->w);
    for (uint32_t x = 0; x < t->w; x++) sx[x] = std::min(gw - 1, uint32_t(uint64_t(x) * gw / t->w));
    for (uint32_t y = 0; y < t->h; y++) {
        const uint32_t sy = std::min(gh - 1, uint32_t(uint64_t(y) * gh / t->h));
        const uint8_t* srow = &src[size_t(sy) * gw * 4];
        uint8_t* drow = &scratch_[size_t(y) * t->w * 4];
        for (uint32_t x = 0; x < t->w; x++) std::memcpy(drow + size_t(x) * 4, srow + size_t(sx[x]) * 4, 4);
    }
    glBindTexture(GL_TEXTURE_2D, t->tex);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, GLsizei(t->w), GLsizei(t->h), GL_BGRA, GL_UNSIGNED_BYTE, scratch_.data());
    RecordEpoch(*t);
    t->sig = t->mem_bytes ? MemSig(t->data, t->mem_bytes) : 0;
    t->drawn = false;
}

// the GL image into guest memory (vulkan.cpp ReadTarget)
bool GlBackend::ReadTarget(Target* t) {
    if (!t || !t->drawn || !t->tex) return false;
    if (t->depth) {
        t->drawn = false;
        RecordEpoch(*t);
        return false;
    }
    const uint64_t t0 = NowNs();
    perf_.readbacks++;
    const GLuint fbo = Framebuffer(t->tex, 0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
    scratch_.resize(size_t(t->w) * t->h * 4);
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glReadPixels(0, 0, GLsizei(t->w), GLsizei(t->h), GL_BGRA, GL_UNSIGNED_BYTE, scratch_.data());
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    WriteGuestSurface(t->data, t->size, scratch_.data(), t->w, t->h, t->w * 4, t->gw, t->gh, t->pitch, t->swizzled,
                      t->bytes);
    InvalidateTextures(t->data, t->mem_bytes);
    t->drawn = false;
    RecordEpoch(*t);
    t->sig = t->mem_bytes ? MemSig(t->data, t->mem_bytes) : 0;
    perf_.readback_ns += NowNs() - t0;
    return true;
}

GLuint GlBackend::Framebuffer(GLuint color, GLuint depth) {
    const uint64_t key = uint64_t(color) << 32 | depth;
    if (auto it = fbos_.find(key); it != fbos_.end()) return it->second;
    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    if (color) {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        glReadBuffer(GL_COLOR_ATTACHMENT0);
    } else {
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
    }
    if (depth) glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, depth, 0);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE) LOG_FIRST(8, "gl: framebuffer %u/%u incomplete: %04X", color, depth, status);
    fbos_[key] = fbo;
    return fbo;
}

bool GlBackend::BindTargets(const State& s, Target*& rt, Target*& ds) {
    rt = EnsureTarget(s.rt, false);
    ds = s.zs.data || s.zs.header ? EnsureTarget(s.zs, true) : nullptr;
    // one extent for the pass, as the Vulkan renderer: a depth buffer of another size is left out
    if (rt && ds && (rt->w != ds->w || rt->h != ds->h)) {
        LOG_FIRST(8, "gl: depth %08X %ux%u dropped for target %08X %ux%u", ds->data, ds->gw, ds->gh, rt->data, rt->gw,
                  rt->gh);
        ds = nullptr;
    }
    if (!rt && !ds) return false;
    glBindFramebuffer(GL_FRAMEBUFFER, Framebuffer(rt ? rt->tex : 0, ds ? ds->tex : 0));
    return true;
}

void GlBackend::InvalidateTextures(uint32_t va, uint32_t size) {
    const uint64_t end = uint64_t(va) + std::max<uint32_t>(size, 1);
    for (auto& [key, t] : textures_)
        if (uint64_t(t->data) < end && uint64_t(t->data) + std::max<uint32_t>(t->total, 1) > va) t->stale = true;
}

void GlBackend::InvalidateMemory(uint32_t va, uint32_t size) {
    if (!Current()) return;
    const uint64_t end = uint64_t(va) + size;
    for (auto it = targets_.begin(); it != targets_.end();) {
        Target* t = it->second;
        if (uint64_t(t->data) < end && uint64_t(t->data) + std::max<uint32_t>(t->mem_bytes, 1) > va) {
            DestroyTarget(t);
            it = targets_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = textures_.begin(); it != textures_.end();) {
        Tex* t = it->second;
        if (uint64_t(t->data) < end && uint64_t(t->data) + std::max<uint32_t>(t->total, 1) > va) {
            DeleteTexture(t->id);
            delete t;
            it = textures_.erase(it);
        } else {
            ++it;
        }
    }
}

void GlBackend::Sync(uint32_t data, uint32_t) {
    if (!Current()) return;
    for (auto& [key, t] : targets_) {
        if (t->depth) continue;
        if (data == t->data || (data >= t->data && data < t->data + std::max(t->size, t->mem_bytes))) {
            // the title wrote guest memory after the last GPU use: do not replace it with stale pixels
            if (!DirtySince(*t)) ReadTarget(t);
            return;
        }
    }
}

// ---------------------------------------------------------------------------------------------
// textures

const uint32_t* GlBackend::ReadStagePalette(const State& s, int stage, const TextureDesc& d, uint64_t& hash) {
    constexpr uint32_t kFmtP8 = 0x0B;
    hash = 0;
    const uint32_t header = s.palettes[size_t(stage)];
    if (d.format != kFmtP8 || !header) return nullptr;
    const uint32_t address = mem::VirtualFromPhysical(kernel::R32(header + 4));
    const size_t entries = 256u >> std::min(kernel::R32(header) >> 30, 2u);
    const size_t bytes = entries * sizeof(uint32_t);
    if (!address || uint64_t(address) + bytes > (1ull << 32) || !mem::IsCommitted(address) ||
        !mem::IsCommitted(address + uint32_t(bytes - 1)))
        return nullptr;
    PaletteMemo& memo = palettes_[size_t(stage)];
    const auto* source = kernel::HostPtr(address);
    if (memo.address != address || memo.bytes != bytes || std::memcmp(memo.colours.data(), source, bytes)) {
        std::memcpy(memo.colours.data(), source, bytes);
        std::fill(memo.colours.begin() + entries, memo.colours.end(), 0u);
        memo.address = address;
        memo.bytes = bytes;
        memo.hash = Hash(memo.colours.data(), sizeof(memo.colours));
    }
    hash = memo.hash;
    return memo.colours.data();
}

bool GlBackend::UploadTexture(Tex* t, const TextureDesc& d, const uint32_t* palette) {
    struct Timed {
        GlPerf& p;
        uint64_t t0 = NowNs();
        ~Timed() { p.texture_ns += NowNs() - t0; p.textures++; }
    } timed{perf_};
    const FormatInfo& f = Format(d.format);
    if (f.host == Host::None) return false;
    const uint8_t* guest = static_cast<const uint8_t*>(kernel::HostPtr(d.data));
    glBindTexture(t->target, t->id);
    glTexParameteri(t->target, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(t->target, GL_TEXTURE_MAX_LEVEL, GLint(d.levels - 1));
    const bool compressed = f.host == Host::BC1 || f.host == Host::BC2 || f.host == Host::BC3;
    std::vector<uint8_t> px, decoded;
    const uint32_t faces = d.cube ? 6 : 1;
    for (uint32_t face = 0; face < faces; face++)
        for (uint32_t level = 0; level < d.levels; level++) {
            const uint32_t w = std::max(1u, d.width >> level), h = std::max(1u, d.height >> level);
            const uint32_t depth = std::max(1u, d.depth >> level);
            uint32_t pitch = 0;
            DecodeLevel(d, level, face, guest, palette, px, pitch);
            if (px.empty()) continue;
            const GLenum target = d.cube ? GLenum(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face) : t->target;
            if (compressed && s3tc_) {
                const GLenum fmt = f.host == Host::BC1   ? GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
                                   : f.host == Host::BC2 ? GL_COMPRESSED_RGBA_S3TC_DXT3_EXT
                                                         : GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
                if (t->target == GL_TEXTURE_3D)
                    glCompressedTexImage3D(target, GLint(level), fmt, GLsizei(w), GLsizei(h), GLsizei(depth), 0,
                                           GLsizei(px.size()), px.data());
                else
                    glCompressedTexImage2D(target, GLint(level), fmt, GLsizei(w), GLsizei(h), 0, GLsizei(px.size()),
                                           px.data());
                continue;
            }
            const uint8_t* data = px.data();
            GLenum internal = GL_RGBA8, format = GL_BGRA, type = GL_UNSIGNED_BYTE;
            uint32_t bpp = 4;
            if (compressed) {
                DecodeBc(px.data(), w, h * depth, f.host, decoded);
                data = decoded.data();
                format = GL_RGBA;
                pitch = w * 4;
            } else if (f.host == Host::R32F) {
                internal = f.depth ? GL_DEPTH_COMPONENT32F : GL_R32F;
                format = f.depth ? GL_DEPTH_COMPONENT : GL_RED;
                type = GL_FLOAT;
                bpp = 4;
            } else if (f.host == Host::R16Unorm) {
                internal = f.depth ? GL_DEPTH_COMPONENT16 : GL_R16;
                format = f.depth ? GL_DEPTH_COMPONENT : GL_RED;
                type = GL_UNSIGNED_SHORT;
                bpp = 2;
            }
            glPixelStorei(GL_UNPACK_ROW_LENGTH, pitch && pitch != w * bpp ? GLint(pitch / bpp) : 0);
            if (t->target == GL_TEXTURE_3D)
                glTexImage3D(target, GLint(level), GLint(internal), GLsizei(w), GLsizei(h), GLsizei(depth), 0, format,
                             type, data);
            else
                glTexImage2D(target, GLint(level), GLint(internal), GLsizei(w), GLsizei(h), 0, format, type, data);
        }
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    RecordEpoch(*t);
    t->sig = MemSig(d.data, t->total);
    t->stale = false;
    return true;
}

// the texture a stage samples: a render target of its size at its address, else the guest texture decoded
bool GlBackend::EnsureTexture(const State& s, int stage, const TextureDesc& d, Bound& out, Target*& target) {
    target = nullptr;
    const FormatInfo& f = Format(d.format);
    if (!d.cube && d.depth == 1 && !f.compressed) {
        if (Target* t = SampledTarget(d.data, f.depth, d.width, d.height)) {
            if (!t->depth && t->upload_pending) {
                UploadTarget(t);
                t->upload_pending = false;
            }
            t->last_use = frames_ + 1;
            target = t;
            out.id = t->tex;
            out.target = GL_TEXTURE_2D;
            out.levels = 1;
            out.depth = t->depth;
            return true;
        }
    }
    if (!mem::IsCommitted(d.data) || d.width > 4096 || d.height > 4096) return false;
    const uint32_t total = uint32_t(std::min<uint64_t>(TotalSize(d), UINT32_MAX));
    if (total && !mem::IsCommitted(d.data + total - 1)) return false;
    uint64_t palette_hash = 0;
    const uint32_t* palette = ReadStagePalette(s, stage, d, palette_hash);
    const TexKey key{d.data, d.format, d.width, d.height, d.depth, d.levels, d.pitch,
                     uint32_t(d.cube) | uint32_t(d.linear) << 1, palette_hash};
    Tex* t = nullptr;
    if (auto it = textures_.find(key); it != textures_.end()) {
        t = it->second;
        bool reload = t->stale;
        if (!reload && DirtySince(*t)) {
            const uint64_t sig = MemSig(d.data, t->total);
            if (sig != t->sig) reload = true;
            else RecordEpoch(*t);
        }
        if (reload && !UploadTexture(t, d, palette)) return false;
    } else {
        t = new Tex();
        t->data = d.data;
        t->total = total;
        t->levels = d.levels;
        t->palette = palette_hash;
        t->target = d.cube ? GL_TEXTURE_CUBE_MAP : d.depth > 1 ? GL_TEXTURE_3D : GL_TEXTURE_2D;
        glGenTextures(1, &t->id);
        if (!UploadTexture(t, d, palette)) {
            DeleteTexture(t->id);
            delete t;
            return false;
        }
        textures_[key] = t;
    }
    t->last_use = frames_ + 1;
    out.id = t->id;
    out.target = t->target;
    out.levels = t->levels;
    out.depth = f.depth;
    return true;
}

GLuint GlBackend::Sampler(const State& s, int stage, const TexInfo& info, uint32_t levels, bool raw) {
    const auto& t = s.tss[size_t(stage)];
    SamplerKey key{};
    if (raw) {
        key.mag = key.min = key.mip = 0;
        key.addr_u = key.addr_v = key.addr_w = 3;
        key.shadow = 2;  // marks the plain point sampler
    } else {
        key.mag = t[kTssMagFilter];
        key.min = t[kTssMinFilter];
        key.mip = levels > 1 ? t[kTssMipFilter] : 0;
        key.addr_u = t[kTssAddressU];
        key.addr_v = t[kTssAddressV];
        key.addr_w = t[kTssAddressW];
        key.maxmip = t[kTssMaxMipLevel];
        key.aniso = (key.mag == kTexfAnisotropic || key.min == kTexfAnisotropic)
                        ? std::clamp<uint32_t>(t[kTssMaxAnisotropy], 1, 16)
                        : 1;
        key.lodbias = t[kTssMipLodBias];
        key.border = t[kTssBorderColor];
        key.shadow = info.shadow ? 1 : 0;
        key.compare = info.shadow ? ReverseCompare(s.rs[kRsShadowFunc]) : 0;
        if (info.shadow) key.aniso = 1;
    }
    key.levels = levels;
    if (auto it = samplers_.find(key); it != samplers_.end()) return it->second;
    GLuint sm = 0;
    glGenSamplers(1, &sm);
    auto lin = [](uint32_t f) { return f >= kTexfLinear; };
    const bool an = key.aniso > 1;
    const bool mag = an || lin(key.mag), min = an || lin(key.min);
    GLenum min_filter = min ? GL_LINEAR : GL_NEAREST;
    if (key.mip && levels > 1)
        min_filter = min ? (an || key.mip == kTexfLinear ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_NEAREST)
                         : (key.mip == kTexfLinear ? GL_NEAREST_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_NEAREST);
    glSamplerParameteri(sm, GL_TEXTURE_MAG_FILTER, mag ? GL_LINEAR : GL_NEAREST);
    glSamplerParameteri(sm, GL_TEXTURE_MIN_FILTER, GLint(min_filter));
    glSamplerParameteri(sm, GL_TEXTURE_WRAP_S, GLint(AddressMode(key.addr_u)));
    glSamplerParameteri(sm, GL_TEXTURE_WRAP_T, GLint(AddressMode(key.addr_v)));
    glSamplerParameteri(sm, GL_TEXTURE_WRAP_R, GLint(AddressMode(key.addr_w)));
    if (!raw) {
        glSamplerParameterf(sm, GL_TEXTURE_LOD_BIAS, Bits(key.lodbias));
        glSamplerParameterf(sm, GL_TEXTURE_MIN_LOD, float(key.maxmip));
        if (!key.mip) glSamplerParameterf(sm, GL_TEXTURE_MAX_LOD, float(key.maxmip));
        float border[4];
        Color(key.border, border);
        glSamplerParameterfv(sm, GL_TEXTURE_BORDER_COLOR, border);
        if (an) glSamplerParameterf(sm, 0x84FE /* GL_TEXTURE_MAX_ANISOTROPY */, float(key.aniso));
        if (key.shadow) {
            glSamplerParameteri(sm, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
            glSamplerParameteri(sm, GL_TEXTURE_COMPARE_FUNC, GLint(CompareFunc(key.compare)));
        }
    }
    samplers_[key] = sm;
    return sm;
}

// sampling the target the draw renders into is undefined in GL: give the stage a copy
GLuint GlBackend::FeedbackCopy(Target* t, int stage) {
    const GLenum fmt = t->depth ? GL_DEPTH24_STENCIL8 : GL_RGBA8;
    GLuint& copy = feedback_[size_t(stage)];
    if (!copy || feedback_w_[size_t(stage)] != t->w || feedback_h_[size_t(stage)] != t->h ||
        feedback_fmt_[size_t(stage)] != fmt) {
        if (copy) DeleteTexture(copy);
        glGenTextures(1, &copy);
        glBindTexture(GL_TEXTURE_2D, copy);
        glTexStorage2D(GL_TEXTURE_2D, 1, fmt, GLsizei(t->w), GLsizei(t->h));
        feedback_w_[size_t(stage)] = t->w;
        feedback_h_[size_t(stage)] = t->h;
        feedback_fmt_[size_t(stage)] = fmt;
    }
    glCopyImageSubData(t->tex, GL_TEXTURE_2D, 0, 0, 0, 0, copy, GL_TEXTURE_2D, 0, 0, 0, 0, GLsizei(t->w),
                       GLsizei(t->h), 1);
    LOG_FIRST(8, "gl: target %08X sampled while drawn into, copied", t->data);
    return copy;
}

// ---------------------------------------------------------------------------------------------
// shaders

GLuint GlBackend::CompileStage(const std::string& hlsl, gl::Stage stage) {
    // the GLSL is kept on the SD card by the HLSL's hash: the translation is the slow part on this CPU
    const uint64_t h = Hash(hlsl.data(), hlsl.size()) ^ (stage == gl::Stage::Vertex ? 0x5653ull : 0x5053ull);
    const std::filesystem::path file = cache_dir_ / (HexKey(h) + (stage == gl::Stage::Vertex ? ".vert" : ".frag"));
    std::string glsl;
    if (std::ifstream in{file, std::ios::binary}) {
        glsl.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    const bool cached = !glsl.empty();
    if (!cached) {
        const auto t0 = std::chrono::steady_clock::now();
        glsl = gl::HlslToGlsl(hlsl, stage);
        if (glsl.empty()) return 0;
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        LOG_FIRST(32, "gl: %s shader %s translated in %.1f ms", stage == gl::Stage::Vertex ? "vertex" : "pixel",
                  HexKey(h).c_str(), ms);
        if (std::ofstream out{file, std::ios::binary}) out << glsl;
    }
    const GLuint sh = glCreateShader(stage == gl::Stage::Vertex ? GL_VERTEX_SHADER : GL_FRAGMENT_SHADER);
    const char* src = glsl.c_str();
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048] = {};
        glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
        LOG_FIRST(8, "gl: Mesa refused %s shader %s: %s", stage == gl::Stage::Vertex ? "vertex" : "pixel",
                  HexKey(h).c_str(), log);
        glDeleteShader(sh);
        if (cached) {
            std::error_code ec;
            std::filesystem::remove(file, ec);
        }
        return 0;
    }
    return sh;
}

uint64_t GlBackend::VertexKey(const State& s, const Assembled& a, bool prog, bool quad) const {
    if (prog && !s.vs->hash) s.vs->hash = Hash(s.vs->program.data(), s.vs->program.size() * 4) | 1;
    const FixedKey fk = prog ? FixedKey{} : MakeFixedKey(s);
    const uint8_t tag = prog ? 1 : 0;
    uint64_t key = Hash(&tag, sizeof(tag));
    if (prog) key = Hash(&s.vs->hash, sizeof(s.vs->hash), key);
    else key = Hash(&fk, sizeof(fk), key);
    key = Hash(&a.regs, sizeof(a.regs), key);
    key = Hash(&a.decode, sizeof(a.decode), key);
    key = Hash(&a.pretransformed, sizeof(a.pretransformed), key);
    if (quad) key ^= 0xC3C30000ull;  // the QuadHlsl variant: its extra output feeds the quad pixel shader's input
    return key;
}

std::string GlBackend::VertexSource(const State& s, const Assembled& a, bool prog, bool quad) const {
    const FixedKey fk = prog ? FixedKey{} : MakeFixedKey(s);
    std::string src = prog ? VertexProgramHlsl(s.vs->program, a.regs, a.decode, false)
                           : FixedVertexHlsl(a.regs, a.pretransformed, a.decode, fk);
    // the distant-city depth scale, as the Vulkan renderer applies it (vulkan.cpp VertexShaderFor)
    constexpr char kDepthScale[] = "    o.pos.z *= zparams.w;\n";
    for (const char* tail : {"    o.pos = q;\n", "    o.pos = cp;\n"}) {
        const size_t at = src.find(tail);
        if (at != std::string::npos) src.insert(at + std::strlen(tail), kDepthScale);
    }
    if (quad) src = QuadHlsl(std::move(src));
    return src;
}

// Translates (or reads the GLSL cache), compiles and links one program in whichever context is current: the
// compile thread's, or the render thread's when there is no compile thread. Only one of them ever calls this.
Program GlBackend::BuildProgram(const ProgramJob& job) {
    GLuint vs = 0, ps = 0;
    if (auto it = vs_cache_.find(job.vkey); it != vs_cache_.end()) vs = it->second;
    else vs = vs_cache_[job.vkey] = CompileStage(job.vs, gl::Stage::Vertex);
    if (auto it = ps_cache_.find(job.pkey); it != ps_cache_.end()) ps = it->second;
    else ps = ps_cache_[job.pkey] = CompileStage(job.ps, gl::Stage::Fragment);
    if (!vs || !ps) return Program{};
    const uint64_t key = job.key;
    Program p;
    std::fill(std::begin(p.attr), std::end(p.attr), -1);
    p.id = glCreateProgram();
    const std::filesystem::path file = cache_dir_ / (HexKey(key) + ".bin");
    bool linked = false;
    if (binary_cache_) {
        if (std::ifstream in{file, std::ios::binary}) {
            std::vector<char> blob((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (blob.size() > 4) {
                GLenum format;
                std::memcpy(&format, blob.data(), 4);
                glProgramBinary(p.id, format, blob.data() + 4, GLsizei(blob.size() - 4));
                GLint ok = 0;
                glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
                linked = ok != 0;
            }
        }
    }
    if (!linked) {
        glAttachShader(p.id, vs);
        glAttachShader(p.id, ps);
        if (binary_cache_) glProgramParameteri(p.id, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
        glLinkProgram(p.id);
        GLint ok = 0;
        glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
        glDetachShader(p.id, vs);
        glDetachShader(p.id, ps);
        if (!ok) {
            char log[2048] = {};
            glGetProgramInfoLog(p.id, sizeof(log), nullptr, log);
            LOG_FIRST(8, "gl: program %s did not link: %s", HexKey(key).c_str(), log);
            glDeleteProgram(p.id);
            return Program{};
        }
        if (binary_cache_) {
            GLint length = 0;
            glGetProgramiv(p.id, GL_PROGRAM_BINARY_LENGTH, &length);
            if (length > 0) {
                std::vector<char> blob(size_t(length) + 4);
                GLenum format = 0;
                glGetProgramBinary(p.id, length, nullptr, &format, blob.data() + 4);
                std::memcpy(blob.data(), &format, 4);
                if (std::ofstream out{file, std::ios::binary}) out.write(blob.data(), std::streamsize(blob.size()));
            }
        }
    }
    for (int r = 0; r < 16; r++) {
        char name[8];
        std::snprintf(name, sizeof(name), "i_v%d", r);
        p.attr[r] = glGetAttribLocation(p.id, name);
        if (p.attr[r] < 0) {
            std::snprintf(name, sizeof(name), "ri_v%d", r);
            p.attr[r] = glGetAttribLocation(p.id, name);
        }
    }
    return p;
}

void GlBackend::CompileLoop() {
    if (!eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, worker_ctx_)) {
        LOGE("gl: the shader thread cannot use its context (%04X): shaders compile on the render thread",
             eglGetError());
        std::lock_guard lock(job_lock_);
        worker_state_ = -1;
        done_cv_.notify_all();
        return;
    }
    {
        std::lock_guard lock(job_lock_);
        worker_state_ = 1;
    }
    done_cv_.notify_all();
    for (;;) {
        ProgramJob job;
        {
            std::unique_lock lock(job_lock_);
            job_cv_.wait(lock, [&] { return stop_ || !jobs_.empty(); });
            if (stop_) break;
            job = std::move(jobs_.front());
            jobs_.pop_front();
        }
        const uint64_t t0 = NowNs();
        Program p = BuildProgram(job);
        glFlush();  // the objects reach the render thread's context complete
        const uint64_t ns = NowNs() - t0;
        {
            std::lock_guard lock(job_lock_);
            done_.emplace_back(job.key, p);
            compile_ns_ += ns;
        }
        done_cv_.notify_all();
    }
    eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
}

void GlBackend::DrainCompiled() {
    std::lock_guard lock(job_lock_);
    for (auto& [key, p] : done_) {
        programs_[key] = p;
        pending_.erase(key);
    }
    done_.clear();
}

// The program for a draw. A missing one goes to the compile thread; a draw into the frame itself is then skipped
// (a moment of missing geometry instead of a stalled frame), while a draw into another target waits for it, since
// such a target (a reflection, a shadow map, a texture the title renders once) may never be drawn again.
const Program* GlBackend::GetProgram(const State& s, const Assembled& a, bool prog, bool quad, const PixelKey& pk,
                                     bool may_skip) {
    const uint64_t vkey = VertexKey(s, a, prog, quad);
    const uint64_t pkey = Hash(&pk, sizeof(pk));
    const uint64_t key = Hash(&pkey, sizeof(pkey), vkey);
    if (!pending_.empty()) DrainCompiled();
    if (auto it = programs_.find(key); it != programs_.end()) return it->second.id ? &it->second : nullptr;
    if (!pending_.count(key)) {
        perf_.links++;
        ProgramJob job{key, vkey, pkey, VertexSource(s, a, prog, quad), PixelHlsl(pk)};
        if (!async_) {
            const uint64_t t0 = NowNs();
            programs_[key] = BuildProgram(job);
            perf_.compile_wait_ns += NowNs() - t0;
            const Program& p = programs_[key];
            return p.id ? &p : nullptr;
        }
        pending_.insert(key);
        {
            std::lock_guard lock(job_lock_);
            jobs_.push_back(std::move(job));
        }
        job_cv_.notify_one();
    }
    if (may_skip) {
        perf_.skipped++;
        return nullptr;
    }
    const uint64_t t0 = NowNs();
    {
        std::unique_lock lock(job_lock_);
        done_cv_.wait(lock, [&] {
            for (const auto& d : done_)
                if (d.first == key) return true;
            return false;
        });
    }
    perf_.compile_wait_ns += NowNs() - t0;
    DrainCompiled();
    auto it = programs_.find(key);
    return it != programs_.end() && it->second.id ? &it->second : nullptr;
}

// ---------------------------------------------------------------------------------------------
// draws

void GlBackend::FillConstants(const State& s, const std::array<TexInfo, 4>& info, bool prog, bool fixed_transform,
                              uint32_t gw, uint32_t gh, DrawConstants& c) const {
    c = {};
    c.surf[0] = float(gw);
    c.surf[1] = float(gh);
    c.surf[2] = 1.0f / s.zscale;
    if (s.rs[kRsFogEnable]) {
        if (s.fog_full) {
            c.fog[0] = -2e9f;
            c.fog[1] = -1e9f;
            c.fog[3] = kFogTableLinear;
        } else if (prog && s.rs[kRsFogTableMode] == kFogTableNone) {
            c.fog[0] = 1.0f;
            c.fog[3] = kFogTableLinear;
        } else {
            c.fog[0] = Bits(s.rs[kRsFogStart]);
            c.fog[1] = Bits(s.rs[kRsFogEnd]);
            c.fog[2] = Bits(s.rs[kRsFogDensity]);
            c.fog[3] = float(s.rs[kRsFogTableMode]);
        }
    }
    Color(s.rs[kRsFogColor], c.fog_color);
    c.misc[0] = float(SimpleState(s, kMAlphaRef) & 0xFF);
    c.misc[1] = SimpleState(s, kMAlphaTestEnable) ? float(CompareOpIndex(SimpleState(s, kMAlphaFunc))) : kAlphaTestAlways;
    c.misc[2] = float(CompareOpIndex(s.rs[kRsShadowFunc]));
    c.misc[3] = s.rs[kRsSpecularEnable] ? 1.0f : 0.0f;
    for (int i = 0; i < 8; i++) {
        Color(SimpleState(s, kMPsConstant0 + i * 4), c.pc[i * 2]);
        Color(SimpleState(s, kMPsConstant1 + i * 4), c.pc[i * 2 + 1]);
    }
    Color(SimpleState(s, kMPsFinalConstant0), c.pc[16]);
    Color(SimpleState(s, kMPsFinalConstant1), c.pc[17]);
    Color(s.rs[kRsTextureFactor], c.tfactor);
    for (int i = 0; i < 4; i++) {
        const auto& ts = s.tss[size_t(i)];
        c.bump[i][0] = Bits(ts[kTssBumpEnvMat00]);
        c.bump[i][1] = Bits(ts[kTssBumpEnvMat01]);
        c.bump[i][2] = Bits(ts[kTssBumpEnvMat10]);
        c.bump[i][3] = Bits(ts[kTssBumpEnvMat11]);
        c.bumpl[i][0] = Bits(ts[kTssBumpEnvLScale]);
        c.bumpl[i][1] = Bits(ts[kTssBumpEnvLOffset]);
    }
    if (fixed_transform) {
        float wv[16], wvp[16], full[16];
        MatMul(s.transforms[256].data(), s.transforms[2].data(), wv);
        MatMul(wv, s.transforms[3].data(), wvp);
        const auto& v = s.viewport;
        const float sx = v.w ? float(v.w) / gw : 1;
        const float sy = v.h ? float(v.h) / gh : 1;
        const float ox = (2.0f * v.x + v.w) / gw - 1;
        const float oy = 1 - (2.0f * v.y + v.h) / gh;
        const float vpm[16] = {sx, 0, 0, 0, 0, sy, 0, 0, 0, 0, v.max_z - v.min_z, 0, ox, oy, v.min_z, 1};
        MatMul(wvp, vpm, full);
        Transpose(full, c.wvp);
        Transpose(wv, c.wv);
        float n[16] = {};
        InverseTranspose3x3(wv, n);
        Transpose(n, c.wvn);
        for (int t = 0; t < 4; t++) Transpose(s.transforms[16 + size_t(t)].data(), c.tm[t]);
        std::memcpy(c.mat, s.material.data(), sizeof(float) * 16);
        c.mat[4][0] = s.material[16];
        Color(s.rs[kRsAmbient], c.amb);
        const FixedKey fk = MakeFixedKey(s);
        for (int i = 0; i < 8; i++) {
            if (!((fk.types >> (i * 2)) & 3)) continue;
            float f[26];
            std::memcpy(f, s.lights[size_t(i)].data(), sizeof(f));
            for (int j = 0; j < 4; j++) {
                c.lt[i][0][j] = f[1 + j];
                c.lt[i][1][j] = f[5 + j];
                c.lt[i][2][j] = f[9 + j];
            }
            const float* pos = f + 13;
            const float* dir = f + 16;
            const float* vm = s.transforms[2].data();
            for (int j = 0; j < 3; j++) {
                c.lt[i][3][j] = pos[0] * vm[j] + pos[1] * vm[4 + j] + pos[2] * vm[8 + j] + vm[12 + j];
                c.lt[i][4][j] = dir[0] * vm[j] + dir[1] * vm[4 + j] + dir[2] * vm[8 + j];
            }
            c.lt[i][3][3] = f[19];
            c.lt[i][4][3] = f[20];
            c.lt[i][5][0] = f[21];
            c.lt[i][5][1] = f[22];
            c.lt[i][5][2] = f[23];
            c.lt[i][6][0] = std::cos(f[24] * 0.5f);
            c.lt[i][6][1] = std::cos(f[25] * 0.5f);
        }
    }
    std::memcpy(c.vdef, s.vdef, sizeof(c.vdef));
    c.zclips[0] = s.zclip[0];
    c.zclips[1] = s.zclip[1];
    c.zclips[2] = s.zclip_on && prog ? 1.0f : 0.0f;
    c.zparams[3] = prog && s.rs[kRsZEnable] != kZUseW ? s.program_depth_scale : 1.0f;
    for (int i = 0; i < 4; i++) {
        if (info[size_t(i)].flags & kTexTarget) {
            c.rtshift[i] = (!prog || ReadsViewportOffset(s.vs->program)) ? -0.5f : 0.0f;
            constexpr float kOpen = 1e9f;
            c.rtclip[i][0] = c.rtclip[i][1] = -kOpen;
            c.rtclip[i][2] = c.rtclip[i][3] = kOpen;
        }
    }
}

void GlBackend::Draw(const State& s, uint32_t prim, uint32_t start, uint32_t count, const uint8_t* indices) {
    if (!Current()) return;
    // a program's point sprites under the fixed-function stages take stage 3's texture (vulkan.cpp Draw)
    if (prim == 1 && (s.vs_handle & 1) && s.vs && !s.vs->program.empty() && !s.ps && s.rs[kRsPointSpriteEnable] &&
        s.tss[3][kTssColorOp] != 1) {
        State moved = s;
        moved.tss[0] = s.tss[3];
        moved.textures[0] = s.textures[3];
        moved.palettes[0] = s.palettes[3];
        for (int i = 1; i < 4; i++) {
            moved.tss[i][kTssColorOp] = 1;
            moved.tss[i][kTssAlphaOp] = 1;
            moved.textures[i] = 0;
        }
        Draw(moved, prim, start, count, indices);
        return;
    }
    const uint64_t t_draw = NowNs();
    Assembled& a = assembled_;
    // the guest's vertices as they are where GL can read them, decoded in the vertex shader (as vulkan.cpp)
    const bool assembled = Assemble(s, prim, start, count, indices, a);
    perf_.assemble_ns += NowNs() - t_draw;
    if (!assembled || !a.vertex_count || (!a.index_count && !a.draw_count) || !a.buffer_count) return;
    draws_++;
    (a.vertices.empty() ? perf_.raw : perf_.converted)++;

    const bool prog = (s.vs_handle & 1) && s.vs && !s.vs->program.empty();
    const bool fixed_transform = !prog && !a.pretransformed;
    // up to a quad with no depth test: it may be a pass over the whole target (QuadHlsl), in both stages
    const bool quad = count <= 4 && !s.rs[kRsZEnable] && a.topology != Topology::Points;
    uint64_t t_mark = NowNs();

    std::array<TexInfo, 4> info{};
    std::array<TextureDesc, 4> descs{};
    std::array<Bound, 4> bound{};
    std::array<Target*, 4> sampled{};
    for (int i = 0; i < 4; i++) {
        if (!s.textures[size_t(i)] || !Describe(s.textures[size_t(i)], descs[size_t(i)])) continue;
        const TextureDesc& d = descs[size_t(i)];
        if (!d.width || !d.height) continue;
        info[size_t(i)].kind = d.cube ? kTexCube : d.depth > 1 ? kTex3D : kTex2D;
        info[size_t(i)].rect = d.linear ? 1 : 0;
        if (Format(d.format).depth) info[size_t(i)].shadow = uint8_t(d.format == 0x2C || d.format == 0x30 ? 2 : 1);
        if (!EnsureTexture(s, i, d, bound[size_t(i)], sampled[size_t(i)])) continue;
        if (sampled[size_t(i)]) info[size_t(i)].flags |= kTexTarget;
    }

    perf_.tex_ns += NowNs() - t_mark;
    t_mark = NowNs();
    Target* rt = nullptr;
    Target* ds = nullptr;
    const bool targets = BindTargets(s, rt, ds);
    perf_.target_ns += NowNs() - t_mark;
    if (!targets) return;
    for (int i = 0; i < 4; i++)
        if (sampled[size_t(i)] && (sampled[size_t(i)] == rt || sampled[size_t(i)] == ds))
            bound[size_t(i)].id = FeedbackCopy(sampled[size_t(i)], i);

    PixelKey pk = MakePixelKey(s, info.data());
    pk.quad = quad ? 1 : 0;
    t_mark = NowNs();
    // a missing program may only be skipped for a draw into the frame-sized targets (GetProgram)
    const bool frame_target = rt && rt->gw == width_ && rt->gh == height_;
    const Program* program = GetProgram(s, a, prog, quad, pk, frame_target);
    perf_.shader_ns += NowNs() - t_mark;
    if (!program) return;
    t_mark = NowNs();

    // constants
    const uint32_t gw = rt ? rt->gw : ds->gw, gh = rt ? rt->gh : ds->gh;
    const uint32_t host_w = rt ? rt->w : ds->w, host_h = rt ? rt->h : ds->h;
    DrawConstants c;
    FillConstants(s, info, prog, fixed_transform, gw, gh, c);
    c.tscale[0] = float(host_w) / float(std::max(1u, gw));
    c.tscale[1] = float(host_h) / float(std::max(1u, gh));
    if (a.topology == Topology::Points) c.surf[3] = c.tscale[0];
    else if (a.topology == Topology::Lines) c.surf[3] = -c.tscale[0];
    c.tscale[2] = 1.0f;  // the output is the frame's own 16:9: no 2D squeeze
    c.tscale[3] = 0.0f;  // the console's single shadow compare
    for (int i = 0; i < 4; i++)
        if (descs[size_t(i)].width) {
            c.texsize[i][0] = float(descs[size_t(i)].width);
            c.texsize[i][1] = float(descs[size_t(i)].height);
        }
    perf_.state_ns += NowNs() - t_mark;
    // constants: most draws repeat the last draw's, which are then read where they already are
    const uint64_t t_upload = NowNs();
    size_t vc_off = last_vc_off_;
    if (last_vc_gen_ != uniforms_.generation || std::memcmp(last_vc_.data(), s.vsc.data(), sizeof(last_vc_)) != 0) {
        vc_off = uniforms_.Put(s.vsc.data(), sizeof(s.vsc), size_t(ubo_align_));
        std::memcpy(last_vc_.data(), s.vsc.data(), sizeof(last_vc_));
        last_vc_off_ = vc_off;
        last_vc_gen_ = uniforms_.generation;
    } else {
        perf_.ubo_reused++;
    }
    size_t dc_off = last_dc_off_;
    if (last_dc_gen_ != uniforms_.generation || std::memcmp(&last_dc_, &c, sizeof(c)) != 0) {
        dc_off = uniforms_.Put(&c, sizeof(c), size_t(ubo_align_));
        last_dc_ = c;
        last_dc_off_ = dc_off;
        last_dc_gen_ = uniforms_.generation;
        // the DC write may have orphaned the ring under the VC block
        if (last_vc_gen_ != uniforms_.generation) {
            vc_off = uniforms_.Put(s.vsc.data(), sizeof(s.vsc), size_t(ubo_align_));
            last_vc_off_ = vc_off;
            last_vc_gen_ = uniforms_.generation;
        }
    } else {
        perf_.ubo_reused++;
    }
    if (vc_off != bound_vc_off_ || dc_off != bound_dc_off_) {
        glBindBufferRange(GL_UNIFORM_BUFFER, 0, uniforms_.id, GLintptr(vc_off), GLsizeiptr(sizeof(s.vsc)));
        glBindBufferRange(GL_UNIFORM_BUFFER, 1, uniforms_.id, GLintptr(dc_off), GLsizeiptr(sizeof(c)));
        bound_vc_off_ = vc_off;
        bound_dc_off_ = dc_off;
    }

    // geometry: Assemble's buffers (the guest's own vertex bytes, or the float4 copy) and its elements
    glBindVertexArray(vao_);
    size_t vb_off[16] = {};
    // One buffer (most draws) goes at a multiple of its stride and is drawn from a base vertex: the attribute
    // pointers then stay as they are from draw to draw, and Mesa keeps its vertex state instead of rebuilding it.
    const bool single = a.buffer_count == 1 && a.buffers[0].stride;
    int32_t base = 0;
    if (single) {
        const size_t stride = a.buffers[0].stride;
        const size_t off = vertices_.Put(a.buffers[0].src, a.buffers[0].bytes, stride, 16);
        base = int32_t(off / stride);
        perf_.bytes += a.buffers[0].bytes;
    } else {
        for (uint32_t b = 0; b < a.buffer_count; b++) {
            vb_off[b] = vertices_.Put(a.buffers[b].src, a.buffers[b].bytes, 16, 16);
            perf_.bytes += a.buffers[b].bytes;
        }
    }
    uint64_t layout = 0;
    if (single) {
        layout = Hash(&a.regs, sizeof(a.regs), uint64_t(a.buffers[0].stride) * 0x9E3779B97F4A7C15ull + 1);
        for (int r = 0; r < 16; r++)
            if ((a.regs >> r) & 1) {
                const uint32_t v = uint32_t(a.elements[size_t(r)].format) | uint32_t(a.elements[size_t(r)].offset) << 8 |
                                   uint32_t(program->attr[r] & 0xFF) << 24;
                layout = Hash(&v, sizeof(v), layout);
            }
        layout |= 1;
    }
    glBindBuffer(GL_ARRAY_BUFFER, vertices_.id);
    uint32_t want = 0;
    if (single && layout == layout_key_) {
        want = attribs_on_;
        perf_.layout_reused++;
    } else for (int r = 0; r < 16; r++) {
        const GLint loc = program->attr[r];
        if (!((a.regs >> r) & 1) || loc < 0) continue;
        const VertexElement& e = a.elements[size_t(r)];
        const AttribFormat f = AttribOf(e.format);
        if (!f.size || e.buffer >= a.buffer_count) continue;
        const GLsizei stride = GLsizei(a.buffers[e.buffer].stride);
        const void* at = reinterpret_cast<const void*>(vb_off[e.buffer] + e.offset);
        if (f.integer) glVertexAttribIPointer(GLuint(loc), f.size, f.type, stride, at);
        else glVertexAttribPointer(GLuint(loc), f.size, f.type, f.normalized ? GL_TRUE : GL_FALSE, stride, at);
        want |= 1u << loc;
    }
    layout_key_ = single ? layout : 0;
    for (uint32_t changed = want ^ attribs_on_; changed; changed &= changed - 1) {
        const GLuint loc = GLuint(std::countr_zero(changed));
        if ((want >> loc) & 1) glEnableVertexAttribArray(loc);
        else glDisableVertexAttribArray(loc);
    }
    attribs_on_ = want;
    size_t ib_off = 0;
    if (a.index_count) {
        const size_t bytes = size_t(a.index_count) * (a.index16 ? 2 : 4);
        ib_off = indices_.Put(a.index_src, bytes, 4);
        perf_.bytes += bytes;
    }
    perf_.upload_ns += NowNs() - t_upload;
    t_mark = NowNs();

    // textures: units 0..3 the stages, 4..7 the same images through a plain sampler (gl_shaders.cpp). Uploads
    // since the last draw bound their textures on unit 0, which is therefore set again.
    gs_.tex[0] = ~0u;
    for (int i = 0; i < 4; i++) {
        const TexInfo& ti = info[size_t(i)];
        Bound b = bound[size_t(i)];
        if (!b.id) {
            b.target = ti.kind == kTexCube ? GL_TEXTURE_CUBE_MAP : ti.kind == kTex3D ? GL_TEXTURE_3D : GL_TEXTURE_2D;
            b.id = white_[ti.kind == kTexCube ? 1 : ti.kind == kTex3D ? 2 : 0];
            b.levels = 1;
        }
        gs_.Texture(i, b.target, b.id);
        gs_.Sampler(i, Sampler(s, i, ti, b.levels, false));
        gs_.Texture(4 + i, b.target, b.id);
        gs_.Sampler(4 + i, Sampler(s, i, ti, b.levels, true));
    }
    gs_.Active(0);  // uploads outside the draws bind on unit 0

    if (gs_.program != program->id) {
        glUseProgram(program->id);
        gs_.program = program->id;
    }

    // render state, each part sent only when it changed
    if (gs_.viewport[2] != GLint(host_w) || gs_.viewport[3] != GLint(host_h) || gs_.viewport[0] || gs_.viewport[1]) {
        glViewport(0, 0, GLsizei(host_w), GLsizei(host_h));
        gs_.viewport[0] = gs_.viewport[1] = 0;
        gs_.viewport[2] = GLint(host_w);
        gs_.viewport[3] = GLint(host_h);
    }
    const float sx = float(host_w) / float(std::max(1u, gw)), sy = float(host_h) / float(std::max(1u, gh));
    int32_t x0 = s.scissor_count ? int32_t(float(s.scissors[0]) * sx) : int32_t(float(s.viewport.x) * sx);
    int32_t y0 = s.scissor_count ? int32_t(float(s.scissors[1]) * sy) : int32_t(float(s.viewport.y) * sy);
    int32_t x1 = s.scissor_count ? int32_t(float(s.scissors[2]) * sx) : int32_t(float(s.viewport.x + s.viewport.w) * sx);
    int32_t y1 = s.scissor_count ? int32_t(float(s.scissors[3]) * sy) : int32_t(float(s.viewport.y + s.viewport.h) * sy);
    x0 = std::clamp(x0, 0, int32_t(host_w));
    x1 = std::clamp(x1, 0, int32_t(host_w));
    y0 = std::clamp(y0, 0, int32_t(host_h));
    y1 = std::clamp(y1, 0, int32_t(host_h));
    gs_.Cap(5, GL_SCISSOR_TEST, true);
    const GLint box[4] = {x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};  // GL row 0 is the guest's top row
    if (std::memcmp(box, gs_.scissor, sizeof(box)) != 0) {
        glScissor(box[0], box[1], box[2], box[3]);
        std::memcpy(gs_.scissor, box, sizeof(box));
    }

    const bool blend = SimpleState(s, kMBlendEnable) != 0;
    gs_.Cap(0, GL_BLEND, blend);
    if (blend) {
        const GLenum src = BlendFactor(SimpleState(s, kMSrcBlend)), dst = BlendFactor(SimpleState(s, kMDestBlend));
        if (src != gs_.blend_src || dst != gs_.blend_dst) {
            glBlendFunc(src, dst);
            gs_.blend_src = src;
            gs_.blend_dst = dst;
        }
        const GLenum eq = BlendEquation(SimpleState(s, kMBlendOp));
        if (eq != gs_.blend_eq) {
            glBlendEquation(eq);
            gs_.blend_eq = eq;
        }
        float bc[4];
        Color(SimpleState(s, kMBlendColor), bc);
        if (std::memcmp(bc, gs_.blend_color, sizeof(bc)) != 0) {
            glBlendColor(bc[0], bc[1], bc[2], bc[3]);
            std::memcpy(gs_.blend_color, bc, sizeof(bc));
        }
    }
    const uint32_t cw = SimpleState(s, kMColorWriteEnable);
    const uint32_t mask = ((cw >> 16) & 1) | ((cw >> 8) & 1) << 1 | (cw & 1) << 2 | ((cw >> 24) & 1) << 3;
    if (mask != gs_.color_mask) {
        glColorMask(mask & 1, (mask >> 1) & 1, (mask >> 2) & 1, (mask >> 3) & 1);
        gs_.color_mask = mask;
    }

    const bool depth = ds && s.rs[kRsZEnable];
    gs_.Cap(1, GL_DEPTH_TEST, depth);
    const int depth_mask = depth && SimpleState(s, kMZWriteEnable) ? 1 : 0;
    if (depth) {
        const GLenum f = CompareFunc(SimpleState(s, kMZFunc));
        if (f != gs_.depth_func) {
            glDepthFunc(f);
            gs_.depth_func = f;
        }
    }
    if (depth_mask != gs_.depth_mask) {
        glDepthMask(depth_mask ? GL_TRUE : GL_FALSE);
        gs_.depth_mask = depth_mask;
    }
    const bool stencil = ds && s.rs[kRsStencilEnable];
    gs_.Cap(2, GL_STENCIL_TEST, stencil);
    if (stencil) {
        const GLenum f = CompareFunc(SimpleState(s, kMStencilFunc));
        const GLint ref = GLint(SimpleState(s, kMStencilRef) & 0xFF);
        const GLuint m = SimpleState(s, kMStencilMask) & 0xFF, wm = SimpleState(s, kMStencilWriteMask) & 0xFF;
        if (f != gs_.stencil_func || ref != gs_.stencil_ref || m != gs_.stencil_mask) {
            glStencilFunc(f, ref, m);
            gs_.stencil_func = f;
            gs_.stencil_ref = ref;
            gs_.stencil_mask = m;
        }
        if (wm != gs_.stencil_write) {
            glStencilMask(wm);
            gs_.stencil_write = wm;
        }
        const GLenum o1 = StencilOp(s.rs[kRsStencilFail]), o2 = StencilOp(SimpleState(s, kMStencilZFail)),
                     o3 = StencilOp(SimpleState(s, kMStencilPass));
        if (o1 != gs_.sfail || o2 != gs_.zfail || o3 != gs_.zpass) {
            glStencilOp(o1, o2, o3);
            gs_.sfail = o1;
            gs_.zfail = o2;
            gs_.zpass = o3;
        }
    }
    const uint32_t cull = s.rs[kRsCullMode];
    const bool culled = cull && a.topology == Topology::Triangles;
    gs_.Cap(3, GL_CULL_FACE, culled);
    if (culled) {
        // the Vulkan renderer's front face, mirrored: its framebuffer y runs down, GL's window y up
        const GLenum front = cull == kCullCw ? GL_CW : GL_CCW;
        if (front != gs_.front_face) {
            glFrontFace(front);
            gs_.front_face = front;
        }
    }
    const float slope = Bits(SimpleState(s, kMSlopeScale));
    const bool offset =
        a.topology == Topology::Triangles && SimpleState(s, kMSolidOffsetEnable) && std::isfinite(slope) && slope;
    gs_.Cap(4, GL_POLYGON_OFFSET_FILL, offset);
    if (offset && -slope != gs_.offset_factor) {
        glPolygonOffset(-slope, 0.0f);
        gs_.offset_factor = -slope;
    }
    const GLenum fill = s.rs[kRsFillMode] == 0x1B01 ? GL_LINE : GL_FILL;
    if (fill != gs_.polygon_mode) {
        glPolygonMode(GL_FRONT_AND_BACK, fill);
        gs_.polygon_mode = fill;
    }

    const GLenum mode = a.topology == Topology::Points ? GL_POINTS
                        : a.topology == Topology::Lines ? (a.strip ? GL_LINE_STRIP : GL_LINES)
                                                        : (a.strip ? GL_TRIANGLE_STRIP : GL_TRIANGLES);
    perf_.state_ns += NowNs() - t_mark;
    t_mark = NowNs();
    if (a.index_count)
        glDrawElementsBaseVertex(mode, GLsizei(a.index_count), a.index16 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT,
                                 reinterpret_cast<const void*>(ib_off), a.base_vertex + base);
    else
        glDrawArrays(mode, base, GLsizei(a.draw_count));
    perf_.gl_ns += NowNs() - t_mark;
    if (rt) rt->drawn = true;
    if (ds) ds->drawn = true;
    perf_.draw_ns += NowNs() - t_draw;
}

void GlBackend::Clear(const State& s, uint32_t count, const uint8_t* rects, uint32_t flags, uint32_t color, float z,
                      uint32_t stencil) {
    if (!Current()) return;
    Target* rt = nullptr;
    Target* ds = nullptr;
    if (!BindTargets(s, rt, ds)) return;
    const Target* sized = rt ? rt : ds;
    const uint32_t tw = sized->w, th = sized->h;
    const float sx = sized->gw ? float(tw) / float(sized->gw) : 1.0f;
    const float sy = sized->gh ? float(th) / float(sized->gh) : 1.0f;
    std::vector<std::array<int32_t, 4>> area;
    if (count && rects) {
        for (uint32_t i = 0; i < count && i < 256; i++) {
            int32_t rc[4];
            std::memcpy(rc, rects + size_t(i) * 16, sizeof(rc));
            area.push_back({std::clamp(int32_t(float(rc[0]) * sx), 0, int32_t(tw)),
                            std::clamp(int32_t(float(rc[1]) * sy), 0, int32_t(th)),
                            std::clamp(int32_t(float(rc[2]) * sx), 0, int32_t(tw)),
                            std::clamp(int32_t(float(rc[3]) * sy), 0, int32_t(th))});
        }
    } else {
        // a clear with no rects clears the current viewport, not the whole target (d3d12.cpp ClearTarget)
        const auto& v = s.viewport;
        area.push_back({std::clamp(int32_t(float(v.x) * sx), 0, int32_t(tw)),
                        std::clamp(int32_t(float(v.y) * sy), 0, int32_t(th)),
                        std::clamp(int32_t(float(v.x + v.w) * sx), 0, int32_t(tw)),
                        std::clamp(int32_t(float(v.y + v.h) * sy), 0, int32_t(th))});
    }
    GLbitfield mask = 0;
    if (rt && (flags & kClearTarget)) {
        mask |= GL_COLOR_BUFFER_BIT;
        // D3DCLEAR_TARGET_R 0x10, G 0x20, B 0x40, A 0x80
        glColorMask((flags & 0x10) != 0, (flags & 0x20) != 0, (flags & 0x40) != 0, (flags & 0x80) != 0);
        float col[4];
        Color(color, col);
        glClearColor(col[0], col[1], col[2], col[3]);
    }
    if (ds && (flags & kClearZ)) {
        mask |= GL_DEPTH_BUFFER_BIT;
        glDepthMask(GL_TRUE);
        glClearDepthf(std::clamp(z, 0.0f, 1.0f));
    }
    if (ds && (flags & kClearStencil)) {
        mask |= GL_STENCIL_BUFFER_BIT;
        glStencilMask(0xFF);
        glClearStencil(GLint(stencil & 0xFF));
    }
    if (!mask) return;
    glViewport(0, 0, GLsizei(tw), GLsizei(th));
    glEnable(GL_SCISSOR_TEST);
    for (const auto& r : area) {
        if (r[2] <= r[0] || r[3] <= r[1]) continue;
        glScissor(r[0], r[1], r[2] - r[0], r[3] - r[1]);
        glClear(mask);
    }
    gs_.Forget();  // the clear set masks, scissor and viewport of its own
    if (rt && (mask & GL_COLOR_BUFFER_BIT)) rt->drawn = true;
    if (ds && (mask & (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT))) ds->drawn = true;
}

void GlBackend::Copy(const Surface& src, const Surface& dst, uint32_t count, uint32_t rects, uint32_t points) {
    if (!Current()) return;
    auto virtual_data = [](const Surface& surface) {
        TextureDesc d;
        return DescribeSurface(surface, d) ? d.data : surface.data;
    };
    const uint32_t src_data = virtual_data(src), dst_data = virtual_data(dst);
    Target* src_t = TargetAt(src_data, false);
    Target* dst_t = TargetAt(dst_data, false);
    if (src_t && !DirtySince(*src_t)) ReadTarget(src_t);
    if (dst_t && dst_t != src_t && !DirtySince(*dst_t)) ReadTarget(dst_t);
    if (!CopySurfaceMemory(src, dst, count, rects, points)) reference::Copy(src, dst, count, rects, points);
    TextureDesc dd;
    InvalidateTextures(dst_data, DescribeSurface(dst, dd) ? uint32_t(std::min<uint64_t>(LevelSize(dd, 0), UINT32_MAX))
                                                          : dst.size);
    for (auto& [key, t] : targets_)
        if (!t->depth && t->data == dst_data) t->upload_pending = true;
}

// ---------------------------------------------------------------------------------------------
// presenting

void GlBackend::Present(const Surface& front) {
    if (!Current()) return;
    TextureDesc fd;
    const bool described = DescribeSurface(front, fd);
    const uint32_t front_data = described ? fd.data : front.data;
    Target* ft = nullptr;
    for (auto& [key, t] : targets_)
        if (!t->depth && t->data == front_data && (!described || (t->gw == fd.width && t->gh == fd.height)) &&
            (!ft || t->last_use > ft->last_use))
            ft = t;
    // Guest memory newer than the GPU image (a CPU-decoded movie frame, a lock or a copy) must win.
    const bool stale = ft && DirtySince(*ft);
    const bool direct = ft && ft->drawn && !stale;
    GLuint image = 0;
    if (direct) {
        image = ft->tex;
    } else {
        uint32_t w = 0, h = 0;
        if (reference::ReadRgba(front, frame_, w, h) && w && h) {
            if (!frame_tex_ || frame_w_ != w || frame_h_ != h) {
                if (frame_tex_) DeleteTexture(frame_tex_);
                glGenTextures(1, &frame_tex_);
                glBindTexture(GL_TEXTURE_2D, frame_tex_);
                glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, GLsizei(w), GLsizei(h));
                frame_w_ = w;
                frame_h_ = h;
            }
            glBindTexture(GL_TEXTURE_2D, frame_tex_);
            glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, GLsizei(w), GLsizei(h), GL_RGBA, GL_UNSIGNED_BYTE, frame_.data());
            image = frame_tex_;
        }
    }

    // the window: the picture's shape inside it, letterboxed or pillarboxed on black
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glViewport(0, 0, GLsizei(out_w_), GLsizei(out_h_));
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (image) {
        const float screen = float(out_w_) / float(out_h_);
        const app::Settings settings = app::Snapshot();
        const Picture picture = direct ? Picture::Unknown : front.picture;
        const PictureLayout layout = LayoutPicture(picture, app::AspectRatio(), settings.fmv_keep_aspect);
        uint32_t vw = out_w_, vh = out_h_;
        if (layout.aspect < screen) vw = uint32_t(std::lround(out_h_ * layout.aspect));
        else if (layout.aspect > screen) vh = uint32_t(std::lround(out_w_ / layout.aspect));
        glViewport(GLint((out_w_ - vw) / 2), GLint((out_h_ - vh) / 2), GLsizei(vw), GLsizei(vh));
        if (gamma_dirty_) {
            std::vector<uint8_t> ramp(256 * 4);
            for (int i = 0; i < 256; i++) {
                ramp[size_t(i) * 4 + 0] = gamma_[i];
                ramp[size_t(i) * 4 + 1] = gamma_[256 + i];
                ramp[size_t(i) * 4 + 2] = gamma_[512 + i];
                ramp[size_t(i) * 4 + 3] = 255;
            }
            glBindTexture(GL_TEXTURE_2D, ramp_tex_);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 1, GL_RGBA, GL_UNSIGNED_BYTE, ramp.data());
            gamma_dirty_ = false;
        }
        glUseProgram(present_prog_);
        glUniform4f(present_rect_, layout.uv[0], layout.uv[1], layout.uv[2], layout.uv[3]);
        glUniform1i(present_gamma_, gamma_on_ ? 1 : 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, image);
        glBindSampler(0, present_sampler_);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, ramp_tex_);
        glBindSampler(1, present_sampler_);
        glActiveTexture(GL_TEXTURE0);
        glBindVertexArray(vao_);
        for (uint32_t on = attribs_on_; on; on &= on - 1) glDisableVertexAttribArray(GLuint(std::countr_zero(on)));
        attribs_on_ = 0;
        layout_key_ = 0;
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    gs_.Forget();  // the window pass set its own program, textures and state
    const uint64_t t_swap = NowNs();
    eglSwapBuffers(display_, surface_);
    perf_.swap_ns += NowNs() - t_swap;
    bound_vc_off_ = bound_dc_off_ = SIZE_MAX;  // the present pass used no constants, but stay safe after a swap

    frames_++;
    if (frames_ % 300 == 0) {
        const uint64_t now = NowNs();
        const double wall = perf_since_ ? double(now - perf_since_) / 1e6 : 0;
        const double n = 300.0;
        LOGI("gl: frame %llu, %llu draws, %zu targets, %zu textures, %zu programs", (unsigned long long)frames_,
             (unsigned long long)draws_, targets_.size(), textures_.size(), programs_.size());
        LOGI("gl: per frame %.1f ms (%.1f fps): draws %.1f ms (assembly %.1f, upload %.1f), swap wait %.1f ms, "
             "%.0f KB geometry; %.1f raw / %.1f converted draws, %.0f%% constants reused",
             wall / n, wall > 0 ? n * 1000.0 / wall : 0.0, perf_.draw_ns / 1e6 / n, perf_.assemble_ns / 1e6 / n,
             perf_.upload_ns / 1e6 / n, perf_.swap_ns / 1e6 / n, perf_.bytes / 1024.0 / n, perf_.raw / n,
             perf_.converted / n,
             perf_.raw + perf_.converted ? 50.0 * perf_.ubo_reused / double(perf_.raw + perf_.converted) : 0.0);
        LOGI("gl: per frame %.2f readbacks (%.1f ms), %.2f texture loads (%.1f ms), %.2f target uploads",
             perf_.readbacks / n, perf_.readback_ns / 1e6 / n, perf_.textures / n, perf_.texture_ns / 1e6 / n,
             perf_.target_uploads / n);
        uint64_t compile_ns = 0;
        {
            std::lock_guard lock(job_lock_);
            compile_ns = compile_ns_;
            compile_ns_ = 0;
        }
        LOGI("gl: shaders per frame: %.1f ms on the shader thread, %.1f ms waited for, %.1f draws skipped meanwhile",
             compile_ns / 1e6 / n, perf_.compile_wait_ns / 1e6 / n, perf_.skipped / n);
        LOGI("gl: draw split per frame: textures %.1f ms, targets %.1f, shaders %.1f (%llu new programs), state %.1f, "
             "GL draw calls %.1f; %.0f%% vertex layouts reused",
             perf_.tex_ns / 1e6 / n, perf_.target_ns / 1e6 / n, perf_.shader_ns / 1e6 / n,
             (unsigned long long)perf_.links, perf_.state_ns / 1e6 / n, perf_.gl_ns / 1e6 / n,
             perf_.raw + perf_.converted ? 100.0 * perf_.layout_reused / double(perf_.raw + perf_.converted) : 0.0);
        perf_ = {};
        perf_since_ = now;
    }
    draws_ = 0;

    // the output may have changed size (settings are read once, but RenderScale follows render_percent)
    const float scale = app::RenderScale(height_), stretch = app::RenderStretch(width_, height_);
    if (std::fabs(scale - scale_) > 1e-4f || std::fabs(stretch - stretch_) > 1e-4f) {
        scale_ = scale;
        stretch_ = stretch;
        LOGR("gl: render scale %.3f, stretch %.3f", scale_, stretch_);
    }
    if (frames_ % 60 == 0) Sweep();
}

// targets and textures unused for ten seconds go
void GlBackend::Sweep() {
    for (auto it = targets_.begin(); it != targets_.end();) {
        Target* t = it->second;
        if (frames_ > t->last_use && frames_ - t->last_use > 600) {
            DestroyTarget(t);
            it = targets_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = textures_.begin(); it != textures_.end();) {
        Tex* t = it->second;
        if (frames_ > t->last_use && frames_ - t->last_use > 600) {
            DeleteTexture(t->id);
            delete t;
            it = textures_.erase(it);
        } else {
            ++it;
        }
    }
}

}  // namespace

std::unique_ptr<Backend> CreateGlBackend() { return std::make_unique<GlBackend>(); }

}  // namespace gpu
