#pragma once
#include <cmath>
#include "gpu/state.h"
namespace gpu {
// NV2A constant matrices may already include viewport scale/offset and integer
// depth units. Invert that affine map; do not use a world-camera cache or UI bounds.
inline bool DecodeAffineViewportProjection(const State& s, unsigned base, std::array<float,16>& out) {
    if (base + 3 >= s.vsc.size()) return false;
    for (unsigned r = 0; r < 4; ++r)
        for (float v : s.vsc[base + r]) if (!std::isfinite(v)) return false;
    const auto& w = s.vsc[base + 3];
    if (w[0] != 0 || w[1] != 0 || w[2] != 0 || w[3] == 0) return false;
    for (unsigned axis = 0; axis < 3; ++axis)
        if (!std::isfinite(s.vsc[58][axis]) || s.vsc[58][axis] == 0 ||
            !std::isfinite(s.vsc[59][axis])) return false;
    // Distinguish hardware-depth output from ordinary clip-space orthographic
    // constants. The guest's depth scale is state, not a D24-only literal.
    const auto& z = s.vsc[base + 2];
    if (std::fabs(s.vsc[58][2]) <= 1 ||
        (std::fabs(z[0]) <= 1 && std::fabs(z[1]) <= 1 &&
         std::fabs(z[2]) <= 1 && std::fabs(z[3] / w[3]) <= 1)) return false;
    std::array<float,16> result{};
    for (unsigned i = 0; i < 4; ++i) {
        for (unsigned axis = 0; axis < 3; ++axis)
            result[i * 4 + axis] = (s.vsc[base + axis][i] - s.vsc[59][axis] * w[i]) / s.vsc[58][axis];
        result[i * 4 + 3] = w[i];
    }
    for (float v : result) if (!std::isfinite(v)) return false;
    out = result;
    return true;
}
}
