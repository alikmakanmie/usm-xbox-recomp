// USM spin-trace hooks (DEBUG ONLY — remove once the game boots).
// Mechanism (same as Black): a strong X86_FUNC definition here overrides the
// weak generated one at link time; the original stays callable as __imp__.
#include <atomic>
#include <thread>

#include "core/log.h"
#include "xdk/hle.h"

using namespace kernel;

X86_EXTERN_FUNC(__imp__sub_0011C620);
X86_FUNC(sub_0011C620) {
    __imp__sub_0011C620(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_0032D830);
X86_FUNC(sub_0032D830) {
    __imp__sub_0032D830(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_003420A1);
X86_FUNC(sub_003420A1) {
    std::this_thread::yield();
    __imp__sub_003420A1(ctx, base);
}
