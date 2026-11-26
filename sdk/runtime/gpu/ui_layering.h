#pragma once
#include <cmath>
namespace gpu {
// Original NV2A post-viewport depth uses scale/offset from c[58]/c[59].
inline bool DecodeUiWindowDepth(float window_z, float scale, float offset, float& out) {
    if (!std::isfinite(window_z) || !std::isfinite(scale) || scale == 0 || !std::isfinite(offset)) return false;
    const float z = (window_z - offset) / scale;
    if (!std::isfinite(z)) return false;
    out = z;
    return true;
}
inline bool UiPrecedesMesh(float quad_z, float mesh_z) {
    return std::isfinite(quad_z) && std::isfinite(mesh_z) && quad_z >= mesh_z;
}
}
