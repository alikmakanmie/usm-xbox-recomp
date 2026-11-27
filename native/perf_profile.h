#pragma once

#ifndef USM_ENABLE_PERF_PROFILE
#define USM_ENABLE_PERF_PROFILE 0
#endif

#if USM_ENABLE_PERF_PROFILE
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace perf {
enum class Stage : size_t {
    Draw, Assemble, TextureBind, TextureHash, TextureUpload, Shader, Pipeline,
    DynamicUpload, Descriptor, GpuWait, Present, Limiter, Acquire, QueuePresent,
    RenderTargets, DrawClassify, DrawGeometry, DrawDispatch, Vblank,
    GeometryConstants, VertexCopy, IndexAudit, Sampler, VertexSanitize, VertexSkin, Count
};
enum class Counter : size_t {
    TextureHit, TextureMiss, TextureUpload, TextureBytes, ShaderCompile, ShaderCacheHit,
    PipelineCreate, Draw, DescriptorUpdate, BufferCreate, UploadBytes, RingFlush, InputPoll,
    StateEmitted, StateSkipped, Count
};
inline constexpr size_t kStages = size_t(Stage::Count);
inline constexpr size_t kCounters = size_t(Counter::Count);
using Clock = std::chrono::steady_clock;
struct Sample {
    uint64_t elapsed_ns = 0, frame_ns = 0;
    bool gameplay = false;
    std::array<uint64_t, kStages> stages{};
    std::array<uint64_t, kCounters> counters{};
};
struct Distribution {
    double avg = 0, p50 = 0, p95 = 0, p99 = 0, max = 0;
};
Distribution Summarize(double* values, size_t count);
void Init();
bool Enabled();
void Count(Counter counter, uint64_t value = 1);
void FinishFrame(bool gameplay);
void Flush();
class Scope {
public:
    explicit Scope(Stage stage);
    ~Scope();
    void Stop();
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
private:
    Stage stage_;
    Scope* parent_ = nullptr;
    Clock::time_point start_{};
    uint64_t children_ = 0;
    bool active_;
};
}
#define USM_PERF_JOIN_IMPL(left, right) left##right
#define USM_PERF_JOIN(left, right) USM_PERF_JOIN_IMPL(left, right)
#define USM_PERF_SCOPE(stage) ::perf::Scope USM_PERF_JOIN(usm_perf_scope_, __LINE__)(::perf::Stage::stage)
#define USM_PERF_NAMED_SCOPE(name, stage) ::perf::Scope name(::perf::Stage::stage)
#define USM_PERF_END(name) name.Stop()
#define USM_PERF_COUNT(counter, ...) ::perf::Count(::perf::Counter::counter __VA_OPT__(,) __VA_ARGS__)
#define USM_PERF_INIT() ::perf::Init()
#define USM_PERF_FRAME(gameplay) ::perf::FinishFrame(gameplay)
#define USM_PERF_FLUSH() ::perf::Flush()
#else
#define USM_PERF_SCOPE(...) do {} while (0)
#define USM_PERF_NAMED_SCOPE(...) do {} while (0)
#define USM_PERF_END(...) do {} while (0)
#define USM_PERF_COUNT(...) do {} while (0)
#define USM_PERF_INIT() do {} while (0)
#define USM_PERF_FRAME(...) do {} while (0)
#define USM_PERF_FLUSH() do {} while (0)
#endif
