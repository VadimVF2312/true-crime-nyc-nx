// Root-cause fixes for 12-byte slab pool (0x41DC90) double-frees and stale list iterators.
//
// The game allocates all 12-byte blocks from a single slab pool at 0x41DC90 (255 slots per
// 0xC00-byte slab, refcounted by slab->used_count at [slab+0x05], returned to RtlFreeHeap
// when used_count hits 0). That pool serves exactly three structures:
//   1. Doubly-linked entity/inventory list nodes (0x228C50(0x0C) / sub_0021FCC0)
//   2. Scene-node LOD chain links (sub_0021C920 -> sub_00228C90(0x0C) / sub_00228B20)
//   3. Animation TrackState sub-track pointer arrays when capacity == 3 (0x20CC70 / sub_0020CCF0)
//
// Four bugs in those three subsystems decrement slab->used_count an extra time (double-freeing
// a 12-byte slot) or dereference a freed 12-byte node mid-iteration. When a slab later drains
// its other slots, used_count reaches 0 while a long-lived node (such as Marcus Reed's weapon
// inventory list at Comp8F0+0x28) is still live inside it; RtlFreeHeap frees the slab out from
// under that live node and subsequent heap traffic writes a HEAP_FREE_ENTRY over it.
//
// Root fixes implemented here:
//   1. sub_002101D0 & sub_00210330 (animation blend layer removal): swap adjacent TrackState
//      payloads (preserving next links) instead of shallow-copying layer[i+1] onto layer[i]
//      while leaving layer[i+1] linked with the same owned [node+0x04] array pointer.
//   2. sub_0020CCF0 (TrackState::Clear): clear [track+0x04] and [track+0x09] after freeing
//      the sub-track array so reuse via 0x20CC70 or a second clear cannot reuse/double-free it.
//   3. sub_0021C920 (LOD chain builder): do not free cur itself when cur->next == cur
//      (self-loop sentinel) on subsequent LOD levels, and stop advancing when new_next == 0.
//   4. sub_0021FCC0, sub_0021FD20, sub_001DCFA0, sub_0023C150, sub_0023C310: track active list
//      iterators so removing a node mid-traversal (e.g. 0x979E0 / 0x92C50 / camera
//      reordering in sub_0023C310, or child destruction in sub_001DCFA0) advances active cursors
//      past the removed node instead of leaving stale pointers to freed/reallocated 12-byte nodes,
//      and unlink nodes before invoking callbacks/destructors in sub_001DCFA0 and sub_0023C150.

#include "game_addresses.h"
#include "kernel/kernel.h"

#include <cmath>
#include <cstdint>
#include <cstring>

X86_EXTERN_FUNC(__imp__sub_0020CCF0);
X86_EXTERN_FUNC(__imp__sub_0021FCC0);
X86_EXTERN_FUNC(sub_001365E0);
X86_EXTERN_FUNC(sub_0021C380);
X86_EXTERN_FUNC(sub_0021C650);
X86_EXTERN_FUNC(sub_0021EAF0);
X86_EXTERN_FUNC(sub_0021FC00);
X86_EXTERN_FUNC(sub_00228B00);
X86_EXTERN_FUNC(sub_00228B20);
X86_EXTERN_FUNC(sub_00228C90);
X86_EXTERN_FUNC(sub_00243060);
X86_EXTERN_FUNC(sub_00268A85);

X86_FUNC(sub_0021FCC0);
X86_FUNC(sub_0023C150);

