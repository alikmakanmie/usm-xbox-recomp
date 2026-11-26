// USM spin-trace hooks, round 2 (DEBUG ONLY — remove once the game boots).
#include "xdk/hle.h"

using namespace kernel;

X86_EXTERN_FUNC(__imp__sub_002F66B0);
X86_FUNC(sub_002F66B0) {
    __imp__sub_002F66B0(ctx, base);
}
