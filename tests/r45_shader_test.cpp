#include <cassert>
#include <string>
#include "gpu/shaders.h"
#include "gpu/state.h"
int main() {
    gpu::PixelKey k{};
    k.programmable = 1;
    k.final_abcd = 0x23040300; // final combiner explicitly reads FOG
    k.final_efg = 0x1000;
    const std::string ps = gpu::PixelHlsl(k);
    assert(ps.find("if (misc.w == 0)") == std::string::npos); // programmable v1 is not fixed-function specular
    assert(ps.find("float4(fogcolor.rgb, saturate(i.fogamt))") != std::string::npos);
    k.programmable = 0;
    assert(gpu::PixelHlsl(k).find("if (misc.w == 0)") != std::string::npos);
    const auto vs = gpu::VertexProgramHlsl({}, 1);
    assert(vs.find("o.fogamt = saturate(oFog.x)") != std::string::npos);
}
