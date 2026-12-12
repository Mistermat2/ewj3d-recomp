// Widescreen and upscaling fixes for things the game draws in 2D.
//
// 1. Sprites (marbles, pickups, particles drawn as billboards) in obj_draw_all (vram 0x8007C724).
//    The game projects each sprite to the 320x240 screen itself and then:
//      - skips it unless it overlaps 0..320 horizontally (0x8007D388..0x8007D3C0, against D_800AF142 = 320);
//      - mirrors its x (320 - x) and builds a texture rectangle whose left edge is clamped at 0, moving the
//        texture start instead (0x8007D618..0x8007D690).
//    RT64 widens the 3D picture to 16:9, but these rectangles stay inside the 4:3 area, so marbles vanish or are
//    cut at the old screen edges. The hooks below widen the visible range by Margin pixels on each side and move
//    every sprite Margin pixels to the right before the rectangle is built, so nothing on the extra left strip
//    is negative and gets clamped. A G_EX rect offset of -Margin, set at the start of the sprite pass and cleared
//    at its end, puts them back where they belong. obj_draw_all draws no other rectangle, so the offset touches
//    only sprites. (RT64 also clips rectangles with a full-width scissor to the 4:3 area; patch 06 widens that.)
//
// 2. Images drawn as a textured mesh (model_instance_build, vram 0x80014FEC), such as the spinning spiral behind
//    the title menu. The image is cut in tiles; every tile row loads its texels starting one row early and skips
//    that row with its texture coordinates (t starts at one texel). For the last row that extra row lies before
//    the image in RAM. The title spiral sits right after the 320x240 framebuffer at 0x140000, so that row is the
//    framebuffer's last line, and RT64 treats the whole load as a copy of the framebuffer: half the background
//    came out wrong. The hook loads the last row from the image's first line instead and moves its texture
//    coordinates down one texel, which samples the same texels without touching the memory before the image.

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "recomp.h"
#include "ewj3d_support.h"
#include "ultramodern/config.hpp"

namespace {
    // How far the picture reaches past 4:3, from the window's shape and the Aspect Ratio setting.
    // With "Original", or a window no wider than 4:3, every fix below does nothing.
    struct Widescreen {
        int32_t margin;    // room added on each side, in 320-wide screen pixels
        float cullWiden;   // how much wider the 3D offscreen tests have to be
        float spiralScale; // how much bigger the menu spiral has to be to keep its corners off screen
    };

    Widescreen widescreen() {
        if (ultramodern::renderer::get_graphics_config().ar_option == ultramodern::renderer::AspectRatio::Original) {
            return { 0, 1.0f, 1.0f };
        }

        // Width relative to 4:3: 1.33 for 16:9, 1.67 for 20:9.
        const float ratio = ewj3d::window_aspect_ratio() / (4.0f / 3.0f);
        if (ratio <= 1.0f) {
            return { 0, 1.0f, 1.0f };
        }

        // Extra width per side (53.3 pixels at 16:9), rounded up to 16 pixels (64 at 16:9). The culls get 5% more so
        // nothing pops right at the border (1.4 at 16:9), the spiral a little over the ratio (1.35 at 16:9).
        const float extraPerSide = 320.0f * (ratio - 1.0f) / 2.0f;
        return { int32_t(std::ceil(extraPerSide / 16.0f)) * 16, ratio * 1.05f, ratio * 1.0125f };
    }

    // RT64 extended GBI (rt64_extended_gbi.h), F3DEX: hooks ride on G_SPNOOP (0x00).
    constexpr uint32_t HookMagic = 0x525464;
    constexpr uint32_t HookOpEnable = 0x1;
    constexpr uint32_t ExtendedOpcode = 0x64;
    constexpr uint32_t SetRectAlignV1 = 0x000006;
    constexpr uint32_t OriginNone = 0x800;