namespace {

constexpr uint32_t kGameSingleton = TC_ADDR(0x00360E00u);
constexpr uint32_t kGlobalTickCounter = TC_ADDR(0x003F4F8Cu);
constexpr uint32_t kFrameHistoryBase = TC_ADDR(0x00420490u);

// Active doubly-linked list iterators on this thread. Whenever sub_0021FCC0 unlinks a node,
// any active iterator whose next_node equals that node advances to node->next before the node
// is freed back to 0x41DC90.
struct ActiveListIter {
    uint32_t next_node;
    ActiveListIter *prev;
};

thread_local ActiveListIter *t_active_iters = nullptr;

struct ScopedListIter {
    ActiveListIter iter;
    explicit ScopedListIter(uint32_t next) : iter{next, t_active_iters} { t_active_iters = &iter; }
    ~ScopedListIter() { t_active_iters = iter.prev; }
};

void AdvanceActiveIters(uint8_t *base, uint32_t node) {
    if (!t_active_iters || !node) return;
    const uint32_t next = X86_MEM32(node);
    for (ActiveListIter *it = t_active_iters; it; it = it->prev) {
        if (it->next_node == node) it->next_node = next;
    }
}

void CallThiscall0(X86Context &ctx, uint8_t *base, X86Func fn, uint32_t self) {
    ctx.ecx = self;
    X86_PUSH32(0u);
    fn(ctx, base);
}

uint32_t CallThiscall1(X86Context &ctx, uint8_t *base, X86Func fn, uint32_t self, uint32_t arg0) {
    ctx.ecx = self;
    X86_PUSH32(arg0);
    X86_PUSH32(0u);
    fn(ctx, base);
    return ctx.eax;
}

uint32_t CallThiscall2(X86Context &ctx, uint8_t *base, X86Func fn, uint32_t self, uint32_t arg0, uint32_t arg1) {
    ctx.ecx = self;
    X86_PUSH32(arg1);
    X86_PUSH32(arg0);
    X86_PUSH32(0u);
    fn(ctx, base);
    return ctx.eax;
}

uint32_t CallCdecl1(X86Context &ctx, uint8_t *base, X86Func fn, uint32_t arg0) {
    X86_PUSH32(arg0);
    X86_PUSH32(0u);
    fn(ctx, base);
    ctx.esp += 4;
    return ctx.eax;
}

void CallCdecl2(X86Context &ctx, uint8_t *base, X86Func fn, uint32_t arg0, uint32_t arg1) {
    X86_PUSH32(arg1);
    X86_PUSH32(arg0);
    X86_PUSH32(0u);
    fn(ctx, base);
    ctx.esp += 8;
}

uint32_t CallEntityHandler(X86Context &ctx, uint8_t *base, uint32_t handler, uint32_t obj, uint32_t msg,
                           uint32_t param) {
    X86_PUSH32(param);
    X86_PUSH32(msg);
    X86_PUSH32(obj);
    X86_PUSH32(0u);
    x86_icall(ctx, base, handler);
    ctx.esp += 12;
    return ctx.eax;
}

void ReleaseObjectRef(X86Context &ctx, uint8_t *base, uint32_t obj) {
    const uint16_t old_ref = X86_MEM16(obj + 0x1Au);
    X86_MEM16(obj + 0x1Au) = uint16_t(old_ref - 1u);
    if (old_ref == 0u) {
        const uint32_t backing = X86_MEM32(obj + 0x2Cu);
        CallCdecl1(ctx, base, sub_00268A85, backing);
    }
}

// Swap the TrackState payload fields copied by 0x20FBC0 (offsets 0x00..0x13 and 0x20..0x63)
// while leaving each node's intrusive next pointer at +0x14 untouched.
void SwapTrackStatePayload(uint8_t *base, uint32_t a, uint32_t b) {
    uint8_t tmp_lo[0x14];
    uint8_t tmp_hi[0x44];
    std::memcpy(tmp_lo, base + a, sizeof(tmp_lo));
    std::memcpy(base + a, base + b, sizeof(tmp_lo));
    std::memcpy(base + b, tmp_lo, sizeof(tmp_lo));

    std::memcpy(tmp_hi, base + a + 0x20u, sizeof(tmp_hi));
    std::memcpy(base + a + 0x20u, base + b + 0x20u, sizeof(tmp_hi));
    std::memcpy(base + b + 0x20u, tmp_hi, sizeof(tmp_hi));
}

// Shift removed blend layer `idx` to the inactive tail slot by swapping payloads along the chain,
// keeping exclusive ownership of every TrackState's [node+0x04] tracks array and sub-tracks.
void RemoveBlendLayer(uint8_t *base, uint32_t anim, int32_t idx) {
    if (idx <= 0) return;
    const uint16_t count = X86_MEM16(anim + 0xF4u);
    if (idx >= int32_t(count)) return;

    uint32_t cur = anim;
    for (int32_t i = 0; i < idx; ++i) {
        cur = X86_MEM32(cur + 0x14u);
        if (!cur) return;
    }

    int32_t pos = idx;
    while (pos < int32_t(count) - 1) {
        const uint32_t next = X86_MEM32(cur + 0x14u);
        if (!next) break;
        SwapTrackStatePayload(base, cur, next);
        cur = next;
        ++pos;
    }
    X86_MEM16(anim + 0xF4u) = uint16_t(count - 1u);
}

void RemoveBlendLayerTree(uint8_t *base, uint32_t node, uint16_t idx, uint8_t force_root) {
    while (node != 0u) {
        if (force_root != 0u || (X86_MEM32(node + 0x14u) & 0x20000u) == 0u) {
            const uint32_t anim = X86_MEM32(node + 0x34u);
            if (anim != 0u) {
                RemoveBlendLayer(base, anim, int32_t(idx));
                const uint32_t child = X86_MEM32(node + 0x24u);
                if (child != 0u) {
                    RemoveBlendLayerTree(base, child, idx, 0u);
                }
            }
        }
        node = X86_MEM32(node + 0x20u);
    }
}

void UpdateFrameHistory(uint8_t *base, uint32_t flags_addr, uint32_t count_addr, uint32_t times_addr, float dt) {
    for (uint32_t i = 7; i >= 1; --i) {
        X86_MEMF32(times_addr + i * 4u) = X86_MEMF32(times_addr + (i - 1u) * 4u) + dt;
    }
    const uint32_t frame = X86_MEM32(count_addr) + 1u;
    X86_MEM32(count_addr) = frame;
    X86_MEMF32(times_addr) = dt;
    for (uint32_t i = 0; i < 8u; ++i) {
        X86_MEM8(flags_addr + i) = uint8_t((frame % (i + 1u)) != 0u);
    }
}

void RunTickListLoop(X86Context &ctx, uint8_t *base, uint32_t world, uint32_t req_mask, uint32_t req_val,
                     uint32_t param) {
    uint32_t cur = X86_MEM32(world + 0x54u);
    ScopedListIter scoped(X86_MEM32(cur));
    while (scoped.iter.next_node != 0u) {
        const uint32_t obj = X86_MEM32(cur + 0x08u);
        const uint32_t flags = X86_MEM32(obj + 0x14u);
        if ((flags & 0x80010000u) != 0x10000u) {
            CallThiscall0(ctx, base, sub_0021FCC0, cur);
        } else if ((flags & req_mask) == req_val) {
            const uint32_t handler = X86_MEM32(obj + 0x10u);
            if (handler != 0u) {
                const uint32_t r = CallEntityHandler(ctx, base, handler, obj, 0u, param);
                if (r == 0xFFFFFFFEu) break;
            }
            const uint32_t deferred_head = X86_MEM32(world + 0x74u);
            if (X86_MEM32(deferred_head) != 0u) {
                CallThiscall0(ctx, base, sub_0023C150, world);
            }
        }
        cur = scoped.iter.next_node;
        scoped.iter.next_node = X86_MEM32(cur);
    }
}

} // namespace

