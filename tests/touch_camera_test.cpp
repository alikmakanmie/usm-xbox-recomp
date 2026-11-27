// Exercises real Android touch event ownership and Apply without launching the game.
// Run: python3 tests/run_camera_tests.py
#include <SDL3/SDL.h>
#include <imgui.h>
#include <toml++/toml.hpp>
#include <cassert>
#include <cmath>
#include <cstdarg>
#include <cstdlib>
#include <iostream>
#include <thread>
#include "../src/common/mouse_keyboard.h"
#include "../src/common/options.h"
#include "../sdk/runtime/app/app.h"
#include "../sdk/runtime/core/input.h"
#include "../native/host.h"

// SDL's platform headers are loaded above; select only Android's Apply path.
#define __ANDROID__ 1
#include "../native/touch.cpp"
#undef __ANDROID__

namespace host {
void WindowPixels(int& w, int& h) { w = 1600; h = 720; }
bool Foreground() { return true; }
}
namespace app {
std::recursive_mutex& UiLock() { static std::recursive_mutex mutex; return mutex; }
bool menu_open = false;
bool MenuOpen() { return menu_open; }
void ToggleMenu() { menu_open = !menu_open; }
bool Capturing() { return false; }
std::filesystem::path ExeDir() { return std::filesystem::current_path(); }
}
namespace game {
Options& Opt() { static Options o; return o; }
bool HudShown() { return true; }
}
namespace gyro { void NextMode() {} }
namespace logx { void Write(Level, const char*, ...) {} }

