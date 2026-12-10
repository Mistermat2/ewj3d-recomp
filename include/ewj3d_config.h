#ifndef __EWJ3D_CONFIG_H__
#define __EWJ3D_CONFIG_H__

#include <filesystem>
#include <string>

namespace ewj3d {
    inline const std::u8string program_id = u8"EarthwormJim3DRecompiled";
    inline const std::string program_name = "Earthworm Jim 3D: Recompiled";

    namespace configkeys {
        namespace general {
        }
    }

    void init_config();
};

#endif
