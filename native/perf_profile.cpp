#include "perf_profile.h"

#if USM_ENABLE_PERF_PROFILE
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <numeric>

namespace perf {
namespace {
constexpr size_t kCapacity = 8192;
constexpr const char* kStageNames[] = {"draw_record", "vertex_assemble", "texture_bind", "texture_hash",
    "texture_upload", "shader", "pipeline", "dynamic_upload", "descriptor", "gpu_wait", "present", "limiter",
    "acquire", "queue_present", "render_targets", "draw_classify", "draw_geometry", "draw_dispatch", "vblank",
    "geometry_constants", "vertex_copy", "index_audit", "sampler", "vertex_sanitize", "vertex_skin"};
constexpr const char* kCounterNames[] = {"texture_hit", "texture_miss", "texture_upload", "texture_bytes",
    "shader_compile", "shader_cache_hit", "pipeline_create", "draw", "descriptor_update", "buffer_create",
    "upload_bytes", "ring_flush", "input_poll", "state_emitted", "state_skipped"};
static_assert(std::size(kStageNames) == kStages && std::size(kCounterNames) == kCounters);
bool enabled = false;
std::array<std::atomic<uint64_t>, kStages> times{};
std::array<std::atomic<uint64_t>, kCounters> counts{};
std::array<Sample, kCapacity> samples{};
size_t size = 0, written = 0;
uint64_t dropped = 0;
Clock::time_point origin{}, previous{};
std::mutex output_mutex;
FILE* output = nullptr;
thread_local Scope* current = nullptr;

uint64_t Nanoseconds(Clock::duration duration) {
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count());
}

void WriteLocked() {
    if (!output) return;
    for (; written < size; ++written) {
        const Sample& sample = samples[written];
        std::fprintf(output, "{\"type\":\"frame\",\"frame\":%zu,\"elapsed_s\":%.6f,\"ms\":%.6f,\"gameplay\":%s,\"stages_ms\":{",
            written + 1, sample.elapsed_ns / 1e9, sample.frame_ns / 1e6, sample.gameplay ? "true" : "false");
        uint64_t host_ns = 0;
        for (size_t index = 0; index < kStages; ++index) {
            host_ns += sample.stages[index];
            std::fprintf(output, "%s\"%s\":%.6f", index ? "," : "", kStageNames[index], sample.stages[index] / 1e6);
        }
        std::fprintf(output, ",\"guest_other\":%.6f},\"counts\":{",
            (sample.frame_ns > host_ns ? sample.frame_ns - host_ns : 0) / 1e6);
        for (size_t index = 0; index < kCounters; ++index)
            std::fprintf(output, "%s\"%s\":%llu", index ? "," : "", kCounterNames[index],
                static_cast<unsigned long long>(sample.counters[index]));
        std::fprintf(output, "}}\n");
    }
    std::array<double, kCapacity> durations{};
    for (size_t index = 0; index < size; ++index) durations[index] = samples[index].frame_ns / 1e6;
    Distribution distribution = Summarize(durations.data(), size);
    std::fprintf(output, "{\"type\":\"summary\",\"frames\":%zu,\"dropped\":%llu,\"avg_ms\":%.6f,\"p50_ms\":%.6f,"
        "\"p95_ms\":%.6f,\"p99_ms\":%.6f,\"max_ms\":%.6f}\n", size,
        static_cast<unsigned long long>(dropped), distribution.avg, distribution.p50,
        distribution.p95, distribution.p99, distribution.max);
    std::fflush(output);
}
}

Distribution Summarize(double* values, size_t count) {
    if (!count) return {};
    Distribution result;
    result.avg = std::accumulate(values, values + count, 0.0) / double(count);
    std::sort(values, values + count);
    auto quantile = [&](double fraction) { return values[size_t(std::ceil(fraction * double(count))) - 1]; };
    result.p50 = quantile(.50);
    result.p95 = quantile(.95);
    result.p99 = quantile(.99);
    result.max = values[count - 1];
    return result;
}

void Init() {
    const char* flag = std::getenv("USM_PERF_PROFILE");
    if (!flag || std::strcmp(flag, "1")) return;
    const char* path = std::getenv("USM_PERF_OUTPUT");
    output = path && *path ? std::fopen(path, "w") : stderr;
    if (!output) return;
    origin = Clock::now();
    enabled = true;
    std::atexit(Flush);
    std::fprintf(output, "{\"type\":\"metadata\",\"clock\":\"steady_clock\",\"exclusive_stages\":true,"
        "\"guest_other\":\"frame minus timed host stages; includes uninstrumented host work\","
        "\"gpu_wait\":\"CPU blocking time, not GPU timestamp duration\",\"capacity\":%zu}\n", kCapacity);
    std::fflush(output);
}

bool Enabled() { return enabled; }

void Count(Counter counter, uint64_t value) {
    if (enabled) counts[size_t(counter)].fetch_add(value, std::memory_order_relaxed);
}

Scope::Scope(Stage stage) : stage_(stage), active_(enabled) {
    if (!active_) return;
    parent_ = current;
    current = this;
    start_ = Clock::now();
}

Scope::~Scope() { Stop(); }

void Scope::Stop() {
    if (!active_) return;
    uint64_t elapsed = Nanoseconds(Clock::now() - start_);
    times[size_t(stage_)].fetch_add(elapsed - std::min(elapsed, children_), std::memory_order_relaxed);
    if (parent_) parent_->children_ += elapsed;
    current = parent_;
    active_ = false;
}

void FinishFrame(bool gameplay) {
    if (!enabled) return;
    std::lock_guard lock(output_mutex);
    auto now = Clock::now();
    Sample sample;
    sample.elapsed_ns = Nanoseconds(now - origin);
    sample.frame_ns = previous == Clock::time_point{} ? 0 : Nanoseconds(now - previous);
    sample.gameplay = gameplay;
    for (size_t index = 0; index < kStages; ++index)
        sample.stages[index] = times[index].exchange(0, std::memory_order_relaxed);
    for (size_t index = 0; index < kCounters; ++index)
        sample.counters[index] = counts[index].exchange(0, std::memory_order_relaxed);
    if (previous != Clock::time_point{}) {
        if (size < kCapacity) samples[size++] = sample;
        else ++dropped;
        if (size && size % 300 == 0) WriteLocked();
    }
    previous = Clock::now();
}

void Flush() {
    if (!enabled) return;
    std::lock_guard lock(output_mutex);
    WriteLocked();
}
}
#endif
