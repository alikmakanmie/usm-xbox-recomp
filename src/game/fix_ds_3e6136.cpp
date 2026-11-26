// FIX (not debug) — DSOUND stream setup crash, found 27 Okt 2026.
// Root cause: the host's DirectSoundCreateStream (src/sound/streams.cpp)
// allocates the CDirectSoundStream object zeroed except for its two vtables.
// It never sets the game's +0x14 field (the voice pointer). The game's own
// stream-setup path (352980 -> 3E66A9 -> 3E6136) then dereferences
// [stream+0x14] (= NULL) -> [NULL+0xB4] -> SIGSEGV SEGV_ACCERR, ~0.15 s
// after the stack probe returns. On real hardware the XDK's CreateStream
// constructs the full object including +0x14; the host's simplification
// does not, and Black never trips it because Black's code does not read
// +0x14 on this path.
// Fix: when the chain is not fully committed (NULL or unmapped at any
// link), skip the original and return 0, which is the original's own
// success value (xor eax,eax; ret 0x0C). Otherwise run the original.
#include "core/log.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

using namespace kernel;

X86_EXTERN_FUNC(__imp__sub_003E6136);
X86_FUNC(sub_003E6136) {
    uint32_t arg0 = R32(ctx.esp + 4);
    bool ok = false;
    if (mem::IsCommitted(arg0 + 0x10)) {
        uint32_t p1 = R32(arg0 + 0x10);
        if (p1 && mem::IsCommitted(p1 + 0xB4)) {
            uint32_t p2 = R32(p1 + 0xB4);
            ok = p2 && mem::IsCommitted(p2 + 0x40) && mem::IsCommitted(p2 + 0x02);
        }
    }
    if (!ok) {
        ctx.eax = 0;
        ctx.esp += 16;  // ret 0x0C: return address + 3 args
        return;
    }
    __imp__sub_003E6136(ctx, base);
}
