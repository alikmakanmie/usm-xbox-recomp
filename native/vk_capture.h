#pragma once

#include <cstdint>
#include <cstdio>

namespace gpu::vk_capture {

// Vulkan transfer row 0 is written unchanged to PPM row 0. Swap BGRA into PPM RGB.
inline bool WritePpm(std::FILE* file, const uint8_t* pixels, uint32_t width, uint32_t height, bool bgra) {
    if (!file || !pixels || !width || !height) return false;
    if (std::fprintf(file, "P6\n%u %u\n255\n", width, height) < 0) return false;
    for (size_t i = 0, n = size_t(width) * height; i < n; ++i) {
        const uint8_t rgb[3] = {pixels[i * 4 + (bgra ? 2 : 0)], pixels[i * 4 + 1], pixels[i * 4 + (bgra ? 0 : 2)]};
        if (std::fwrite(rgb, 1, sizeof(rgb), file) != sizeof(rgb)) return false;
    }
    return std::fflush(file) == 0;
}

}  // namespace gpu::vk_capture
