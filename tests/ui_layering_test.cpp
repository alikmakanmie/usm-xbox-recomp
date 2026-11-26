#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>
#include "gpu/ui_layering.h"
int main() {
    // Captured original guest window-depths, not UI coordinates.
    float fill=0, portrait=0;
    assert(gpu::DecodeUiWindowDepth(14722006.f,16777215.f,0,fill));
    assert(gpu::DecodeUiWindowDepth(15158214.f,16777215.f,0,portrait));
    assert(!gpu::UiPrecedesMesh(portrait,0.904999971f));
    assert(gpu::UiPrecedesMesh(portrait,0.877812505f));
    assert(!gpu::UiPrecedesMesh(fill,0.877812505f));
    assert(gpu::UiPrecedesMesh(fill,0.876874983f));
    // Equal-depth surfaces retain guest-emitted precedence before the mesh.
    assert(gpu::UiPrecedesMesh(0.5f,0.5f));
    // Other depth formats and viewport offsets use the original hardware state.
    float depth=0;
    assert(gpu::DecodeUiWindowDepth(33767.5f,65535.f,1000.f,depth));
    assert(std::fabs(depth-0.5f)<1e-6f);
    assert(!gpu::DecodeUiWindowDepth(1,0,0,depth));
    assert(!gpu::DecodeUiWindowDepth(std::numeric_limits<float>::quiet_NaN(),65535,0,depth));
    assert(!gpu::UiPrecedesMesh(std::numeric_limits<float>::quiet_NaN(),0.5f));
    std::puts("ui_layering_test: PASS (portrait, undertrack, fill, ticks, depth units)");
}
