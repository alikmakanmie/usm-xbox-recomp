#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace gpu {

inline void SanitizeCopiedPositions(uint8_t* destination, const uint8_t* source, uint32_t bytes, uint32_t stride) {
    if (stride < 12) return;
    for (uint32_t vertex = 0; vertex < bytes / stride; ++vertex) {
        const size_t offset = size_t(vertex) * stride;
        float position[3];
        std::memcpy(position, source + offset, sizeof(position));
        for (size_t axis = 0; axis < 3; ++axis) {
            if (!std::isfinite(position[axis]) || std::fabs(position[axis]) > 20000.0f) {
                const float zero = 0.0f;
                std::memcpy(destination + offset + axis * sizeof(float), &zero, sizeof(zero));
            }
        }
    }
}

}
