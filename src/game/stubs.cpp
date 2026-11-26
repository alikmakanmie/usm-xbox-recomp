// stubs.cpp — USM first-boot stubs, NOT Black code.
// Black's src/game/* is deliberately NOT copied: its hooks, weapons, HUD, cheats,
// language and mouse code are keyed to Black x86 addresses and Black files.
// These stubs satisfy the symbols src/common/* and native/* expect, with safe
// no-op behaviour, until real USM hooks are written from boot logs.
//
// - Keyboard: no keyboard->pad mapping yet (touch + controller still work via
//   native/input.cpp and game::Pad in src/common/game_info.cpp).
// - HudShown: true, so touch controls are visible during gameplay.
// - Language: English only for now; USM's language files are not Black's
//   Language/Strings/Main*.bin, so Black's language.cpp must not be used.
// - Weapons panel: empty (no level running yet), Give/FillAmmo are no-ops.
#include <cstdint>
#include <string>

#include "common/options.h"
#include "game/weapons.h"

// NOTE: input::Keyboard / KeyboardActive are NOT stubbed here: they are
// already defined in native/touch.cpp (the touch controls own the pad mapping).
namespace game {
bool HudShown() { return true; }
bool HasLanguages() { return false; }
bool LanguageAvailable(const std::string& code) { return code == "int" || code == "en"; }
bool Translated() { return false; }
const char* IndonesianString(uint32_t) { return nullptr; }
}  // namespace game

namespace app {
uint32_t ConsoleLanguage() {
    const std::string& bl = game::BootLanguage();
    if (bl == "fra") return 4;      // XC_LANGUAGE_FRENCH
    if (bl == "deu") return 3;      // XC_LANGUAGE_GERMAN
    if (bl == "esp") return 5;      // XC_LANGUAGE_SPANISH
    if (bl == "ita") return 6;      // XC_LANGUAGE_ITALIAN
    return 1;                       // XC_LANGUAGE_ENGLISH (1) for "int", "en", "ind", default
}
}  // namespace app

namespace weapons {
View Current() { return View{}; }
void Give(int) {}
void FillAmmo() {}
}  // namespace weapons
