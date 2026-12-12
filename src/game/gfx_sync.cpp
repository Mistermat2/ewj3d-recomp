// Keeps the game from running ahead of the renderer.
//
// Earthworm Jim 3D builds a frame, sends it to libultra's scheduler and, without waiting for anything, goes on to
// the next frame's logic (game_update follows game_draw in its main loop; game_init also submits a frame and then
// loads a level). The scheduler only starts a graphics task on the next vertical retrace. On the console that was
// harmless: the slow part of a level load is cartridge DMA, so the RSP had long finished the pending frame before
// any of its models were overwritten. Here DMA and game logic are effectively instant, so the frame still waiting
// for the retrace ended up calling display lists that had already been replaced by level data, and the renderer
// walked unrelated memory (garbage on screen, then a crash).
//
// This hook runs right after the game sends a graphics task to the scheduler (vram 0x8003A21C, see the
// [[patches.hook]] entry in ewj3d.us.toml) and holds the calling game thread until the renderer has read that
// task. While it waits it lets higher priority game threads run (the scheduler, audio), which is what gets the
// task started in the first place.

#include <chrono>
#include <cstdint>
#include <cstdio>

#include "recomp.h"

extern "C" void yield_self_1ms(uint8_t *rdram);
extern "C" uint64_t ewj3d_gfx_tasks_read(void);
extern "C" uint64_t ewj3d_gfx_tasks_submitted(void);
extern "C" void ewj3d_pin_fast_cores(void); // thread_affinity.cpp
extern "C" void ewj3d_frame_done(void);     // thread_affinity.cpp

extern "C" void ewj3d_wait_gfx_task(uint8_t *rdram, recomp_context *ctx) {
    (void)ctx;
    ewj3d_pin_fast_cores();

    // Graphics tasks the game has handed to the scheduler so far. The scheduler starts each of them exactly once and
    // in order, so this count and the renderer's count of tasks read refer to the same sequence. It is never rewound:
    // rewinding it after a slow frame would leave every later wait satisfied by the previous frame's read.
    static uint64_t tasks_queued = 0;
    static uint32_t timeouts_logged = 0;
    static uint32_t consecutive_timeouts = 0;
    tasks_queued++;

    const auto start = std::chrono::steady_clock::now();
    while (ewj3d_gfx_tasks_read() < tasks_queued) {
        if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(500)) {
            // The renderer is not consuming tasks right now (first frame while it starts up, app in the background,
            // surface lost). Do not freeze the game over it.
            if (timeouts_logged < 8) {
                timeouts_logged++;
                fprintf(stderr, "EWJ3D: frame %llu was not read by the renderer within 500 ms (read so far: %llu); continuing.\n",
                    (unsigned long long)(tasks_queued), (unsigned long long)(ewj3d_gfx_tasks_read()));
            }

            // Only if this keeps happening is the count itself wrong (a task that never reached the renderer).
            if (++consecutive_timeouts >= 4) {
                tasks_queued = ewj3d_gfx_tasks_submitted();
                consecutive_timeouts = 0;
            }

            ewj3d_frame_done();
            return;
        }

        yield_self_1ms(rdram);
    }

    consecutive_timeouts = 0;
    ewj3d_frame_done();
}
