#pragma once
#include <bit>
#include "gpu/state.h"
namespace gpu {
// NV097 constants are a load cursor plus 0xB80..0xBFC data, never 0x1E00 state.
struct Nv2aConstants {
    uint32_t slot=0, component=0;
    bool Apply(State& s,uint32_t method,uint32_t value) {
        if(method==0x1EA4) { slot=value; component=0; return true; }
        if(method<0x0B80 || method>=0x0C00 || (method&3)) return false;
        if(slot<s.vsc.size()) s.vsc[slot][component]=std::bit_cast<float>(value);
        if(++component==4) { component=0; ++slot; }
        return true;
    }
};
}
