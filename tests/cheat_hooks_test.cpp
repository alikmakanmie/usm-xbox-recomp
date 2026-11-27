// ABI/concurrency tests of the production wrappers. Gameplay evidence is separate.
#include <atomic>
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <thread>
#include <vector>
#include "common/cheat_state.h"
#include "kernel/kernel.h"

namespace kernel { uint8_t* g_base = nullptr; }
namespace logx { void Write(Level, const char*, ...) {} }
std::atomic<unsigned> queries{0};
extern "C" void __imp__sub_001F7890(X86Context& ctx, uint8_t*) {
    ++queries;
    // Fixture original query: only the ordinary suit was earned.
    ctx.eax = kernel::R32(ctx.esp + 4) == 3 ? 1 : 0;
    ctx.esp += 8;
}
extern "C" void __imp__sub_001F7FC0(X86Context& ctx, uint8_t*) { ctx.esp += 8; }
extern "C" void __imp__sub_000BDE00(X86Context& ctx, uint8_t*) { ctx.esp += 56; }
X86_EXTERN_FUNC(sub_001F7890);

int main() {
    std::vector<uint8_t> memory(32768, 0xA5);
    kernel::g_base = memory.data();
    auto query = [&](unsigned index, unsigned stack) {
        X86Context ctx{};
        ctx.esp = stack;
        ctx.ebx = 0x12345678;
        kernel::W32(stack, 0x12345);
        kernel::W32(stack + 4, index);
        sub_001F7890(ctx, memory.data());
        assert(ctx.esp == stack + 8 && ctx.ebx == 0x12345678);
        assert(kernel::R32(stack + 4) == index);
        return ctx.eax;
    };
    for (unsigned index = 0; index < 6; ++index) assert(query(index, 0x100) == unsigned(index == 3));
    cheats::Values enabled;
    enabled.unlock_costumes = true;
    cheats::detail::session.Write(enabled); // Test fixture only; UI publication gate remains separate.
    for (unsigned index = 0; index < 6; ++index) assert(query(index, 0x100) == 1);
    assert(query(6, 0x100) == 0); // Never override unknown/non-costume queries.
    assert(query(0xFFFFFFFF, 0x100) == 0);
    cheats::DisableAll();
    for (unsigned index = 0; index < 6; ++index) assert(query(index, 0x100) == unsigned(index == 3));
    std::thread ui([&] {
        for (unsigned i = 0; i < 100000; ++i) {
            if (i % 2) cheats::detail::session.Write(enabled);
            else cheats::DisableAll();
        }
    });
    std::thread guest([&] {
        for (unsigned i = 0; i < 100000; ++i) assert(query(i % 6, 0x200) <= 1);
    });
    ui.join(); guest.join();
    cheats::DisableAll();
    assert(queries == 100020);
    std::puts("cheat_hooks_test: PASS (original query called, six costumes, bounds, ABI, disable, concurrency)");
}
