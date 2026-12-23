// Addresses for the German PAL executable.
#pragma once
#include <cstdint>

// Guest addresses in this image that replace the USA build's constants.
constexpr uint32_t TC_ADDR(uint32_t usa) {
    switch (usa) {
        case 0x00016E2Au: return 0x00016E6Au;
        case 0x000173D5u: return 0x00017415u;
        case 0x0001CC6Cu: return 0x0001CD5Cu;
        case 0x0001E492u: return 0x0001E582u;
        case 0x00061A16u: return 0x00061AF6u;
        case 0x0007E1BAu: return 0x0007E36Au;
        case 0x0007E900u: return 0x0007EAB0u;
        case 0x0007EAC0u: return 0x0007EC70u;
        case 0x0007F510u: return 0x0007F6C0u;
        case 0x000802E0u: return 0x00080490u;
        case 0x000854A0u: return 0x000856B0u;
        case 0x0008746Au: return 0x0008768Au;
        case 0x0008748Du: return 0x000876ADu;
        case 0x0009F460u: return 0x0009F310u;
        case 0x000A5221u: return 0x000A51A1u;
        case 0x000A7558u: return 0x000A7528u;
        case 0x000A75DDu: return 0x000A75ADu;
        case 0x000A7910u: return 0x000A7A39u;
        case 0x000A794Bu: return 0x000A7AD1u;
        case 0x000A7952u: return 0x000A7AD8u;
        case 0x00110AD0u: return 0x00110D90u;
        case 0x00137600u: return 0x00137AA0u;
        case 0x001388AFu: return 0x00138D4Fu;
        case 0x00138B90u: return 0x00139030u;
        case 0x0013A1B0u: return 0x0013A650u;
        case 0x0013A480u: return 0x0013A920u;
        case 0x0013A850u: return 0x0013ACF0u;
        case 0x0013ABB0u: return 0x0013B050u;
        case 0x0013C180u: return 0x0013C620u;
        case 0x0013C1D0u: return 0x0013C670u;
        case 0x0013C4C0u: return 0x0013C960u;
        case 0x0013CB50u: return 0x0013CFF0u;
        case 0x0013CF40u: return 0x0013D3E0u;
        case 0x0013D350u: return 0x0013D7F0u;
        case 0x0013D750u: return 0x0013DBF0u;
        case 0x0013E7F0u: return 0x0013EC90u;
        case 0x0013E91Du: return 0x0013EDBDu;
        case 0x0013EB08u: return 0x0013EFA8u;
        case 0x0013F188u: return 0x0013F628u;
        case 0x0013F2BBu: return 0x0013F75Bu;
        case 0x0013F353u: return 0x0013F7F3u;
        case 0x0013F3DAu: return 0x0013F87Au;
        case 0x0013F5CAu: return 0x0013FA6Au;
        case 0x0013F7C2u: return 0x0013FC62u;
        case 0x0013F840u: return 0x0013FCE0u;
        case 0x0013FBE0u: return 0x00140080u;
        case 0x001400DAu: return 0x0014057Au;
        case 0x001420A0u: return 0x001423A0u;
        case 0x00142C90u: return 0x00142F90u;
        case 0x00142CEEu: return 0x00142DCEu;
        case 0x0014396Fu: return 0x00143C6Fu;
        case 0x00143DC6u: return 0x001440C6u;
        case 0x00143F29u: return 0x00144229u;
        case 0x00143FB9u: return 0x001442B9u;
        case 0x00144250u: return 0x00144550u;
        case 0x0014475Au: return 0x00144A5Au;
        case 0x00145350u: return 0x00145650u;
        case 0x00145AC6u: return 0x00145DC6u;
        case 0x00146CA0u: return 0x00146FA0u;
        case 0x00146CC8u: return 0x00146FC8u;
        case 0x00146D66u: return 0x00147066u;
        case 0x00146FC0u: return 0x001472C0u;
        case 0x00146FE8u: return 0x001472E8u;
        case 0x001472E0u: return 0x001475E0u;
        case 0x00147308u: return 0x00147608u;
        case 0x0014A240u: return 0x0014A540u;
        case 0x0014F460u: return 0x0014F760u;
        case 0x00150034u: return 0x00150334u;
        case 0x0016FCC0u: return 0x00170000u;
        case 0x00191650u: return 0x00191990u;
        case 0x00191800u: return 0x00191B40u;
        case 0x001A6870u: return 0x001A6B60u;  // start street race (dev menu)
        case 0x001B50ECu: return 0x001B547Cu;
        case 0x001BA40Eu: return 0x001BA79Eu;
        case 0x001BFFFBu: return 0x001C038Bu;
        case 0x001C7629u: return 0x001C79B9u;
        case 0x001CCC46u: return 0x001CCFD6u;
        case 0x001CCC72u: return 0x001CD002u;
        case 0x001CF101u: return 0x001CF491u;
        case 0x001D0316u: return 0x001D06A6u;
        case 0x001D07C0u: return 0x001D0B50u;
        case 0x0021CF50u: return 0x0021D000u;
        case 0x0021D0E0u: return 0x0021D190u;
        case 0x0021DC00u: return 0x0021DCB0u;
        case 0x0021E1A0u: return 0x0021E250u;
        case 0x0021EC70u: return 0x0021ED20u;
        case 0x0023E2A4u: return 0x0023E2D4u;
        case 0x0023E2EBu: return 0x0023E31Bu;
        case 0x0023EBCDu: return 0x0023EBFDu;
        case 0x0023F2D8u: return 0x0023F308u;
        case 0x00240D22u: return 0x00240D52u;
        case 0x00240E62u: return 0x00240E92u;
        case 0x00240F74u: return 0x00240FA4u;
        case 0x00240F8Eu: return 0x00240FBEu;
        case 0x00241010u: return 0x00241040u;
        case 0x0024BAB0u: return 0x0024BBC0u;
        case 0x00250E7Fu: return 0x00250FFFu;
        case 0x00251138u: return 0x002512B8u;
        case 0x002C8F50u: return 0x002C9190u;
        case 0x002D4A48u: return 0x002D4C6Cu;
        case 0x002D4A58u: return 0x002D4C7Cu;
        case 0x002D4A6Cu: return 0x002D4C90u;
        case 0x002D4A7Cu: return 0x002D4CA0u;
        case 0x002D5A7Cu: return 0x002D30ACu;
        case 0x002D9C44u: return 0x002D9E74u;
        case 0x002D9C48u: return 0x002D9E78u;
        case 0x002D9C4Cu: return 0x002D9E7Cu;
        case 0x002D9C50u: return 0x002D9E80u;
        case 0x002D9E0Cu: return 0x002DA03Cu;
        case 0x002D9E10u: return 0x002DA040u;
        case 0x002D9E14u: return 0x002DA044u;
        case 0x002D9E18u: return 0x002DA048u;
        case 0x002DA270u: return 0x002D30ACu;
        case 0x002E78BCu: return 0x002E7AFCu;
        case 0x002E78C0u: return 0x002E7B00u;
        case 0x002E7C5Cu: return 0x002E7E9Cu;
        case 0x002EA780u: return 0x002EA9C0u;
        case 0x002EA794u: return 0x002EA9D4u;
        case 0x002EA7B8u: return 0x002EA9F8u;
        case 0x002EA7CCu: return 0x002EAA0Cu;
        case 0x002EA7E0u: return 0x002EAA20u;
        case 0x002EA7E8u: return 0x002EAA28u;
        case 0x002EA7F4u: return 0x002EAA34u;
        case 0x002EA808u: return 0x002EAA48u;
        case 0x002EA81Cu: return 0x002EAA5Cu;
        case 0x002EA840u: return 0x002EAA80u;
        case 0x002EA854u: return 0x002EAA94u;
        case 0x002EA860u: return 0x002EAAA0u;
        case 0x002EA868u: return 0x002EAAA8u;
        case 0x002EA87Cu: return 0x002EAABCu;
        case 0x002EA890u: return 0x002EAAD0u;
        case 0x002EA8A4u: return 0x002EAAE4u;
        case 0x002EA8B8u: return 0x002EAAF8u;
        case 0x002EA8CCu: return 0x002EAB0Cu;
        case 0x002EA8E0u: return 0x002EAB20u;
        case 0x002EA8F4u: return 0x002EAB34u;
        case 0x002EA908u: return 0x002EAB48u;
        case 0x002EA920u: return 0x002EAB60u;
        case 0x002EA934u: return 0x002EAB74u;
        case 0x002EA980u: return 0x002EABC0u;
        case 0x002EA9B8u: return 0x002EABF8u;
        case 0x002EA9CCu: return 0x002EAC0Cu;
        case 0x002EA9F0u: return 0x002EAC30u;
        case 0x002ECDB0u: return 0x002ECFF0u;
        case 0x002F01B0u: return 0x002F03F0u;
        case 0x002F01B4u: return 0x002F03F4u;
        case 0x003376C8u: return 0x00337908u;
        case 0x00348988u: return 0x00348CC8u;
        case 0x00348A80u: return 0x00348DC0u;
        case 0x00348B20u: return 0x00348E60u;
        case 0x00348B9Cu: return 0x00348EDCu;
        case 0x00348C24u: return 0x00348F64u;
        case 0x00348E10u: return 0x00349150u;
        case 0x00349380u: return 0x003496C0u;
        case 0x003493CCu: return 0x0034970Cu;
        case 0x00351544u: return 0x00351884u;
        case 0x00351558u: return 0x00351898u;
        case 0x0035C30Cu: return 0x0035C64Cu;
        case 0x0035C310u: return 0x0035C650u;
        case 0x00360DD0u: return 0x0036110Cu;
        case 0x00360DE0u: return 0x0036111Cu;
        case 0x00360E00u: return 0x0036113Cu;
        case 0x00360E0Cu: return 0x0036114Cu;
        case 0x00363D0Cu: return 0x0036404Cu;
        case 0x00363D38u: return 0x00364078u;
        case 0x00363D3Cu: return 0x0036407Cu;
        case 0x00363D44u: return 0x00364084u;
        case 0x00363D50u: return 0x00364090u;
        case 0x0036FE80u: return 0x003701C0u;
        case 0x00373554u: return 0x003738A4u;
        case 0x0037493Cu: return 0x00374C8Cu;
        case 0x0037BD54u: return 0x0037C0A4u;
        case 0x0037BE08u: return 0x0037C158u;
        case 0x0037BE28u: return 0x0037C178u;
        case 0x0037D284u: return 0x0037D5D4u;
        case 0x0037D33Cu: return 0x0037D68Cu;
        case 0x0037D340u: return 0x0037D690u;
        case 0x0037D348u: return 0x0037D698u;
        case 0x0037F630u: return 0x0037F980u;
        case 0x0037F8BCu: return 0x0037FC0Cu;
        case 0x0037F8D0u: return 0x0037FC20u;
        case 0x0037F8F0u: return 0x0037FC40u;
        case 0x0037F8FCu: return 0x0037FC4Cu;
        case 0x0037F940u: return 0x0037FC90u;
        case 0x003EE31Au: return 0x003EE66Au;
        case 0x003F54CCu: return 0x003F581Cu;
        case 0x003F58E0u: return 0x003F5C30u;
        case 0x00400000u: return 0x003FFB80u;
        case 0x00420468u: return 0x004207B8u;
        case 0x004204ECu: return 0x0042083Cu;  // input state: right stick bytes at +0x70
        case 0x004C632Cu: return 0x004C66ACu;
        case 0x004C6380u: return 0x004C6700u;
        case 0x004D48A4u: return 0x004D4C24u;
        case 0x004D48A8u: return 0x004D4C28u;
        // Manual cases: data and guest constants the symbol scanner does not alias.
        // Keep these when regenerating the table.
        case 0x003493C0u: return 0x00349700u;  // per-frame planar reflection counter in 0x606F0
        case 0x0037F7B8u: return 0x0037FB08u;  // road reflection wetness intensity in 0x144250
        case 0x00018E46u: return 0x00018EF6u;  // 0x15420 return in the 0x18C80 spawn check
        case 0x0001C8A0u: return 0x0001C990u;
        case 0x0001CE10u: return 0x0001CF00u;
        case 0x0007D780u: return 0x0007D930u;
        case 0x0007D820u: return 0x0007D9D0u;
        case 0x0007D9B0u: return 0x0007DB60u;
        case 0x0007DA50u: return 0x0007DC00u;
        case 0x00083240u: return 0x000833C0u;
        case 0x000DBDE0u: return 0x000DBF10u;
        case 0x0001E370u: return 0x0001E460u;
        case 0x000C15AEu: return 0x000C166Eu;  // 0xAFF30 return after the Music Player list build
        case 0x00081CC0u: return 0x00081E40u;
        case 0x000828F0u: return 0x00082A70u;
        case 0x00144670u: return 0x00144970u;  // 0x137C00 return in the instance draw cull
        case 0x00148D10u: return 0x00149010u;  // tile instance walk
        case 0x00149B20u: return 0x00149E20u;  // building stencil shadow gather return
        case 0x00149B80u: return 0x00149E80u;  // building stencil shadow frustum cull return
        case 0x0014A73Bu: return 0x0014AA3Bu;  // 0x148D10 return in 0x14A240
        case 0x0014BD60u: return 0x0014C060u;
        case 0x0014C0D0u: return 0x0014C3D0u;
        case 0x0014C150u: return 0x0014C450u;
        case 0x002D3D9Cu: return 0x002D3FDCu;
        case 0x002D3DB4u: return 0x002D3FF4u;
        case 0x002D9654u: return 0x002D30ACu;  // ambient traffic car vtable
        case 0x002E3500u: return 0x002E3740u;  // traffic despawn/spawn limits
        case 0x002E3504u: return 0x002E3744u;
        case 0x002E4110u: return 0x002E4350u;
        case 0x003A7860u: return 0x003A7BB0u;
        case 0x0025A62Bu: return 0x0025A7ABu;  // sub_000C3750 return in sub_0025A540
        case 0x00373564u: return 0x003738B4u;  // CompressedFightingStyles count
        case 0x00373568u: return 0x003738B8u;  // CompressedFightingStyles translationTable
        case 0x00373574u: return 0x003738C4u;  // CompressedWeapons count
        case 0x00373578u: return 0x003738C8u;  // CompressedWeapons translationTable
        case 0x000FCFA0u: return 0x000FD1A0u;  // GetCurrentScriptActor
        case 0x0016DA10u: return 0x0016DD50u;  // PedNav::GetAwayFromRoadDir
        case 0x0021EC00u: return 0x0021ECB0u;  // Object::GetPos
        case 0x0013983Eu: return 0x00139CDEu;  // sub_0021C800 return in scene translucent pass
        case 0x00139844u: return 0x00139CE4u;  // sub_001B8720 return in scene translucent pass
        case 0x003F4F8Cu: return 0x003F52DCu;  // global tick counter (sub_0023C310)
        case 0x00420490u: return 0x004207E0u;  // frame timing history block (sub_0023C310)
        case 0x000CF490u: return 0x000CF560u;  // Cabbie CI spawn point hash
        case 0x000D97A0u: return 0x000D98B0u;  // CI crib / Cabbie cab spawner
        case 0x00148030u: return 0x00148330u;  // world streamer step at position
        case 0x00187DE0u: return 0x00188120u;  // object physical root (vehicle or actor)
        case 0x0021ED60u: return 0x0021EE10u;  // object message dispatch
        case 0x0021FB20u: return 0x0021FBD0u;  // world object lookup by id
        case 0x0037F610u: return 0x0037F960u;  // world manager
        case 0x0037F644u: return 0x0037F994u;  // world object table 1
        case 0x0037F674u: return 0x0037F9C4u;  // world object table 2
        case 0x002E4158u: return 0x002E4398u;  // on-foot camera target ramp step
        case 0x00348B60u: return 0x00348EA0u;  // on-foot camera pitch reset last pos
        case 0x00348B70u: return 0x00348EB0u;  // on-foot camera pitch reset flags
        case 0x00348BE4u: return 0x00348F24u;  // on-foot camera auto-align blend rate
        case 0x00348C64u: return 0x00348FA4u;  // on-foot camera idle-align blend rate
        default: return usa;
    }
}

