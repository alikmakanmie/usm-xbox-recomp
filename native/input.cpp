// controllers through SDL on Android: as the SDK's runtime/core/input.cpp reads them, but the plug events come from
// the main thread's event loop (Android's input reaches SDL there), and port 0 also takes the touch controls
#include "core/input.h"

#ifdef __ANDROID__
#include <jni.h>
#include <android/log.h>
#define LOG_ANDROID_INFO(...) __android_log_print(ANDROID_LOG_INFO, "USM", __VA_ARGS__)
#define LOG_ANDROID_WARN(...) __android_log_print(ANDROID_LOG_WARN, "USM", __VA_ARGS__)
#else
#define LOG_ANDROID_INFO(...) do { fprintf(stderr, "[USM] " __VA_ARGS__); fprintf(stderr, "\n"); fflush(stderr); } while(0)
#define LOG_ANDROID_WARN(...) do { fprintf(stderr, "[USM] " __VA_ARGS__); fprintf(stderr, "\n"); fflush(stderr); } while(0)
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <mutex>

#include <SDL3/SDL.h>

#include "app/app.h"
#include "common/options.h"
#include "common/live_settings.h"
#include "core/log.h"
#include "host.h"
#include "stick_input.h"
#include "perf_profile.h"

namespace input {

static inline uint64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

namespace {

// a controller takes the lowest free port when it is plugged in and keeps it until it is unplugged
std::mutex g_lock;
SDL_Gamepad* g_pads[4] = {};

void AddPad(SDL_JoystickID id) {
    for (SDL_Gamepad* pad : g_pads)
        if (pad && SDL_GetGamepadID(pad) == id) return;
    SDL_Gamepad** slot = std::find(std::begin(g_pads), std::end(g_pads), nullptr);
    if (slot == std::end(g_pads)) return;
    *slot = SDL_OpenGamepad(id);
    const char* name = *slot ? SDL_GetGamepadName(*slot) : SDL_GetError();
    LOG_ANDROID_INFO("input: controller %d %s: %s (id=%d)", int(slot - g_pads) + 1, *slot ? "plugged in" : "failed to open", name ? name : "", (int)id);
}

void RemovePad(SDL_JoystickID id) {
    for (int i = 0; i < 4; i++) {
        if (!g_pads[i] || SDL_GetGamepadID(g_pads[i]) != id) continue;
        SDL_CloseGamepad(g_pads[i]);
        g_pads[i] = nullptr;
        LOG_ANDROID_INFO("input: controller %d unplugged", i + 1);
    }
}

void Read(SDL_Gamepad* pad, Pad& p) {
    p.connected = true;
    constexpr SDL_GamepadButton kButtons[] = {
        SDL_GAMEPAD_BUTTON_DPAD_UP,    SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT,
        SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SDL_GAMEPAD_BUTTON_START,     SDL_GAMEPAD_BUTTON_BACK,
        SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK};
    for (int i = 0; i < 8; i++) p.buttons |= uint16_t(SDL_GetGamepadButton(pad, kButtons[i]) << i);
    // A B X Y black white
    constexpr SDL_GamepadButton kAnalog[] = {SDL_GAMEPAD_BUTTON_SOUTH,          SDL_GAMEPAD_BUTTON_EAST,
                                             SDL_GAMEPAD_BUTTON_WEST,           SDL_GAMEPAD_BUTTON_NORTH,
                                             SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER};
    for (int i = 0; i < 6; i++) p.analog[i] = SDL_GetGamepadButton(pad, kAnalog[i]) ? 0xFF : 0;
    auto axis = [&](SDL_GamepadAxis a) { return int(SDL_GetGamepadAxis(pad, a)); };
    // 0 to 32767 into 0 to 255
    p.analog[6] = uint8_t(std::max(axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER), 0) >> 7);
    p.analog[7] = uint8_t(std::max(axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), 0) >> 7);
    // SDL's sticks have y down; not plain negation: -32768 has no positive
    p.lx = int16_t(axis(SDL_GAMEPAD_AXIS_LEFTX));
    p.ly = int16_t(-1 - axis(SDL_GAMEPAD_AXIS_LEFTY));
    p.rx = int16_t(axis(SDL_GAMEPAD_AXIS_RIGHTX));
    p.ry = int16_t(-1 - axis(SDL_GAMEPAD_AXIS_RIGHTY));
}

