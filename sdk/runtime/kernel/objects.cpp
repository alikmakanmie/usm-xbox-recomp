#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <queue>

#include "kernel/kernel.h"

namespace kernel {

namespace {

std::mutex g_dispatch;
std::condition_variable g_cv;

std::mutex g_handles_lock;
std::unordered_map<uint32_t, ObjectRef> g_handles;
uint32_t g_next_handle = 0x1000;

std::mutex g_ptr_lock;
struct PtrEntry {
    ObjectRef obj;
    uint32_t serial;
};
std::unordered_map<uint32_t, PtrEntry> g_by_ptr;
uint32_t g_serial = 1;
constexpr uint32_t kStamp = 0x4A424F4Bu;  // written into WaitListHead.Blink of objects the host tracks

std::mutex g_names_lock;
std::unordered_map<std::string, std::weak_ptr<Object>> g_names;

}  // namespace

std::mutex& DispatchLock() { return g_dispatch; }
void SignalChanged() { g_cv.notify_all(); }

uint32_t NewHandle(ObjectRef obj) {
    std::lock_guard<std::mutex> lock(g_handles_lock);
    uint32_t h = g_next_handle;
    g_next_handle += 4;
    g_handles[h] = std::move(obj);
    return h;
}

ObjectRef FromHandle(uint32_t handle) {
    if (handle == 0xFFFFFFFE) return CurrentRef();  // NtCurrentThread pseudo handle
    std::lock_guard<std::mutex> lock(g_handles_lock);
    auto it = g_handles.find(handle);
    return it == g_handles.end() ? nullptr : it->second;
}

bool CloseHandle(uint32_t handle) {
    std::lock_guard<std::mutex> lock(g_handles_lock);
    return g_handles.erase(handle) != 0;
}

uint32_t DuplicateHandle(uint32_t handle) {
    ObjectRef o = FromHandle(handle);
    return o ? NewHandle(o) : 0;
}

// serial in WaitListHead.Flink, stamp in Blink
static void Stamp(uint32_t guest, uint32_t serial) {
    W32(guest + 8, serial);
    W32(guest + 12, kStamp);
}

void Bind(ObjectRef obj, uint32_t guest) {
    obj->guest = guest;
    std::lock_guard<std::mutex> lock(g_ptr_lock);
    uint32_t serial = g_serial++;
    g_by_ptr[guest] = {obj, serial};
    Stamp(guest, serial);
}

ObjectRef FromPointer(uint32_t guest) {
    if (!guest) return nullptr;
    std::lock_guard<std::mutex> lock(g_ptr_lock);
    auto it = g_by_ptr.find(guest);
    if (it != g_by_ptr.end() && R32(guest + 12) == kStamp && R32(guest + 8) == it->second.serial) return it->second.obj;
    // first sight, or the guest reinitialised the structure: build from the header
    uint8_t type = G<uint8_t>(guest);
    int32_t state = int32_t(R32(guest + 4));
    ObjectRef o;
    switch (type) {
        case 0:
        case 1:
            o = std::make_shared<Object>(ObjType::Event);
            o->notification = type == 0;
            o->signal = state;
            break;
        case 2:
            o = std::make_shared<Object>(ObjType::Mutant);
            o->signal = state;
            break;
        case 5:
            o = std::make_shared<Object>(ObjType::Semaphore);
            o->signal = state;
            o->limit = int32_t(R32(guest + 0x10));
            break;
        case 8:
        case 9:
            o = std::make_shared<Object>(ObjType::Timer);
            o->notification = type == 8;
            o->signal = state;
            break;
        case 6:
            if (it != g_by_ptr.end()) return it->second.obj;  // threads keep their object
            o = std::make_shared<Object>(ObjType::Other);
            break;
        default:
            LOGW("objects: unknown dispatcher type %u at %08X", type, guest);
            if (Current()) LogGuestStack(*Current()->ctx, 64);
            o = std::make_shared<Object>(ObjType::Event);
            o->notification = true;
            o->signal = state;
            break;
    }
    o->guest = guest;
    uint32_t serial = g_serial++;
    g_by_ptr[guest] = {o, serial};
    Stamp(guest, serial);
    return o;
}

ObjectRef FindNamed(const std::string& name) {
    std::lock_guard<std::mutex> lock(g_names_lock);
    auto it = g_names.find(name);
    return it == g_names.end() ? nullptr : it->second.lock();
}

void AddNamed(const std::string& name, ObjectRef obj) {
    std::lock_guard<std::mutex> lock(g_names_lock);
    obj->name = name;
    g_names[name] = obj;
}

void SetSignal(Object& o, int32_t v) {
    o.signal = v;
    if (o.guest) W32(o.guest + 4, uint32_t(v));
}

static uint32_t Me() {
    Thread* t = Current();
    return t ? t->ethread : 1;
}

static bool Satisfied(Object& o, uint32_t me) {
    if (o.type == ObjType::Mutant) return o.signal > 0 || o.owner == me;
    return o.signal > 0;
}

static void Consume(Object& o, uint32_t me) {
    switch (o.type) {
        case ObjType::Event:
        case ObjType::Timer:
            if (!o.notification) SetSignal(o, 0);
            break;
        case ObjType::Semaphore:
            SetSignal(o, o.signal - 1);
            break;
        case ObjType::Mutant:
            if (o.owner == me) {
                o.recursion++;
            } else {
                o.owner = me;
                o.recursion = 1;
                SetSignal(o, 0);
            }
            break;
        default:
            break;
    }
}

int64_t Now100ns() {
    using namespace std::chrono;
    // 1601 to 1970 in 100 ns units
    auto t = duration_cast<nanoseconds>(system_clock::now().time_since_epoch()).count();
    return t / 100 + 116444736000000000ll;
}

int64_t ToDeadline(int64_t due) {
    using namespace std::chrono;
    int64_t now = duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
    if (due < 0) return now + (-due) * 100;  // negative due is relative, positive is absolute system time
    int64_t rel = due - Now100ns();
    return now + std::max<int64_t>(rel, 0) * 100;
}

static uint32_t WaitFor(const std::vector<ObjectRef>& objs, bool wait_all, int64_t timeout, bool alertable) {
    using namespace std::chrono;
    Thread* self = Current();
    uint32_t me = Me();
    bool infinite = timeout == INT64_MAX;
    int64_t deadline = infinite ? 0 : ToDeadline(timeout);
    std::unique_lock<std::mutex> lock(g_dispatch);
    for (;;) {
        if (wait_all) {
            bool all = std::all_of(objs.begin(), objs.end(), [&](const ObjectRef& o) { return o && Satisfied(*o, me); });
            if (all) {
                for (auto& o : objs) Consume(*o, me);
                return kWait0;
            }
        } else {
            for (size_t i = 0; i < objs.size(); i++)
                if (objs[i] && Satisfied(*objs[i], me)) {
                    Consume(*objs[i], me);
                    return kWait0 + uint32_t(i);
                }
        }
        if (alertable && self) {
            bool pending;
            {
                std::lock_guard<std::mutex> al(self->apc_lock);
                pending = !self->apcs.empty();
            }
            if (pending) {
                lock.unlock();
                RunApcs(*self);
                return kUserApc;
            }
        }
        if (!infinite) {
            int64_t now = duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
            if (now >= deadline) return kTimeout;
            // bounded so alertable waits notice new APCs
            g_cv.wait_for(lock, nanoseconds(std::min<int64_t>(deadline - now, 50000000)));
        } else {
            g_cv.wait_for(lock, milliseconds(50));
        }
    }
}

static std::atomic<uint64_t> g_wait_calls{};
uint32_t Wait(const std::vector<ObjectRef>& objs, bool wait_all, int64_t timeout, bool alertable) {
    SuspendPoint();
    uint64_t n = ++g_wait_calls;
    {
        // R37-LOCAL: spin-dump gate is first-2-triggers only (was 5-sec sampled spam).
        static int _spin_log_n = 0;
        for (auto& o : objs) {
            if (o && o->guest == 0xB0000C00) {
                // USM DEBUG: state-change detector for job 0x80 (slot 0).
                {
                    static uint32_t last_state = 0xFFFFFFFF;
                    uint32_t wb = R32(0x4FCAB0);
                    if (wb && mem::IsCommitted(wb + 0x2C) && mem::IsCommitted(wb + 0x40)) {
                        uint32_t st = R32(wb + 0x2C), wid = R32(wb + 0x40);
                        if (st <= 7 && wid == 0x80 && st != last_state) {
                            if (last_state != 0xFFFFFFFF) LOGE("statechange slot0 id=%08X %u -> %u", wid, last_state, st);
{
                            Thread* sc_self = Current();
                            for (auto& tr : Threads()) {
                                if (!tr || (sc_self && tr.get() == sc_self) || !tr->ctx) continue;
                                uint32_t sc_esp = tr->ctx->esp;
                                uint32_t sc_s0 = mem::IsCommitted(sc_esp) ? R32(sc_esp) : 0;
                                uint32_t sc_s1 = mem::IsCommitted(sc_esp + 4) ? R32(sc_esp + 4) : 0;
                                uint32_t sc_bp0 = tr->ctx->ebp;
                                auto sc_ok = [](uint32_t b) { return b >= 0x10000 && b < 0xE0000000; };
                                uint32_t sc_r0 = (sc_ok(sc_bp0) && mem::IsCommitted(sc_bp0 + 4)) ? R32(sc_bp0 + 4) : 0;
                                uint32_t sc_bp1 = (sc_ok(sc_bp0) && mem::IsCommitted(sc_bp0)) ? R32(sc_bp0) : 0;
                                uint32_t sc_r1 = (sc_ok(sc_bp1) && mem::IsCommitted(sc_bp1 + 4)) ? R32(sc_bp1 + 4) : 0;
                                uint32_t sc_bp2 = (sc_ok(sc_bp1) && mem::IsCommitted(sc_bp1)) ? R32(sc_bp1) : 0;
                                uint32_t sc_r2 = (sc_ok(sc_bp2) && mem::IsCommitted(sc_bp2 + 4)) ? R32(sc_bp2 + 4) : 0;
                                LOGE("statewriter id=%X esp=%08X s0=%08X s1=%08X bret=%08X c1=%08X c2=%08X", tr->id, sc_esp, sc_s0, sc_s1, sc_r0, sc_r1, sc_r2);
                            }
                        }
                            last_state = st;
                        }
                    }
                }
                Thread* ct = Current();
                if (ct && ct->ctx) {
                    if (_spin_log_n < 2) {
                        _spin_log_n++;
                        uint32_t sp = ct->ctx->esp;
                        size_t qsz = 0; uint32_t qr = 0, qa1 = 0, qa2 = 0, qa3 = 0;
                        { std::lock_guard<std::mutex> al(ct->apc_lock); qsz = ct->apcs.size(); if (qsz) { qr = ct->apcs.front()[0]; qa1 = ct->apcs.front()[1]; qa2 = ct->apcs.front()[2]; qa3 = ct->apcs.front()[3]; } }
                        uint32_t bp = ct->ctx->ebp;
                        LOGE("wait-spin caller esp=%08X ret=%08X s1=%08X s2=%08X s3=%08X apcq=%zu head=%08X,%08X,%08X,%08X ebp=%08X caller=%08X a8=%08X aC=%08X a10=%08X r1=%08X r1b=%08X r1c=%08X",
                             sp,
                             mem::IsCommitted(sp) ? R32(sp) : 0,
                             mem::IsCommitted(sp + 4) ? R32(sp + 4) : 0,
                             mem::IsCommitted(sp + 8) ? R32(sp + 8) : 0,
                             mem::IsCommitted(sp + 12) ? R32(sp + 12) : 0,
                             qsz, qr, qa1, qa2, qa3, bp,
                             (bp && mem::IsCommitted(bp + 4)) ? R32(bp + 4) : 0,
                             (bp && mem::IsCommitted(bp + 8)) ? R32(bp + 8) : 0,
                             (bp && mem::IsCommitted(bp + 12)) ? R32(bp + 12) : 0,
                             (bp && mem::IsCommitted(bp + 16)) ? R32(bp + 16) : 0,
                             mem::IsCommitted(sp + 0x34) ? R32(sp + 0x34) : 0,
                             mem::IsCommitted(sp + 0x30) ? R32(sp + 0x30) : 0,
                             mem::IsCommitted(sp + 0x38) ? R32(sp + 0x38) : 0);
                        for (auto& tr : Threads()) {
                            if (!tr || tr.get() == ct || !tr->ctx) continue;
                            uint32_t tsp = tr->ctx->esp, tbp = tr->ctx->ebp;
                            uint32_t iptr = mem::IsCommitted(tsp + 12) ? R32(tsp + 12) : 0;
                            LOGE("threaddump id=%X ethread=%08X esp=%08X ebp=%08X s0=%08X s1=%08X s2=%08X bret=%08X delaycaller=%08X iptr=%08X interval=%lld susp=%d",
                                 tr->id, tr->ethread, tsp, tbp,
                                 mem::IsCommitted(tsp) ? R32(tsp) : 0,
                                 mem::IsCommitted(tsp + 4) ? R32(tsp + 4) : 0,
                                 mem::IsCommitted(tsp + 8) ? R32(tsp + 8) : 0,
                                 (tbp >= 0x10000 && tbp < 0xE0000000 && mem::IsCommitted(tbp + 4)) ? R32(tbp + 4) : 0,
                                 mem::IsCommitted(tsp + 0x2C) ? R32(tsp + 0x2C) : 0,
                                 iptr,
                                 (long long)(mem::IsCommitted(iptr) ? int64_t(R64(iptr)) : 0),
                                 tr->suspend.load());
                        }
                        {
                            uint32_t qq = 0x4FCA38;
                            uint32_t qbase = R32(qq + 0), qstride = R32(qq + 0x1C), qcap = R32(qq + 0x20), qmask = R32(qq + 0x24), qcursor = R32(qq + 0x10);
                            uint32_t qcurval = 0xDEADBEEF;
                            if (qcursor && mem::IsCommitted(qcursor + 8)) qcurval = R32(qcursor + 8);
                            uint32_t qlive = 0, qtomb = 0, qscanned = 0;
                            if (qbase && qstride > 0 && qstride < 0x1000 && qcap > 0 && qcap < 100000) {
                                for (uint32_t qi = 0; qi < qcap && qi < 4096; qi++) {
                                    uint32_t qe = qbase + qi * qstride;
                                    if (!mem::IsCommitted(qe + 8)) break;
                                    uint32_t qkey = R32(qe + 8);
                                    qscanned++;
                                    if (qkey == 0xFFFFFFFF) continue;
                                    if (qkey & 0x80000000) { qtomb++; continue; }
                                    qlive++;
                                }
                            }
                            LOGE("queuedump base=%08X stride=%u cap=%u mask=%08X cursor=%08X curval=%08X live=%u tomb=%u scanned=%u", qbase, qstride, qcap, qmask, qcursor, qcurval, qlive, qtomb, qscanned);
                            if (qbase && qstride > 0 && qstride < 0x1000 && qcap > 0 && qcap < 100000) {
                                for (uint32_t qi = 0; qi < qcap && qi < 4096; qi++) {
                                    uint32_t qe = qbase + qi * qstride;
                                    if (!mem::IsCommitted(qe + 8)) break;
                                    uint32_t qkey = R32(qe + 8);
                                    if (qkey == 0xFFFFFFFF || (qkey & 0x80000000)) continue;
                                    uint32_t f0 = mem::IsCommitted(qe) ? R32(qe) : 0, f4 = mem::IsCommitted(qe + 4) ? R32(qe + 4) : 0;
                                    uint32_t fC = mem::IsCommitted(qe + 0x0C) ? R32(qe + 0x0C) : 0, f10 = mem::IsCommitted(qe + 0x10) ? R32(qe + 0x10) : 0;
                                    uint32_t f14 = mem::IsCommitted(qe + 0x14) ? R32(qe + 0x14) : 0, f2C = mem::IsCommitted(qe + 0x2C) ? R32(qe + 0x2C) : 0;
                                    uint32_t f40 = mem::IsCommitted(qe + 0x40) ? R32(qe + 0x40) : 0;
                                    LOGE("jobdump slot=%u id=%08X +00=%08X +04=%08X +0C=%08X +10=%08X +14=%08X +2C=%08X +40=%08X outcnt=%u modeflag=%u", qi, qkey, f0, f4, fC, f10, f14, f2C, f40, R32(0x4FCAB4), R32(0x4BB3A8));
                                    {
                                        uint32_t wbase = R32(0x4FCAB0);
                                        uint32_t wi = wbase + qi * 0x44;
                                        uint32_t w00 = mem::IsCommitted(wi) ? R32(wi) : 0, w10 = mem::IsCommitted(wi + 0x10) ? R32(wi + 0x10) : 0;
                                        uint32_t w14 = mem::IsCommitted(wi + 0x14) ? R32(wi + 0x14) : 0, w2C = mem::IsCommitted(wi + 0x2C) ? R32(wi + 0x2C) : 0;
                                        uint32_t w40 = mem::IsCommitted(wi + 0x40) ? R32(wi + 0x40) : 0;
                                        LOGE("workitem slot=%u base=%08X wi=%08X +00=%08X +10=%08X +14=%08X +2C=%08X +40=%08X", qi, wbase, wi, w00, w10, w14, w2C, w40);
                                        {
                                            uint32_t cx = w14;
                                            uint32_t c00 = (cx && mem::IsCommitted(cx)) ? R32(cx) : 0, c04 = (cx && mem::IsCommitted(cx + 4)) ? R32(cx + 4) : 0;
                                            uint32_t c08 = (cx && mem::IsCommitted(cx + 8)) ? R32(cx + 8) : 0, c0C = (cx && mem::IsCommitted(cx + 0x0C)) ? R32(cx + 0x0C) : 0;
                                            uint32_t c10 = (cx && mem::IsCommitted(cx + 0x10)) ? R32(cx + 0x10) : 0, c78 = (cx && mem::IsCommitted(cx + 0x78)) ? R32(cx + 0x78) : 0;
                                            uint32_t c3C = (cx && mem::IsCommitted(cx + 0x3C)) ? R32(cx + 0x3C) : 0, c84 = (cx && mem::IsCommitted(cx + 0x84)) ? R32(cx + 0x84) : 0;
                                            uint32_t c40 = (cx && mem::IsCommitted(cx + 0x40)) ? R32(cx + 0x40) : 0;
                                            uint32_t c88 = (cx && mem::IsCommitted(cx + 0x88)) ? R32(cx + 0x88) : 0;
                                            uint32_t cb1 = (cx && mem::IsCommitted(cx)) ? (R32(cx) & 0xFF) : 0;
                                            // [ctx+1] is the second byte of the first dword:
                                            uint32_t cb = (cx && mem::IsCommitted(cx)) ? ((R32(cx) >> 8) & 0xFF) : 0;
                                            (void)cb1;
                                            {
                                                uint32_t ca_cnt = mem::IsCommitted(0x4BB4A4) ? R32(0x4BB4A4) : 0;
                                                uint32_t ca_base = mem::IsCommitted(0x4BB4A8) ? R32(0x4BB4A8) : 0;
                                                uint32_t ca0 = (ca_base && mem::IsCommitted(ca_base)) ? R32(ca_base) : 0, ca1 = (ca_base && mem::IsCommitted(ca_base + 4)) ? R32(ca_base + 4) : 0;
                                                uint32_t ca2 = (ca_base && mem::IsCommitted(ca_base + 8)) ? R32(ca_base + 8) : 0, ca3 = (ca_base && mem::IsCommitted(ca_base + 0x0C)) ? R32(ca_base + 0x0C) : 0;
                                                uint32_t found = 0;
                                                for (uint32_t ii = 0; ii < ca_cnt && ii < 256; ii++) {
                                                    uint32_t e = (ca_base && mem::IsCommitted(ca_base + ii * 4)) ? R32(ca_base + ii * 4) : 0;
                                                    if (e == 0x00895BA8) { found = 1; break; }
                                                }
                                                {
                                                uint32_t gctx = 0x004BB458;
                                                uint32_t g00 = mem::IsCommitted(gctx) ? R32(gctx) : 0, g04 = mem::IsCommitted(gctx + 4) ? R32(gctx + 4) : 0;
                                                uint32_t g08 = mem::IsCommitted(gctx + 8) ? R32(gctx + 8) : 0, g0C = mem::IsCommitted(gctx + 0x0C) ? R32(gctx + 0x0C) : 0;
                                                uint32_t g10 = mem::IsCommitted(gctx + 0x10) ? R32(gctx + 0x10) : 0, g40 = mem::IsCommitted(gctx + 0x40) ? R32(gctx + 0x40) : 0;
                                                uint32_t vp = 0, vprep = 0, vexec = 0, vfin = 0;
                                                if (g0C && mem::IsCommitted(g0C)) { vp = g0C; vprep = mem::IsCommitted(g0C + 4) ? R32(g0C + 4) : 0; vexec = mem::IsCommitted(g0C + 8) ? R32(g0C + 8) : 0; vfin = mem::IsCommitted(g0C + 0x10) ? R32(g0C + 0x10) : 0; }
                                                LOGE("vtable gctx=%08X +00=%08X +04=%08X +08=%08X +0C=%08X +10=%08X +40=%08X vtab=%08X prep=%08X exec=%08X fin=%08X", gctx, g00, g04, g08, g0C, g10, g40, vp, vprep, vexec, vfin);
                                            }
                                            LOGE("checkarray cnt=%u base=%08X e0=%08X e1=%08X e2=%08X e3=%08X ours_in_array=%u", ca_cnt, ca_base, ca0, ca1, ca2, ca3, found);
                                            }
                                            LOGE("ctxdump ctx=%08X +00=%08X +04=%08X +08=%08X +0C=%08X +10=%08X +78=%08X +3C=%08X +84=%08X +88=%08X +40=%08X byte1=%02X", cx, c00, c04, c08, c0C, c10, c78, c3C, c84, c88, c40, cb);
                                            {
                                                uint32_t o = c10;
                                                uint32_t o00 = (o && mem::IsCommitted(o)) ? R32(o) : 0, o04 = (o && mem::IsCommitted(o + 4)) ? R32(o + 4) : 0;
                                                uint32_t o08 = (o && mem::IsCommitted(o + 8)) ? R32(o + 8) : 0, o0C = (o && mem::IsCommitted(o + 0x0C)) ? R32(o + 0x0C) : 0;
                                                uint32_t o10 = (o && mem::IsCommitted(o + 0x10)) ? R32(o + 0x10) : 0, o14 = (o && mem::IsCommitted(o + 0x14)) ? R32(o + 0x14) : 0;
                                                uint32_t o18 = (o && mem::IsCommitted(o + 0x18)) ? R32(o + 0x18) : 0, o1C = (o && mem::IsCommitted(o + 0x1C)) ? R32(o + 0x1C) : 0;
                                                uint32_t o20 = (o && mem::IsCommitted(o + 0x20)) ? R32(o + 0x20) : 0, o24 = (o && mem::IsCommitted(o + 0x24)) ? R32(o + 0x24) : 0;
                                                LOGE("ctx10dump owner=%08X +00=%08X +04=%08X +08=%08X +0C=%08X +10=%08X +14=%08X +18=%08X +1C=%08X +20=%08X +24=%08X", o, o00, o04, o08, o0C, o10, o14, o18, o1C, o20, o24);
                                                {
                                                    uint32_t cg = o18;
                                                    uint32_t g00 = (cg && mem::IsCommitted(cg)) ? R32(cg) : 0, g04 = (cg && mem::IsCommitted(cg + 4)) ? R32(cg + 4) : 0;
                                                    uint32_t g08 = (cg && mem::IsCommitted(cg + 8)) ? R32(cg + 8) : 0, g0C = (cg && mem::IsCommitted(cg + 0x0C)) ? R32(cg + 0x0C) : 0;
                                                    uint32_t g10 = (cg && mem::IsCommitted(cg + 0x10)) ? R32(cg + 0x10) : 0, g14 = (cg && mem::IsCommitted(cg + 0x14)) ? R32(cg + 0x14) : 0;
                                                    uint32_t g18 = (cg && mem::IsCommitted(cg + 0x18)) ? R32(cg + 0x18) : 0, g1C = (cg && mem::IsCommitted(cg + 0x1C)) ? R32(cg + 0x1C) : 0;
                                                    uint32_t g20 = (cg && mem::IsCommitted(cg + 0x20)) ? R32(cg + 0x20) : 0, g24 = (cg && mem::IsCommitted(cg + 0x24)) ? R32(cg + 0x24) : 0;
                                                    LOGE("contigdump cg=%08X +00=%08X +04=%08X +08=%08X +0C=%08X +10=%08X +14=%08X +18=%08X +1C=%08X +20=%08X +24=%08X", cg, g00, g04, g08, g0C, g10, g14, g18, g1C, g20, g24);
                                                }
                                            }
                                        }
                                    }
                                    break;
                                }
                            }
                        }
                    }
                }
                break;
            }
        }
    }
    bool spin_mutex = false;
    for (auto& o : objs) if (o && o->guest == 0xB0000C00) { spin_mutex = true; break; }
    if ((n <= 200 || n % 1000 == 0) && !spin_mutex) {
        std::string desc;
        for (auto& o : objs) {
            if (!o) { desc += " null"; continue; }
            char buf[160];
            std::snprintf(buf, sizeof(buf), " [t=%d g=%08X s=%d %s]", (int)o->type, o->guest, (int)o->signal, o->name.c_str());
            desc += buf;
        }
        LOGE("kernel: Wait #%llu all=%d timeout=%lld objs=%zu%s", (unsigned long long)n, (int)wait_all, (long long)timeout, objs.size(), desc.c_str());
    }
    uint32_t r = WaitFor(objs, wait_all, timeout, alertable);
    {
        for (auto& o : objs) {
            if (o && o->guest == 0xB0000C00) {
                static int _wsr_log_n = 0;
                if (_wsr_log_n < 3) {
                    _wsr_log_n++;
                    LOGE("wait-spin result r=%08X timeout_arg=%lld alertable=%d", r, (long long)timeout, (int)alertable);
                }
                break;
            }
        }
    }
    SuspendPoint();
    return r;
}

int32_t SetEvent(Object& o) {
    std::lock_guard<std::mutex> lock(g_dispatch);
    int32_t old = o.signal;
    SetSignal(o, 1);
    g_cv.notify_all();
    return old;
}

int32_t ResetEvent(Object& o) {
    std::lock_guard<std::mutex> lock(g_dispatch);
    int32_t old = o.signal;
    SetSignal(o, 0);
    return old;
}

int32_t PulseEvent(Object& o) {
    // waiters already blocked cannot be told apart here, so a pulse behaves like set for one pass
    std::lock_guard<std::mutex> lock(g_dispatch);
    int32_t old = o.signal;
    SetSignal(o, 1);
    g_cv.notify_all();
    return old;
}

int32_t ReleaseSemaphore(Object& o, int32_t count, uint32_t& status) {
    std::lock_guard<std::mutex> lock(g_dispatch);
    int32_t old = o.signal;
    if (o.limit && old + count > o.limit) {
        status = kSemaphoreLimitExceeded;
        return old;
    }
    SetSignal(o, old + count);
    status = kSuccess;
    g_cv.notify_all();
    return old;
}

int32_t ReleaseMutant(Object& o, uint32_t& status) {
    std::lock_guard<std::mutex> lock(g_dispatch);
    uint32_t me = Me();
    if (o.owner != me) {
        status = kMutantNotOwned;
        return o.signal;
    }
    int32_t old = o.signal;
    if (--o.recursion == 0) {
        o.owner = 0;
        SetSignal(o, 1);
        g_cv.notify_all();
    }
    status = kSuccess;
    return old;
}

// timers and DPCs

namespace {

struct TimerEntry {
    int64_t deadline;
    uint64_t seq;
    ObjectRef timer;
    int32_t period_ms;
    uint32_t dpc;
    std::weak_ptr<Thread> apc_thread;
    uint32_t apc_routine, apc_context;
    bool operator>(const TimerEntry& o) const { return deadline > o.deadline; }
};

std::mutex g_timer_lock;
std::condition_variable g_timer_cv;
std::priority_queue<TimerEntry, std::vector<TimerEntry>, std::greater<TimerEntry>> g_timers;
std::unordered_map<Object*, uint64_t> g_timer_seq;  // latest arm per timer, older entries are stale
uint64_t g_seq = 1;
bool g_timer_thread = false;

std::mutex g_dpc_lock;
std::condition_variable g_dpc_cv;
std::deque<std::array<uint32_t, 3>> g_dpcs;
bool g_dpc_thread = false;

}  // namespace

void RunDpcs(X86Context& ctx) {
    for (;;) {
        std::array<uint32_t, 3> d;
        {
            std::unique_lock<std::mutex> lock(g_dpc_lock);
            g_dpc_cv.wait(lock, [] { return !g_dpcs.empty(); });
            d = g_dpcs.front();
            g_dpcs.pop_front();
        }
        uint32_t dpc = d[0];
        G<uint8_t>(dpc + 2) = 0;  // Inserted
        uint32_t routine = R32(dpc + 0x0C), context = R32(dpc + 0x10);  // KDPC.DeferredRoutine and DeferredContext
        if (routine) CallGuest(ctx, routine, {dpc, context, d[1], d[2]});
    }
}

void QueueDpc(uint32_t dpc, uint32_t arg1, uint32_t arg2) {
    std::lock_guard<std::mutex> lock(g_dpc_lock);
    W32(dpc + 0x14, arg1);  // KDPC.SystemArgument1 and 2
    W32(dpc + 0x18, arg2);
    g_dpcs.push_back({dpc, arg1, arg2});
    g_dpc_cv.notify_one();
    if (!g_dpc_thread) {
        g_dpc_thread = true;
        StartHostThread("dpc", [](X86Context& ctx) { RunDpcs(ctx); });
    }
}

static void TimerLoop() {
    using namespace std::chrono;
    std::unique_lock<std::mutex> lock(g_timer_lock);
    for (;;) {
        if (g_timers.empty()) {
            g_timer_cv.wait(lock);
            continue;
        }
        int64_t now = duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
        TimerEntry e = g_timers.top();
        if (e.deadline > now) {
            g_timer_cv.wait_for(lock, nanoseconds(e.deadline - now));
            continue;
        }
        g_timers.pop();
        auto it = g_timer_seq.find(e.timer.get());
        if (it == g_timer_seq.end() || it->second != e.seq) continue;
        {
            std::lock_guard<std::mutex> dl(g_dispatch);
            SetSignal(*e.timer, 1);
            g_cv.notify_all();
        }
        if (e.dpc) QueueDpc(e.dpc, uint32_t(Now100ns()), uint32_t(Now100ns() >> 32));
        if (auto t = e.apc_thread.lock(); t && e.apc_routine)
            QueueApc(*t, e.apc_routine, e.apc_context, uint32_t(Now100ns()), uint32_t(Now100ns() >> 32));
        if (e.period_ms > 0) {
            e.deadline += int64_t(e.period_ms) * 1000000;
            g_timers.push(e);
        } else {
            g_timer_seq.erase(e.timer.get());
        }
    }
}

void SetTimer(ObjectRef timer, int64_t due, int32_t period_ms, uint32_t dpc, std::shared_ptr<Thread> apc_thread,
              uint32_t apc_routine, uint32_t apc_context) {
    std::lock_guard<std::mutex> lock(g_timer_lock);
    if (!g_timer_thread) {
        g_timer_thread = true;
        std::thread(TimerLoop).detach();
    }
    {
        std::lock_guard<std::mutex> dl(g_dispatch);
        SetSignal(*timer, 0);
    }
    uint64_t seq = g_seq++;
    g_timer_seq[timer.get()] = seq;
    g_timers.push({ToDeadline(due), seq, timer, period_ms, dpc, apc_thread, apc_routine, apc_context});
    g_timer_cv.notify_all();
}

bool CancelTimer(Object& timer) {
    std::lock_guard<std::mutex> lock(g_timer_lock);
    return g_timer_seq.erase(&timer) != 0;
}

}  // namespace kernel
