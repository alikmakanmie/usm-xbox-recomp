#include "perf_profile.h"
#include <cassert>
#include <chrono>
#include <cstring>
#include <thread>
#include <vector>

int main(int argc, char** argv) {
#if USM_ENABLE_PERF_PROFILE
    double values[]{100, 1, 5, 2, 3};
    auto distribution = perf::Summarize(values, 5);
    assert(distribution.avg == 22.2 && distribution.p50 == 3);
    assert(distribution.p95 == 100 && distribution.p99 == 100 && distribution.max == 100);
    assert(perf::Summarize(nullptr, 0).max == 0);
    perf::Init();
    if (argc > 1 && !std::strcmp(argv[1], "disabled")) {
        assert(!perf::Enabled());
        USM_PERF_SCOPE(Draw);
        USM_PERF_COUNT(Draw);
        perf::FinishFrame(false);
        perf::Flush();
        return 0;
    }
    assert(perf::Enabled());
    perf::FinishFrame(false);
    std::vector<std::thread> threads;
    for (int worker = 0; worker < 4; ++worker) {
        threads.emplace_back([] {
            for (int iteration = 0; iteration < 1000; ++iteration) {
                USM_PERF_SCOPE(DynamicUpload);
                USM_PERF_COUNT(UploadBytes, 16);
            }
        });
    }
    for (auto& thread : threads) thread.join();
    {
        USM_PERF_SCOPE(Draw);
        USM_PERF_COUNT(Draw);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        {
            USM_PERF_SCOPE(TextureUpload);
            USM_PERF_COUNT(TextureUpload);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    {
        USM_PERF_NAMED_SCOPE(geometry, DrawGeometry);
        {
            USM_PERF_NAMED_SCOPE(vertices, VertexCopy);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            USM_PERF_END(vertices);
            USM_PERF_END(vertices);
        }
        USM_PERF_END(geometry);
        USM_PERF_SCOPE(DrawDispatch);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    perf::FinishFrame(true);
    perf::Flush();
#else
    (void)argc;
    (void)argv;
    int evaluations = 0;
    USM_PERF_INIT();
    USM_PERF_SCOPE(Draw);
    USM_PERF_NAMED_SCOPE(no_declaration, MissingStage);
    USM_PERF_END(no_declaration);
    USM_PERF_COUNT(Draw, ++evaluations);
    USM_PERF_FRAME(++evaluations);
    USM_PERF_FLUSH();
    assert(evaluations == 0);
#endif
}