int main(int argc, char** argv) {
    using namespace touch;
    const std::string scenario = argc > 1 ? argv[1] : "look";
    g_loaded = true;
    g_layout = kUsmPad;
    g_scale = 1.0f;
    input::g_menu = false;
    FingerDown(41, 170, 500);
    FingerMove(41, 230, 460);
    FingerDown(87, 950, 260); // free right-side space, not an action button
    FingerMove(87, 1050, 210);
    input::Pad p;
    Apply(0, p);
    if (scenario == "look") {
        std::cerr << "touch L=(" << p.lx << ',' << p.ly << ") R=(" << p.rx << ',' << p.ry << ")\n";
        assert(p.lx > 0 && p.ly > 0);
        assert(p.rx >= 9577 && p.ry >= 9577);
        FingerUp(87);
        p = {};
        Apply(0, p);
        assert(p.rx == 0 && p.ry == 0 && p.lx > 0);
    } else if (scenario == "button") {
        FingerUp(87);
        input::g_touch_dx = input::g_touch_dy = 0;
        float x, y;
        Centre(23, x, y); // Xbox A
        FingerDown(99, x, y);
        FingerMove(99, x - 300, y - 100);
        p = {};
        Apply(0, p);
        assert(p.rx == 0 && p.ry == 0);
        assert(input::g_touch_dx.load() == 0 && input::g_touch_dy.load() == 0);
    } else if (scenario == "merge") {
        input::Pad physical;
        physical.lx = -32000;
        physical.rx = -31000;
        physical.ry = 30000;
        physical.analog[1] = 255;
        Apply(0, physical);
        assert(physical.lx == -32000 && physical.rx == -31000 && physical.ry == 30000);
        assert(physical.ly > 0 && physical.analog[1] == 255);
        FingerUp(87);
        Apply(0, physical);
        assert(physical.rx == -31000 && physical.ry == 30000);
    } else if (scenario == "fixed-pointer") {
        ReleaseAll();
        g_fixed_stick = true;
        float cx = g_layout[kStick].x * Width(), cy = g_layout[kStick].y * Height();
        float offset = Radius(kStick) * 0.5f;
        FingerDown(41, cx + offset, cy);
        input::Pad original;
        Apply(0, original);
        assert(original.lx > 0 && original.ly == 0);
        FingerDown(99, cx - offset, cy);
        p = {};
        Apply(0, p);
        std::cerr << "fixed owner lx=" << original.lx << " after secondary down=" << p.lx << '\n';
        assert(p.lx == original.lx && p.ly == original.ly);
        FingerUp(99);
        p = {};
        Apply(0, p);
        assert(p.lx == original.lx && p.ly == original.ly);
    } else if (scenario == "pointer") {
        FingerDown(87, 1000, 200);
        assert(g_fingers.size() == 2);
        FingerDown(999, 900, 100);
        FingerMove(999, 1300, 300);
        FingerUp(999);
        FingerUp(41);
        p = {};
        Apply(0, p);
        assert(p.lx == 0 && p.rx >= 9577);
        SDL_Event canceled{};
        canceled.type = SDL_EVENT_FINGER_CANCELED;
        canceled.tfinger.fingerID = 87;
        OnEvent(canceled);
        p = {};
        Apply(0, p);
        assert(p.rx == 0 && p.ry == 0 && g_fingers.empty());
    } else if (scenario == "reset") {
        FingerMove(87, 950, 260);
        p = {};
        Apply(0, p);
        assert(p.rx == 0 && p.ry == 0);
        FingerMove(87, 850, 310);
        p = {};
        Apply(0, p);
        assert(p.rx <= -9577 && p.ry <= -9577);
        ReleaseAll();
        p = {};
        Apply(0, p);
        assert(p.rx == 0 && p.ry == 0 && p.lx == 0 && p.ly == 0);
    } else if (scenario == "concurrent-settings") {
        ReleaseAll();
        std::atomic<bool> start{false};
        std::thread settings([&] {
            while (!start.load()) std::this_thread::yield();
            for (int i = 0; i < 20000; ++i) {
                std::lock_guard ui(app::UiLock());
                auto value = settings::Read();
                value.touch_sensitivity = i % 2 ? 0.5f : 2.0f;
                value.invert_y = i % 2;
                settings::live.Write(value);
            }
        });
        SDL_Event event{};
        event.type = SDL_EVENT_FINGER_DOWN;
        event.tfinger.fingerID = 87;
        event.tfinger.x = 0.6f;
        event.tfinger.y = 0.3f;
        OnEvent(event);
        start.store(true);
        for (int i = 0; i < 20000; ++i) {
            event.type = SDL_EVENT_FINGER_MOTION;
            event.tfinger.x = i % 2 ? 0.7f : 0.65f;
            event.tfinger.y = 0.25f;
            OnEvent(event);
        }
        settings.join();
        event.type = SDL_EVENT_FINGER_UP;
        OnEvent(event);
        p = {};
        Apply(0, p);
        assert(p.rx == 0 && p.ry == 0);
    } else if (scenario == "sensitivity") {
        auto value = settings::Read();
        const auto original = p;
        value.touch_sensitivity = 0.5f;
        settings::live.Write(value);
        p = {}; Apply(0, p);
        assert(p.rx > 9577 && p.rx < original.rx && p.ry > 9577 && p.ry < original.ry);
        value.touch_sensitivity = 2;
        value.right_sensitivity = 0.25f; // physical setting must not shape touch
        settings::live.Write(value);
        p = {}; Apply(0, p);
        assert(p.rx > original.rx && p.ry > original.ry);
        value.invert_x = value.invert_y = true;
        settings::live.Write(value);
        p = {}; Apply(0, p);
        assert(p.rx < -9577 && p.ry < -9577);
        FingerUp(87);
        p = {}; Apply(0, p);
        assert(p.rx == 0 && p.ry == 0);
    } else if (scenario == "panel") {
        app::menu_open = true;
        p = {}; Apply(0, p);
        assert(p.rx == 0 && p.ry == 0 && p.lx == 0 && p.ly == 0);
        ReleaseAll();
        SDL_Event e{};
        e.type = SDL_EVENT_FINGER_DOWN;
        e.tfinger.fingerID = 901;
        e.tfinger.x = .6f; e.tfinger.y = .3f;
        assert(!OnEvent(e)); // ImGui owns the full lifecycle
        e.type = SDL_EVENT_FINGER_MOTION;
        assert(!OnEvent(e));
        e.type = SDL_EVENT_FINGER_UP;
        assert(!OnEvent(e));
        assert(g_fingers.empty());
        app::menu_open = false;
        p = {}; Apply(0, p);
        assert(p.rx == 0 && p.ry == 0 && p.lx == 0 && p.ly == 0);
    } else if (scenario == "concurrent") {
        ReleaseAll();
        auto poller = [] { for (int i = 0; i < 1000; ++i) { input::Pad q; Apply(0, q); } };
        std::thread one(poller), two(poller);
        for (int i = 0; i < 1000; ++i) {
            SDL_Event e{};
            e.type = SDL_EVENT_FINGER_DOWN;
            e.tfinger.fingerID = 123;
            e.tfinger.x = 0.6f;
            e.tfinger.y = 0.3f;
            OnEvent(e);
            e.type = SDL_EVENT_FINGER_MOTION;
            e.tfinger.x = 0.7f;
            OnEvent(e);
            ReleaseAll();
        }
        one.join(); two.join();
        p = {};
        Apply(0, p);
        assert(p.rx == 0 && p.ry == 0);
    } else {
        std::abort();
    }
    ReleaseAll();
    std::cout << scenario << ": PASS\n";
}
