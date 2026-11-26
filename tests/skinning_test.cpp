#include <cassert>
#include <cstdint>

#include "gpu/skinning.h"

int main() {
    uint8_t vertex[32]{};
    gpu::SkinInfluences skin{};

    vertex[24] = 2; vertex[25] = 40; vertex[26] = 0xFF; vertex[27] = 0xFF;
    vertex[28] = 128; vertex[29] = 127;
    assert(gpu::DecodeSkinInfluences(vertex, skin));
    assert(skin.max_index == 40 && skin.weight_sum == 255);

    vertex[24] = 57; vertex[25] = vertex[26] = vertex[27] = 0xFF;
    vertex[28] = 255; vertex[29] = vertex[30] = vertex[31] = 0;
    assert(gpu::DecodeSkinInfluences(vertex, skin));
    assert(skin.max_index == 57);

    vertex[24] = 42; vertex[25] = vertex[26] = vertex[27] = 0xFF;
    vertex[28] = vertex[29] = vertex[30] = vertex[31] = 0;
    assert(gpu::DecodeSkinInfluences(vertex, skin));
    assert(skin.index[0] == 42 && skin.weight[0] == 255 && skin.weight_sum == 255);

    vertex[0] = 10; // character local extents must not be mistaken for a world-size gate.
    assert(gpu::IsCharacterStride32Vertex(vertex));

    vertex[12] = 0; vertex[13] = 0; vertex[14] = 0; vertex[15] = 0;
    vertex[16] = 0; vertex[17] = 0; vertex[18] = 0; vertex[19] = 0;
    vertex[20] = 0; vertex[21] = 0; vertex[22] = 0; vertex[23] = 0;
    vertex[24] = 1; vertex[28] = 255;
    assert(gpu::IsCharacterStride32Vertex(vertex));

    float world_normal[3] = {0.0f, 1.0f, 0.0f};
    std::memcpy(vertex + 12, world_normal, sizeof(world_normal));
    assert(gpu::IsCharacterStride32Vertex(vertex));
    assert(!gpu::IsWorldStride32Vertex(vertex));

    // World normal plus ordinary float UVs must remain world geometry.
    uint8_t world[32]{};
    std::memcpy(world + 12, world_normal, sizeof(world_normal));
    const float world_uv[2] = {0.0f, 0.4f};
    std::memcpy(world + 24, world_uv, sizeof(world_uv));
    assert(gpu::IsWorldStride32Vertex(world));
    assert(!gpu::IsCharacterStride32Vertex(world));

    vertex[24] = 58;
    vertex[28] = 255;
    assert(!gpu::DecodeSkinInfluences(vertex, skin));

    vertex[24] = vertex[25] = vertex[26] = vertex[27] = 0xFF;
    vertex[28] = vertex[29] = vertex[30] = vertex[31] = 0;
    assert(!gpu::DecodeSkinInfluences(vertex, skin));

    vertex[24] = 1; vertex[25] = 2;
    vertex[28] = 234; vertex[29] = 0; vertex[30] = 0; vertex[31] = 0;
    assert(!gpu::DecodeSkinInfluences(vertex, skin));

    vertex[28] = 255; vertex[29] = 21;
    assert(!gpu::DecodeSkinInfluences(vertex, skin));

    vertex[28] = 255; vertex[29] = 10;
    assert(gpu::DecodeSkinInfluences(vertex, skin));

    vertex[28] = 255; vertex[29] = 20;
    assert(!gpu::DecodeSkinInfluences(vertex, skin));
}
