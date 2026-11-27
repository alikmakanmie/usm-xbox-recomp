#pragma once

#include <array>
#include <cstdint>

namespace gpu {

template <typename Value>
class RecordedValue {
public:
    bool Update(const Value& value) {
        if (valid_ && value_ == value) return false;
        value_ = value;
        valid_ = true;
        return true;
    }

private:
    Value value_{};
    bool valid_ = false;
};

template <typename Pipeline>
struct DrawCommandCache {
    bool Bind(Pipeline value, bool preserve_dynamic = false) {
        if (!pipeline.Update(value)) return false;
        if (!preserve_dynamic) {
            viewport = {};
            scissor = {};
            blend = {};
            stencil = {};
        }
        return true;
    }

    void Reset() { *this = {}; }

    RecordedValue<Pipeline> pipeline;
    RecordedValue<std::array<float, 4>> viewport;
    RecordedValue<std::array<int32_t, 4>> scissor;
    RecordedValue<std::array<float, 4>> blend;
    RecordedValue<uint32_t> stencil;
};

}