// Animation blend layer removal on a single animator (__thiscall, ret 0x04).
X86_FUNC(sub_002101D0) {
    const int32_t idx = int32_t(X86_MEM32(ctx.esp + 4u));
    RemoveBlendLayer(base, ctx.ecx, idx);
    ctx.esp += 8u;
}

// Recursive animation blend layer removal across a skeleton hierarchy (__cdecl, ret).
X86_FUNC(sub_00210330) {
    const uint32_t node = X86_MEM32(ctx.esp + 4u);
    const uint16_t idx = uint16_t(X86_MEM32(ctx.esp + 8u));
    const uint8_t force_root = uint8_t(X86_MEM32(ctx.esp + 0x0Cu));
    RemoveBlendLayerTree(base, node, idx, force_root);
    ctx.esp += 4u;
}

// TrackState::Clear (__thiscall, ret): clear the freed tracks pointer and capacity after freeing.
X86_FUNC(sub_0020CCF0) {
    const uint32_t track = ctx.ecx;
    __imp__sub_0020CCF0(ctx, base);
    X86_MEM32(track + 0x04u) = 0u;
    X86_MEM8(track + 0x09u) = 0u;
}

// Scene-node LOD chain builder (__thiscall, ret 0x0C):
//   ecx = head LodEntry*, [esp+4] = model_data, [esp+8] = root_node_idx, [esp+0xC] = lod_dist.
X86_FUNC(sub_0021C920) {
    const uint32_t saved_ebx = ctx.ebx;
    const uint32_t saved_ebp = ctx.ebp;
    const uint32_t saved_esi = ctx.esi;
    const uint32_t saved_edi = ctx.edi;

    const uint32_t head = ctx.ecx;
    const uint32_t model_data = X86_MEM32(ctx.esp + 4u);
    const uint32_t root_node_idx = X86_MEM32(ctx.esp + 8u);
    float lod_dist = X86_MEMF32(ctx.esp + 0x0Cu);

    const uint32_t mesh_idx0 = X86_MEM32(head);
    const uint32_t mesh_table = X86_MEM32(model_data + 0x08u);
    const uint32_t mesh0 = X86_MEM32(mesh_table + mesh_idx0 * 4u);
    CallThiscall0(ctx, base, sub_001365E0, mesh0);
    const float radius = static_cast<float>(X87_ST(0));
    x87_pop(ctx);

    if (lod_dist == 0.0f) {
        lod_dist = (radius < 4.6875f) ? (radius * 10.0f) : (radius * 5.0f);
    }

    uint32_t cur = head;
    uint32_t lod_idx = CallThiscall2(ctx, base, sub_0021C650, model_data, root_node_idx, 0x0Cu);
    while (lod_idx != 0u) {
        const uint32_t nodes = X86_MEM32(model_data + 0x04u);
        const uint32_t lod_node = nodes + (lod_idx << 6);
        const uint32_t lod_mesh = uint32_t(X86_MEM16(lod_node + 0x2Cu)) & 0x7FFu;
        const uint32_t old_next = X86_MEM32(cur + 0x04u);

        // Do not free self-loop sentinels (old_next == cur or old_next == head).
        if (old_next != 0u && old_next != head && old_next != cur) {
            const uint32_t next_next = X86_MEM32(old_next + 0x04u);
            if (next_next != 0u && next_next != old_next) {
                CallThiscall1(ctx, base, sub_0021C380, next_next, 1u);
            }
            CallCdecl2(ctx, base, sub_00228B20, old_next, 0x0Cu);
        }

        uint32_t new_next = 0u;
        if (lod_mesh < 0x700u) {
            const uint32_t root_mesh = uint32_t(X86_MEM16(nodes + (root_node_idx << 6) + 0x2Cu));
            if (((root_mesh ^ lod_mesh) & 0x7FFu) == 0u) {
                new_next = cur;
            } else {
                new_next = CallCdecl1(ctx, base, sub_00228C90, 0x0Cu);
                if (new_next != 0u) {
                    X86_MEM32(new_next + 0x00u) = lod_mesh;
                    X86_MEM32(new_next + 0x04u) = 0u;
                    X86_MEMF32(new_next + 0x08u) = 0.0f;
                }
            }
        }

        X86_MEM32(cur + 0x04u) = new_next;
        const uint16_t override_dist = X86_MEM16(lod_node + 0x30u);
        X86_MEMF32(cur + 0x08u) = (override_dist != 0u) ? static_cast<float>(override_dist) : lod_dist;
        lod_dist *= 2.0f;

        if (new_next == 0u) break;
        cur = new_next;
        lod_idx = CallThiscall2(ctx, base, sub_0021C650, model_data, lod_idx, 0x0Cu);
    }

    ctx.ebx = saved_ebx;
    ctx.ebp = saved_ebp;
    ctx.esi = saved_esi;
    ctx.edi = saved_edi;
    ctx.esp += 16u;
}

