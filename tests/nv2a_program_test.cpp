#include <cassert>
#include "gpu/nv2a_program.h"
int main() {
 gpu::Nv2aProgram p;
 assert(p.Program().empty());
 p.Apply(0x1E9C,2);
 for(unsigned n=0;n<8;++n) assert(p.Apply(0xB00+n*4,n==7?1:0));
 p.Apply(0x1EA0,2);
 assert(p.Program().size()==8);
 assert(p.Program().back()==1);
 assert(!p.Apply(0x1E20,0xFFFFFFFF));
 p.Apply(0x1EA0,135);assert(p.Program().empty());
 p.Apply(0x1E9C,136);p.Apply(0xB00,1);assert(p.Program().empty());
}
