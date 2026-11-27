#include <atomic>
#include <cassert>
#include <climits>
#include <cstdio>
#include <thread>
#include <vector>
#include "common/cheat_state.h"

int main() {
    const cheats::Values defaults;
    assert(!defaults.god_mode && !defaults.unlock_levels && !defaults.costume_override);
    assert(defaults.game_speed == 100 && defaults.costume_index == 0);
    cheats::AtomicState state;
    assert(state.Read() == defaults && cheats::Read() == defaults);
    auto low = cheats::Validate({true, true, true, INT_MIN, INT_MIN});
    auto high = cheats::Validate({true, true, true, INT_MAX, INT_MAX});
    assert(low.game_speed == 50 && low.costume_index == 0);
    assert(high.game_speed == 150 && high.costume_index == 5);
    for (int speed : {50, 100, 125, 150}) {
        for (int costume = 0; costume <= 5; ++costume) {
            const cheats::Values v{true, false, true, speed, costume};
            state.Write(v);
            assert(state.Read() == v);
        }
    }
    state.Reset();
    assert(state.Read() == defaults);
    // Candidates stay unavailable even when requested through the production API.
    assert(cheats::kRuntimeVerified.empty());
    cheats::Request(high);
    assert(cheats::Read() == defaults);
    cheats::DisableAll();
    assert(cheats::Read() == defaults);
    // Exercise distinct snapshots, reset, independent writers, and game/render readers.
    const cheats::Values a{true, false, true, 50, 1}, b{false, true, false, 150, 5};
    std::atomic<bool> start{false};
    std::vector<std::thread> workers;
    for (int n = 0; n < 3; ++n) workers.emplace_back([&, n] {
        while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
        for (int i = 0; i < 100000; ++i) {
            if (n == 0) state.Write(i % 2 ? a : b);
            else if (n == 1) state.Reset();
            else cheats::Request(i % 2 ? a : b);
        }
    });
    for (int n = 0; n < 3; ++n) workers.emplace_back([&] {
        while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
        for (int i = 0; i < 100000; ++i) {
            const auto v = state.Read();
            assert(v == defaults || v == a || v == b);
            assert(cheats::Read() == defaults);
        }
    });
    start.store(true, std::memory_order_release);
    for (auto& worker : workers) worker.join();
    state.Reset();
    cheats::DisableAll();
    assert(state.Read() == defaults && cheats::Read() == defaults);
    std::puts("cheat_state_test: PASS (defaults, clamps, reset, publication gate, concurrent snapshots)");
}
