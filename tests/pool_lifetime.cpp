#include "game_addresses.h"
#include "kernel/kernel.h"

#include <cstdlib>
#include <cstring>
#include <iostream>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace kernel {
uint8_t *g_base = nullptr;
Thread *Current() { return nullptr; }
}

X86_EXTERN_FUNC(sub_002101D0);
X86_EXTERN_FUNC(sub_00210330);
X86_EXTERN_FUNC(sub_0020CCF0);
X86_EXTERN_FUNC(sub_0021C920);
X86_EXTERN_FUNC(sub_0021FCC0);
X86_EXTERN_FUNC(sub_0021FD20);
X86_EXTERN_FUNC(sub_001DCFA0);
X86_EXTERN_FUNC(sub_0023C150);
X86_EXTERN_FUNC(sub_0023C310);

namespace {

constexpr uint32_t kPage = 0x1000u;
constexpr uint32_t kGameSingleton = TC_ADDR(0x00360E00u);
constexpr uint32_t kGlobalTickCounter = TC_ADDR(0x003F4F8Cu);
constexpr uint32_t kFrameHistoryBase = TC_ADDR(0x00420490u);

constexpr uint32_t kHandlerCutscene = 0x00010001u;
constexpr uint32_t kHandlerPed = 0x00010002u;
constexpr uint32_t kHandlerSurvivor = 0x00010003u;
constexpr uint32_t kHandlerDeferredReenter = 0x00010004u;
constexpr uint32_t kHandlerDeferredSecond = 0x00010005u;

void Expect(bool condition, const char *message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    std::exit(1);
}

// Strict 12-byte pool tracker: fails immediately on any double-free or invalid free.
struct PoolTracker {
    uint32_t next_slot = 0;
    std::unordered_set<uint32_t> live;
    std::unordered_map<uint32_t, int> free_counts;
    int double_frees = 0;

    void Reset(uint32_t base_addr) {
        next_slot = base_addr;
        live.clear();
        free_counts.clear();
        double_frees = 0;
    }

    uint32_t Alloc(uint8_t *base) {
        const uint32_t ptr = next_slot;
        next_slot += 0x10u;
        std::memset(base + ptr, 0, 0x0Cu);
        live.insert(ptr);
        return ptr;
    }

    void Free(uint8_t *base, uint32_t ptr) {
        free_counts[ptr]++;
        if (live.erase(ptr) == 0) {
            double_frees++;
            return;
        }
        // Poison freed slot like a reused heap entry to catch any subsequent dereference.
        X86_MEM32(ptr + 0x00u) = 0x00240012u;
        X86_MEM32(ptr + 0x04u) = 0xDEAD0001u;
        X86_MEM32(ptr + 0x08u) = 0xDEAD0002u;
    }
};

PoolTracker g_pool;

// Mock state for LOD test.
std::unordered_map<uint32_t, uint32_t> g_lod_next_idx;
float g_mesh_radius = 2.0f;

// Mock state for list / tick / teardown tests.
struct WorldTestState {
    uint32_t world = 0;
    uint32_t ped1_node = 0;
    uint32_t ped2_node = 0;
    uint32_t ped1_obj = 0;
    uint32_t ped2_obj = 0;
    uint32_t child_node = 0;
    uint32_t child_obj = 0;
    uint32_t parent_obj = 0;
    int cutscene_ticks = 0;
    int ped_ticks = 0;
    int survivor_ticks = 0;
    int deferred_reenter_calls = 0;
    int deferred_second_calls = 0;
    std::vector<uint32_t> destroyed_objs;
    std::vector<uint32_t> detached_objs;
    bool reentered = false;
};

WorldTestState g_world_state;

void LinkNodeAtTail(uint8_t *base, uint32_t list_addr, uint32_t node, uint32_t obj) {
    const uint32_t sentinel = list_addr + 0x08u;
    const uint32_t prev = X86_MEM32(sentinel + 0x04u);
    X86_MEM32(node + 0x00u) = sentinel;
    X86_MEM32(node + 0x04u) = prev;
    X86_MEM32(node + 0x08u) = obj;
    X86_MEM32(prev) = node;
    X86_MEM32(sentinel + 0x04u) = node;
}

void InitList(uint8_t *base, uint32_t list_addr) {
    const uint32_t sentinel = list_addr + 0x08u;
    X86_MEM32(list_addr + 0x00u) = sentinel;
    X86_MEM32(list_addr + 0x04u) = 0u;
    X86_MEM32(sentinel + 0x00u) = 0u;
    X86_MEM32(sentinel + 0x04u) = list_addr;
}

} // namespace