// Doubly-linked list node unlink & free (__thiscall, ecx = node, ret):
// advance any active list iterators pointing at this node before freeing it.
X86_FUNC(sub_0021FCC0) {
    AdvanceActiveIters(base, ctx.ecx);
    __imp__sub_0021FCC0(ctx, base);
}

// Sweep destroyed entities from a doubly-linked list (__thiscall, ecx = list, ret):
// route each unlink through sub_0021FCC0 so active iterators advance cleanly.
X86_FUNC(sub_0021FD20) {
    const uint32_t saved_ebx = ctx.ebx;
    const uint32_t saved_ebp = ctx.ebp;
    const uint32_t saved_esi = ctx.esi;
    const uint32_t saved_edi = ctx.edi;

    uint32_t cur = X86_MEM32(ctx.ecx);
    ScopedListIter scoped(X86_MEM32(cur));
    while (scoped.iter.next_node != 0u) {
        const uint32_t obj = X86_MEM32(cur + 0x08u);
        if ((X86_MEM32(obj + 0x14u) & 0x80000000u) != 0u) {
            CallThiscall0(ctx, base, sub_0021FCC0, cur);
        }
        cur = scoped.iter.next_node;
        scoped.iter.next_node = X86_MEM32(cur);
    }

    ctx.ebx = saved_ebx;
    ctx.ebp = saved_ebp;
    ctx.esi = saved_esi;
    ctx.edi = saved_edi;
    ctx.esp += 4u;
}

