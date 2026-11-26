// DEBUG ONLY — remove once the game boots.
// CORRECTED target set (27 Okt ~04:00 WIB): the earlier PC->symbol mapping
// was off by 0x3BDD (APK page-alignment padding mistaken for .so bytes), so
// hooks 2F66B0/2F9950 targeted the WRONG functions and never fired. The true
// spinning functions are 2F5900 (run 1792, +0x16) and 2F59F0 (run 1964,
// +0x86); the true caller chain is 3427E2 -> 342799 -> 342414 -> 161DD0 ->
// 312F30 -> 2F5900. Log counts + args for all of them.
#include <atomic>

#include "core/log.h"
#include "xdk/hle.h"

using namespace kernel;

namespace {
std::atomic<uint64_t> g_c2f5900{};
std::atomic<uint64_t> g_c2f59f0{};
std::atomic<uint64_t> g_c312f30{};
std::atomic<uint64_t> g_c161dd0{};
std::atomic<uint64_t> g_c342799{};
std::atomic<uint64_t> g_c3427e2{};
}  // namespace

X86_EXTERN_FUNC(__imp__sub_002F5900);
X86_FUNC(sub_002F5900) {
    uint64_t n = ++g_c2f5900;
    (void)n;
    __imp__sub_002F5900(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_002F59F0);
X86_FUNC(sub_002F59F0) {
    uint64_t n = ++g_c2f59f0;
    (void)n;
    __imp__sub_002F59F0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00312F30);
X86_FUNC(sub_00312F30) {
    uint64_t n = ++g_c312f30;
    (void)n;
    __imp__sub_00312F30(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00161DD0);
X86_FUNC(sub_00161DD0) {
    uint64_t n = ++g_c161dd0;
    (void)n;
    __imp__sub_00161DD0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00342799);
X86_FUNC(sub_00342799) {
    uint64_t n = ++g_c342799;
    (void)n;
    __imp__sub_00342799(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_003427E2);
X86_FUNC(sub_003427E2) {
    uint64_t n = ++g_c3427e2;
    (void)n;
    __imp__sub_003427E2(ctx, base);
}
