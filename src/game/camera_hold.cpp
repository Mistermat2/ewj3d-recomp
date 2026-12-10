// Free camera rotation while C-left / C-right is held.
//
// The original game turns the third-person camera 45 degrees per *press* of C-left / C-right and then snaps it
// to one of eight directions, so turning any distance means tapping the button over and over.
//
// How the game's camera works (camera_update, vram 0x8000F514): the camera keeps a *wanted* offset from the
// player (D_800C5B54) and every frame moves its real position toward it by at most a tenth of its distance to
// the player, eased as it gets close. The field the C buttons rotate (camera + 0x1FC / 0x204) is rebuilt every
// frame from the camera's real position; when the game rotates it and sets $s4, the result is checked against
// the level (camera_collision / camera_raycast) and, if clear, becomes the new wanted offset.
//
// This hook sits right after the "newly pressed" word has been loaded and before C-left / C-right are tested
// (vram 0x8000FB30, see the [[patches.hook]] entry in ewj3d.us.toml). While exactly one of the two buttons is
// held it does every frame what the game does once per press, with a smaller angle: it puts the wanted offset
// a fixed lead ahead of where the camera is now, so the game's own follow code turns the camera at its normal
// top speed, with its own smoothing and its own wall checks. The two bits are hidden from the original test, so
// the 45 degree step and the snap never run. On the first frame after release the wanted offset is set to where
// the camera is, so it stops there instead of coasting through the remaining lead. Every gate the game applies
// before that point (camera mode, R not held, timers) still applies, because the hook is only reached after them.

#include <cmath>
#include <cstdint>

#include "recomp.h"

namespace {
    constexpr uint32_t HeldButtonsAddress = 0x800D40E8;   // input struct + 0x10: buttons currently held
    constexpr uint32_t CameraOffsetX = 0x1FC;             // camera struct: offset from the player, X
    constexpr uint32_t CameraOffsetZ = 0x204;             // camera struct: offset from the player, Z
    constexpr uint32_t ButtonCLeft = 0x0002;
    constexpr uint32_t ButtonCRight = 0x0001;
    // How far ahead of the camera the wanted direction is kept while turning. The game's follow speed grows with
    // this angle up to about 28.6 degrees (0.5 rad) and is flat above it; a larger lead only makes the wall check
    // reject the turn more often.
    constexpr float LeadDegrees = 30.0f;

    float &mem_float(uint8_t *rdram, uint32_t vaddr) {
        return *reinterpret_cast<float *>(rdram + (vaddr - 0x80000000U));
    }

    uint32_t mem_word(uint8_t *rdram, uint32_t vaddr) {
        return *reinterpret_cast<uint32_t *>(rdram + (vaddr - 0x80000000U));
    }
}

extern "C" void ewj3d_camera_hold(uint8_t *rdram, recomp_context *ctx) {
    static bool was_turning = false;

    const uint32_t held = mem_word(rdram, HeldButtonsAddress);
    const bool left = (held & ButtonCLeft) != 0;
    const bool right = (held & ButtonCRight) != 0;
    if (left == right) {
        // Neither or both. If a turn was in progress, $s4 = 1 with the offset untouched makes the camera's current
        // position the wanted one, which ends the turn here.
        if (was_turning) {
            was_turning = false;
            ctx->r20 = 1;
        }

        return;
    }

    was_turning = true;

    static const float c = std::cos(LeadDegrees * (3.14159265f / 180.0f));
    static const float s = std::sin(LeadDegrees * (3.14159265f / 180.0f));
    const uint32_t camera = uint32_t(ctx->r17);
    float &offset_x = mem_float(rdram, camera + CameraOffsetX);
    float &offset_z = mem_float(rdram, camera + CameraOffsetZ);
    const float x = offset_x;
    const float z = offset_z;
    if (left) {
        // Same sense as the original C-left step: x' = c*x + s*z, z' = -s*x + c*z.
        offset_x = c * x + s * z;
        offset_z = -s * x + c * z;
    }
    else {
        offset_x = c * x - s * z;
        offset_z = s * x + c * z;
    }

    // $s4 = 1 is what the original sets on a turn ("the offset changed"); $s0, which requests the snap to eight
    // directions, is deliberately left alone. Hide the two buttons from the press test that follows.
    ctx->r20 = 1;
    ctx->r3 &= ~uint64_t(ButtonCLeft | ButtonCRight);
}
