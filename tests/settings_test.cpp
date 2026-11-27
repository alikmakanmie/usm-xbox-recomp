#include <cassert>
#include <sstream>
#include <thread>
#include <vector>
#include <unistd.h>
#include "common/settings_config.h"
#include "stick_input.h"
int main() {
    auto invalid = toml::parse(R"(
render_percent = -80
fps_cap = 60
anisotropic_filtering = 3
touch_sensitivity = nan
right_stick_sensitivity = 99.0
right_stick_deadzone = 90
left_stick_deadzone = -5
touch_controls_opacity = 0
dynamic_min_percent = 120
dynamic_max_percent = 40
screen_filter = 100
anti_aliasing = -1
)");
    const auto clamped = settings::Decode(invalid);
    assert(clamped.render_percent == 50 && clamped.fps_cap == 30 && clamped.aniso == 0);
    assert(clamped.touch_sensitivity == 1 && clamped.right_sensitivity == 3);
    assert(clamped.right_deadzone == 30 && clamped.left_deadzone == 0);
    assert(clamped.touch_opacity == 20 && clamped.dynamic_max_percent == 120);
    assert(clamped.screen_filter == 8 && clamped.anti_aliasing == 0);
    settings::Values v;
    v.render_percent = 125; v.aniso = 16; v.vsync = false;
    v.touch_sensitivity = .25f; v.right_sensitivity = 2.75f; v.right_deadzone = 17;
    v.invert_x = true; v.invert_y = true; v.touch_visible = false; v.touch_opacity = 45;
    v.screen_filter = 3; v.anti_aliasing = 1; v.fps_counter = true;
    toml::table table;
    settings::Encode(table, v);
    std::ostringstream text;
    text << table;
    assert(settings::Decode(toml::parse(text.str())) == v);
    const auto directory = std::filesystem::temp_directory_path() / ("usm-settings-file-" + std::to_string(getpid()));
    std::filesystem::create_directories(directory);
    const auto file = directory / "usm.toml";
    assert(settings::WriteFile(file, table));
    assert(settings::Decode(toml::parse_file(file.string())) == v);
    assert(!std::filesystem::exists(file.string() + ".tmp"));
    settings::Values defaults;
    settings::Encode(table, defaults);
    // A blocked temp path simulates a failed save: the previous config must survive.
    std::filesystem::create_directory(file.string() + ".tmp");
    assert(!settings::WriteFile(file, table));
    assert(settings::Decode(toml::parse_file(file.string())) == v);
    std::filesystem::remove(file.string() + ".tmp");
    assert(settings::WriteFile(file, table));
    assert(settings::Decode(toml::parse_file(file.string())) == defaults);
    std::filesystem::remove_all(directory);
    auto wrong_types = settings::Decode(toml::parse("touch_sensitivity = 'bad'\nrender_percent = []\nvsync = 1"));
    assert(wrong_types == settings::Values{});
    int16_t x = 1000, y = 1000;
    input::sticks::Camera(x, y, 20, 3, true, true);
    assert(x == 0 && y == 0);
    x = -32768; y = 32767;
    input::sticks::Camera(x, y, 0, 1, true, true);
    assert(x == 32767 && y == -32767);
    x = 10000; y = 0;
    input::sticks::Camera(x, y, 0, .5f, false, false);
    assert(x >= 4999 && x <= 5001 && y == 0);
    // A coherent snapshot must never mix fields from different updates.
    settings::Store store;
    auto a = v, b = settings::Values{};
    store.Write(a);
    std::vector<std::thread> workers;
    workers.emplace_back([&] { for (int i=0;i<50000;++i) store.Write(i%2 ? a : b); });
    for (int n=0;n<3;++n) workers.emplace_back([&] {
        for (int i=0;i<50000;++i) {
            const auto snapshot = store.Read();
            assert(snapshot == a || snapshot == b);
            toml::table t;
            if (i % 1000 == 0) {
                settings::Encode(t, snapshot);
                assert(settings::Decode(t) == snapshot);
            }
        }
    });
    for (auto& thread : workers) thread.join();
}
