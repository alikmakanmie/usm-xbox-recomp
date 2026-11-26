// USM host hooks — SKELETON, not Black's hooks.
// Black's src/game/hooks.cpp must NOT be copied here: its [[hook]] addresses are Black x86 addresses.
// Pattern (from XboxXBE-Recomp README + Black-Android CLAUDE.md):
//   1. Add a [[hook]] entry in config/game.toml:  at = <x86 address>, call = "<Name>"
//   2. Define here:  void Name(X86Context& ctx, uint8_t* base) { ... }
//   3. Re-run xbe_recomp (build.sh step 4) — never edit generated/game/ by hand.
//   4. Read/write guest memory via HostPtr(va), R32, etc.; registers via X86Context.
//
// TODO, in order, once the first boot is attempted:
//   - AfterCreateDevice-style hook: confirm D3D device creation, log viewport / backbuffer.
//   - Menu/HUD hooks: only after the game is seen booting to a menu in logs.
//   - Touch mapping hooks: none yet — see README-USM.md "Kontrol" for the mapping that still needs
//     the Xbox controller layout for USM verified from the game itself, not assumed from Black (FPS).
//
// This file intentionally contains no hooks yet: a wrong-address hook is worse than no hook,
// because xbe_recomp will happily emit a call at that address into recompiled USM code.
