#pragma once
#include "app/app.h"
#include "common/options.h"
#include "common/live_settings.h"
namespace settings {
// Caller holds app::UiLock. Legacy rows edit staging fields, never shared state.
inline Values Staged() {
    const auto& s = app::Get();
    const auto& o = game::Opt();
    Values v;
    v.render_percent = s.render_percent;
    v.fps_cap = s.fps_cap;
    v.aniso = s.aniso;
    v.vsync = s.vsync;
    v.screen_filter = o.screen_filter;
    v.anti_aliasing = o.anti_aliasing;
    v.dynamic_target_fps = o.dynamic_target_fps;
    v.dynamic_min_percent = o.dynamic_min_percent;
    v.dynamic_max_percent = o.dynamic_max_percent;
    v.dynamic_hold = o.dynamic_hold;
    v.left_deadzone = o.left_deadzone;
    v.right_deadzone = o.right_deadzone;
    v.mouse_sensitivity = o.mouse_sensitivity;
    v.touch_sensitivity = o.touch_sensitivity;
    v.left_sensitivity = o.left_sensitivity;
    v.right_sensitivity = o.right_sensitivity;
    v.fps_counter = o.fps_counter;
    v.bloom = o.bloom;
    v.hdr = o.hdr;
    v.dynamic_resolution = o.dynamic_resolution;
    v.invert_mouse = o.invert_mouse;
    v.invert_x = o.camera_invert_x;
    v.invert_y = o.camera_invert_y;
    v.touch_visible = o.touch_controls_visible;
    v.touch_opacity = o.touch_controls_opacity;
    return v;
}
inline void Stage(const Values& v) {
    auto& s = app::Get();
    auto& o = game::Opt();
    s.render_percent = v.render_percent;
    s.fps_cap = v.fps_cap;
    s.aniso = v.aniso;
    s.vsync = v.vsync;
    o.screen_filter = v.screen_filter;
    o.anti_aliasing = v.anti_aliasing;
    o.dynamic_target_fps = v.dynamic_target_fps;
    o.dynamic_min_percent = v.dynamic_min_percent;
    o.dynamic_max_percent = v.dynamic_max_percent;
    o.dynamic_hold = v.dynamic_hold;
    o.left_deadzone = v.left_deadzone;
    o.right_deadzone = v.right_deadzone;
    o.mouse_sensitivity = v.mouse_sensitivity;
    o.touch_sensitivity = v.touch_sensitivity;
    o.left_sensitivity = v.left_sensitivity;
    o.right_sensitivity = v.right_sensitivity;
    o.fps_counter = v.fps_counter;
    o.bloom = v.bloom;
    o.hdr = v.hdr;
    o.dynamic_resolution = v.dynamic_resolution;
    o.invert_mouse = v.invert_mouse;
    o.camera_invert_x = v.invert_x;
    o.camera_invert_y = v.invert_y;
    o.touch_controls_visible = v.touch_visible;
    o.touch_controls_opacity = v.touch_opacity;
}
inline void Publish() {
    const auto v = Validate(Staged());
    Stage(v);
    live.Write(v);
}
} // namespace settings
