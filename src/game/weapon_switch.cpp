// Manual weapon switching on D-pad up.
//
// The game already has a "next weapon" routine, player_cycle_weapon: it moves to the next slot that is owned and
// has ammo. input_update only calls it when R is pressed AND the byte D_800E022D is set, and that byte belongs to
// the cheat flags (cheat_flags_*), which normal play never sets. These hooks let D-pad up (bit 0x0800, unused by
// the game) reach the same call without touching any cheat flag, so ammo, damage and pickups stay as they are.
// The R path is left exactly as the game had it.
//
// input_update:
//   0x8008470C  beqz $v0 ...   $v0 = pressed buttons & 0x10 (R)      -> also 1 on a fresh D-pad up press
//   0x8008471C  beqz $v0 ...   $v0 = D_800E022D (cheat flag)        -> also 1 on that same press

#include <cstdint>

#include "recomp.h"

namespace {
    constexpr uint32_t HeldButtonsAddress = 0x800D40E8;   // buttons currently held
    constexpr uint32_t ButtonDpadUp = 0x0800;

    bool previousHeld = false;
    bool switchThisFrame = false;

    uint32_t mem_word(uint8_t *rdram, uint32_t vaddr) {
        return *reinterpret_cast<uint32_t *>(rdram + (vaddr - 0x80000000U));
    }
}

extern "C" void ewj3d_weapon_switch_button(uint8_t *rdram, recomp_context *ctx) {
    const bool held = (mem_word(rdram, HeldButtonsAddress) & ButtonDpadUp) != 0;
    switchThisFrame = held && !previousHeld;
    previousHeld = held;
    if (switchThisFrame) {
        ctx->r2 = 1;
    }
}

extern "C" void ewj3d_weapon_switch_flag(uint8_t *rdram, recomp_context *ctx) {
    if (switchThisFrame) {
        ctx->r2 = 1;
        switchThisFrame = false;
    }
}
