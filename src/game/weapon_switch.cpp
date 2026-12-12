// Manual weapon switching on D-pad up.
//
// The game already has a "next weapon" routine, player_cycle_weapon: it moves to the next slot that is owned and
// has ammo. input_update only calls it when R is pressed AND the byte D_800E022D is set, and that byte belongs to
// the cheat flags (cheat_flags_*), which normal play never sets. These hooks let D-pad up (bit 0x0800, unused by
// the game) reach the same call without touching any cheat flag, so ammo, damage and pickups stay as they are.
// The R path is left exactly as the game had it.
//
// Some weapons refill, but only while they are in hand (player_check_bounds): the default gun (slot 0, type 1) and
// weapon types 0xA and 0xF (the ricochet laser in Hungry Tonite?, for one). When the default gun runs dry the game
// calls player_select_weapon, which moves on to the next weapon with ammo; in a normal level there is none, so the
// game stays on the gun and it refills. With a second weapon the gun was dropped for the rest of the level, and an
// empty refilling weapon left behind could never be reached again, since the cycle skips empty slots. So:
//   - player_select_weapon does nothing while the default gun is in hand (it stays and refills, as in a level
//     without other weapons);
//   - a D-pad up press gives every empty, owned refilling weapon other than the current one a single round, so
//     the cycle can reach it (the refill does the rest once it is in hand).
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

    constexpr uint32_t PlayerPointerAddress = 0x800AF148; // D_800AF148, the player
    constexpr uint32_t CurrentSlotOffset = 0x27C;
    constexpr uint32_t SlotsOffset = 0x104;               // 13 slots: s32 ammo, u16 type at +6, u8 owned at +8
    constexpr uint32_t SlotSize = 0x18;
    constexpr int32_t WeaponSlots = 13;

    uint32_t &mem_word(uint8_t *rdram, uint32_t vaddr) {
        return *reinterpret_cast<uint32_t *>(rdram + (vaddr - 0x80000000U));
    }

    uint16_t mem_half(uint8_t *rdram, uint32_t vaddr) {
        return *reinterpret_cast<uint16_t *>(rdram + ((vaddr ^ 2) - 0x80000000U));
    }

    uint8_t mem_byte(uint8_t *rdram, uint32_t vaddr) {
        return rdram[(vaddr ^ 3) - 0x80000000U];
    }

    uint32_t player(uint8_t *rdram) {
        const uint32_t p = mem_word(rdram, PlayerPointerAddress);
        return ((p >= 0x80000000U) && (p < 0x80800000U)) ? p : 0;
    }
}

extern "C" void ewj3d_weapon_switch_button(uint8_t *rdram, recomp_context *ctx) {
    const bool held = (mem_word(rdram, HeldButtonsAddress) & ButtonDpadUp) != 0;
    switchThisFrame = held && !previousHeld;
    previousHeld = held;
    if (switchThisFrame) {
        ctx->r2 = 1;
        const uint32_t p = player(rdram);
        if (p != 0) {
            const int32_t current = int32_t(mem_word(rdram, p + CurrentSlotOffset));
            for (int32_t i = 0; i < WeaponSlots; i++) {
                const uint32_t slot = p + SlotsOffset + uint32_t(i) * SlotSize;
                const uint16_t type = mem_half(rdram, slot + 6);
                const bool refills = (i == 0) || (type == 0xA) || (type == 0xF);
                if ((i != current) && refills && (mem_byte(rdram, slot + 8) != 0) && (int32_t(mem_word(rdram, slot)) <= 0)) {
                    mem_word(rdram, slot) = 1;
                }
            }
        }
    }
}

// player_select_weapon entry: returns 1 (skip the function) while the default gun is in hand.
extern "C" int ewj3d_keep_default_gun(uint8_t *rdram, recomp_context *ctx) {
    (void)ctx;
    const uint32_t p = player(rdram);
    return (p != 0) && (int32_t(mem_word(rdram, p + CurrentSlotOffset)) == 0);
}

extern "C" void ewj3d_weapon_switch_flag(uint8_t *rdram, recomp_context *ctx) {
    if (switchThisFrame) {
        ctx->r2 = 1;
        switchThisFrame = false;
    }
}