// Recompiled function names in this image, so the host hooks attach to the right bodies.
#define sub_00013D90 sub_00013D90
#define __imp__sub_00013D90 __imp__sub_00013D90
#define sub_00014120 sub_00014120
#define __imp__sub_00014120 __imp__sub_00014120
#define sub_00014170 sub_00014170
#define __imp__sub_00014170 __imp__sub_00014170
#define sub_00014990 sub_00014A10
#define __imp__sub_00014990 __imp__sub_00014A10
#define sub_00014C30 sub_00014CB0
#define __imp__sub_00014C30 __imp__sub_00014CB0
#define sub_000158F0 sub_00015970
#define __imp__sub_000158F0 __imp__sub_00015970
#define sub_000168F0 sub_00016930
#define __imp__sub_000168F0 __imp__sub_00016930
#define sub_00017BE0 sub_00017C90
#define __imp__sub_00017BE0 __imp__sub_00017C90
#define sub_00018C80 sub_00018D30
#define __imp__sub_00018C80 __imp__sub_00018D30
#define sub_00019230 sub_000192E0
#define __imp__sub_00019230 __imp__sub_000192E0
#define sub_0001F030 sub_0001F0D0
#define __imp__sub_0001F030 __imp__sub_0001F0D0
#define sub_0001FD40 sub_0001FE30
#define __imp__sub_0001FD40 __imp__sub_0001FE30
#define sub_000205A0 sub_00020690
#define __imp__sub_000205A0 __imp__sub_00020690
#define sub_00021C10 sub_00021D00
#define __imp__sub_00021C10 __imp__sub_00021D00
#define sub_00024040 sub_00024130
#define __imp__sub_00024040 __imp__sub_00024130
#define sub_00025910 sub_00025A00
#define __imp__sub_00025910 __imp__sub_00025A00
#define sub_00029A40 sub_00029B30
#define __imp__sub_00029A40 __imp__sub_00029B30
#define sub_0002A7B0 sub_0002A8A0
#define __imp__sub_0002A7B0 __imp__sub_0002A8A0
#define sub_0002AAF0 sub_0002ABE0
#define __imp__sub_0002AAF0 __imp__sub_0002ABE0
#define sub_0001FCA0 sub_0001FD90
#define __imp__sub_0001FCA0 __imp__sub_0001FD90
#define sub_00027380 sub_00027470
#define __imp__sub_00027380 __imp__sub_00027470
#define sub_000225B0 sub_000226A0
#define __imp__sub_000225B0 __imp__sub_000226A0
#define sub_0002CFC0 sub_0002D0C0
#define __imp__sub_0002CFC0 __imp__sub_0002D0C0
#define sub_0002E200 sub_0002E2F0
#define __imp__sub_0002E200 __imp__sub_0002E2F0
#define sub_00058D90 sub_00058E60
#define __imp__sub_00058D90 __imp__sub_00058E60
#define sub_00068300 sub_00068460
#define __imp__sub_00068300 __imp__sub_00068460
#define sub_000703D0 sub_00070600
#define __imp__sub_000703D0 __imp__sub_00070600
#define sub_00072660 sub_00072890
#define __imp__sub_00072660 __imp__sub_00072890
#define sub_00074600 sub_000747D0
#define __imp__sub_00074600 __imp__sub_000747D0
// child scene node constructor (scene_nodes.cpp hook; not part of the generated table)
#define sub_000746B0 sub_00074880
#define __imp__sub_000746B0 __imp__sub_00074880
#define sub_0001E370 sub_0001E460
#define __imp__sub_0001E370 __imp__sub_0001E460
#define sub_0007D820 sub_0007D9D0
#define __imp__sub_0007D820 __imp__sub_0007D9D0
#define sub_0007DA50 sub_0007DC00
#define __imp__sub_0007DA50 __imp__sub_0007DC00
#define sub_0007DBD0 tcnyc_region_sub_0007DD80  // sub_0007DD80 is remapped itself: region_aliases.cpp
#define __imp__sub_0007DBD0 tcnyc_region___imp__sub_0007DD80  // __imp__sub_0007DD80 is remapped itself: region_aliases.cpp
#define sub_0007DD80 sub_0007DF30
#define __imp__sub_0007DD80 __imp__sub_0007DF30
#define sub_000823C0 sub_00082540
#define __imp__sub_000823C0 __imp__sub_00082540
#define sub_00083240 sub_000833C0
#define __imp__sub_00083240 __imp__sub_000833C0
#define sub_00087350 sub_00087570
#define __imp__sub_00087350 __imp__sub_00087570
#define sub_000A5200 sub_000A5180
#define __imp__sub_000A5200 __imp__sub_000A5180
#define sub_000A73F0 sub_000A73C0
#define __imp__sub_000A73F0 __imp__sub_000A73C0
#define sub_000AD5C0 sub_000AD770
#define __imp__sub_000AD5C0 __imp__sub_000AD770
#define sub_000B13C0 sub_000B14A0
#define __imp__sub_000B13C0 __imp__sub_000B14A0
#define sub_000B14F0 sub_000B15D0
#define __imp__sub_000B14F0 __imp__sub_000B15D0
#define sub_000B6400 sub_000B64E0
#define __imp__sub_000B6400 __imp__sub_000B64E0
#define sub_000C7B80 sub_000C7C50
#define __imp__sub_000C7B80 __imp__sub_000C7C50
#define sub_000CB400 sub_000CB4D0
#define __imp__sub_000CB400 __imp__sub_000CB4D0
#define sub_000DB4F0 sub_000DB600
#define __imp__sub_000DB4F0 __imp__sub_000DB600
#define sub_000F9C60 sub_000F9F20
#define sub_0009DDB0 sub_0009DC60
#define __imp__sub_0009DDB0 __imp__sub_0009DC60
#define __imp__sub_000F9C60 __imp__sub_000F9F20
#define sub_000FD220 sub_000FD420
#define __imp__sub_000FD220 __imp__sub_000FD420
#define sub_00136A70 sub_00136F10
#define __imp__sub_00136A70 __imp__sub_00136F10
#define sub_00136DB0 sub_00137250
#define __imp__sub_00136DB0 __imp__sub_00137250
#define sub_00137600 sub_00137AA0
#define __imp__sub_00137600 __imp__sub_00137AA0
#define sub_001378F0 sub_00137D90
#define __imp__sub_001378F0 __imp__sub_00137D90
#define sub_00138070 sub_00138510
#define __imp__sub_00138070 __imp__sub_00138510
#define sub_001387F0 sub_00138C90
#define __imp__sub_001387F0 __imp__sub_00138C90
#define sub_00138B90 sub_00139030
#define __imp__sub_00138B90 __imp__sub_00139030
#define sub_0013A1B0 sub_0013A650
#define __imp__sub_0013A1B0 __imp__sub_0013A650
#define sub_0013A480 sub_0013A920
#define __imp__sub_0013A480 __imp__sub_0013A920
#define sub_0013A850 sub_0013ACF0
#define __imp__sub_0013A850 __imp__sub_0013ACF0
#define sub_0013ABB0 sub_0013B050
#define __imp__sub_0013ABB0 __imp__sub_0013B050
#define sub_0013B460 sub_0013B900
#define __imp__sub_0013B460 __imp__sub_0013B900
#define sub_0013C390 sub_0013C830
#define __imp__sub_0013C390 __imp__sub_0013C830
#define sub_0013C4C0 sub_0013C960
#define __imp__sub_0013C4C0 __imp__sub_0013C960
#define sub_0013C8F0 sub_0013CD90
#define __imp__sub_0013C8F0 __imp__sub_0013CD90
#define sub_0013CB50 sub_0013CFF0
#define __imp__sub_0013CB50 __imp__sub_0013CFF0
#define sub_0013CF40 sub_0013D3E0
#define __imp__sub_0013CF40 __imp__sub_0013D3E0
#define sub_0013D100 sub_0013D5A0
#define __imp__sub_0013D100 __imp__sub_0013D5A0
#define sub_0013D350 sub_0013D7F0
#define __imp__sub_0013D350 __imp__sub_0013D7F0
#define sub_0013D750 sub_0013DBF0
#define __imp__sub_0013D750 __imp__sub_0013DBF0
#define sub_0013D880 sub_0013DD20
#define __imp__sub_0013D880 __imp__sub_0013DD20
#define sub_0013E4A0 sub_0013E940
#define __imp__sub_0013E4A0 __imp__sub_0013E940
#define sub_0013E7F0 sub_0013EC90
#define __imp__sub_0013E7F0 __imp__sub_0013EC90
#define sub_0013E91D sub_0013EDBD
#define __imp__sub_0013E91D __imp__sub_0013EDBD
#define sub_0013EB08 sub_0013EFA8
#define __imp__sub_0013EB08 __imp__sub_0013EFA8
#define sub_0013EF50 sub_0013F3F0
#define __imp__sub_0013EF50 __imp__sub_0013F3F0
#define sub_0013EFB0 sub_0013F450
#define __imp__sub_0013EFB0 __imp__sub_0013F450
#define sub_0013F090 sub_0013F530
#define __imp__sub_0013F090 __imp__sub_0013F530
#define sub_0013F4C0 sub_0013F960
#define __imp__sub_0013F4C0 __imp__sub_0013F960
#define sub_0013FBE0 sub_00140080
#define __imp__sub_0013FBE0 __imp__sub_00140080
#define sub_001400DA sub_0014057A
#define __imp__sub_001400DA __imp__sub_0014057A
#define sub_00141660 sub_00141960
#define __imp__sub_00141660 __imp__sub_00141960
#define sub_00141D40 sub_00142040
#define __imp__sub_00141D40 __imp__sub_00142040
#define sub_001420A0 sub_001423A0
#define __imp__sub_001420A0 __imp__sub_001423A0
#define sub_00142C90 sub_00142F90
#define __imp__sub_00142C90 __imp__sub_00142F90
#define sub_00142CE0 sub_00142FE0
#define __imp__sub_00142CE0 __imp__sub_00142FE0
#define sub_00142DB0 sub_001430B0
#define __imp__sub_00142DB0 __imp__sub_001430B0
#define sub_00143650 sub_00143950
#define __imp__sub_00143650 __imp__sub_00143950
#define sub_00144250 sub_00144550
#define __imp__sub_00144250 __imp__sub_00144550
#define sub_00145350 sub_00145650
#define __imp__sub_00145350 __imp__sub_00145650
#define sub_00145AC6 sub_00145DC6
#define __imp__sub_00145AC6 __imp__sub_00145DC6
#define sub_00146CA0 sub_00146FA0
#define __imp__sub_00146CA0 __imp__sub_00146FA0
#define sub_00146CC8 sub_00146FC8
#define __imp__sub_00146CC8 __imp__sub_00146FC8
#define sub_00146D66 sub_00147066
#define __imp__sub_00146D66 __imp__sub_00147066
#define sub_00146FC0 sub_001472C0
#define __imp__sub_00146FC0 __imp__sub_001472C0
#define sub_00146FE8 sub_001472E8
#define __imp__sub_00146FE8 __imp__sub_001472E8
#define sub_001472E0 sub_001475E0
#define __imp__sub_001472E0 __imp__sub_001475E0
#define sub_00147308 sub_00147608
#define __imp__sub_00147308 __imp__sub_00147608
#define sub_00148A00 sub_00148D00
#define __imp__sub_00148A00 __imp__sub_00148D00
#define sub_0014A240 sub_0014A540
#define __imp__sub_0014A240 __imp__sub_0014A540
#define sub_0014B390 sub_0014B690
#define __imp__sub_0014B390 __imp__sub_0014B690
#define sub_0014F460 sub_0014F760
#define __imp__sub_0014F460 __imp__sub_0014F760
#define sub_001785A0 sub_001788E0
#define __imp__sub_001785A0 __imp__sub_001788E0
#define __imp__sub_001785D0 __imp__sub_00178910
#define sub_001806B0 sub_001809F0
#define __imp__sub_001806B0 __imp__sub_001809F0
#define sub_0017FA70 sub_0017FDB0
#define __imp__sub_0017FA70 __imp__sub_0017FDB0
#define sub_00182830 sub_00182B70
#define __imp__sub_00182830 __imp__sub_00182B70
#define sub_001828C0 sub_00182C00
#define __imp__sub_001828C0 __imp__sub_00182C00
#define sub_00185D80 sub_001860C0
#define __imp__sub_00185D80 __imp__sub_001860C0
#define sub_00185D90 sub_001860D0
#define __imp__sub_00185D90 __imp__sub_001860D0
#define sub_0019D3B0 sub_0019D6F0
#define __imp__sub_0019D3B0 __imp__sub_0019D6F0
#define sub_001B1C60 sub_001B1FF0
#define __imp__sub_001B1C60 __imp__sub_001B1FF0
#define sub_001B3C00 sub_001B3F90
#define __imp__sub_001B3C00 __imp__sub_001B3F90
#define sub_001B4F20 sub_001B52B0
#define __imp__sub_001B4F20 __imp__sub_001B52B0
#define sub_001CA180 sub_001CA510
#define __imp__sub_001CA180 __imp__sub_001CA510
#define sub_0021C330 sub_0021C3E0
#define __imp__sub_0021C330 __imp__sub_0021C3E0
#define sub_0021C520 sub_0021C5D0
#define __imp__sub_0021C520 __imp__sub_0021C5D0
#define sub_0021C570 sub_0021C620
#define __imp__sub_0021C570 __imp__sub_0021C620
#define sub_0021C5C0 sub_0021C670
#define __imp__sub_0021C5C0 __imp__sub_0021C670
#define sub_0021C600 sub_0021C6B0
#define __imp__sub_0021C600 __imp__sub_0021C6B0
#define sub_0021C640 sub_0021C6F0
#define __imp__sub_0021C640 __imp__sub_0021C6F0
#define sub_0021C6D0 sub_0021C780
#define __imp__sub_0021C6D0 __imp__sub_0021C780
#define sub_0021C800 sub_0021C8B0
#define __imp__sub_0021C800 __imp__sub_0021C8B0
#define sub_0021CF50 sub_0021D000
#define __imp__sub_0021CF50 __imp__sub_0021D000
#define sub_0021DC00 sub_0021DCB0
#define __imp__sub_0021DC00 __imp__sub_0021DCB0
#define sub_0021E1A0 sub_0021E250
#define __imp__sub_0021E1A0 __imp__sub_0021E250
#define sub_0021FC00 sub_0021FCB0
#define __imp__sub_0021FC00 __imp__sub_0021FCB0
#define sub_002219E0 sub_00221A20
#define __imp__sub_002219E0 __imp__sub_00221A20
#define sub_002291F0 sub_002291D0
#define __imp__sub_002291F0 __imp__sub_002291D0
#define __imp__sub_00229120 __imp__sub_00229100
#define sub_00229D50 sub_00229D50
#define __imp__sub_00229D50 __imp__sub_00229D50
#define sub_0023DAD0 sub_0023DB00
#define __imp__sub_0023DAD0 __imp__sub_0023DB00
#define sub_002BBB10 sub_002BBD50
#define __imp__sub_002BBB10 __imp__sub_002BBD50
#define sub_00240003 sub_00240033
#define __imp__sub_00240003 __imp__sub_00240033
#define sub_00240CC0 sub_00240CF0
#define __imp__sub_00240CC0 __imp__sub_00240CF0
#define sub_00242F20 sub_00242FA0
#define __imp__sub_00242F20 __imp__sub_00242FA0
#define sub_00242F30 sub_00242FB0
#define __imp__sub_00242F30 __imp__sub_00242FB0
#define sub_00243000 sub_00243080
#define __imp__sub_00243000 __imp__sub_00243080
#define sub_002453C0 sub_00245440
#define __imp__sub_002453C0 __imp__sub_00245440
#define sub_00245BB0 sub_00245C30
#define __imp__sub_00245BB0 __imp__sub_00245C30
#define sub_00245CE0 sub_00245D60
#define __imp__sub_00245CE0 __imp__sub_00245D60
#define sub_00245EF0 sub_00245F70
#define __imp__sub_00245EF0 __imp__sub_00245F70
#define sub_0024C020 sub_0024C170
#define __imp__sub_0024C020 __imp__sub_0024C170
#define sub_0024C6E0 sub_0024C830
#define __imp__sub_0024C6E0 __imp__sub_0024C830
#define sub_0024CEC0 sub_0024D010
#define __imp__sub_0024CEC0 __imp__sub_0024D010
#define sub_00250170 sub_002502B0
#define __imp__sub_00250170 __imp__sub_002502B0
#define sub_00258EB0 sub_00259030
#define __imp__sub_00258EB0 __imp__sub_00259030
#define sub_0025DA90 sub_0025DC10
#define __imp__sub_0025DA90 __imp__sub_0025DC10
#define sub_000AFF30 sub_000B0070
#define __imp__sub_000AFF30 __imp__sub_000B0070
#define sub_00079A60 sub_00079C30
#define __imp__sub_00079A60 __imp__sub_00079C30
#define sub_000B8740 sub_000B8800
#define __imp__sub_000B8740 __imp__sub_000B8800
#define sub_000B89F0 sub_000B8AB0
#define __imp__sub_000B89F0 __imp__sub_000B8AB0
#define sub_00260710 sub_00260890
#define __imp__sub_00260710 __imp__sub_00260890
#define sub_0025DE90 sub_0025E010
#define __imp__sub_0025DE90 __imp__sub_0025E010
#define sub_0029F14F sub_0029F38F
#define __imp__sub_0029F14F __imp__sub_0029F38F
#define sub_0029F21F sub_0029F45F
#define __imp__sub_0029F21F __imp__sub_0029F45F
#define sub_0029F25C sub_0029F49C
#define __imp__sub_0029F25C __imp__sub_0029F49C
#define sub_0029F261 sub_0029F4A1
#define __imp__sub_0029F261 __imp__sub_0029F4A1
#define sub_0029F296 sub_0029F4D6
#define __imp__sub_0029F296 __imp__sub_0029F4D6
#define sub_0029F2E0 sub_0029F520
#define __imp__sub_0029F2E0 __imp__sub_0029F520
#define sub_0029F31A sub_0029F55A
#define __imp__sub_0029F31A __imp__sub_0029F55A
#define sub_0029F380 sub_0029F5C0
#define __imp__sub_0029F380 __imp__sub_0029F5C0
#define sub_0029F4C5 sub_0029F705
#define __imp__sub_0029F4C5 __imp__sub_0029F705
#define sub_0029F4E3 sub_0029F723
#define __imp__sub_0029F4E3 __imp__sub_0029F723
#define sub_0029F547 sub_0029F787
#define __imp__sub_0029F547 __imp__sub_0029F787
#define sub_0029F637 sub_0029F877
#define __imp__sub_0029F637 __imp__sub_0029F877
#define sub_0029F66D sub_0029F8AD
#define __imp__sub_0029F66D __imp__sub_0029F8AD
#define sub_00250580 sub_002506C0
#define __imp__sub_00250580 __imp__sub_002506C0
#define sub_0025F100 sub_0025F280
#define __imp__sub_0025F100 __imp__sub_0025F280
#define sub_0026381D sub_002639C7
#define __imp__sub_0026381D __imp__sub_002639C7
#define sub_002688F9 sub_00268AD9
#define __imp__sub_002688F9 __imp__sub_00268AD9
#define sub_00269405 sub_002695E5
#define __imp__sub_00269405 __imp__sub_002695E5
#define sub_00293541 sub_00293791
#define __imp__sub_00293541 __imp__sub_00293791
#define sub_0029366D sub_002938BD
#define __imp__sub_0029366D __imp__sub_002938BD
#define sub_002BEDE0 sub_002BF020
#define __imp__sub_002BEDE0 __imp__sub_002BF020
#define sub_00015420 sub_000154A0
#define __imp__sub_00015420 __imp__sub_000154A0
#define sub_00044090 sub_00044180
#define __imp__sub_00044090 __imp__sub_00044180
#define sub_00137C00 sub_001380A0
#define __imp__sub_00137C00 __imp__sub_001380A0
#define sub_00148D10 sub_00149010
#define __imp__sub_00148D10 __imp__sub_00149010

