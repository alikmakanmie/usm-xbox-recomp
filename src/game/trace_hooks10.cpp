// USM frame-trace hooks (DEBUG ONLY — remove once the game renders).
// Mechanism (same as trace_hooks.cpp): a strong X86_FUNC definition here
// overrides the weak generated one at link time; the original stays
// callable as __imp__.
#include <atomic>
#include <thread>

#include "core/log.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

using namespace kernel;

X86_EXTERN_FUNC(__imp__sub_0030ACE0);
X86_FUNC(sub_0030ACE0) {
    __imp__sub_0030ACE0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00302A40);
X86_FUNC(sub_00302A40) {
    __imp__sub_00302A40(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00312160);
X86_FUNC(sub_00312160) {
    __imp__sub_00312160(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00308E20);
X86_FUNC(sub_00308E20) {
    __imp__sub_00308E20(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_001C5240);
X86_FUNC(sub_001C5240) {
    std::this_thread::yield();
    __imp__sub_001C5240(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00309790);
X86_FUNC(sub_00309790) {
    __imp__sub_00309790(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_0030BE00);
X86_FUNC(sub_0030BE00) {
    __imp__sub_0030BE00(ctx, base);
}