// Mock guest implementations of the symbols called by src/game/pool_lifetime.cpp.

X86_FUNC(__imp__sub_0020CCF0) {
    // Reproduces the original guest TrackState::Clear bug: frees [esi+0x04] and zeroes
    // [esi+0x08], but intentionally leaves [esi+0x04] and [esi+0x09] untouched.
    const uint32_t track = ctx.ecx;
    const uint32_t ptr = X86_MEM32(track + 0x04u);
    if (ptr != 0u) {
        g_pool.Free(base, ptr);
    }
    X86_MEM8(track + 0x08u) = 0u;
    ctx.esp += 4u;
}

X86_FUNC(__imp__sub_0021FCC0) {
    const uint32_t node = ctx.ecx;
    const uint32_t next = X86_MEM32(node + 0x00u);
    const uint32_t prev = X86_MEM32(node + 0x04u);
    const uint32_t obj = X86_MEM32(node + 0x08u);
    X86_MEM32(next + 0x04u) = prev;
    X86_MEM32(prev + 0x00u) = next;
    if (obj != 0u) {
        X86_MEM16(obj + 0x1Au) = uint16_t(X86_MEM16(obj + 0x1Au) - 1u);
    }
    X86_MEM32(node + 0x08u) = 0u;
    g_pool.Free(base, node);
    ctx.eax = obj;
    ctx.esp += 4u;
}

X86_FUNC(sub_001365E0) {
    (void)base;
    x87_push(ctx, g_mesh_radius);
    ctx.esp += 4u;
}

X86_FUNC(sub_0021C380) {
    const uint32_t node = ctx.ecx;
    const uint32_t del = X86_MEM32(ctx.esp + 4u);
    const uint32_t next = X86_MEM32(node + 0x04u);
    if (next != 0u && next != node) {
        ctx.ecx = next;
        X86_PUSH32(1u);
        X86_PUSH32(0u);
        sub_0021C380(ctx, base);
    }
    if (del & 1u) {
        g_pool.Free(base, node);
    }
    ctx.esp += 8u;
}

X86_FUNC(sub_0021C650) {
    const uint32_t cur_idx = X86_MEM32(ctx.esp + 4u);
    auto it = g_lod_next_idx.find(cur_idx);
    ctx.eax = (it != g_lod_next_idx.end()) ? it->second : 0u;
    ctx.esp += 12u;
}

X86_FUNC(sub_00228B00) {
    (void)base;
    ctx.esp += 4u;
}

X86_FUNC(sub_00228B20) {
    const uint32_t ptr = X86_MEM32(ctx.esp + 4u);
    const uint32_t sz = X86_MEM32(ctx.esp + 8u);
    Expect(sz == 0x0Cu, "sub_00228B20 expected size 0x0C");
    g_pool.Free(base, ptr);
    ctx.esp += 4u;
}

X86_FUNC(sub_00228C90) {
    const uint32_t sz = X86_MEM32(ctx.esp + 4u);
    Expect(sz == 0x0Cu, "sub_00228C90 expected size 0x0C");
    ctx.eax = g_pool.Alloc(base);
    ctx.esp += 4u;
}

X86_FUNC(sub_0021EAF0) {
    (void)base;
    g_world_state.detached_objs.push_back(ctx.ecx);
    ctx.esp += 4u;
}