    uint32_t &word(uint8_t *rdram, uint32_t vaddr) {
        return *reinterpret_cast<uint32_t *>(rdram + ((vaddr | 0x80000000U) - 0x80000000U));
    }

    int16_t &half(uint8_t *rdram, uint32_t vaddr) {
        // RDRAM is stored word-swapped by the recompiler: halfword at addr lives at addr ^ 2.
        return *reinterpret_cast<int16_t *>(rdram + (((vaddr | 0x80000000U) - 0x80000000U) ^ 2));
    }

    uint8_t byte(uint8_t *rdram, uint32_t vaddr) {
        return *(rdram + (((vaddr | 0x80000000U) - 0x80000000U) ^ 3));
    }

    // Writes gEXEnable + gEXSetRectAlign(NONE, NONE, offset, 0, offset, 0) at dl; returns the bytes written.
    uint32_t write_rect_offset(uint8_t *rdram, uint32_t dl, int32_t offsetQuarterPixels, bool enable) {
        uint32_t at = dl;
        if (enable) {
            word(rdram, at + 0) = (0x00U << 24) | HookMagic;
            word(rdram, at + 4) = (HookOpEnable << 28) | ExtendedOpcode;
            at += 8;
        }

        const uint32_t off = uint32_t(offsetQuarterPixels) & 0xFFFF;
        word(rdram, at + 0) = (ExtendedOpcode << 24) | SetRectAlignV1;
        word(rdram, at + 4) = OriginNone | (OriginNone << 12);
        word(rdram, at + 8) = (off << 16);
        word(rdram, at + 12) = (off << 16);
        at += 16;
        return at - dl;
    }
}

// 0x8007C7FC, after obj_draw_all's early exit: $s1 is the display list cursor.
extern "C" void ewj3d_sprites_begin(uint8_t *rdram, recomp_context *ctx) {
    const uint32_t dl = uint32_t(ctx->r17);
    ctx->r17 = int64_t(int32_t(dl + write_rect_offset(rdram, dl, -widescreen().margin * 4, true)));
}

// 0x8007D390: $f0 = x + radius, about to be tested against 0.
extern "C" void ewj3d_sprites_cull_left(uint8_t *rdram, recomp_context *ctx) {
    ctx->f0.fl += float(widescreen().margin);
}

// 0x8007D3A8 and 0x8007D620: $v0 = screen width (D_800AF142), used for the right-hand test and for mirroring x.
extern "C" void ewj3d_sprites_widen(uint8_t *rdram, recomp_context *ctx) {
    ctx->r2 += widescreen().margin;
}

// 0x8007DB84, obj_draw_all about to store its final display list cursor ($s1).
extern "C" void ewj3d_sprites_end(uint8_t *rdram, recomp_context *ctx) {
    const uint32_t dl = uint32_t(ctx->r17);
    ctx->r17 = int64_t(int32_t(dl + write_rect_offset(rdram, dl, 0, false)));
}

