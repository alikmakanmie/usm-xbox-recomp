// Calls the actual Xbox shim and the game's generated right-axis decoder.
#include <cassert>
#include <cstdarg>
#include <fstream>
#include <iostream>
#include <iterator>
#include "../sdk/runtime/xdk/xapi.cpp"
#include "../sdk/runtime/xbe/xbe.h"

namespace kernel { uint8_t* g_base = nullptr; }
namespace input {
Pad sample;
Pad Poll(int) { return sample; }
}
namespace logx { void Write(Level, const char*, ...) {} }
X86_EXTERN_FUNC(sub_00163840);
X86_EXTERN_FUNC(sub_001638C0);
void x86_icall(X86Context&, uint8_t*, uint32_t) { std::abort(); }

int main() {
    xbe::Image image;
    std::ifstream in("assets/default.xbe", std::ios::binary);
    std::vector<uint8_t> file((std::istreambuf_iterator<char>(in)), {});
    std::string error;
    assert(image.Parse(std::move(file), error));
    std::vector<uint8_t> memory(image.base + image.image_size + 0x1000, 0);
    kernel::g_base = memory.data();
    for (const auto& section : image.sections)
        std::memcpy(memory.data() + section.va, image.file.data() + section.raw, section.rsize);

    constexpr uint32_t handle = 0x40, state = 0x1000, stack = 0x2000;
    g_handles[handle] = {0, 0, {}};
    auto& p = input::sample;
    p.connected = true;
    p.buttons = 0xa5;
    p.analog[0] = 255;
    p.lx = -12345;
    p.ly = 23456;
    p.rx = 24485;
    p.ry = 18005;
    auto poll = [&] {
        std::fill(memory.begin() + state, memory.begin() + state + 26, 0xa5);
        kernel::W32(stack + 4, handle);
        kernel::W32(stack + 8, state);
        X86Context context{};
        context.esp = stack;
        GUEST(XInputGetState)(context, memory.data());
        assert(context.eax == 0 && context.esp == stack + 12);
        assert(kernel::R16(state + 4) == p.buttons);
        assert(std::memcmp(memory.data() + state + 6, p.analog, 8) == 0);
        assert(int16_t(kernel::R16(state + 14)) == p.lx);
        assert(int16_t(kernel::R16(state + 16)) == p.ly);
        assert(int16_t(kernel::R16(state + 18)) == p.rx);
        assert(int16_t(kernel::R16(state + 20)) == p.ry);
        assert(memory[state + 22] == 0xa5); // no Windows-XInput layout or overrun
    };
    auto decode = [&](int axis) {
        X86Context context{};
        context.esp = stack;
        kernel::W32(stack + 4, uint32_t(axis));
        kernel::W32(stack + 8, 0);
        // Decoder receives the 18-byte GAMEPAD report, not the packet header.
        std::memcpy(memory.data() + stack + 12, memory.data() + state + 4, 18);
        sub_001638C0(context, memory.data());
        assert(context.esp == stack + 32);
        return float(context.st[context.top & 7]);
    };
    poll();
    float horizontal = decode(7), vertical = decode(8);
    std::cout << "Xbox offsets RX@0x12=" << p.rx << " RY@0x14=" << p.ry
              << "; guest decoder=(" << horizontal << ',' << vertical << ")\n";
    assert(horizontal > 0.1f && vertical < -0.1f);
    p.rx = 9576; p.ry = -9576;
    poll();
    assert(decode(7) == 0 && decode(8) == 0);
    p.rx = 9577; p.ry = -9577;
    poll();
    assert(decode(7) >= 0.1f && decode(8) >= 0.1f);
    p.rx = -32768; p.ry = 32767;
    poll();
    assert(decode(7) < -0.99f && decode(8) < -0.99f);
    std::cout << "Xbox ABI, camera decoder, engine threshold and polarity: PASS\n";
}
