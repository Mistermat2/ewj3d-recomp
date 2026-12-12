// Billboard sprites (marbles) in front of the blob shadows.
//
// particles_draw draws the marbles as texture rectangles at a primitive depth, translucent and without writing
// the depth buffer (render mode 0x005049D8). The blob shadows come after them as decals, which only check that
// they lie on the ground, so a marble's shadow showed through any marble in front of it.
//
// Where particles_draw sets up that render mode (0x800060A8..0x80006120, once per run of sprites of one type),
// the hook adds depth writes and an alpha threshold to marble runs only, so the transparent corners write no
// depth. A shadow then fails its decal test wherever a marble is in front of the ground. Other sprites keep the
// game's mode: with depth writes, a laser shot fired straight ahead hid the shots behind it. Their runs turn
// the threshold off again, as does ewj3d_sprite_depth_end after particles_draw.

#include <cstdint>

#include "recomp.h"

namespace {
    constexpr uint32_t SetRenderModeW0 = 0xB900031D;  // G_SETOTHERMODE_L, G_MDSFT_RENDERMODE, 29 bits
    constexpr uint32_t SpriteRenderMode = 0x005049D8;
    constexpr uint32_t ZUpdate = 0x20;                // Z_UPD
    constexpr uint32_t SetAlphaCompareW0 = 0xB9000002; // G_SETOTHERMODE_L, G_MDSFT_ALPHACOMPARE, 2 bits
    constexpr uint32_t AlphaCompareThreshold = 1;     // G_AC_THRESHOLD
    constexpr uint32_t SetBlendColorW0 = 0xF9000000;  // G_SETBLENDCOLOR (its alpha is the threshold)
    constexpr uint32_t Threshold = 0x40;
    constexpr uint16_t MarbleSpriteType = 62;         // index into D_800AED24; its texture is the marble

    uint32_t &word(uint8_t *rdram, uint32_t vaddr) {
        return *reinterpret_cast<uint32_t *>(rdram + (vaddr & 0x7FFFFF));
    }

    uint16_t half(uint8_t *rdram, uint32_t vaddr) {
        return *reinterpret_cast<uint16_t *>(rdram + ((vaddr ^ 2) & 0x7FFFFF));
    }

    void put(uint8_t *rdram, uint32_t &cursor, uint32_t w0, uint32_t w1) {
        word(rdram, cursor) = w0;
        word(rdram, cursor + 4) = w1;
        cursor += 8;
    }
}

// particles_draw 0x80006124: the display list cursor is at 0x370($sp) and $t2 is the sprite, whose type is the
// halfword at 0x10. If the setup above just ran, its last command is the sprite render mode.
extern "C" void ewj3d_sprite_depth(uint8_t *rdram, recomp_context *ctx) {
    const uint32_t cursorPtr = uint32_t(ctx->r29) + 0x370;
    uint32_t cursor = word(rdram, cursorPtr);
    if ((word(rdram, cursor - 8) != SetRenderModeW0) || (word(rdram, cursor - 4) != SpriteRenderMode)) {
        return;
    }

    if (half(rdram, uint32_t(ctx->r10) + 0x10) == MarbleSpriteType) {
        word(rdram, cursor - 4) = SpriteRenderMode | ZUpdate;
        put(rdram, cursor, SetAlphaCompareW0, AlphaCompareThreshold);
        put(rdram, cursor, SetBlendColorW0, Threshold);
    }
    else {
        put(rdram, cursor, SetAlphaCompareW0, 0);
    }
    word(rdram, cursorPtr) = cursor;
}

// Called from ewj3d_particles_end with the display list cursor; returns the bytes written.
extern "C" uint32_t ewj3d_sprite_depth_end(uint8_t *rdram, uint32_t cursor) {
    const uint32_t start = cursor;
    put(rdram, cursor, SetAlphaCompareW0, 0);
    return cursor - start;
}