X86_FUNC(sub_0021FC00) {
    const uint32_t obj = ctx.ecx;
    X86_MEM32(obj + 0x14u) |= 0x80000000u;
    g_world_state.destroyed_objs.push_back(obj);
    // Simulate sub_001A6FD0 -> sub_0023BF20 destroying the NEXT entity (child) in 0x37F634.
    if (obj == g_world_state.parent_obj && g_world_state.child_node != 0u) {
        const uint32_t cnode = g_world_state.child_node;
        const uint32_t cobj = g_world_state.child_obj;
        g_world_state.child_node = 0u;
        ctx.ecx = cnode;
        X86_PUSH32(0u);
        sub_0021FCC0(ctx, base);
        ctx.ecx = cobj;
        X86_PUSH32(0u);
        sub_0021FC00(ctx, base);
    }
    ctx.esp += 4u;
}

X86_FUNC(sub_00243060) {
    (void)base;
    x87_push(ctx, 1.0 / 60.0);
    ctx.esp += 4u;
}

X86_FUNC(sub_00268A85) {
    (void)base;
    ctx.esp += 4u;
}

X86_HOST_API void x86_icall(X86Context &ctx, uint8_t *base, uint32_t target) {
    const uint32_t obj = X86_MEM32(ctx.esp + 4u);
    const uint32_t msg = X86_MEM32(ctx.esp + 8u);
    (void)obj;
    (void)msg;

    if (target == kHandlerCutscene) {
        g_world_state.cutscene_ticks++;
        // Simulate sub_000979E0 removing ped1 and ped2 from 0x37F664 mid-tick and returning 0.
        X86_MEM32(g_world_state.ped1_obj + 0x14u) &= ~0x10000u;
        X86_MEM32(g_world_state.ped2_obj + 0x14u) &= ~0x10000u;
        ctx.ecx = g_world_state.ped1_node;
        X86_PUSH32(0u);
        sub_0021FCC0(ctx, base);
        ctx.ecx = g_world_state.ped2_node;
        X86_PUSH32(0u);
        sub_0021FCC0(ctx, base);
        ctx.eax = 0u;
    } else if (target == kHandlerPed) {
        g_world_state.ped_ticks++;
        ctx.eax = 0u;
    } else if (target == kHandlerSurvivor) {
        g_world_state.survivor_ticks++;
        ctx.eax = 0u;
    } else if (target == kHandlerDeferredReenter) {
        g_world_state.deferred_reenter_calls++;
        if (!g_world_state.reentered) {
            g_world_state.reentered = true;
            ctx.ecx = g_world_state.world;
            X86_PUSH32(0u);
            sub_0023C150(ctx, base);
        }
        ctx.eax = 0u;
    } else if (target == kHandlerDeferredSecond) {
        g_world_state.deferred_second_calls++;
        ctx.eax = 0u;
    } else {
        Expect(false, "unexpected x86_icall target");
    }
    ctx.esp += 4u;
}

