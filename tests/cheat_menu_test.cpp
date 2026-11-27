#include <cassert>
#include <cstdio>
#include <mutex>
#include <thread>
#include "app/app.h"
#include "audio/output.h"
#include "common/cheat_state.h"
#include "common/live_settings.h"
#include "common/menu.h"
#include "common/mouse_keyboard.h"
#include "common/options.h"

namespace app {
int saves = 0;
std::recursive_mutex& UiLock() { static std::recursive_mutex mutex; return mutex; }
Settings& Get() { static Settings values; return values; }
void Save() { ++saves; }
}
namespace game { Options& Opt() { static Options values; return values; } }
namespace input {
const Action* Actions(size_t* count) { *count = 0; return nullptr; }
void ResetBindings() {}
}
namespace audio { void SetOutputMode(uint32_t) {} }

int main() {
    size_t count = 999;
    app::rows::Page(4, &count);
    assert(count == 0); // No unverified rows, weapon buttons or Black template controls.
    app::rows::Page(0, &count);
    assert(count > 0);
    app::rows::Page(1, &count);
    assert(count > 0);
    settings::Values graphics_camera;
    graphics_camera.render_percent = 95;
    graphics_camera.aniso = 4;
    graphics_camera.screen_filter = 2;
    graphics_camera.right_sensitivity = 2.25f;
    graphics_camera.invert_x = true;
    settings::live.Write(graphics_camera);
    // Test fixture only: inject raw state to check that the actual menu reset clears it.
    // This is not a runtime cheat, nor evidence of gameplay effects.
    cheats::detail::session.Write({true, true, true, 150, 5});
    app::rows::Defaults(4);
    assert(cheats::Read() == cheats::Values{});
    assert(settings::Read() == graphics_camera && app::saves == 0);
    std::thread ui([] { for (int i = 0; i < 50000; ++i) app::rows::Defaults(4); });
    std::thread game_render([&] {
        for (int i = 0; i < 50000; ++i) {
            assert(cheats::Read() == cheats::Values{});
            assert(settings::Read() == graphics_camera);
        }
    });
    ui.join();
    game_render.join();
    assert(app::saves == 0);
    std::puts("cheat_menu_test: PASS (no unverified rows, actual menu reset, graphics/camera isolation, no save)");
}
