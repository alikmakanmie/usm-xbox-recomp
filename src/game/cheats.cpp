// USM-only strong wrappers; generated/game remains an unmodified authority.
#include <atomic>
#include <bit>
#include <cmath>
#include "common/cheat_state.h"
#include "core/log.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

using namespace kernel;

X86_EXTERN_FUNC(__imp__sub_001F7890);
X86_FUNC(sub_001F7890) {
    const bool enabled = cheats::Read().unlock_costumes;
    const bool trace = cheats::trace_enabled.load(std::memory_order_relaxed);
    // This is a query only. Preserve the original script lookup/refcount/ABI and
    // override its boolean result, never gv_unlockable_costumes or save progress.
    const uint32_t index = enabled || trace ? R32(ctx.esp + 4) : 0;
    __imp__sub_001F7890(ctx, base);
    const uint32_t original = ctx.eax;
    if (enabled && index < 6) ctx.eax = 1;
    if (trace) LOGR("[CHEAT-COSTUMES] index=%u enabled=%u original=%u result=%u",
                    index, unsigned(enabled), original, ctx.eax);
}

X86_EXTERN_FUNC(__imp__sub_001F7FC0);
X86_FUNC(sub_001F7FC0) {
    if (cheats::trace_enabled.load(std::memory_order_relaxed))
        LOGR("[CHEAT-COSTUME-SELECT] index=%u", R32(ctx.ecx + 0x114));
    __imp__sub_001F7FC0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_000BDE00);
X86_FUNC(sub_000BDE00) {
    if (!cheats::trace_enabled.load(std::memory_order_relaxed)) {
        __imp__sub_000BDE00(ctx, base);
        return;
    }
    const uint32_t health = ctx.ecx;
    const uint32_t caller = R32(ctx.esp);
    const float amount = std::bit_cast<float>(R32(ctx.esp + 8));
    const uint32_t type = R32(ctx.esp + 12);
    const uint32_t owner = R32(health + 4);
    const uint32_t vtable = R32(owner);
    const uint32_t predicate = R32(vtable + 0x4c);
    const float before = std::bit_cast<float>(R32(health + 0x200));
    __imp__sub_000BDE00(ctx, base);
    static std::atomic<unsigned> samples{0};
    if (amount > 0 && samples.fetch_add(1, std::memory_order_relaxed) < 128)
        LOGR("[CHEAT-DAMAGE-AUDIT] caller=%08X health=%08X owner=%08X vtable=%08X predicate=%08X type=%u amount=%.4f hp=%.4f->%.4f",
             caller, health, owner, vtable, predicate, type, amount, before, std::bit_cast<float>(R32(health + 0x200)));
}
