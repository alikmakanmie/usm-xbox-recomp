#include <SDL3/SDL.h>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <time.h>

namespace {
struct State {
    double at;
    unsigned buttons;
    int lx, ly, rx, ry;
};
std::array<State, 512> states{};
size_t count = 0, position = 0;
std::atomic<SDL_Joystick*> joystick{nullptr};
std::atomic_flag attaching = ATOMIC_FLAG_INIT;
double origin = 0;

double Seconds() {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return double(now.tv_sec) + double(now.tv_nsec) / 1e9;
}

void Update(void*) {
    SDL_Joystick* pad = joystick.load(std::memory_order_acquire);
    if (!pad || !count) return;
    const double elapsed = Seconds() - origin;
    while (position + 1 < count && states[position + 1].at <= elapsed) ++position;
    const State& state = states[position];
    const std::array<int, 4> axes{state.lx, state.ly, state.rx, state.ry};
    for (size_t index = 0; index < axes.size(); ++index)
        SDL_SetJoystickVirtualAxis(pad, int(index), Sint16(axes[index]));
    for (int button = 0; button < SDL_GAMEPAD_BUTTON_COUNT; ++button)
        SDL_SetJoystickVirtualButton(pad, button, (state.buttons & (1u << button)) != 0);
}

void Attach(SDL_InitFlags flags) {
    const char* path = std::getenv("USM_GAMEPAD_SCENARIO");
    if (!(flags & SDL_INIT_GAMEPAD) || !path || joystick.load() || attaching.test_and_set()) return;
    if (FILE* file = std::fopen(path, "r")) {
        State state{};
        while (count < states.size() && std::fscanf(file, "%lf %u %d %d %d %d", &state.at,
                &state.buttons, &state.lx, &state.ly, &state.rx, &state.ry) == 6) {
            if (state.lx < -32768 || state.lx > 32767 || state.ly < -32768 || state.ly > 32767 ||
                state.rx < -32768 || state.rx > 32767 || state.ry < -32768 || state.ry > 32767 ||
                (count && state.at < states[count - 1].at)) std::abort();
            states[count++] = state;
        }
        std::fclose(file);
    }
    const char* start = std::getenv("USM_GAMEPAD_ORIGIN");
    origin = start ? std::strtod(start, nullptr) : Seconds();
    SDL_VirtualJoystickDesc description{};
    SDL_INIT_INTERFACE(&description);
    description.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    description.vendor_id = 0x1209;
    description.product_id = 0x0046;
    description.naxes = SDL_GAMEPAD_AXIS_COUNT;
    description.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    description.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
    description.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
    description.name = "USM R46 process-local performance controller";
    description.Update = Update;
    const SDL_JoystickID identity = SDL_AttachVirtualJoystick(&description);
    SDL_Joystick* pad = identity ? SDL_OpenJoystick(identity) : nullptr;
    if (pad) {
        SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);
        SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768);
        joystick.store(pad, std::memory_order_release);
        std::fprintf(stderr, "[PERF-GAMEPAD] attached id=%u states=%zu start=%d A=%d\n",
                     identity, count, SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_SOUTH);
    } else {
        std::fprintf(stderr, "[PERF-GAMEPAD] attach failed: %s\n", SDL_GetError());
    }
    attaching.clear();
}
}

extern "C" bool SDL_Init(SDL_InitFlags flags) {
    using Function = bool (*)(SDL_InitFlags);
    static auto real = reinterpret_cast<Function>(dlsym(RTLD_NEXT, "SDL_Init"));
    const bool result = real(flags);
    if (result) Attach(flags);
    return result;
}

extern "C" bool SDL_InitSubSystem(SDL_InitFlags flags) {
    using Function = bool (*)(SDL_InitFlags);
    static auto real = reinterpret_cast<Function>(dlsym(RTLD_NEXT, "SDL_InitSubSystem"));
    const bool result = real(flags);
    if (result) Attach(flags);
    return result;
}
