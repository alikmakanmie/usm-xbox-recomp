#pragma once
#include <toml++/toml.hpp>
#include <filesystem>
#include <fstream>
#include "common/live_settings.h"

namespace settings {
// Signed parsing is intentional: negative TOML values must not wrap to UINT_MAX.
inline Values Decode(const toml::table& t, Values v = {}) {
    auto number = [&](const char* key, uint32_t& value) {
        if (auto n = t[key].value<int64_t>()) value = uint32_t(std::clamp(*n, int64_t(0), int64_t(UINT32_MAX)));
    };
    auto real = [&](const char* key, float& value) { if (auto n = t[key].value<double>()) value = float(*n); };
    auto flag = [&](const char* key, bool& value) { if (auto n = t[key].value<bool>()) value = *n; };
    number("render_percent", v.render_percent);
    number("fps_cap", v.fps_cap);
    number("anisotropic_filtering", v.aniso);
    number("screen_filter", v.screen_filter);
    number("anti_aliasing", v.anti_aliasing);
    number("dynamic_target_fps", v.dynamic_target_fps);
    number("dynamic_min_percent", v.dynamic_min_percent);
    number("dynamic_max_percent", v.dynamic_max_percent);
    number("dynamic_hold", v.dynamic_hold);
    number("left_stick_deadzone", v.left_deadzone);
    number("right_stick_deadzone", v.right_deadzone);
    number("touch_controls_opacity", v.touch_opacity);
    real("mouse_sensitivity", v.mouse_sensitivity);
    real("touch_sensitivity", v.touch_sensitivity);
    real("left_stick_sensitivity", v.left_sensitivity);
    real("right_stick_sensitivity", v.right_sensitivity);
    flag("vsync", v.vsync);
    flag("fps_counter", v.fps_counter);
    flag("bloom", v.bloom);
    flag("hdr", v.hdr);
    flag("dynamic_resolution", v.dynamic_resolution);
    flag("invert_mouse", v.invert_mouse);
    flag("camera_invert_x", v.invert_x);
    flag("camera_invert_y", v.invert_y);
    flag("touch_controls_visible", v.touch_visible);
    return Validate(v);
}
inline void Encode(toml::table& t, const Values& input) {
    const auto v = Validate(input);
    t.insert_or_assign("render_percent", int64_t(v.render_percent));
    t.insert_or_assign("fps_cap", int64_t(v.fps_cap));
    t.insert_or_assign("anisotropic_filtering", int64_t(v.aniso));
    t.insert_or_assign("screen_filter", int64_t(v.screen_filter));
    t.insert_or_assign("anti_aliasing", int64_t(v.anti_aliasing));
    t.insert_or_assign("dynamic_target_fps", int64_t(v.dynamic_target_fps));
    t.insert_or_assign("dynamic_min_percent", int64_t(v.dynamic_min_percent));
    t.insert_or_assign("dynamic_max_percent", int64_t(v.dynamic_max_percent));
    t.insert_or_assign("dynamic_hold", int64_t(v.dynamic_hold));
    t.insert_or_assign("left_stick_deadzone", int64_t(v.left_deadzone));
    t.insert_or_assign("right_stick_deadzone", int64_t(v.right_deadzone));
    t.insert_or_assign("touch_controls_opacity", int64_t(v.touch_opacity));
    t.insert_or_assign("mouse_sensitivity", double(v.mouse_sensitivity));
    t.insert_or_assign("touch_sensitivity", double(v.touch_sensitivity));
    t.insert_or_assign("left_stick_sensitivity", double(v.left_sensitivity));
    t.insert_or_assign("right_stick_sensitivity", double(v.right_sensitivity));
    t.insert_or_assign("vsync", v.vsync);
    t.insert_or_assign("fps_counter", v.fps_counter);
    t.insert_or_assign("bloom", v.bloom);
    t.insert_or_assign("hdr", v.hdr);
    t.insert_or_assign("dynamic_resolution", v.dynamic_resolution);
    t.insert_or_assign("invert_mouse", v.invert_mouse);
    t.insert_or_assign("camera_invert_x", v.invert_x);
    t.insert_or_assign("camera_invert_y", v.invert_y);
    t.insert_or_assign("touch_controls_visible", v.touch_visible);
}
// Caller serializes writers (production uses app::UiLock). Failed writes preserve the last config.
inline bool WriteFile(const std::filesystem::path& path, const toml::table& table) {
    auto temporary = path;
    temporary += ".tmp";
    {
        std::ofstream output(temporary, std::ios::trunc);
        output << table << "\n";
        output.flush();
        if (!output) return false;
        output.close();
        if (!output) return false;
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    return !error;
}
} // namespace settings