#define sub_001400D0 sub_0013FCE0
#define __imp__sub_001400D0 __imp__sub_0013FCE0
#define sub_001B8630 sub_001B89C0
#define __imp__sub_001B8630 __imp__sub_001B89C0
#define sub_00247270 sub_002472D0
#define __imp__sub_00247270 __imp__sub_002472D0
#define sub_00244080 sub_00244100
#define __imp__sub_00244080 __imp__sub_00244100
#define sub_002440F0 sub_00244170
#define __imp__sub_002440F0 __imp__sub_00244170
#define sub_000606F0 sub_000607D0
#define __imp__sub_000606F0 __imp__sub_000607D0
#define sub_000C3750 sub_000C3820
#define __imp__sub_000C3750 __imp__sub_000C3820
#define sub_000BB930 sub_000BB9F0
#define __imp__sub_000BB930 __imp__sub_000BB9F0
#define sub_001707A0 sub_00170AE0
#define __imp__sub_001707A0 __imp__sub_00170AE0
#define sub_0013E5A0 sub_0013EA40
#define __imp__sub_0013E5A0 __imp__sub_0013EA40
#define sub_000AE0D0 sub_000AE280
#define __imp__sub_000AE0D0 __imp__sub_000AE280
#define sub_000143B0 sub_000143B0
#define __imp__sub_000143B0 __imp__sub_000143B0
#define sub_00083610 sub_00083790
#define __imp__sub_00083610 __imp__sub_00083790
#define sub_001B9A00 sub_001B9D90
#define __imp__sub_001B9A00 __imp__sub_001B9D90
#define sub_0021E7D0 sub_0021E880
#define __imp__sub_0021E7D0 __imp__sub_0021E880
#define sub_0007D100 sub_0007D2B0
#define __imp__sub_0007D100 __imp__sub_0007D2B0
#define sub_00086D60 sub_00086F80
#define __imp__sub_00086D60 __imp__sub_00086F80
#define sub_001B9930 sub_001B9CC0
#define __imp__sub_001B9930 __imp__sub_001B9CC0
#define sub_001D0AC0 sub_001D0E50
#define __imp__sub_001D0AC0 __imp__sub_001D0E50
#define sub_0021CB40 sub_0021CBF0
#define __imp__sub_0021CB40 __imp__sub_0021CBF0
#define sub_000B0020 tcnyc_region_sub_000B0160  // sub_000B0160 is remapped itself: region_aliases.cpp
#define __imp__sub_000B0020 tcnyc_region___imp__sub_000B0160  // __imp__sub_000B0160 is remapped itself: region_aliases.cpp
#define sub_000B0060 sub_000B01A0
#define __imp__sub_000B0060 __imp__sub_000B01A0
#define sub_000B00A0 sub_000B01E0
#define __imp__sub_000B00A0 __imp__sub_000B01E0
#define sub_000B0160 sub_000B02A0
#define __imp__sub_000B0160 __imp__sub_000B02A0
#define sub_000B0190 sub_000B02D0
#define __imp__sub_000B0190 __imp__sub_000B02D0
#define sub_002574A0 sub_00257620
#define __imp__sub_002574A0 __imp__sub_00257620
#define sub_0005E4C0 sub_0005E590
#define __imp__sub_0005E4C0 __imp__sub_0005E590
#define sub_00016DD0 sub_00016E10
#define __imp__sub_00016DD0 __imp__sub_00016E10
#define sub_0007E9A0 sub_0007EB50
#define __imp__sub_0007E9A0 __imp__sub_0007EB50
#define sub_001C73F0 sub_001C7780
#define __imp__sub_001C73F0 __imp__sub_001C7780
#define sub_001D0020 sub_001D03B0
#define __imp__sub_001D0020 __imp__sub_001D03B0
#define sub_00238210 sub_00238210
#define __imp__sub_00238210 __imp__sub_00238210
#define sub_000E92B0 sub_000E9410
#define __imp__sub_000E92B0 __imp__sub_000E9410
#define sub_002168C0 sub_00216970
#define __imp__sub_002168C0 __imp__sub_00216970
#define sub_002169E0 sub_00216A90
#define __imp__sub_002169E0 __imp__sub_00216A90
#define sub_001394D0 sub_00139970
#define __imp__sub_001394D0 __imp__sub_00139970
#define sub_001B8720 sub_001B8AB0
#define __imp__sub_001B8720 __imp__sub_001B8AB0
#define sub_001547D0 sub_00154AD0
#define __imp__sub_001547D0 __imp__sub_00154AD0
#define sub_00139880 sub_00139D20
#define __imp__sub_00139880 __imp__sub_00139D20
#define sub_001462B0 sub_001465B0
#define __imp__sub_001462B0 __imp__sub_001465B0
#define sub_000FC910 sub_000FCB10
#define __imp__sub_000FC910 __imp__sub_000FCB10
#define sub_00195400 sub_00195740
#define __imp__sub_00195400 __imp__sub_00195740
#define sub_00241DD0 sub_00241E50
#define __imp__sub_00241DD0 __imp__sub_00241E50
#define sub_002BC8B0 sub_002BCAF0
#define __imp__sub_002BC8B0 __imp__sub_002BCAF0
#define sub_0022C1D0 sub_0022C1D0
#define __imp__sub_0022C1D0 __imp__sub_0022C1D0
#define sub_00244A90 sub_00244B10
#define __imp__sub_00244A90 __imp__sub_00244B10
#define sub_002101D0 sub_00210280
#define __imp__sub_002101D0 __imp__sub_00210280
#define sub_00210330 sub_002103E0
#define __imp__sub_00210330 __imp__sub_002103E0
#define sub_0020CCF0 sub_0020CDA0
#define __imp__sub_0020CCF0 __imp__sub_0020CDA0
#define sub_0021C920 sub_0021C9D0
#define __imp__sub_0021C920 __imp__sub_0021C9D0
#define sub_001365E0 sub_00136A80
#define __imp__sub_001365E0 __imp__sub_00136A80
#define sub_0021C380 sub_0021C430
#define __imp__sub_0021C380 __imp__sub_0021C430
#define sub_0021C650 sub_0021C700
#define __imp__sub_0021C650 __imp__sub_0021C700
#define sub_00228B00 sub_00228B00
#define __imp__sub_00228B00 __imp__sub_00228B00
#define sub_00228B20 sub_00228B20
#define __imp__sub_00228B20 __imp__sub_00228B20
#define sub_00228C90 sub_00228C90
#define __imp__sub_00228C90 __imp__sub_00228C90
#define sub_0021EAF0 sub_0021EBA0
#define __imp__sub_0021EAF0 __imp__sub_0021EBA0
#define sub_0021FCC0 sub_0021FD70
#define __imp__sub_0021FCC0 __imp__sub_0021FD70
#define sub_0021FD20 sub_0021FDD0
#define __imp__sub_0021FD20 __imp__sub_0021FDD0
#define sub_001DCFA0 sub_001DD280
#define __imp__sub_001DCFA0 __imp__sub_001DD280
#define sub_0023C150 sub_0023C150
#define __imp__sub_0023C150 __imp__sub_0023C150
#define sub_0023C310 sub_0023C310
#define __imp__sub_0023C310 __imp__sub_0023C310
#define sub_00243060 sub_002430E0
#define __imp__sub_00243060 __imp__sub_002430E0
#define sub_00268A85 sub_00268C65
#define __imp__sub_00268A85 __imp__sub_00268C65
#define sub_000201C0 sub_000202B0
#define __imp__sub_000201C0 __imp__sub_000202B0
#define sub_000214B0 sub_000215A0
#define __imp__sub_000214B0 __imp__sub_000215A0
#define sub_00022970 sub_00022A60
#define __imp__sub_00022970 __imp__sub_00022A60
#define sub_00022E90 sub_00022F80
#define __imp__sub_00022E90 __imp__sub_00022F80
#define sub_00028C50 sub_00028D40
#define __imp__sub_00028C50 __imp__sub_00028D40
#define sub_000DCC00 sub_000DCDA0
#define __imp__sub_000DCC00 __imp__sub_000DCDA0
#define sub_000E03A0 sub_000E0540
#define __imp__sub_000E03A0 __imp__sub_000E0540
#define sub_000E37C0 sub_000E3960
#define __imp__sub_000E37C0 __imp__sub_000E3960
#define sub_0014FF10 sub_00150210
#define __imp__sub_0014FF10 __imp__sub_00150210
#define sub_00245E10 sub_00245E90
#define __imp__sub_00245E10 __imp__sub_00245E90
#define sub_001A2BB0 sub_000145F0
#define __imp__sub_001A2BB0 __imp__sub_000145F0

// forwarders that keep the targets above from chaining through their own entries (region_aliases.cpp)
#include "cpu/x86_ops.h"
X86_EXTERN_FUNC(tcnyc_region_sub_0007DD80);
X86_EXTERN_FUNC(tcnyc_region___imp__sub_0007DD80);
X86_EXTERN_FUNC(tcnyc_region_sub_000B0160);
X86_EXTERN_FUNC(tcnyc_region___imp__sub_000B0160);
