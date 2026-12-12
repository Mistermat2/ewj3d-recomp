// Drops model draws whose segment points nowhere before the frame goes to the renderer.
//
// D-pad up switches weapons through the game's cheat routine (weapon_switch.cpp), which, unlike the game's own
// switch, also lets the player leave a weapon a level hands out (the ricochet laser in Hungry Tonite?). The
// default gun works there, but in some rooms one of its shot models is drawn from memory the level reuses: the
// frame's display list then sets segment 3 to a value like 0xFFF80000 and calls a "display list" at garbage,
// and the renderer walks texture data (black or red screen, slow motion, then a crash).
//
// Every model draw in the frame's top-level list is "G_MOVEWORD segment 3 = base; G_DL model". Right before the
// game sends the frame (pause_check_controller 0x8003A1F0), this turns each such pair whose base is not a KSEG0
// RDRAM address into no-ops, so the rest of the frame draws normally.

#include <cstdint>

#include "recomp.h"

namespace {
    constexpr uint32_t DisplayListBuffer = 0x800D9D20; // D_800D9D20
    constexpr uint32_t DisplayListSize = 0x5DC0;
    constexpr uint32_t SetSegment3W0 = 0xBC000C06;     // F3D G_MOVEWORD, G_MW_SEGMENT, segment 3
    constexpr uint32_t CallW0 = 0x06000000;            // F3D G_DL (push)
    constexpr uint32_t EndW0 = 0xB8000000;             // F3D G_ENDDL

    uint32_t &word(uint8_t *rdram, uint32_t vaddr) {
        return *reinterpret_cast<uint32_t *>(rdram + (vaddr & 0x7FFFFF));
    }

    bool in_rdram(uint32_t p) {
        return (p >= 0x80000000U) && (p < 0x80800000U);
    }
}

extern "C" void ewj3d_dl_guard(uint8_t *rdram, recomp_context *ctx) {
    (void)ctx;
    for (uint32_t a = DisplayListBuffer; a + 16 <= DisplayListBuffer + DisplayListSize; a += 8) {
        const uint32_t w0 = word(rdram, a);
        if (w0 == EndW0) {
            break;
        }
        if ((w0 == SetSegment3W0) && !in_rdram(word(rdram, a + 4)) && (word(rdram, a + 8) == CallW0)) {
            word(rdram, a) = 0;
            word(rdram, a + 4) = 0;
            word(rdram, a + 8) = 0;
            word(rdram, a + 12) = 0;
        }
    }
}