// A controller Android hands over without its device: some phones' game services (MIUI's on a Redmi Note 8 Pro)
// take a DualShock 4 and pass its buttons and sticks on as a virtual device, which SDL takes for no controller.
// UsmActivity sends those here as Android's key codes and axes; they play port 0.
struct Loose {
    uint16_t buttons = 0;
    uint16_t latch_buttons = 0;
    uint8_t analog[8] = {};
    uint8_t latch_analog[8] = {};
    float lx = 0, ly = 0, rx = 0, ry = 0, lt = 0, rt = 0, hx = 0, hy = 0;
    bool seen = false;
};
std::mutex g_loose_lock;
Loose g_loose;

// Android's key code as the pad's: a button bit (dpad, start, back, thumbs) or an analog button, -1 for neither
[[maybe_unused]] void LooseKey(int code, int& bit, int& analog) {
    bit = analog = -1;
    switch (code) {
        case 19: bit = 0; break;    // DPAD_UP
        case 20: bit = 1; break;    // DPAD_DOWN
        case 21: bit = 2; break;    // DPAD_LEFT
        case 22: bit = 3; break;    // DPAD_RIGHT
        case 108: bit = 4; break;   // BUTTON_START (Options)
        case 66:  bit = 4; break;   // KEYCODE_ENTER -> START
        case 109: bit = 5; break;   // BUTTON_SELECT (Share)
        case 106: bit = 6; break;   // BUTTON_THUMBL
        case 107: bit = 7; break;   // BUTTON_THUMBR
        case 96: analog = 0; break;   // BUTTON_A (cross)
        case 23: analog = 0; break;   // KEYCODE_DPAD_CENTER -> A
        case 97: analog = 1; break;   // BUTTON_B (circle)
        case 99: analog = 2; break;   // BUTTON_X (square)
        case 100: analog = 3; break;  // BUTTON_Y (triangle)
        case 103: analog = 4; break;  // BUTTON_R1: black
        case 102: analog = 5; break;  // BUTTON_L1: white
        case 104: analog = 6; break;  // BUTTON_L2
        case 105: analog = 7; break;  // BUTTON_R2
        default: break;
    }
}

using sticks::Axis;
using sticks::Shape;
uint8_t Trigger(float v) { return uint8_t(std::clamp(v, 0.0f, 1.0f) * 255.0f); }

// the loose controller's state on top of what SDL read: buttons added, the stick pushed further taken
void MergeLoose(Pad& p) {
    std::lock_guard lock(g_loose_lock);
    Loose& l = g_loose;
    if (!l.seen) return;
    p.connected = true;
    p.buttons |= (l.buttons | l.latch_buttons);
    l.latch_buttons = 0;
    // the hat as the dpad: x left -1 right 1, y up -1 down 1
    if (l.hy < -0.5f) p.buttons |= 1 << 0;
    if (l.hy > 0.5f) p.buttons |= 1 << 1;
    if (l.hx < -0.5f) p.buttons |= 1 << 2;
    if (l.hx > 0.5f) p.buttons |= 1 << 3;
    for (int i = 0; i < 8; i++) {
        p.analog[i] = std::max(p.analog[i], std::max(l.analog[i], l.latch_analog[i]));
        l.latch_analog[i] = 0;
    }
    p.analog[6] = std::max(p.analog[6], Trigger(l.lt));
    p.analog[7] = std::max(p.analog[7], Trigger(l.rt));
    // Android's y is down, the pad's up
    int16_t lx = Axis(l.lx), ly = Axis(-l.ly), rx = Axis(l.rx), ry = Axis(-l.ry);
    const auto o = settings::Read();
    Shape(lx, ly, o.left_deadzone, o.left_sensitivity);
    sticks::Camera(rx, ry, o.right_deadzone, o.right_sensitivity, o.invert_x, o.invert_y);
    sticks::Further(p.lx, lx);
    sticks::Further(p.ly, ly);
    sticks::Further(p.rx, rx);
    sticks::Further(p.ry, ry);
}

// A stick's dead zone is radial: a push in any direction counts once it is deadzone percent of the way out, and
// the travel past it runs from rest to full again, times the sensitivity. Axial dead zones (each axis on its own)
// would make a slow turn snap to the axes. The game keeps its own dead zone: at 0 and 1 the stick passes as it is,
// each axis clamped to its range rather than the pair to a circle, as the console's sticks reach the corners.
void ShapeSticks(Pad& p) {
    const auto o = settings::Read();
    Shape(p.lx, p.ly, o.left_deadzone, o.left_sensitivity);
    sticks::Camera(p.rx, p.ry, o.right_deadzone, o.right_sensitivity, o.invert_x, o.invert_y);
}

}  // namespace

