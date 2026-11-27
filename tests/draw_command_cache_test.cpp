#include "draw_command_cache.h"

#include <cassert>
#include <limits>
#include <thread>
#include <vector>

void Check() {
    gpu::DrawCommandCache<uintptr_t> cache;
    auto establish = [&] {
        assert(cache.viewport.Update({0, 0, 1280, 720}));
        assert(cache.scissor.Update({0, 0, 1280, 720}));
        assert(cache.blend.Update({0, 0, 0, 1}));
        assert(cache.stencil.Update(0));
    };
    auto unchanged = [&] {
        assert(!cache.viewport.Update({0, 0, 1280, 720}));
        assert(!cache.scissor.Update({0, 0, 1280, 720}));
        assert(!cache.blend.Update({0, 0, 0, 1}));
        assert(!cache.stencil.Update(0));
    };
    assert(cache.Bind(1));
    establish();
    for (int repeat = 0; repeat < 10000; ++repeat) {
        assert(!cache.Bind(1));
        unchanged();
    }
    assert(cache.Bind(2, true));
    unchanged();
    assert(cache.Bind(3));
    establish();
    assert(cache.Bind(1));
    establish();
    assert(cache.viewport.Update({1, 0, 1280, 720}));
    assert(cache.scissor.Update({0, 1, 1279, 719}));
    assert(cache.blend.Update({1, 0, 0, 1}));
    assert(cache.stencil.Update(255));
    cache.Reset();
    assert(cache.Bind(1));
    establish();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    assert(cache.blend.Update({nan, 0, 0, 1}));
    assert(cache.blend.Update({nan, 0, 0, 1}));
    cache.Reset();
    assert(cache.Bind(0));
    establish();
}

int main() {
    std::vector<std::thread> workers;
    for (unsigned worker = 0; worker < 4; ++worker) workers.emplace_back(Check);
    for (auto& worker : workers) worker.join();
}
