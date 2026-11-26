#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "vk_capture.h"

int main() {
    const uint8_t bgra[] = {0x33, 0x22, 0x11, 0xFF, 0x66, 0x55, 0x44, 0xFF};
    FILE* f = std::tmpfile();
    assert(f && gpu::vk_capture::WritePpm(f, bgra, 2, 1, true));
    assert(std::fseek(f, 0, SEEK_END) == 0);
    const long size = std::ftell(f);
    assert(size > 0 && std::fseek(f, 0, SEEK_SET) == 0);
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    assert(std::fread(bytes.data(), 1, bytes.size(), f) == bytes.size());
    const char header[] = "P6\n2 1\n255\n";
    assert(bytes.size() == sizeof(header) - 1 + 6);
    assert(std::equal(header, header + sizeof(header) - 1, bytes.begin()));
    const uint8_t rgb[] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
    assert(std::equal(rgb, rgb + sizeof(rgb), bytes.begin() + sizeof(header) - 1));
    assert(!gpu::vk_capture::WritePpm(nullptr, bgra, 1, 1, true));
    assert(!gpu::vk_capture::WritePpm(f, nullptr, 1, 1, true));
    assert(!gpu::vk_capture::WritePpm(f, bgra, 0, 1, true));
    std::fclose(f);
}
