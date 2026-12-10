#include "ewj3d_launcher.h"
#include <atomic>
#include <cstdlib>
#include <string>
#include <unistd.h>
#include "librecomp/game.hpp"

void ewj3d::launcher_animation_setup(recompui::LauncherMenu *menu) {
    auto context = recompui::get_current_context();
    recompui::Element *background_container = menu->get_background_container();
    background_container->set_background_color({ 0x00, 0x00, 0x00, 0xFF });

    (void)context;
}

// The launcher only shows when it has something to ask. With a valid ROM the game
// starts on its own a few frames after the launcher comes up. Without one (first
// run, or the ROM was removed) the launcher stays to ask for it, and the game
// starts as soon as a valid ROM has been picked. A marker file ewj3d_show_launcher
// in the app folder keeps the launcher open (for mods or switching the ROM).
void ewj3d::launcher_animation_update(recompui::LauncherMenu *menu) {
    (void)menu;
    static int frames = 0;
    static bool done = false;
    static bool keep_launcher = false;
    if (done || (++frames < 3)) {
        return;
    }

    if (frames == 3) {
        const char *folder = getenv("APP_FOLDER_PATH");
        keep_launcher = (folder != nullptr) && (access((std::string(folder) + "/ewj3d_show_launcher").c_str(), F_OK) == 0);
    }

    if (keep_launcher) {
        done = true;
        return;
    }

    std::u8string game_id = u8"ewj3d.us";
    if (!recomp::is_rom_valid(game_id)) {
        return;
    }

    done = true;
    recompui::update_game_mod_id("ewj3d");
    recomp::start_game(game_id, {});
    recompui::hide_all_contexts();
}
