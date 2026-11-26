#include <cassert>
#include <string>
#include "gpu/shaders.h"
int main() {
    // NV097 combiner state sent inline must win over a stale shader definition.
    gpu::State s{};
    s.ps = std::make_shared<gpu::PixelShader>();
    s.ps->def[53] = 1;
    s.ps->def[8] = 0x23040300;
    s.simple[gpu::kMPsCombinerCount >> 2] = 2;
    s.simple[gpu::kMPsFinalAbcd >> 2] = 0x04030201;
    s.simple[gpu::kMPsRgbInputs >> 2] = 0x08040300;
    gpu::TexInfo tex[4]{};
    const auto k = gpu::MakePixelKey(s, tex);
    assert(k.count == 2);
    assert(k.final_abcd == 0x04030201);
    assert(k.rgb_in[0] == 0x08040300);
    return 0;
}