// UsmActivity: the loose controller's buttons, sticks and triggers, and its letting go when the app loses the focus
#ifdef __ANDROID__
extern "C" JNIEXPORT void JNICALL Java_com_racas_usm_UsmActivity_nativeLooseKey(JNIEnv*, jclass, jint code,
                                                                                     jboolean down) {
    int bit, analog;
    LooseKey(code, bit, analog);
    if (bit < 0 && analog < 0) return;
    std::lock_guard lock(g_loose_lock);
    g_loose.seen = true;
    if (bit >= 0) {
        g_loose.buttons = uint16_t(down ? g_loose.buttons | (1u << bit) : g_loose.buttons & ~(1u << bit));
        if (down) g_loose.latch_buttons |= (1u << bit);
        else g_loose.latch_buttons &= ~(1u << bit);
    }
    if (analog >= 0) {
        g_loose.analog[analog] = down ? 0xFF : 0;
        if (down) g_loose.latch_analog[analog] = 0xFF;
        else g_loose.latch_analog[analog] = 0;
    }
    // LOG_ANDROID_INFO("[LOOSE-KEY] code=%d bit=%d analog=%d down=%d", code, bit, analog, (int)down);
}
#endif

#ifdef __ANDROID__
extern "C" JNIEXPORT void JNICALL Java_com_racas_usm_UsmActivity_nativeLooseAxes(JNIEnv*, jclass, jfloat lx,
                                                                                      jfloat ly, jfloat rx, jfloat ry,
                                                                                      jfloat lt, jfloat rt, jfloat hx,
                                                                                      jfloat hy) {
    std::lock_guard lock(g_loose_lock);
    g_loose.seen = true;
    g_loose.lx = lx, g_loose.ly = ly, g_loose.rx = rx, g_loose.ry = ry;
    g_loose.lt = lt, g_loose.rt = rt, g_loose.hx = hx, g_loose.hy = hy;
}
#endif

#ifdef __ANDROID__
extern "C" JNIEXPORT void JNICALL Java_com_racas_usm_UsmActivity_nativeTouchCancel(JNIEnv*, jclass) {
    touch::ReleaseAll();
}

extern "C" JNIEXPORT void JNICALL Java_com_racas_usm_UsmActivity_nativeLooseRelease(JNIEnv*, jclass) {
    {
        std::lock_guard lock(g_loose_lock);
        bool seen = g_loose.seen;
        g_loose = {};
        g_loose.seen = seen;
    }
    touch::ReleaseAll();
}
#endif

void Init() {
    int v = SDL_GetVersion();
    LOG_ANDROID_INFO("input: SDL %d.%d.%d", SDL_VERSIONNUM_MAJOR(v), SDL_VERSIONNUM_MINOR(v), SDL_VERSIONNUM_MICRO(v));
    std::lock_guard lock(g_lock);
    int count = 0;
    if (SDL_JoystickID* ids = SDL_GetGamepads(&count)) {
        LOG_ANDROID_INFO("input: found %d SDL gamepads", count);
        for (int i = 0; i < count; i++) AddPad(ids[i]);
        SDL_free(ids);
    } else {
        LOG_ANDROID_INFO("input: SDL_GetGamepads returned null (no pads found by SDL)");
    }
}

void OnPadEvent(const SDL_Event& e) {
    std::lock_guard lock(g_lock);
    if (e.type == SDL_EVENT_GAMEPAD_ADDED) AddPad(e.gdevice.which);
    else if (e.type == SDL_EVENT_GAMEPAD_REMOVED) RemovePad(e.gdevice.which);
}