namespace {

void TestBlendLayerSwap(uint8_t *base, uint32_t arena, uint32_t stack) {
    // 1. Single animator: 3 layers (0 -> 1 -> 2), remove layer 1 via sub_002101D0.
    const uint32_t anim = arena + 0x000u;
    const uint32_t layer1 = arena + 0x100u;
    const uint32_t layer2 = arena + 0x180u;
    std::memset(base + anim, 0, 0x200u);

    X86_MEM32(anim + 0x04u) = 0xAAAA0000u;
    X86_MEM8(anim + 0x08u) = 3u;
    X86_MEM8(anim + 0x09u) = 3u;
    X86_MEM32(anim + 0x14u) = layer1;
    X86_MEM16(anim + 0xF4u) = 3u;

    X86_MEM32(layer1 + 0x04u) = 0xBBBB1111u;
    X86_MEM8(layer1 + 0x08u) = 3u;
    X86_MEM8(layer1 + 0x09u) = 3u;
    X86_MEM32(layer1 + 0x14u) = layer2;
    X86_MEMF32(layer1 + 0x60u) = 0.25f;

    X86_MEM32(layer2 + 0x04u) = 0xCCCC2222u;
    X86_MEM8(layer2 + 0x08u) = 2u;
    X86_MEM8(layer2 + 0x09u) = 3u;
    X86_MEM32(layer2 + 0x14u) = 0u;
    X86_MEMF32(layer2 + 0x60u) = 0.75f;

    X86Context ctx{};
    ctx.esp = stack;
    ctx.ecx = anim;
    X86_MEM32(ctx.esp + 4u) = 1u;
    sub_002101D0(ctx, base);

    Expect(ctx.esp == stack + 8u, "sub_002101D0 must pop ret + 1 arg");
    Expect(X86_MEM16(anim + 0xF4u) == 2u, "layer count must decrement from 3 to 2");
    Expect(X86_MEM32(layer1 + 0x04u) == 0xCCCC2222u, "layer1 must adopt layer2's tracks array");
    Expect(X86_MEMF32(layer1 + 0x60u) == 0.75f, "layer1 must adopt layer2's blend weight");
    Expect(X86_MEM32(layer2 + 0x04u) == 0xBBBB1111u, "layer2 must take layer1's old array instead of aliasing");
    Expect(X86_MEM32(layer1 + 0x04u) != X86_MEM32(layer2 + 0x04u), "layer1 and layer2 must never alias [node+0x04]");
    Expect(X86_MEM32(layer1 + 0x14u) == layer2 && X86_MEM32(layer2 + 0x14u) == 0u, "next links must stay intact");

    // 2. Skeleton tree: root has 2 layers, child bone has 3 layers; remove layer 1 via sub_00210330.
    const uint32_t root_node = arena + 0x300u;
    const uint32_t child_node = arena + 0x380u;
    const uint32_t root_anim = arena + 0x400u;
    const uint32_t root_l1 = arena + 0x500u;
    const uint32_t child_anim = arena + 0x600u;
    const uint32_t child_l1 = arena + 0x700u;
    const uint32_t child_l2 = arena + 0x780u;
    std::memset(base + root_node, 0, 0x500u);

    X86_MEM32(root_node + 0x24u) = child_node;
    X86_MEM32(root_node + 0x34u) = root_anim;
    X86_MEM32(root_anim + 0x14u) = root_l1;
    X86_MEM16(root_anim + 0xF4u) = 2u;
    X86_MEM32(root_l1 + 0x04u) = 0x11110000u;

    X86_MEM32(child_node + 0x34u) = child_anim;
    X86_MEM32(child_anim + 0x14u) = child_l1;
    X86_MEM16(child_anim + 0xF4u) = 3u;
    X86_MEM32(child_l1 + 0x04u) = 0x22220000u;
    X86_MEM32(child_l1 + 0x14u) = child_l2;
    X86_MEM32(child_l2 + 0x04u) = 0x33330000u;

    ctx = {};
    ctx.esp = stack;
    X86_MEM32(ctx.esp + 4u) = root_node;
    X86_MEM32(ctx.esp + 8u) = 1u;
    X86_MEM32(ctx.esp + 0x0Cu) = 1u;
    sub_00210330(ctx, base);

    Expect(ctx.esp == stack + 4u, "sub_00210330 must pop ret only (cdecl)");
    Expect(X86_MEM16(root_anim + 0xF4u) == 1u, "root bone layer count must decrement");
    Expect(X86_MEM16(child_anim + 0xF4u) == 2u, "child bone layer count must decrement");
    Expect(X86_MEM32(child_l1 + 0x04u) == 0x33330000u, "child layer1 must get layer2's tracks");
    Expect(X86_MEM32(child_l2 + 0x04u) == 0x22220000u, "child layer2 must get layer1's old tracks without aliasing");
}

void TestTrackStateClear(uint8_t *base, uint32_t arena, uint32_t stack) {
    g_pool.Reset(arena + 0x100u);
    const uint32_t track = arena;
    std::memset(base + track, 0, 0x70u);

    const uint32_t arr = g_pool.Alloc(base);
    X86_MEM32(track + 0x04u) = arr;
    X86_MEM8(track + 0x08u) = 3u;
    X86_MEM8(track + 0x09u) = 3u;

    X86Context ctx{};
    ctx.esp = stack;
    ctx.ecx = track;
    sub_0020CCF0(ctx, base);

    Expect(X86_MEM32(track + 0x04u) == 0u, "sub_0020CCF0 must clear freed tracks pointer");
    Expect(X86_MEM8(track + 0x08u) == 0u, "sub_0020CCF0 must clear track count");
    Expect(X86_MEM8(track + 0x09u) == 0u, "sub_0020CCF0 must clear track capacity");
    Expect(g_pool.double_frees == 0, "first clear must not double-free");

    // A second clear must be a clean no-op with zero double-frees.
    ctx = {};
    ctx.esp = stack;
    ctx.ecx = track;
    sub_0020CCF0(ctx, base);
    Expect(g_pool.double_frees == 0, "second clear must not double-free");
    Expect(g_pool.free_counts[arr] == 1, "tracks array must be freed exactly once");
}

void TestLodChainBuilder(uint8_t *base, uint32_t arena, uint32_t stack) {
    g_pool.Reset(arena + 0x600u);
    g_lod_next_idx.clear();
    g_mesh_radius = 2.0f;

    const uint32_t head = arena + 0x000u;
    const uint32_t model = arena + 0x040u;
    const uint32_t mesh_table = arena + 0x080u;
    const uint32_t nodes = arena + 0x100u;
    std::memset(base + arena, 0, 0x600u);

    // Build 4 LOD nodes: root=0 (mesh 10), LOD1=1 (mesh 20), LOD2=2 (mesh 10 == root), LOD3=3 (mesh 30).
    X86_MEM32(head + 0x00u) = 0u;
    X86_MEM32(model + 0x04u) = nodes;
    X86_MEM32(model + 0x08u) = mesh_table;
    X86_MEM32(mesh_table + 0x00u) = arena + 0x500u;

    X86_MEM16(nodes + (0u << 6) + 0x2Cu) = 10u;
    X86_MEM16(nodes + (1u << 6) + 0x2Cu) = 20u;
    X86_MEM16(nodes + (2u << 6) + 0x2Cu) = 10u; // matches root -> sets N1->next = N1
    X86_MEM16(nodes + (3u << 6) + 0x2Cu) = 30u; // would have freed N1 in original guest code!
    g_lod_next_idx[0u] = 1u;
    g_lod_next_idx[1u] = 2u;
    g_lod_next_idx[2u] = 3u;
    g_lod_next_idx[3u] = 0u;

    X86Context ctx{};
    ctx.esp = stack;
    ctx.ecx = head;
    X86_MEM32(ctx.esp + 4u) = model;
    X86_MEM32(ctx.esp + 8u) = 0u;
    X86_MEMF32(ctx.esp + 0x0Cu) = 0.0f;
    sub_0021C920(ctx, base);

    Expect(ctx.esp == stack + 16u, "sub_0021C920 must pop ret + 3 args");
    Expect(g_pool.double_frees == 0, "sub_0021C920 must not double-free on self-loop LOD");
    const uint32_t n1 = X86_MEM32(head + 0x04u);
    Expect(n1 != 0u && g_pool.live.count(n1) == 1u, "LOD1 node N1 must remain live (not prematurely freed)");
    const uint32_t n3 = X86_MEM32(n1 + 0x04u);
    Expect(n3 != 0u && n3 != n1 && g_pool.live.count(n3) == 1u, "LOD3 node must be linked after N1");

    // Cleanly tear down the chain (mirrors sub_0021C8E0) and verify every allocation is freed once.
    ctx = {};
    ctx.esp = stack;
    ctx.ecx = n1;
    X86_PUSH32(1u);
    X86_PUSH32(0u);
    sub_0021C380(ctx, base);
    Expect(g_pool.double_frees == 0, "LOD chain destruction must have zero double-frees");
    Expect(g_pool.live.empty(), "all LOD nodes must be freed cleanly");

    // Also verify lod_mesh >= 0x700 on a non-last LOD terminates cleanly without null deref.
    g_pool.Reset(arena + 0x600u);
    X86_MEM32(head + 0x04u) = 0u;
    X86_MEM16(nodes + (1u << 6) + 0x2Cu) = 0x705u; // >= 0x700 -> new_next == 0
    ctx = {};
    ctx.esp = stack;
    ctx.ecx = head;
    X86_MEM32(ctx.esp + 4u) = model;
    X86_MEM32(ctx.esp + 8u) = 0u;
    X86_MEMF32(ctx.esp + 0x0Cu) = 15.0f;
    sub_0021C920(ctx, base);
    Expect(X86_MEM32(head + 0x04u) == 0u, "high mesh index must terminate LOD chain cleanly");
}

void TestWorldTickAndTeardownIterators(uint8_t *base, uint32_t arena, uint32_t stack) {
    g_pool.Reset(arena + 0x800u);
    g_world_state = {};

    const uint32_t world = arena + 0x000u;
    const uint32_t cut_obj = arena + 0x100u;
    const uint32_t ped1_obj = arena + 0x180u;
    const uint32_t ped2_obj = arena + 0x200u;
    const uint32_t surv_obj = arena + 0x280u;
    std::memset(base + arena, 0, 0x800u);

    X86_MEM32(world + 0x08u) = 0u; // active state
    X86_MEMF32(world + 0x1Cu) = 1.0f;
    InitList(base, world + 0x54u); // 0x37F664 tick list
    InitList(base, world + 0x74u); // 0x37F684 deferred msg 0x1B list
    InitList(base, world + 0x84u); // 0x37F694 timer queue

    X86_MEM32(cut_obj + 0x10u) = kHandlerCutscene;
    X86_MEM32(cut_obj + 0x14u) = 0x10004u; // post-tick (flags & 4 != 0)
    X86_MEM16(cut_obj + 0x1Au) = 2u;

    X86_MEM32(ped1_obj + 0x10u) = kHandlerPed;
    X86_MEM32(ped1_obj + 0x14u) = 0x10004u;
    X86_MEM16(ped1_obj + 0x1Au) = 2u;

    X86_MEM32(ped2_obj + 0x10u) = kHandlerPed;
    X86_MEM32(ped2_obj + 0x14u) = 0x10004u;
    X86_MEM16(ped2_obj + 0x1Au) = 2u;

    X86_MEM32(surv_obj + 0x10u) = kHandlerSurvivor;
    X86_MEM32(surv_obj + 0x14u) = 0x10004u;
    X86_MEM16(surv_obj + 0x1Au) = 2u;

    const uint32_t cut_node = g_pool.Alloc(base);
    const uint32_t ped1_node = g_pool.Alloc(base);
    const uint32_t ped2_node = g_pool.Alloc(base);
    const uint32_t surv_node = g_pool.Alloc(base);

    LinkNodeAtTail(base, world + 0x54u, cut_node, cut_obj);
    LinkNodeAtTail(base, world + 0x54u, ped1_node, ped1_obj);
    LinkNodeAtTail(base, world + 0x54u, ped2_node, ped2_obj);
    LinkNodeAtTail(base, world + 0x54u, surv_node, surv_obj);

    g_world_state.world = world;
    g_world_state.ped1_node = ped1_node;
    g_world_state.ped2_node = ped2_node;
    g_world_state.ped1_obj = ped1_obj;
    g_world_state.ped2_obj = ped2_obj;

    X86Context ctx{};
    ctx.esp = stack;
    ctx.ecx = world;
    X86_MEM32(ctx.esp + 4u) = 1u; // run_post_tick = true
    X86_MEM32(ctx.esp + 8u) = 0u;
    sub_0023C310(ctx, base);

    Expect(ctx.esp == stack + 12u, "sub_0023C310 must pop ret + 2 args");
    Expect(g_world_state.cutscene_ticks == 1, "cutscene manager must tick once");
    Expect(g_world_state.ped_ticks == 0, "unlinked peds must not be visited via stale iterator");
    Expect(g_world_state.survivor_ticks == 1, "live survivor after unlinked peds must still tick");
    Expect(g_pool.double_frees == 0, "tick loop must have zero double-frees");

    // 2. Test sub_001DCFA0 where parent's destructor unlinks & destroys the cached next node (child).
    g_pool.Reset(arena + 0x900u);
    g_world_state.destroyed_objs.clear();
    g_world_state.detached_objs.clear();

    const uint32_t list34 = arena + 0x300u;
    const uint32_t parent_obj = arena + 0x380u;
    const uint32_t child_obj = arena + 0x400u;
    const uint32_t other_obj = arena + 0x480u;
    std::memset(base + list34, 0, 0x200u);
    InitList(base, list34);

    X86_MEM16(parent_obj + 0x1Au) = 2u;
    X86_MEM16(child_obj + 0x1Au) = 2u;
    X86_MEM16(other_obj + 0x1Au) = 2u;

    const uint32_t pnode = g_pool.Alloc(base);
    const uint32_t cnode = g_pool.Alloc(base);
    const uint32_t onode = g_pool.Alloc(base);
    LinkNodeAtTail(base, list34, pnode, parent_obj);
    LinkNodeAtTail(base, list34, cnode, child_obj);
    LinkNodeAtTail(base, list34, onode, other_obj);

    g_world_state.parent_obj = parent_obj;
    g_world_state.child_obj = child_obj;
    g_world_state.child_node = cnode;

    ctx = {};
    ctx.esp = stack;
    ctx.ecx = 0xFFFFFFFFu; // skip_obj
    X86_MEM32(ctx.esp + 4u) = list34;
    sub_001DCFA0(ctx, base);

    Expect(ctx.esp == stack + 8u, "sub_001DCFA0 must pop ret + 1 arg");
    Expect(g_pool.double_frees == 0, "sub_001DCFA0 must not double-free parent or child nodes");
    Expect(g_pool.live.empty(), "all teardown list nodes must be freed");
    Expect(g_world_state.destroyed_objs.size() == 3u, "parent, child, and other must all be destroyed once");

    // 3. Test re-entrant sub_0023C150: node must be unlinked before callback runs.
    g_pool.Reset(arena + 0xA00u);
    const uint32_t def1_obj = arena + 0x500u;
    const uint32_t def2_obj = arena + 0x580u;
    std::memset(base + def1_obj, 0, 0x100u);
    X86_MEM32(def1_obj + 0x10u) = kHandlerDeferredReenter;
    X86_MEM16(def1_obj + 0x1Au) = 2u;
    X86_MEM32(def2_obj + 0x10u) = kHandlerDeferredSecond;
    X86_MEM16(def2_obj + 0x1Au) = 2u;

    InitList(base, world + 0x74u);
    LinkNodeAtTail(base, world + 0x74u, g_pool.Alloc(base), def1_obj);
    LinkNodeAtTail(base, world + 0x74u, g_pool.Alloc(base), def2_obj);

    ctx = {};
    ctx.esp = stack;
    ctx.ecx = world;
    sub_0023C150(ctx, base);

    Expect(g_world_state.deferred_reenter_calls == 1, "first deferred entity must fire once even on re-entry");
    Expect(g_world_state.deferred_second_calls == 1, "second deferred entity must fire once");
    Expect(g_pool.double_frees == 0, "re-entrant sub_0023C150 must not double-free");
    Expect(g_pool.live.empty(), "all deferred queue nodes must be freed");
}

} // namespace