// Area-transition list teardown (__thiscall, ecx = skip_obj, [esp+4] = list_ptr, ret 0x04):
// unlink each list node BEFORE destroying its entity and track active iterators across callbacks.
X86_FUNC(sub_001DCFA0) {
    const uint32_t saved_ebx = ctx.ebx;
    const uint32_t saved_ebp = ctx.ebp;
    const uint32_t saved_esi = ctx.esi;
    const uint32_t saved_edi = ctx.edi;

    const uint32_t skip_obj = ctx.ecx;
    const uint32_t list_ptr = X86_MEM32(ctx.esp + 4u);

    // Pass 1: detach non-destroyed entities from the scene tree.
    {
        uint32_t cur = X86_MEM32(list_ptr);
        ScopedListIter scoped(X86_MEM32(cur));
        while (scoped.iter.next_node != 0u) {
            const uint32_t obj = X86_MEM32(cur + 0x08u);
            if ((X86_MEM32(obj + 0x14u) & 0x80000000u) == 0u && X86_MEM32(obj + 0x28u) != 0u) {
                CallThiscall0(ctx, base, sub_0021EAF0, obj);
            }
            cur = scoped.iter.next_node;
            scoped.iter.next_node = X86_MEM32(cur);
        }
    }

    // Pass 2: unlink & free each node before calling sub_0021FC00 on its entity.
    {
        uint32_t cur = X86_MEM32(list_ptr);
        ScopedListIter scoped(X86_MEM32(cur));
        while (scoped.iter.next_node != 0u) {
            const uint32_t obj = X86_MEM32(cur + 0x08u);
            const uint32_t game_obj = X86_MEM32(kGameSingleton);
            if (obj != skip_obj && obj != game_obj) {
                X86_MEM16(obj + 0x1Au) = uint16_t(X86_MEM16(obj + 0x1Au) + 1u);
                CallThiscall0(ctx, base, sub_0021FCC0, cur);
                if ((X86_MEM32(obj + 0x14u) & 0x80000000u) == 0u) {
                    CallThiscall0(ctx, base, sub_0021FC00, obj);
                }
                ReleaseObjectRef(ctx, base, obj);
            }
            cur = scoped.iter.next_node;
            scoped.iter.next_node = X86_MEM32(cur);
        }
    }

    ctx.ebx = saved_ebx;
    ctx.ebp = saved_ebp;
    ctx.esi = saved_esi;
    ctx.edi = saved_edi;
    ctx.esp += 8u;
}

