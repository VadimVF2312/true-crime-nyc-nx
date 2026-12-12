#include "game_addresses.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

#include "core/dev_env.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

// Planar reflection fixes (USA 0x606F0):
//
// 1. Alpha-clear quad (0x247270): before each reflective surface, the game
//    clears framebuffer alpha (color write mask = alpha only, full-screen quad
//    with alpha = 0). 0x247270 checks a local cached blend mode at [ecx+4] and
//    skips disabling D3DRS_ALPHABLENDENABLE when that cache is 0. If the
//    preceding reflection scene left (SRC_ALPHA, INV_SRC_ALPHA) active, the
//    quad evaluates 0*0 + dst.a*(1-0) = dst.a and leaves earlier receivers'
//    alpha masks intact, stacking reflections up to 4x in the police garage.
//    Also, if [ecx+4] == 4, 0x247270 resets the color write mask to RGBA right
//    after setting it to alpha-only. Forcing [ecx+4] = 1 makes 0x247270 always
//    disable alpha blending while keeping the alpha-only write mask intact.
//
// 2. Mid-reflection depth loss (0x244080 / 0x2440F0): while rendering a planar
//    reflection scene into an offscreen 256x256 target with depth, a nested
//    offscreen pass (e.g. a 128x64 vehicle plate/decal target) switches render
//    targets and restores the reflection target through 0x244080. Because
//    0x244080 only attaches a depth surface when binding the backbuffer, the
//    rest of the reflection scene renders without depth testing and dark walls
//    overwrite earlier pillars and lights, making floor reflections flicker.
//    While inside 0x606F0 or the wet-road renderer (0x144250), re-binding the
//    active reflection colour target through 0x244080 restores its depth
//    surface via 0x2440F0.
//
// 3. Sharp vertical mirrors & distance cutoff (0x606F0): the Xbox release blurs
//    vertical mirrors (like the locker room mirror) using [receiver+0x98] > 0,
//    whereas PS2 shows a sharp reflection. 0x606F0 already has a native blur==0
//    fast path that skips the soften passes and composites the full 256x256
//    reflection. Multi-panel vertical mirrors (like the dojo) also have a per-panel
//    view-space Z cutoff at [parent->data+0x08] that drops distant panels until
//    you walk right up to them; setting it to 0.0f skips the cutoff. Both are
//    applied temporarily only for vertical mirrors (|normal.y| < 0.5), leaving
//    horizontal floors and the wet-road renderer (0x144250) untouched.

namespace {

thread_local uint32_t g_refl_nesting = 0;
thread_local bool g_in_road_reflection = false;
thread_local bool g_has_road_refl_plane = false;
thread_local float g_road_refl_plane[4] = {};
thread_local uint32_t g_oblique_cam = 0;
thread_local float g_oblique_refl_det = 0.0f;
thread_local float g_saved_proj_col2[4] = {};
thread_local uint32_t g_last_rt_data = 0;
thread_local uint32_t g_refl_rt_data = 0;
thread_local uint32_t g_refl_ds_struct = 0;

void RestoreObliqueProjection(uint8_t *base) {
    if (!g_oblique_cam) return;
    const uint32_t proj = g_oblique_cam + 0x340u;
    for (int r = 0; r < 4; ++r) {
        X86_MEMF32(proj + static_cast<uint32_t>(r * 16 + 8)) = g_saved_proj_col2[r];
    }
    g_oblique_cam = 0;
}

bool IsVerticalReceiver(const X86Context &ctx, uint8_t *base, uint32_t receiver) {
    uint32_t node = receiver;
    if (!X86_MEM32(node + 0x2C)) {
        const uint32_t parent = X86_MEM32(node + 0x24);
        if (parent) node = parent;
    }
    uint32_t matrix = node + 0x40;
    if (X86_MEM32(node + 0x28)) {
        X86Context transform_ctx = ctx;
        matrix = (ctx.esp & ~0xFu) - 0x40;
        transform_ctx.esp = matrix;
        transform_ctx.ecx = node;
        kernel::CallGuest(transform_ctx, TC_ADDR(0x21EC70), {matrix});
    }
    const float ny = X86_MEMF32(matrix + 0x14);
    return std::fabs(ny) < 0.5f;
}

} // namespace

