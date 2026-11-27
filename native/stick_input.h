#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace input::sticks {

inline int16_t Axis(float value) {
    if (!std::isfinite(value)) return 0;
    value = std::clamp(value, -1.0f, 1.0f);
    return int16_t(std::lround(value * (value < 0 ? 32768.0f : 32767.0f)));
}

inline void Further(int16_t& target, int16_t value) {
    if (std::abs(int(value)) > std::abs(int(target))) target = value;
}

// Shape each source BEFORE merging, so one stick cannot lift another's noise
// past its radial deadzone. Zero remains zero even at non-default sensitivity.
inline void Shape(int16_t& x, int16_t& y, uint32_t deadzone, float sensitivity) {
    if (!deadzone && sensitivity == 1.0f) return;
    float fx = float(x) / 32767.0f, fy = float(y) / 32767.0f;
    float magnitude = std::hypot(fx, fy);
    float dz = std::min(float(deadzone), 90.0f) / 100.0f;
    if (magnitude <= dz || !std::isfinite(sensitivity)) {
        x = y = 0;
        return;
    }
    float scale = (magnitude - dz) / (1.0f - dz) * sensitivity / magnitude;
    x = Axis(fx * scale);
    y = Axis(fy * scale);
}

// Invert each source before merging; saturate -(-32768) safely.
inline void Camera(int16_t& x, int16_t& y, uint32_t deadzone, float sensitivity, bool invert_x, bool invert_y) {
    Shape(x, y, deadzone, sensitivity);
    if (invert_x) x = int16_t(std::clamp(-int(x), -32768, 32767));
    if (invert_y) y = int16_t(std::clamp(-int(y), -32768, 32767));
}

}  // namespace input::sticks
