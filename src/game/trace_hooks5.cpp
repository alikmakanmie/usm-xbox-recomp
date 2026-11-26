// DEBUG ONLY — remove once the game boots.
// Bracket the entry into the 0x2Fxxxx spin subsystem. The gdb stack chain
// (unreliable, but the only lead) was: 343534 -> 343024 -> 163254 -> 313CD0
// -> 31DCC0 -> 31DC40 -> ... -> 2F66B0. The known direct callers of 2F66B0
// (26350/26E50) do NOT run in these runs (gentrace = 0). Log which of these
// chain functions actually execute.
#include <atomic>

#include "core/log.h"
#include "xdk/hle.h"

using namespace kernel;

namespace {
std::atomic<uint64_t> g_c343534{};
std::atomic<uint64_t> g_c343024{};
std::atomic<uint64_t> g_c163254{};
std::atomic<uint64_t> g_c313cd0{};
std::atomic<uint64_t> g_c31dcc0{};
std::atomic<uint64_t> g_c31dc40{};
}  // namespace

X86_EXTERN_FUNC(__imp__sub_00343534);
X86_FUNC(sub_00343534) {
    uint64_t n = ++g_c343534;
    (void)n;
    __imp__sub_00343534(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00343024);
X86_FUNC(sub_00343024) {
    uint64_t n = ++g_c343024;
    (void)n;
    __imp__sub_00343024(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00163254);
X86_FUNC(sub_00163254) {
    uint64_t n = ++g_c163254;
    (void)n;
    __imp__sub_00163254(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00313CD0);
X86_FUNC(sub_00313CD0) {
    uint64_t n = ++g_c313cd0;
    (void)n;
    __imp__sub_00313CD0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_0031DCC0);
X86_FUNC(sub_0031DCC0) {
    uint64_t n = ++g_c31dcc0;
    (void)n;
    __imp__sub_0031DCC0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_0031DC40);
X86_FUNC(sub_0031DC40) {
    uint64_t n = ++g_c31dc40;
    (void)n;
    __imp__sub_0031DC40(ctx, base);
}
