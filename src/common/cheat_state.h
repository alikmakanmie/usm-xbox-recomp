#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>

namespace cheats {
// Candidate requests, not a claim of runtime support. Never serialize these values.
struct Values {
    bool god_mode = false;
    bool unlock_levels = false;
    bool costume_override = false;
    int game_speed = 100;
    int costume_index = 0;
    bool unlock_costumes = false;
    bool operator==(const Values&) const = default;
};

constexpr Values Validate(Values v) {
    v.game_speed = std::clamp(v.game_speed, 50, 150);
    v.costume_index = std::clamp(v.costume_index, 0, 5);
    return v;
}

enum class Feature { GodMode, UnlockLevels, CostumeOverride, GameSpeed, UnlockCostumes };
// Publication requires gameplay evidence, including disable/reload and mission safety.
// The audit found candidates, but none has passed that gate. No guessed hooks ship.
inline constexpr std::array<Feature, 0> kRuntimeVerified{};
constexpr bool Available(Feature feature) {
    for (const auto verified : kRuntimeVerified) if (verified == feature) return true;
    return false;
}
constexpr Values Supported(Values v) {
    v = Validate(v);
    if (!Available(Feature::GodMode)) v.god_mode = false;
    if (!Available(Feature::UnlockLevels)) v.unlock_levels = false;
    if (!Available(Feature::CostumeOverride)) { v.costume_override = false; v.costume_index = 0; }
    if (!Available(Feature::GameSpeed)) v.game_speed = 100;
    if (!Available(Feature::UnlockCostumes)) v.unlock_costumes = false;
    return v;
}

// One lock-free word makes reads, updates and reset coherent on both Android ABIs.
// No guest pointer or reference into this store crosses a thread boundary.
class AtomicState {
    static constexpr uint32_t Encode(Values v) {
        v = Validate(v);
        return uint32_t(v.god_mode) | (uint32_t(v.unlock_levels) << 1) |
               (uint32_t(v.costume_override) << 2) | (uint32_t(v.costume_index) << 3) |
               (uint32_t(v.game_speed) << 6) | (uint32_t(v.unlock_costumes) << 14);
    }
    std::atomic<uint32_t> word_{Encode({})};
public:
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    Values Read() const {
        const auto w = word_.load(std::memory_order_relaxed);
        return {bool(w & 1), bool(w & 2), bool(w & 4), int((w >> 6) & 255), int((w >> 3) & 7), bool(w & (1u << 14))};
    }
    void Write(Values v) { word_.store(Encode(v), std::memory_order_relaxed); }
    void Reset() { Write({}); }
};

namespace detail { inline AtomicState session; }
// Linux-only diagnostic activation is latched before boot; never config/UI state.
inline std::atomic<bool> trace_enabled{false};
inline Values Read() { return detail::session.Read(); }
// Fail closed even if an old config, future caller or test requests an unsupported cheat.
inline void Request(Values v) { detail::session.Write(Supported(v)); }
inline void DisableAll() { detail::session.Reset(); }
} // namespace cheats
