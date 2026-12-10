#ifndef __EWJ3D_GAME_H__
#define __EWJ3D_GAME_H__

#include <cstdint>
#include <span>
#include <vector>
#include "recomp.h"

namespace ewj3d {
    void game_on_init(uint8_t* rdram, recomp_context* ctx);
};

#endif