X86_EXTERN_FUNC(__imp__sub_00247270);
X86_FUNC(sub_00247270) {
    const uint32_t cached_blend = X86_MEM32(ctx.ecx + 4);
    if (cached_blend == 0 || cached_blend == 4) {
        X86_MEM32(ctx.ecx + 4) = 1;
    }
    __imp__sub_00247270(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_002440F0);
X86_FUNC(sub_002440F0) {
    if (g_refl_nesting > 0) {
        const uint32_t ds_struct = X86_MEM32(ctx.esp + 4);
        const uint8_t enable = X86_MEM8(ctx.esp + 12);
        if (enable && ds_struct && g_last_rt_data) {
            g_refl_rt_data = g_last_rt_data;
            g_refl_ds_struct = ds_struct;
        }
    }
    __imp__sub_002440F0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00244080);
X86_FUNC(sub_00244080) {
    const uint32_t rt_struct = X86_MEM32(ctx.esp + 4);
    const uint32_t rt_data = rt_struct ? X86_MEM32(rt_struct + 8) : 0;
    g_last_rt_data = rt_data;
    __imp__sub_00244080(ctx, base);
    if (g_refl_nesting > 0 && g_refl_ds_struct && rt_data && rt_data == g_refl_rt_data) {
        X86Context ds_ctx = ctx;
        ds_ctx.esp -= 16;
        X86_MEM32(ds_ctx.esp + 0) = 0;
        X86_MEM32(ds_ctx.esp + 4) = g_refl_ds_struct;
        X86_MEM32(ds_ctx.esp + 8) = 0;
        X86_MEM32(ds_ctx.esp + 12) = 1;
        __imp__sub_002440F0(ds_ctx, base);
    }
}

X86_EXTERN_FUNC(__imp__sub_0005E4C0);
X86_FUNC(sub_0005E4C0) {
    // The 2D reflection blur pass (0x5E4C0) blits the downscaled 96x96 image
    // back into the 256x256 reflection target via 0x244080 without disabling
    // Z-testing, relying on 0x244080 to detach the depth buffer. Suspend depth
    // re-attachment here so the 2D blur quad is never clipped by the 3D scene's
    // stale reflection depth buffer.
    //
    // For outdoor road reflections (0x144250), arg 4 ([esp+16], 0..1) scales the
    // reflection target via D3DRS_BLENDFACTOR before blurring. On dry Xbox roads
    // it sits around 0.25 (before the 0.45 composite tint and road alpha mask),
    // leaving Times Square / streetlight reflections barely visible compared to
    // PS2. Raising the floor to 1.0 (tunable with TCNYC_ROAD_REFLECTION=0..1)
    // restores the glossy PS2-style road sheen without touching rain or mirrors.
    if (g_in_road_reflection) {
        static const float min_road_refl = [] {
            const char *env = DevEnv("TCNYC_ROAD_REFLECTION");
            if (!env || !env[0]) return 1.0f;
            char *end = nullptr;
            const float v = std::strtof(env, &end);
            if (end == env || !(v >= 0.0f)) return 1.0f;
            return v > 1.0f ? 1.0f : v;
        }();
        const float cur = X86_MEMF32(ctx.esp + 16);
        if (min_road_refl > 0.0f && cur < min_road_refl) {
            X86_MEMF32(ctx.esp + 16) = min_road_refl;
        }
    }
    const uint32_t saved_nesting = g_refl_nesting;
    g_refl_nesting = 0;
    __imp__sub_0005E4C0(ctx, base);
    g_refl_nesting = saved_nesting;
}

X86_EXTERN_FUNC(__imp__sub_000606F0);
X86_FUNC(sub_000606F0) {
    const uint32_t receiver = ctx.ecx;
    const bool vertical = receiver && IsVerticalReceiver(ctx, base, receiver);
    float saved_blur = 0.0f;
    uint32_t cutoff_addr = 0;
    float saved_cutoff = 0.0f;
    if (vertical) {
        saved_blur = X86_MEMF32(receiver + 0x98);
        X86_MEMF32(receiver + 0x98) = 0.0f;
        // 0x606F0 caps planar reflections at 4 per frame ([0x3493C0] >= 4), which
        // drops the 4th visible dojo mirror panel whenever the floor reflection is
        // also active. Keep vertical mirrors under the cap so all panels reflect.
        const uint32_t counter_addr = TC_ADDR(0x3493C0u);
        if (X86_MEM32(counter_addr) >= 4u) {
            X86_MEM32(counter_addr) = 3u;
        }
        if (!X86_MEM32(receiver + 0x2C)) {
            const uint32_t parent = X86_MEM32(receiver + 0x24);
            const uint32_t data = parent ? X86_MEM32(parent + 0x2C) : 0;
            if (data) {
                cutoff_addr = data + 0x08;
                saved_cutoff = X86_MEMF32(cutoff_addr);
                X86_MEMF32(cutoff_addr) = 0.0f;
            }
        }
    }
    const uint32_t prev_rt = g_refl_rt_data;
    const uint32_t prev_ds = g_refl_ds_struct;
    g_refl_rt_data = 0;
    g_refl_ds_struct = 0;
    ++g_refl_nesting;
    __imp__sub_000606F0(ctx, base);
    --g_refl_nesting;
    g_refl_rt_data = prev_rt;
    g_refl_ds_struct = prev_ds;
    if (vertical) {
        X86_MEMF32(receiver + 0x98) = saved_blur;
        if (cutoff_addr) {
            X86_MEMF32(cutoff_addr) = saved_cutoff;
        }
    }
}

// Oblique near-plane clipping for outdoor road reflections (0x144250):
// The Xbox road reflection mirrors the camera vertically across the road plane
// without an oblique near-plane clip. Because city buildings and sidewalks are
// drawn double-sided (cull=NONE) with black interior/underside vertex colors,
// backing the camera near a building or overhang puts the reflected camera
// behind solid geometry below the road plane, turning the entire reflection
// target pitch black. Capturing the reflection plane from 0x22C1D0 and applying
// a reversed-Z oblique near-plane to the camera's projection matrix during the
// reflected 0x244A90 camera setup clips all geometry below the road plane while
// preserving exact reversed-Z depth ordering above it.
X86_EXTERN_FUNC(__imp__sub_0022C1D0);
X86_FUNC(sub_0022C1D0) {
    if (g_in_road_reflection) {
        const uint32_t plane_ptr = X86_MEM32(ctx.esp + 8);
        if (plane_ptr) {
            g_road_refl_plane[0] = X86_MEMF32(plane_ptr + 0);
            g_road_refl_plane[1] = X86_MEMF32(plane_ptr + 4);
            g_road_refl_plane[2] = X86_MEMF32(plane_ptr + 8);
            g_road_refl_plane[3] = X86_MEMF32(plane_ptr + 12);
            g_has_road_refl_plane = true;
        }
    }
    __imp__sub_0022C1D0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00244A90);
X86_FUNC(sub_00244A90) {
    static const bool oblique_clip_enabled = [] {
        const char *env = DevEnv("TCNYC_ROAD_REFLECTION_CLIP");
        return !(env && env[0] == '0' && env[1] == '\0');
    }();
    if (oblique_clip_enabled && g_in_road_reflection && g_has_road_refl_plane) {
        const uint32_t cam = ctx.ecx;
        const uint32_t cam_world = X86_MEM32(ctx.esp + 4);
        if (cam && cam_world) {
            float c[4][4];
            for (int r = 0; r < 4; ++r) {
                for (int col = 0; col < 4; ++col) {
                    c[r][col] = X86_MEMF32(cam_world + static_cast<uint32_t>(r * 16 + col * 4));
                }
            }
            const float det3 =
                c[0][0] * (c[1][1] * c[2][2] - c[1][2] * c[2][1]) -
                c[0][1] * (c[1][0] * c[2][2] - c[1][2] * c[2][0]) +
                c[0][2] * (c[1][0] * c[2][1] - c[1][1] * c[2][0]);
            if (!g_oblique_cam) {
                // First sub_00244A90 call in sub_00144250 sets the reflected camera.
                // Transform world plane into view space via P_view = C_refl * P_world
                // (row-vector convention: X_world = X_view * C).
                float pv[4];
                for (int r = 0; r < 4; ++r) {
                    pv[r] = c[r][0] * g_road_refl_plane[0] +
                            c[r][1] * g_road_refl_plane[1] +
                            c[r][2] * g_road_refl_plane[2] +
                            c[r][3] * g_road_refl_plane[3];
                }
                if (std::fabs(pv[3]) >= 0.05f) {
                    // Orient so the reflected camera origin (0,0,0,1) is on the clipped (< 0) side.
                    if (pv[3] > 0.0f) {
                        for (float &v : pv) v = -v;
                    }
                    const uint32_t proj = cam + 0x340u;
                    const float sx = std::fabs(X86_MEMF32(proj + 0));
                    const float sy = std::fabs(X86_MEMF32(proj + 20));
                    float col3[4];
                    for (int r = 0; r < 4; ++r) {
                        col3[r] = X86_MEMF32(proj + static_cast<uint32_t>(r * 16 + 12));
                    }
                    if (sx > 1e-4f && sy > 1e-4f && std::fabs(col3[2]) > 1e-4f) {
                        for (int r = 0; r < 4; ++r) {
                            g_saved_proj_col2[r] = X86_MEMF32(proj + static_cast<uint32_t>(r * 16 + 8));
                        }
                        g_oblique_cam = cam;
                        g_oblique_refl_det = det3;
                        const float max_dot =
                            std::fabs(pv[0]) / sx + std::fabs(pv[1]) / sy + pv[2] / col3[2];
                        const float k = max_dot > 1e-4f ? (0.999f / max_dot) : 1.0f;
                        for (int r = 0; r < 4; ++r) {
                            X86_MEMF32(proj + static_cast<uint32_t>(r * 16 + 8)) = col3[r] - k * pv[r];
                        }
                    }
                }
            } else if (cam == g_oblique_cam && det3 * g_oblique_refl_det < 0.0f) {
                // Restoring the normal camera (opposite handedness from the reflected camera):
                // restore the original projection matrix before sub_00244A90 rebuilds view_proj.
                RestoreObliqueProjection(base);
            }
        }
    }
    __imp__sub_00244A90(ctx, base);
}

namespace tcnyc {
void ReflectionDepthEnter(uint32_t &prev_rt, uint32_t &prev_ds) {
    prev_rt = g_refl_rt_data;
    prev_ds = g_refl_ds_struct;
    g_refl_rt_data = 0;
    g_refl_ds_struct = 0;
    ++g_refl_nesting;
    g_in_road_reflection = true;
    g_has_road_refl_plane = false;
    g_oblique_cam = 0;
}

void ReflectionDepthLeave(uint32_t prev_rt, uint32_t prev_ds, uint8_t *base) {
    RestoreObliqueProjection(base);
    g_has_road_refl_plane = false;
    g_in_road_reflection = false;
    --g_refl_nesting;
    g_refl_rt_data = prev_rt;
    g_refl_ds_struct = prev_ds;
}
} // namespace tcnyc

// Road overlay decal ordering (USA 0x13E5A0):
// The road renderer iterates two 8-byte-stride lists of visible road chunks
// ([this+0x69C8], count [this+0x6B44] and [this+0x6844], count [this+0x69C0])
// into the 256x256 projected road-decal target without a depth buffer. Because
// those lists are populated in camera-dependent spatial order, rotating the
// camera flips whether crosswalks/lane lines draw before or after overlapping
// potholes and oil stains. Sorting both lists by each chunk's fixed guest
// pointer keeps the compositing order deterministic at every camera angle.
X86_EXTERN_FUNC(__imp__sub_0013E5A0);
X86_FUNC(sub_0013E5A0) {
    const uint32_t self = ctx.ecx;
    if (self) {
        auto sort_list = [&](uint32_t arr_off, uint32_t cnt_off) {
            const uint32_t count = X86_MEM32(self + cnt_off);
            if (count > 1u && count <= 47u) {
                auto *entries = reinterpret_cast<uint64_t *>(base + self + arr_off);
                std::sort(entries, entries + count, [](uint64_t a, uint64_t b) {
                    return static_cast<uint32_t>(a) < static_cast<uint32_t>(b);
                });
            }
        };
        sort_list(0x69C8u, 0x6B44u);
        sort_list(0x6844u, 0x69C0u);
    }
    __imp__sub_0013E5A0(ctx, base);
}
