#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

namespace gpu {

inline constexpr uint8_t kSkinPaletteBoneCount = 58;
inline constexpr uint8_t kSkinWeightToleranceLow = 20;
inline constexpr uint8_t kSkinWeightToleranceHigh = 10;

struct SkinInfluences {
    uint8_t index[4]{};
    uint8_t weight[4]{};
    uint8_t max_index = 0;
    uint16_t weight_sum = 0;
};

// Decode the title's four-byte blend indices/weights and provide a rigid-bone fallback.
inline bool DecodeSkinInfluences(const uint8_t* vertex, SkinInfluences& out) {
    if (!vertex) return false;
    SkinInfluences decoded{};
    uint32_t sum = 0;
    bool active = false;
    for (int i = 0; i < 4; ++i) {
        decoded.index[i] = vertex[24 + i];
        decoded.weight[i] = vertex[28 + i];
        sum += decoded.weight[i];
        if (!decoded.weight[i]) continue;
        if (decoded.index[i] >= kSkinPaletteBoneCount) return false;
        decoded.max_index = decoded.index[i] > decoded.max_index ? decoded.index[i] : decoded.max_index;
        active = true;
    }
    if (!active && sum != 0) return false;
    if (sum && (sum < 255 - kSkinWeightToleranceLow || sum > 255 + kSkinWeightToleranceHigh)) return false;
    decoded.weight_sum = static_cast<uint16_t>(sum);
    if (!active) {
        for (int i = 0; i < 4; ++i) {
            if (decoded.index[i] == 0xFF) continue;
            if (decoded.index[i] >= kSkinPaletteBoneCount) return false;
            decoded.weight[i] = 255;
            decoded.weight_sum = 255;
            decoded.max_index = decoded.index[i];
            active = true;
            break;
        }
        if (!active) return false;
    }
    out = decoded;
    return true;
}

inline bool IsWorldStride32Vertex(const uint8_t* vertex) {
    if (!vertex) return false;
    float pos[3];
    std::memcpy(pos, vertex, sizeof(pos));
    if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2]) ||
        std::fabs(pos[0]) > 20000.0f || std::fabs(pos[1]) > 20000.0f || std::fabs(pos[2]) > 20000.0f)
        return false;
    // Skin indices/weights outrank the ambiguous UV-as-normal interpretation.
    SkinInfluences skin{};
    if (DecodeSkinInfluences(vertex, skin)) return false;
    float normal[3];
    std::memcpy(normal, vertex + 12, sizeof(normal));
    if (!std::isfinite(normal[0]) || !std::isfinite(normal[1]) || !std::isfinite(normal[2]) ||
        std::fabs(normal[0]) > 1.15f || std::fabs(normal[1]) > 1.15f || std::fabs(normal[2]) > 1.15f)
        return false;
    const float nlen2 = normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2];
    return nlen2 >= 0.65f && nlen2 <= 1.35f;
}

inline bool IsCharacterStride32Vertex(const uint8_t* vertex) {
    if (!vertex) return false;
    float pos[3];
    std::memcpy(pos, vertex, sizeof(pos));
    if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2]) ||
        std::fabs(pos[0]) > 20000.0f || std::fabs(pos[1]) > 20000.0f || std::fabs(pos[2]) > 20000.0f)
        return false;
    SkinInfluences skin{};
    return DecodeSkinInfluences(vertex, skin);
}

inline bool IsWorldStride32Layout(const uint8_t* vertices, uint32_t stride = 32, uint32_t samples = 4) {
    if (!vertices || stride < 32 || samples == 0) return false;
    for (uint32_t i = 0; i < samples; ++i)
        if (!IsWorldStride32Vertex(vertices + size_t(i) * stride)) return false;
    return true;
}

}  // namespace gpu