// Deferred message 0x1B dispatcher (__thiscall, ecx = world, ret):
// unlink & free each queue node BEFORE invoking its callback so re-entrant calls cannot double-free it.
X86_FUNC(sub_0023C150) {
    const uint32_t saved_ebx = ctx.ebx;
    const uint32_t saved_ebp = ctx.ebp;
    const uint32_t saved_esi = ctx.esi;
    const uint32_t saved_edi = ctx.edi;

    const uint32_t world = ctx.ecx;
    uint32_t cur = X86_MEM32(world + 0x74u);
    ScopedListIter scoped(X86_MEM32(cur));
    while (scoped.iter.next_node != 0u) {
        const uint32_t obj = X86_MEM32(cur + 0x08u);
        if (obj != 0u) {
            X86_MEM16(obj + 0x1Au) = uint16_t(X86_MEM16(obj + 0x1Au) + 1u);
        }
        CallThiscall0(ctx, base, sub_0021FCC0, cur);
        if (obj != 0u) {
            if ((X86_MEM32(obj + 0x14u) & 0x80000000u) == 0u) {
                const uint32_t handler = X86_MEM32(obj + 0x10u);
                if (handler != 0u) {
                    CallEntityHandler(ctx, base, handler, obj, 0x1Bu, 0u);
                }
            }
            ReleaseObjectRef(ctx, base, obj);
        }
        cur = scoped.iter.next_node;
        scoped.iter.next_node = X86_MEM32(cur);
    }

    ctx.ebx = saved_ebx;
    ctx.ebp = saved_ebp;
    ctx.esi = saved_esi;
    ctx.edi = saved_edi;
    ctx.esp += 4u;
}

