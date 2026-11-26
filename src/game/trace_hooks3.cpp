// USM spin-trace hooks, round 3 (DEBUG ONLY — remove once the game boots).
#include "xdk/hle.h"

using namespace kernel;

X86_EXTERN_FUNC(__imp__sub_00026350);
X86_FUNC(sub_00026350) {
    __imp__sub_00026350(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00026E50);
X86_FUNC(sub_00026E50) {
    __imp__sub_00026E50(ctx, base);
}
