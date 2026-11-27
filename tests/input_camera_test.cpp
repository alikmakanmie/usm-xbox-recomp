#include <cstdio>
#include <cassert>
#include <iostream>
#include <thread>
#include "../native/input.cpp"
namespace game { Options& Opt() { static Options o; return o; } }
int main() {
    auto o = settings::Read();
    o.right_deadzone = 20;
    settings::live.Write(o);
    input::Pad p;
    p.connected = true;
    p.rx = 20000;
    input::g_loose.seen = true;
    input::g_loose.rx = 0.01f;
    input::g_loose.ry = 0.15f;
    input::MergeLoose(p);
    std::cerr << "independent deadzones R=(" << p.rx << ',' << p.ry << ")\n";
    assert(p.rx == 20000 && p.ry == 0);
    assert(input::Axis(-1.0f) == -32768);
    assert(input::Axis(1.0f) == 32767);
    assert(input::Axis(0.0f) == 0);
    assert(input::Axis(INFINITY) == 0);
    assert(input::Axis(NAN) == 0);
    o.right_deadzone = 0;
    settings::live.Write(o);
    input::g_loose.rx = 0;
    input::g_loose.ry = -1;
    p = {};
    p.rx = -25000;
    input::MergeLoose(p);
    assert(p.rx == -25000 && p.ry == 32767); // Android up becomes Xbox positive-up
    input::g_loose.ry = 1;
    input::MergeLoose(p);
    assert(p.ry == -32768);
    p.analog[0] = 255;
    input::g_loose.analog[1] = 255;
    input::MergeLoose(p);
    assert(p.analog[0] == 255 && p.analog[1] == 255);
    o.right_sensitivity = .5f;
    o.invert_x = o.invert_y = true;
    settings::live.Write(o);
    p = {}; p.rx = 20000; p.ry = -10000;
    input::ShapeSticks(p);
    assert(p.rx < -9900 && p.rx > -10100 && p.ry > 4900 && p.ry < 5100);
    input::g_loose.rx = input::g_loose.ry = 0;
    std::thread writer([&] {
        for (int i=0;i<30000;++i) {
            auto value = o;
            value.right_sensitivity = i%2 ? .25f : 3.f;
            value.right_deadzone = i%2 ? 30 : 0;
            value.invert_x = i%2;
            settings::live.Write(value);
        }
    });
    for (int i=0;i<30000;++i) {
        input::Pad sample{};
        sample.rx = 20000;
        input::ShapeSticks(sample);
        input::MergeLoose(sample);
    }
    writer.join();
    std::cout << "input sources: PASS\n";
}
