#include <cassert>
#include <cstdio>
#include <string_view>
#include <toml++/toml.hpp>
#include "app/app.h"
#include "audio/output.h"
#include "common/menu.h"
#include "common/mouse_keyboard.h"
#include "common/options.h"
#include "core/input.h"
#include "core/log.h"

namespace logx { void Write(Level, const char*, ...) {} }

namespace app { bool MenuOpen() { return true; } void DrawUi(double) {} }
namespace input {
void SeenPad(const Pad&) {}
void Keyboard(Pad&) {}
bool KeyboardActive() { return false; }
void LoadBindings() {}
}
namespace audio { void SetOutputMode(uint32_t) {} }

int main() {
    const auto legacy = toml::parse(R"(
god_mode = true
unlock_levels = true
game_speed = 150
costume_override = true
costume_index = 5
infinite_ammo = true
rapid_fire = 4
no_recoil = true
one_hit_kill = true
infinite_grenades = true
unlock_black_ops = true
esp = true
aimbot = true
)");
    constexpr std::string_view excluded[] = {"god_mode", "unlock_levels", "game_speed", "costume_override",
        "costume_index", "infinite_ammo", "rapid_fire", "no_recoil", "one_hit_kill", "infinite_grenades",
        "unlock_black_ops", "esp", "aimbot", "USM_SAVE_TRACE", "USM_FRAME_DUMP", "USM_UNLOCK_CITY_TEST"};
    toml::table saved;
    for (const auto& option : app::kGame.options) {
        for (const auto key : excluded) assert(key != option.key);
        if (option.flag) *option.flag = legacy[option.key].value_or(*option.flag);
        else *option.value = legacy[option.key].value_or(*option.value);
        if (option.flag) saved.insert(option.key, *option.flag);
        else saved.insert(option.key, int64_t(*option.value));
    }
    app::kGame.load(&legacy);
    app::kGame.save(&saved);
    for (const auto key : excluded) assert(!saved.contains(key));
    const auto& o = game::Opt();
    assert(!o.god_mode && !o.unlock_levels && o.game_speed == 100 && o.rapid_fire == 0);
    assert(!o.infinite_ammo && !o.no_recoil && !o.one_hit_kill && !o.infinite_grenades);
    assert(!o.unlock_black_ops && !o.esp && !o.aimbot);
    // The actual game-info input filter still blocks attacks and camera while settings are open.
    input::Pad pad{};
    pad.connected = true; pad.buttons = 0xFFFF; pad.analog[0] = 255; pad.rx = 20000;
    app::kGame.pad(0, pad);
    assert(pad.connected && pad.buttons == 0 && pad.analog[0] == 0 && pad.rx == 0);
    std::puts("cheat_config_test: PASS (legacy keys ignored, not persisted, clean defaults, input blocking)");
}
