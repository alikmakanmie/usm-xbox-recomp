#include <cassert>
#include <cstring>
#include "gpu/nv2a_methods.h"
int main() {
    gpu::State s{}; gpu::Nv2aConstants load;
    s.vsc[2][0]=123;
    assert(!load.Apply(s,0x1E20,0xFFFFFFFF));
    assert(s.vsc[2][0]==123);
    assert(load.Apply(s,0x1EA4,11));
    assert(load.Apply(s,0x0B80,0x3F800000));
    assert(s.vsc[11][0]==1);
    for(unsigned i=1;i<4;++i) assert(load.Apply(s,0x0B80+i*4,0));
    assert(load.Apply(s,0x0B80,0x40000000));
    assert(s.vsc[12][0]==2);
}