// Main world tick loop (__thiscall, ecx = world, [esp+4] = run_post_tick, [esp+8] = unused, ret 0x08):
// uses ScopedListIter on all three traversals of [world+0x54] (0x37F664) so callbacks that unlink
// other entities from 0x37F664 (e.g. 0x979E0, 0x92C50, camera target switches) advance the
// loop cursor instead of leaving a stale pointer to a freed or reallocated 12-byte node.
X86_FUNC(sub_0023C310) {
    const uint32_t saved_ebx = ctx.ebx;
    const uint32_t saved_ebp = ctx.ebp;
    const uint32_t saved_esi = ctx.esi;
    const uint32_t saved_edi = ctx.edi;

    const uint32_t world = ctx.ecx;
    const uint8_t run_post_tick = uint8_t(X86_MEM32(ctx.esp + 4u));

    X86_PUSH32(0u);
    sub_00243060(ctx, base);
    const float raw_dt = static_cast<float>(X87_ST(0));
    x87_pop(ctx);

    const float scaled_dt = raw_dt * X86_MEMF32(world + 0x1Cu);
    X86_MEMF32(world + 0x20u) = scaled_dt;
    X86_MEM32(kGlobalTickCounter) += uint32_t(static_cast<int32_t>(scaled_dt * 256.0f));

    if (X86_MEM32(X86_MEM32(world + 0x74u)) != 0u) {
        CallThiscall0(ctx, base, sub_0023C150, world);
    }

    UpdateFrameHistory(base, kFrameHistoryBase + 0x2Cu, kFrameHistoryBase + 0x34u, kFrameHistoryBase + 0x38u,
                       X86_MEMF32(world + 0x20u));

    if (run_post_tick != 0u) {
        const uint32_t diff = X86_MEM32(world + 0x10u) - X86_MEM32(world + 0x18u);
        const float post_dt = static_cast<float>(static_cast<double>(diff) * (1.0 / 256.0)) + X86_MEMF32(world + 0x20u);
        UpdateFrameHistory(base, kFrameHistoryBase + 0x00u, kFrameHistoryBase + 0x08u, kFrameHistoryBase + 0x0Cu,
                           post_dt);
    }

    const uint32_t state = X86_MEM32(world + 0x08u);
    if (state == 2u) {
        X86_MEMF32(world + 0x20u) = 0.0f;
    } else if (state == 0u || state == 4u) {
        const uint32_t cur_ticks =
            X86_MEM32(world + 0x10u) + uint32_t(static_cast<int32_t>(X86_MEMF32(world + 0x20u) * 256.0f));
        X86_MEM32(world + 0x10u) = cur_ticks;
        X86_MEM32(world + 0x0Cu) = cur_ticks >> 8;

        RunTickListLoop(ctx, base, world, 0x04u, 0x00u, world);

        if (run_post_tick != 0u) {
            const uint32_t diff = X86_MEM32(world + 0x10u) - X86_MEM32(world + 0x18u);
            X86_MEMF32(world + 0x20u) = static_cast<float>(static_cast<double>(diff) * (1.0 / 256.0));
            RunTickListLoop(ctx, base, world, 0x04u, 0x04u, 0u);
            X86_MEM32(world + 0x18u) = X86_MEM32(world + 0x10u);
        }

        // Fire due timer events from [world+0x84].
        for (;;) {
            const uint32_t node = X86_MEM32(world + 0x84u);
            if (X86_MEM32(node) == 0u) break;
            if (int32_t(X86_MEM32(node + 0x08u) - X86_MEM32(world + 0x10u)) > 0) break;

            const uint32_t param = X86_MEM32(node + 0x0Cu);
            const uint32_t obj = X86_MEM32(node + 0x10u);
            const uint32_t next = X86_MEM32(node);
            const uint32_t prev = X86_MEM32(node + 0x04u);
            X86_MEM32(next + 0x04u) = prev;
            X86_MEM32(prev) = next;

            const bool alive = (X86_MEM32(obj + 0x14u) & 0x80000000u) == 0u;
            if (obj != 0u) {
                ReleaseObjectRef(ctx, base, obj);
            }
            X86_MEM32(node + 0x10u) = 0u;
            CallCdecl2(ctx, base, sub_00228B00, node, 0x20u);

            if (alive) {
                const uint32_t handler = X86_MEM32(obj + 0x10u);
                if (handler != 0u) {
                    const uint32_t r = CallEntityHandler(ctx, base, handler, obj, 2u, param);
                    if (r == 0xFFFFFFFEu) break;
                }
            }
        }
    } else if (state == 1u) {
        X86_MEM32(world + 0x14u) += uint32_t(static_cast<int32_t>(X86_MEMF32(world + 0x20u) * 256.0f));
        RunTickListLoop(ctx, base, world, 0x400000u, 0x400000u, world);
        if (run_post_tick != 0u) {
            const uint32_t paused = X86_MEM32(world + 0x14u);
            X86_MEM32(world + 0x14u) = 0u;
            X86_MEMF32(world + 0x20u) = static_cast<float>(static_cast<double>(paused) * (1.0 / 256.0));
        }
    }

    ctx.ebx = saved_ebx;
    ctx.ebp = saved_ebp;
    ctx.esi = saved_esi;
    ctx.edi = saved_edi;
    ctx.esp += 12u;
}