Pad Poll(int port) {
    USM_PERF_COUNT(InputPoll);
    Pad p;
    {
        std::lock_guard lock(g_lock);
        if (SDL_Gamepad* pad = port >= 0 && port < 4 ? g_pads[port] : nullptr) Read(pad, p);
    }
    ShapeSticks(p);  // SDL's own source, before Android fallback/touch are merged
    // a controller pushed past a rest, not just plugged in
    constexpr int16_t kStickPushed = 16000;
    auto pushed = [](int16_t v) { return v > kStickPushed || v < -kStickPushed; };
    if (port == 0) {
        p.connected = true; // Always report port 0 connected on Android so XPP_Current has bit 0 set!
        MergeLoose(p);
    }
    bool analog = std::any_of(std::begin(p.analog), std::end(p.analog), [](uint8_t a) { return a > 0x20; });
    if (p.buttons || analog || pushed(p.lx) || pushed(p.ly) || pushed(p.rx) || pushed(p.ry)) touch::PadUsed();
    touch::Apply(port, p);

    if (port == 0) {
        // Port enumeration and the game's XInput poll can run concurrently.
        static std::mutex diagnostics_lock;
        std::lock_guard diagnostics(diagnostics_lock);
        static bool s_pad_first_check = false;
        static Pad s_prev_pad{};
        static uint64_t s_btn_down_ms[16] = {};
        static uint64_t s_last_stuck_warn = 0;
        static uint64_t s_last_input_log_time = 0;

        uint64_t now_ms = NowMs();

        bool any_active = (p.buttons != 0) ||
                          (p.analog[0] > 32 || p.analog[1] > 32 || p.analog[2] > 32 || p.analog[3] > 32 ||
                           p.analog[4] > 32 || p.analog[5] > 32 || p.analog[6] > 32 || p.analog[7] > 32) ||
                          (std::abs(p.lx) > 8000 || std::abs(p.ly) > 8000 || std::abs(p.rx) > 8000 || std::abs(p.ry) > 8000);

        if (!s_pad_first_check && any_active) {
            s_pad_first_check = true;
            LOG_ANDROID_INFO("[PAD-CHECK] Controller response verified! buttons=0x%04X A=%u B=%u X=%u Y=%u L1=%u R1=%u LT=%u RT=%u lx=%d ly=%d rx=%d ry=%d",
                             p.buttons, p.analog[0], p.analog[1], p.analog[2], p.analog[3], p.analog[5], p.analog[4], p.analog[6], p.analog[7],
                             p.lx, p.ly, p.rx, p.ry);
        }

        bool state_changed = (p.buttons != s_prev_pad.buttons);
        for (int i = 0; i < 8; i++) {
            if (std::abs(int(p.analog[i]) - int(s_prev_pad.analog[i])) > 40) state_changed = true;
        }
        if (std::abs(int(p.lx) - int(s_prev_pad.lx)) > 6000 || std::abs(int(p.ly) - int(s_prev_pad.ly)) > 6000 ||
            std::abs(int(p.rx) - int(s_prev_pad.rx)) > 6000 || std::abs(int(p.ry) - int(s_prev_pad.ry)) > 6000) {
            state_changed = true;
        }

        if (state_changed && (now_ms - s_last_input_log_time >= 500)) {
            s_last_input_log_time = now_ms;
            LOG_ANDROID_INFO("[BUG-WATCH:INPUT] Pad state change: btn=0x%04X A=%u B=%u X=%u Y=%u L1=%u R1=%u LT=%u RT=%u LStick=(%d,%d) RStick=(%d,%d)",
                             p.buttons, p.analog[0], p.analog[1], p.analog[2], p.analog[3], p.analog[5], p.analog[4], p.analog[6], p.analog[7],
                             p.lx, p.ly, p.rx, p.ry);
        }

        // Check stuck buttons (> 3s)
        for (int b = 0; b < 8; b++) {
            bool down = (p.buttons & (1 << b)) != 0;
            if (down) {
                if (s_btn_down_ms[b] == 0) s_btn_down_ms[b] = now_ms;
                else if ((now_ms - s_btn_down_ms[b] >= 3000) && (now_ms - s_last_stuck_warn >= 1000)) {
                    s_last_stuck_warn = now_ms;
                    LOG_ANDROID_WARN("[BUG-WATCH:INPUT] STUCK-BUTTON-WARNING: dpad/func button bit %d held for %llu ms!",
                                     b, (unsigned long long)(now_ms - s_btn_down_ms[b]));
                }
            } else {
                s_btn_down_ms[b] = 0;
            }
        }
        for (int a_idx = 0; a_idx < 8; a_idx++) {
            bool down = (p.analog[a_idx] > 128);
            int slot = 8 + a_idx;
            if (down) {
                if (s_btn_down_ms[slot] == 0) s_btn_down_ms[slot] = now_ms;
                else if ((now_ms - s_btn_down_ms[slot] >= 3000) && (now_ms - s_last_stuck_warn >= 1000)) {
                    s_last_stuck_warn = now_ms;
                    static const char* kBtnNames[] = {"A", "B", "X", "Y", "R1/BLACK", "L1/WHITE", "LT", "RT"};
                    LOG_ANDROID_WARN("[BUG-WATCH:INPUT] STUCK-BUTTON-WARNING: button %s held for %llu ms!",
                                     kBtnNames[a_idx], (unsigned long long)(now_ms - s_btn_down_ms[slot]));
                }
            } else {
                s_btn_down_ms[slot] = 0;
            }
        }

        s_prev_pad = p;
    }

    if (app::kGame.pad) app::kGame.pad(port, p);
    return p;
}

// the motors run until set again
void Rumble(int port, uint16_t left, uint16_t right) {
    if (app::kGame.rumble) app::kGame.rumble(port, left, right);
    std::lock_guard lock(g_lock);
    if (port >= 0 && port < 4 && g_pads[port]) SDL_RumbleGamepad(g_pads[port], left, right, 0);
}

}  // namespace input