int main() {
    Expect(mem::Init(), "initialize guest memory");
    uint8_t *base = mem::Base();
    kernel::g_base = base;

    uint32_t alloc = 0u;
    uint32_t size = 16u * kPage;
    Expect(mem::AllocateVirtual(alloc, size, mem::kMemReserve | mem::kMemCommit, 4u) == 0,
           "allocate test arena");
    Expect(mem::Commit(kGameSingleton & ~(kPage - 1u), kPage), "commit game singleton page");
    Expect(mem::Commit(kGlobalTickCounter & ~(kPage - 1u), kPage), "commit global tick counter page");
    Expect(mem::Commit(kFrameHistoryBase & ~(kPage - 1u), kPage), "commit frame history page");

    const uint32_t stack = alloc + 15u * kPage;

    TestBlendLayerSwap(base, alloc + 0u * kPage, stack);
    TestTrackStateClear(base, alloc + 2u * kPage, stack);
    TestLodChainBuilder(base, alloc + 4u * kPage, stack);
    TestWorldTickAndTeardownIterators(base, alloc + 6u * kPage, stack);

    size = 0u;
    Expect(mem::FreeVirtual(alloc, size, mem::kMemRelease) == 0, "release test arena");
    std::cout << "pool_lifetime: all tests passed\n";
    return 0;
}
