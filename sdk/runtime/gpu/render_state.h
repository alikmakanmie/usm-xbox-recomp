#pragma once
#include <cstdint>
namespace gpu {
// NV097_SET_COLOR_MASK stores B/G/R/A enables in separate bytes.
constexpr uint32_t XboxColorWriteMask(uint32_t mask) {
    return ((mask >> 16) & 1u) | (((mask >> 8) & 1u) << 1) |
           ((mask & 1u) << 2) | (((mask >> 24) & 1u) << 3);
}
}
