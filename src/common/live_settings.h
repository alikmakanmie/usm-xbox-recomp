#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>

namespace settings {
// Canonical cross-thread values. No reader retains references into the store.
struct Values {
    uint32_t render_percent = 67, fps_cap = 30, aniso = 0;
    bool vsync = true, fps_counter = false;
    uint32_t screen_filter = 0, anti_aliasing = 0;
    bool bloom = true, hdr = false; // legacy config only
    bool dynamic_resolution = false;
    uint32_t dynamic_target_fps = 30, dynamic_min_percent = 50, dynamic_max_percent = 100, dynamic_hold = 5;
    float mouse_sensitivity = 1, touch_sensitivity = 1, left_sensitivity = 1, right_sensitivity = 1;
    bool invert_mouse = false, invert_x = false, invert_y = false;
    uint32_t left_deadzone = 0, right_deadzone = 0;
    bool touch_visible = true;
    uint32_t touch_opacity = 85;
    bool operator==(const Values&) const = default;
};
inline float Sensitivity(float v) { return std::isfinite(v) ? std::clamp(v, 0.25f, 3.0f) : 1.0f; }
inline Values Validate(Values v) {
    v.render_percent = std::clamp(v.render_percent, 50u, 125u);
    v.fps_cap = 30; // frame-timed game/movie path: higher caps are unsafe
    if (v.aniso != 0 && v.aniso != 1 && v.aniso != 2 && v.aniso != 4 && v.aniso != 8 && v.aniso != 16) v.aniso = 0;
    v.screen_filter = std::min(v.screen_filter, 8u);
    v.anti_aliasing = std::min(v.anti_aliasing, 2u);
    v.dynamic_target_fps = 30;
    v.dynamic_min_percent = std::clamp(v.dynamic_min_percent, 50u, 125u);
    v.dynamic_max_percent = std::clamp(v.dynamic_max_percent, v.dynamic_min_percent, 125u);
    v.dynamic_hold = std::clamp(v.dynamic_hold, 1u, 30u);
    v.mouse_sensitivity = Sensitivity(v.mouse_sensitivity);
    v.touch_sensitivity = Sensitivity(v.touch_sensitivity);
    v.left_sensitivity = Sensitivity(v.left_sensitivity);
    v.right_sensitivity = Sensitivity(v.right_sensitivity);
    v.left_deadzone = std::min(v.left_deadzone, 30u);
    v.right_deadzone = std::min(v.right_deadzone, 30u);
    v.touch_opacity = std::clamp(v.touch_opacity, 20u, 100u);
    return v;
}
class Store {
    mutable std::mutex mutex_;
    Values values_;
public:
    Values Read() const { std::lock_guard lock(mutex_); return values_; }
    void Write(Values v) { std::lock_guard lock(mutex_); values_ = Validate(v); }
};
inline Store live;
inline Values Read() { return live.Read(); }
// Device capabilities are published by Vulkan; UI never invents unsupported AF levels.
inline std::atomic<uint32_t> max_aniso{1};
inline std::atomic<bool> vsync_optional{false};
} // namespace settings
