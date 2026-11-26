#include <cassert>
#include "gpu/render_state.h"
int main() {
    assert(gpu::XboxColorWriteMask(0) == 0);
    assert(gpu::XboxColorWriteMask(1) == 4);
    assert(gpu::XboxColorWriteMask(0x100) == 2);
    assert(gpu::XboxColorWriteMask(0x10000) == 1);
    assert(gpu::XboxColorWriteMask(0x1000000) == 8);
    assert(gpu::XboxColorWriteMask(0x1010101) == 15);
    for (unsigned mask = 0; mask < 16; ++mask) {
        unsigned xbox = ((mask & 1) << 16) | ((mask & 2) << 7) |
                        ((mask & 4) >> 2) | ((mask & 8) << 21);
        assert(gpu::XboxColorWriteMask(xbox) == mask);
    }
}