// 0x80015510, model_instance_build about to return; $s0 = the object.
extern "C" void ewj3d_image_mesh_fix(uint8_t *rdram, recomp_context *ctx) {
    const uint32_t obj = uint32_t(ctx->r16);
    const uint32_t verts = word(rdram, obj + 0x80);
    const uint32_t dl = word(rdram, obj + 0x84);
    const uint32_t image = word(rdram, obj + 0x88);
    if (verts == 0 || dl == 0 || image == 0) {
        return;
    }

    const uint32_t rowBytes = uint32_t(byte(rdram, image + 8)) * 2 * 2;
    const uint32_t imageStart = word(rdram, image + 4) & 0x1FFFFFFF;

    // Header of four commands, then nine per tile: G_VTX, G_SETTIMG, ...
    for (uint32_t tile = 0;; tile++) {
        const uint32_t cmd = dl + 0x20 + tile * 0x48;
        if ((word(rdram, cmd) >> 24) != 0x04) {
            break;
        }

        const uint32_t timg = cmd + 8;
        if ((word(rdram, timg) & 0xFFF00000U) != 0xFD100000U) {
            break;
        }

        const uint32_t tileVerts = verts + tile * 0x40;
        const uint32_t texAddr = word(rdram, timg + 4);
        if (texAddr >= imageStart || (imageStart - texAddr) > rowBytes) {
            continue;
        }

        // The last row: its lowest t is one texel (0x40 with the 0.5 texture scale).
        if (half(rdram, tileVerts + 0x2A) != 0x40 || half(rdram, tileVerts + 0x3A) != 0x40) {
            continue;
        }

        word(rdram, timg + 4) = texAddr + rowBytes;
        for (uint32_t v = 0; v < 4; v++) {
            half(rdram, tileVerts + v * 0x10 + 0xA) -= 0x40;
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Queued sprites (particles_draw). Two producers feed particle_add_sprite with x in quarter
// pixels: obj_draw_all's deferred sprites (already shifted right by Margin by the hooks above)
// and particles_spawn_sprite (marbles, sparkles). Shift the latter too, widen its offscreen test,
// and draw the whole queue with a -Margin rectangle offset so negative x is no longer clamped.
// ---------------------------------------------------------------------------------------------

// particles_spawn_sprite 0x80080628: $f0 = x + radius, tested against 0.
extern "C" void ewj3d_particles_cull_left(uint8_t *rdram, recomp_context *ctx) {
    ctx->f0.fl += float(widescreen().margin);
}

// particles_spawn_sprite 0x80080650: $f0 = x - radius, tested against the screen width.
extern "C" void ewj3d_particles_cull_right(uint8_t *rdram, recomp_context *ctx) {
    ctx->f0.fl -= float(widescreen().margin);
}

// particles_spawn_sprite 0x80080764: $a2/$a3 = left/right x in pixels, about to become quarter pixels.
extern "C" void ewj3d_particles_shift(uint8_t *rdram, recomp_context *ctx) {
    ctx->r6 = int64_t(int32_t(int32_t(ctx->r6) + widescreen().margin));
    ctx->r7 = int64_t(int32_t(int32_t(ctx->r7) + widescreen().margin));
}

// game_draw 0x8003C684 (jal particles_draw) and 0x8003C68C (after it): $s0 = &display list cursor.
extern "C" void ewj3d_particles_begin(uint8_t *rdram, recomp_context *ctx) {
    const uint32_t cursorPtr = uint32_t(ctx->r16);
    const uint32_t dl = word(rdram, cursorPtr);
    word(rdram, cursorPtr) = dl + write_rect_offset(rdram, dl, -widescreen().margin * 4, true);
}

extern "C" uint32_t ewj3d_sprite_depth_end(uint8_t *rdram, uint32_t cursor);

extern "C" void ewj3d_particles_end(uint8_t *rdram, recomp_context *ctx) {
    const uint32_t cursorPtr = uint32_t(ctx->r16);
    uint32_t dl = word(rdram, cursorPtr);
    dl += write_rect_offset(rdram, dl, 0, false);
    dl += ewj3d_sprite_depth_end(rdram, dl); // sprite_depth.cpp
    word(rdram, cursorPtr) = dl;
}

// ---------------------------------------------------------------------------------------------
// Sky / 2D backdrop (backdrop_draw_layer). It tiles texture rectangles from a scrolled start x
// while x < D_800AF142, so it stops at the 4:3 edge. While it runs, widen the screen width by
// 2*Margin and draw with a -Margin rectangle offset: the tiles then cover -Margin..320+Margin.
// (The sky's horizontal scroll ends up Margin pixels different, which nothing ties it to.)
// ---------------------------------------------------------------------------------------------
namespace {
    constexpr uint32_t ScreenWidthAddr = 0x800AF142;
    constexpr uint32_t BackdropDataAddr = 0x800E0420;
    int16_t savedScreenWidth = 0;
    bool backdropWidened = false;
}

// backdrop_draw_layer entry: $a0 = &display list cursor; returns at once when D_800E0420 is null.
extern "C" void ewj3d_backdrop_begin(uint8_t *rdram, recomp_context *ctx) {
    if (word(rdram, BackdropDataAddr) == 0) {
        return;
    }

    const uint32_t cursorPtr = uint32_t(ctx->r4);
    const uint32_t dl = word(rdram, cursorPtr);
    word(rdram, cursorPtr) = dl + write_rect_offset(rdram, dl, -widescreen().margin * 4, true);
    savedScreenWidth = half(rdram, ScreenWidthAddr);
    half(rdram, ScreenWidthAddr) = int16_t(savedScreenWidth + 2 * widescreen().margin);
    backdropWidened = true;
}

// backdrop_draw_layer 0x80014B10: $v0 = display list cursor, about to be stored back.
extern "C" void ewj3d_backdrop_end(uint8_t *rdram, recomp_context *ctx) {
    if (!backdropWidened) {
        return;
    }

    const uint32_t dl = uint32_t(ctx->r2);
    ctx->r2 = int64_t(int32_t(dl + write_rect_offset(rdram, dl, 0, false)));
    half(rdram, ScreenWidthAddr) = savedScreenWidth;
    backdropWidened = false;
}

// ---------------------------------------------------------------------------------------------
// Menu spiral (obj_model_setup with o[0xD4] set: a rotating backdrop scaled by the 5th argument,
// loaded into $f22 at 0x80015548). Scale it up so its corners stay off the wider screen.
// Hooked at 0x8001554C, where $a1 is still the object.
// ---------------------------------------------------------------------------------------------
extern "C" void ewj3d_spinning_backdrop_scale(uint8_t *rdram, recomp_context *ctx) {
    const uint32_t obj = uint32_t(ctx->r5);
    if (byte(rdram, obj + 0xD4) != 0) {
        ctx->f22.fl *= widescreen().spiralScale;
    }
}

// ---------------------------------------------------------------------------------------------
// 3D offscreen tests made for 4:3. Both project with the game's 4:3 matrix and drop what falls
// outside the clip range in x, so things at the widened edges vanished. Widen x by cullWiden
// (1.4 at 16:9: the screen is 1.33x as wide as 4:3, plus a margin so nothing pops at the border).
// ---------------------------------------------------------------------------------------------

// water_draw_surface (really the level object visibility test) 0x80038F24, 0x80038FE0,
// 0x800390A0, 0x8003915C; and water_draw_ripples (animated objects: enemies, hedgehogs, cows) 0x8003999C, 0x80039A70, 0x80039B48, 0x80039C20:
// $f0 = -1.0 or +1.0, compared against a projected x.
extern "C" void ewj3d_level_cull_x(uint8_t *rdram, recomp_context *ctx) {
    ctx->f0.fl *= widescreen().cullWiden;
}

// obj_draw_all 0x8007CAC4: $f0 = the object's projected x, about to be tested against +-1.2.
extern "C" void ewj3d_objects_cull_x(uint8_t *rdram, recomp_context *ctx) {
    ctx->f0.fl /= widescreen().cullWiden;
}

// ---------------------------------------------------------------------------------------------
// Draw distance. game_draw stores the object cut distance D_800D417C each frame (5600, or 8000 in
// some levels), below the 7200 far clip plane. Raise it to 6400, between the two: the full far
// plane cost too much on the K56 (more of the level and more objects every frame).
// ---------------------------------------------------------------------------------------------
// game_draw 0x8003ABF0: $v0 = the cut distance, about to be stored.
extern "C" void ewj3d_draw_distance(uint8_t *rdram, recomp_context *ctx) {
    constexpr int32_t DrawDistance = 6400;
    if (int32_t(ctx->r2) < DrawDistance) {
        ctx->r2 = DrawDistance;
    }
}
