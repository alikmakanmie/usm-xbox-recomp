#include <cassert>
#include <cmath>
#include <cstdio>
#include "gpu/hud_projection.h"

namespace {
bool near(float a, float b) { return std::fabs(a-b) < 2e-5f; }
void apply(const std::array<float,16>& m, const float* p, float* q) {
    for (unsigned j=0;j<4;++j) {
        q[j]=0;
        for (unsigned i=0;i<4;++i) q[j]+=p[i]*m[i*4+j];
    }
}
}
int main() {
    gpu::State s{};
    // Actual R46 frame 1381 draw 1427; game supplies post-viewport homogeneous rows.
    s.vsc[6]={1,0,0,50.0612488f};
    s.vsc[7]={0,1,0,82.0612488f};
    s.vsc[8]={0,0,16777.2148f,15199108.0f};
    s.vsc[9]={0,0,0,1};
    s.vsc[58]={320,-240,16777215,0};
    s.vsc[59]={320,240,0,0};
    std::array<float,16> projection{};
    assert(gpu::DecodeAffineViewportProjection(s,6,projection));
    float p[]={152,4,0,1},q[4];
    apply(projection,p,q);
    assert(near(q[0],(152+50.0612488f-320)/320));
    assert(near(q[1],(4+82.0612488f-240)/-240));
    assert(near(q[2],15199108.0f/16777215));
    assert(near(q[3],1));
    assert(std::fabs(q[0])<=1 && std::fabs(q[1])<=1 && q[2]>=0 && q[2]<=1);
    // No camera/state cache is consulted. Arbitrary world perspective cannot hijack HUD.
    const auto expected=projection;
    for (unsigned camera=0;camera<3;++camera) {
        s.transforms[3].fill(float(1000+camera));
        s.api_transforms[2].fill(float(2000+camera));
        assert(gpu::DecodeAffineViewportProjection(s,6,projection));
        assert(projection==expected);
    }
    // Sub-viewports and other framebuffer sizes use the original scale/offset, not HUD pixels.
    s.vsc[58]={160,-120,65535,0}; s.vsc[59]={240,180,0,0};
    s.vsc[6]={2,0,0,200};s.vsc[7]={0,2,0,100};s.vsc[8]={0,0,65.535f,32767.5f};
    assert(gpu::DecodeAffineViewportProjection(s,6,projection));
    const float p2[]={20,40,0,1};apply(projection,p2,q);
    assert(near(q[0],0));assert(near(q[1],0));assert(near(q[2],0.5f));
    // Real clip-space ortho/fixed-function matrices must not be decoded a second time.
    s.vsc[6]={0.003125f,0,0,-1};s.vsc[7]={0,-0.0041666667f,0,1};
    s.vsc[8]={0,0,1,0};
    assert(!gpu::DecodeAffineViewportProjection(s,6,projection));
    // A perspective program is not the affine fallback and retains the world renderer path.
    s.vsc[9]={0,0,1,0};
    assert(!gpu::DecodeAffineViewportProjection(s,6,projection));
    std::puts("hud_projection_test: PASS");
}
