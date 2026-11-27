#include "vertex_upload.h"

#include <array>
#include <cassert>
#include <limits>
#include <random>
#include <thread>
#include <vector>

void Check(unsigned seed) {
    std::mt19937 random(seed);
    const std::array<float, 12> special{0.0f, -0.0f, 20000.0f, -20000.0f, 20000.002f, -20000.002f,
        std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(),
        std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::signaling_NaN(),
        std::numeric_limits<float>::denorm_min(), -std::numeric_limits<float>::denorm_min()};
    for (uint32_t stride : {0u, 4u, 11u, 12u, 13u, 16u, 20u, 32u, 36u, 64u}) {
        for (unsigned iteration = 0; iteration < 160; ++iteration) {
            const size_t offset = 1 + iteration % 7;
            const uint32_t bytes = iteration % 65 * stride + iteration % 11;
            std::vector<uint8_t> source(offset + bytes + 32);
            for (auto& byte : source) byte = uint8_t(random());
            if (stride >= 12) {
                for (uint32_t vertex = 0; vertex < bytes / stride; ++vertex) {
                    float values[3];
                    for (auto& value : values) value = special[random() % special.size()];
                    std::memcpy(source.data() + offset + size_t(vertex) * stride, values, sizeof(values));
                }
            }
            const auto unchanged = source;
            auto expected = source;
            auto actual = source;
            if (stride >= 12) {
                for (uint32_t vertex = 0; vertex < bytes / stride; ++vertex) {
                    for (size_t axis = 0; axis < 3; ++axis) {
                        auto* address = expected.data() + offset + size_t(vertex) * stride + axis * sizeof(float);
                        float value;
                        std::memcpy(&value, address, sizeof(value));
                        if (!std::isfinite(value) || std::fabs(value) > 20000.0f) {
                            value = 0.0f;
                            std::memcpy(address, &value, sizeof(value));
                        }
                    }
                }
            }
            gpu::SanitizeCopiedPositions(actual.data() + offset, source.data() + offset, bytes, stride);
            assert(actual == expected);
            assert(source == unchanged);
            actual = source;
            gpu::SanitizeCopiedPositions(actual.data() + offset, actual.data() + offset, bytes, stride);
            assert(actual == expected);
        }
    }
}

int main() {
    std::vector<std::thread> workers;
    for (unsigned seed = 0; seed < 4; ++seed) workers.emplace_back(Check, seed);
    for (auto& worker : workers) worker.join();
}
