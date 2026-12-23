// Second names for region functions that a region address table must call by a name that is itself remapped.
//
// pal_*_addresses.h move the NTSC names to a region's addresses with object-like macros, and the preprocessor
// rescans a macro's replacement: when the target address is also an NTSC name with its own entry, the call chains
// into a third function. PAL EU: sub_00228C90 (the 0x0C pool allocator used by the scene-node LOD chain builder,
// pool_lifetime.cpp) resolved to sub_00229730, the mix-bin volume getter, and the LOD builder wrote through the
// float it returned; on the Switch that faulted on guest address 0x0C while the city streamed in. PAL DE has two
// more such chains.
//
// This file includes no address table, so the names below are the real region symbols; the tables point at these
// forwarders instead of at the remapped name.
#include "cpu/x86_ops.h"

#if defined(TCNYC_PAL_EU) && TCNYC_PAL_EU && !(defined(TCNYC_PAL_DE) && TCNYC_PAL_DE)
#define TCNYC_REGION_ALIAS(target)                                                   \
    X86_EXTERN_FUNC(target);                                                         \
    X86_EXTERN_FUNC(__imp__##target);                                                \
    X86_FUNC(tcnyc_region_##target) { target(ctx, base); }                           \
    X86_FUNC(tcnyc_region___imp__##target) { __imp__##target(ctx, base); }
TCNYC_REGION_ALIAS(sub_002291F0)
#elif defined(TCNYC_PAL_DE) && TCNYC_PAL_DE
#define TCNYC_REGION_ALIAS(target)                                                   \
    X86_EXTERN_FUNC(target);                                                         \
    X86_EXTERN_FUNC(__imp__##target);                                                \
    X86_FUNC(tcnyc_region_##target) { target(ctx, base); }                           \
    X86_FUNC(tcnyc_region___imp__##target) { __imp__##target(ctx, base); }
TCNYC_REGION_ALIAS(sub_0007DD80)
TCNYC_REGION_ALIAS(sub_000B0160)
#endif
