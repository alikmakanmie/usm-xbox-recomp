// Direct3D 8 (XDK 5849) entry points the title calls, implemented on the host renderer.
// Resource creation, locking and the XG helpers stay recompiled: they only manage memory.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "app/app.h"
#include "common/menu.h"
#include "common/options.h"
#include "core/diag.h"
#include "d3d/gpu_frame.h"
#include "gpu/backend.h"
#include "gpu/texture.h"
#include "gpu/vertex.h"
#include "gpu/skinning.h"
#include "gpu/nv2a_methods.h"
#include "gpu/nv2a_program.h"
#include "gpu/hud_projection.h"
#include "gpu/ui_layering.h"
#include "xdk/d3d8.h"
#include "xdk/hle.h"
#include "xdk/layout.h"
#include "host.h"
#include "perf_profile.h"

#ifdef __ANDROID__
#include <android/log.h>
#endif

uint32_t g_last_d3d_caller_pc = 0;

static inline uint64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

using namespace kernel;

// configs written before the SDK knew the name
#ifndef SYM_D3DDevice_BeginPush
#define SYM_D3DDevice_BeginPush FFFFFE00
#define HAS_D3DDevice_BeginPush 0
#endif
#ifndef SYM_D3DDevice_EndPush
#define SYM_D3DDevice_EndPush FFFFFE04
#define HAS_D3DDevice_EndPush 0
#endif

static constexpr uint32_t kBuildTag = 0;
#ifndef SYM_D3DDevice_SetPalette
#define SYM_D3DDevice_SetPalette FFFFFE02
#define HAS_D3DDevice_SetPalette 0
#endif

namespace d3d {

namespace {

// A/B switch: 0 draws on the title's thread, as before
#ifndef XBE_RENDER_THREAD
#define XBE_RENDER_THREAD 1
#endif
constexpr bool kRenderThread = XBE_RENDER_THREAD;

// D3D globals of this build
constexpr uint32_t kDevice = SYM(D3D_Device);        // the static CDevice, g_pDevice points at it
static std::atomic<uint64_t> g_cnt_isbusy{}, g_cnt_isfence{}, g_cnt_blockfence{}, g_cnt_blocktime{}, g_cnt_blockres{};
static std::atomic<uint64_t> g_cnt_swap{};
static std::atomic<uint64_t> g_cnt_draw{}, g_cnt_drawidx{}, g_cnt_drawup{}, g_cnt_clear{};
// Step 2: additional counters
std::atomic<uint64_t> g_cnt_drawvtx{0};
static std::atomic<uint64_t> g_cnt_push{}, g_cnt_pushdraw{}, g_cnt_begin{}, g_cnt_end{};
static std::atomic<uint64_t> g_cnt_copy{}, g_cnt_settex{}, g_cnt_setrt{}, g_cnt_setvp{}, g_cnt_setvs{}, g_cnt_selvs{}, g_cnt_stream{}, g_cnt_indices{};
constexpr uint32_t kDevicePtr = SYM(D3D_pDevice);
constexpr uint32_t kIndexData = SYM(D3D_IndexData);  // index data base the inline draws read
constexpr uint32_t kDirtyFlags = SYM(D3D_DirtyFlags);
constexpr uint32_t kTextureState = SYM(D3D_DeferredTextureState);  // [4][32]
constexpr uint32_t kRenderState = SYM(D3D_RenderState);            // [166]
constexpr uint32_t kStreams = SYM(D3D_Streams);                    // [16] stride, offset, buffer
constexpr uint32_t kSimpleEncode = SYM(D3D_SimpleRenderStateEncode);

// CDevice fields mirrored so the recompiled getters and resource code see what the XDK would
constexpr uint32_t kDevPush = XDK_CDevice_Push;
constexpr uint32_t kDevVertexShader = XDK_CDevice_VertexShader;  // USM fix: guest D3D helpers deref Device+0x794 w/o null check
constexpr uint32_t kDevThreshold = XDK_CDevice_PushThreshold;
constexpr uint32_t kDevBaseVertex = XDK_CDevice_BaseVertex;
constexpr uint32_t kDevIndexBuffer = XDK_CDevice_IndexBuffer;
constexpr uint32_t kDevTextures = XDK_CDevice_Textures;
constexpr uint32_t kDevRenderTarget = XDK_CDevice_RenderTarget;
constexpr uint32_t kDevDepth = XDK_CDevice_Depth;
constexpr uint32_t kDevSwapCount = XDK_CDevice_SwapCount;
constexpr uint32_t kDevBackBuffer = XDK_CDevice_BackBuffer;
constexpr uint32_t kDevFrontBuffer = XDK_CDevice_FrontBuffer;
constexpr uint32_t kDevZScale = XDK_CDevice_ZScale;
constexpr uint32_t kDevSuperX = XDK_CDevice_SuperSampleX;
constexpr uint32_t kDevSuperY = XDK_CDevice_SuperSampleY;
constexpr uint32_t kDevTransforms = XDK_CDevice_Transforms;
constexpr uint32_t kDevPalettes = XDK_CDevice_Palettes;
constexpr uint32_t kStageStates = XDK_TextureState_Stage;
constexpr uint32_t kStreamSize = XDK_Stream_Size;

// D3DResource, D3DPixelContainer and D3DSurface fields
constexpr uint32_t kResCommon = 0;  // reference counts and type
constexpr uint32_t kResData = 4;
constexpr uint32_t kResLock = 8;
constexpr uint32_t kContainerFormat = 12;
constexpr uint32_t kContainerSize = 16;
constexpr uint32_t kSurfaceParent = 0x14;
constexpr uint32_t kSurfaceBytes = 24;
constexpr uint32_t kHeaderBytes = 20;  // a header without the surface parent

// Common: the device's references in bits 19 to 22, the type in bits 16 to 18
constexpr uint32_t kInternalRefs = 0x780000;
constexpr uint32_t kTitleRefs = 0xFFFF;  // the title's references
constexpr uint32_t kInternalRef = 0x80000;
constexpr uint32_t kTypeMask = 0x70000;
constexpr uint32_t kTypeTexture = 0x40000;
constexpr uint32_t kTypeSurface = 0x50000;

constexpr uint32_t kVsConstants = 192;  // hardware vertex constant registers
constexpr uint32_t kPsConstants = 16;

gpu::State g_state;
gpu::Nv2aProgram g_pb_program;
std::unique_ptr<gpu::Backend> g_backend;
std::recursive_mutex g_lock;

std::unordered_map<uint32_t, std::shared_ptr<gpu::VertexShader>> g_vs;
std::unordered_map<uint32_t, std::shared_ptr<gpu::PixelShader>> g_ps;
std::array<uint32_t, 3> g_buffers{};  // front, back surfaces
uint32_t g_buffer_count = 2;
uint32_t g_depth = 0;
uint32_t g_scratch_push = 0;
uint32_t g_scratch_size = 0;
uint32_t g_walk = 0;  // first scratch command not read yet
uint32_t g_frame_draws_3d = 0;
uint32_t g_frame_draws_quad = 0;
uint32_t g_frame_last_3d_rt = 0;
uint32_t g_frame_last_quad_rt = 0;
// Cara A state-driven (1 Nov 2026): Present writes trigger file when title ready.
// Title ready when timer obj 0x89B9F0: w[0x12A]==4 and f[0x124] in [2.5,4.0], or [0x54FA80]==3
static std::chrono::steady_clock::time_point g_menu_t0;
static bool g_menu_t0set = false;
extern "C" double MenuElapsed() {
    if (!g_menu_t0set) return -1.0;
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - g_menu_t0).count();
}
static inline bool InMenuWin() { double e = MenuElapsed(); return e >= 55.0 && e <= 90.0; }

uint32_t Dev(uint32_t off) { return R32(kDevice + off); }
void SetDev(uint32_t off, uint32_t v) { W32(kDevice + off, v); }

// The device's own references: a count in bits 19 to 22 of the resource's first dword. A surface's first one
// also holds its parent. The library's functions do it when the image has them, inlined ones are done here.
void AddRef(X86Context& ctx, uint32_t res) {
    if (!res) return;
#if HAS_D3D_InternalAddRef
    GUEST_CALL(D3D_InternalAddRef, ctx, {res});
#else
    (void)ctx;
    uint32_t common = R32(res + kResCommon);
    bool surface = (common & kTypeMask) == kTypeSurface;
    if (!(common & kInternalRefs) && surface) {
        if (uint32_t parent = R32(res + kSurfaceParent)) W32(parent, R32(parent) + kInternalRef);
    }
    W32(res, R32(res) + kInternalRef);
#endif
}
void Release(X86Context& ctx, uint32_t res) {
    if (!res) return;
#if HAS_D3D_InternalRelease
    GUEST_CALL(D3D_InternalRelease, ctx, {res});
#else
    (void)ctx;
    // the library frees a resource nothing holds any more; without its function the memory stays
    auto drop = [](uint32_t r) {
        W32(r, R32(r) - kInternalRef);
        bool unheld = !(R32(r) & (kInternalRefs | kTitleRefs));
        if (unheld) LOG_FIRST(8, "d3d: resource %08X is not freed, the image has no D3D_InternalRelease", r);
    };
    uint32_t common = R32(res + kResCommon);
    bool surface = (common & kTypeMask) == kTypeSurface;
    if ((common & kInternalRefs) == kInternalRef && surface) {
        if (uint32_t parent = R32(res + kSurfaceParent)) drop(parent);
    }
    drop(res);
#endif
}

void Walk(uint32_t end);

// Hardware commands a caller still pushes go to a scratch buffer, rewound at every request once Walk has read it
uint32_t ScratchPush(uint32_t bytes = 0) {
    Walk(Dev(kDevPush));
    uint32_t need = std::max<uint32_t>(0x10000, (bytes + 0x1FFF) & ~0xFFFu);
    if (need > g_scratch_size) {
        if (g_scratch_push) mem::FreeContiguous(g_scratch_push);
        g_scratch_push = mem::AllocContiguous(need, 0, 0xFFFFFFFF, 0x1000);
        g_scratch_size = need;
    }
    SetDev(kDevPush, g_scratch_push);
    SetDev(kDevThreshold, g_scratch_push + g_scratch_size - 0x1000);
    g_walk = g_scratch_push;
    return g_scratch_push;
}

gpu::Surface SurfaceOf(uint32_t header) {
    gpu::Surface s;
    s.header = header;
    if (header) {
        s.data = R32(header + kResData);
        s.format = R32(header + kContainerFormat);
        s.size = R32(header + kContainerSize);
    }
    return s;
}

uint32_t NewSurface(uint32_t w, uint32_t h, uint32_t fmt, uint32_t bpp) {
    uint32_t pitch = (w * bpp + 63) & ~63u;
    uint32_t data = mem::AllocContiguous(pitch * h, 0, 0xFFFFFFFF, 0x1000);
    uint32_t hdr = mem::AllocSystem(kSurfaceBytes);
    W32(hdr + kResCommon, 0x000D0001);  // surface, one reference, one internal reference held by the device
    W32(hdr + kResData, mem::PhysicalFromVirtual(data));
    W32(hdr + kResLock, 0);
    W32(hdr + kContainerFormat, 0x00010021 | (fmt << 8));  // dma A, 2D, one level
    W32(hdr + kContainerSize, (w - 1) | (h - 1) << 12 | (pitch / 64 - 1) << 24);
    W32(hdr + kSurfaceParent, 0);
    return hdr;
}

void SyncDeferred() {
    // deferred states live in the title's memory, the inline SetRenderState and SetTextureStageState write them
    for (uint32_t i = gpu::kRsDeferredFirst; i < gpu::kRsComplexFirst; i++) g_state.rs[i] = R32(kRenderState + i * 4);
    for (int s = 0; s < 4; s++) {
        uint32_t stage = kTextureState + s * kStageStates * 4;
        for (uint32_t i = 0; i < gpu::kTssBumpEnvMat00; i++) g_state.tss[s][i] = R32(stage + i * 4);
    }
    // R36: Sync palettes from CDevice (written by inlined sub_004057B0 at CDevice + 0xF98 + s*4)
    for (int s = 0; s < 4; s++) {
        g_state.palettes[s] = Dev(kDevPalettes + s * 4);
    }
}

float ZScale(const gpu::Surface& zs) {
    uint32_t f = zs.header ? (zs.format >> 8) & 0xFF : 0x2E;
    return f == 0x2C || f == 0x30 ? 65535.0f : 16777215.0f;
}

float g_view_scale = 1.0f;

// c-38 and c-37 hold the viewport scale and offset, as D3D_GetViewportOffsetAndScale computes them
constexpr uint32_t kViewportScale = 58;
constexpr uint32_t kViewportOffset = 59;

void UpdateViewportConstants() {
    auto& v = g_state.viewport;
    g_state.zscale = ZScale(g_state.zs);
    float hw = v.w * 0.5f;
    float hh = v.h * 0.5f;
    g_state.vsc[kViewportScale] = {hw * g_view_scale, -hh * g_view_scale, (v.max_z - v.min_z) * g_state.zscale, 0};
    float x = v.x + g_state.ss_offset_x + hw;
    float y = v.y + g_state.ss_offset_y + hh;
    g_state.vsc[kViewportOffset] = {x, y, v.min_z * g_state.zscale, 0};
}

void SetComplex(uint32_t rs, uint32_t v) {
    g_state.rs[rs] = v;
    W32(kRenderState + rs * 4, v);
}

// The library's default render and texture stage states; its pushes land in the scratch buffer
void ApplyDefaultStates(X86Context& ctx) {
#if HAS_D3D_InitDefaultState
    GUEST_CALL(D3D_InitDefaultState, ctx, {});
#else
    (void)ctx;
    LOG_FIRST(1, "d3d: the image has no D3D_InitDefaultState, default states were not applied");
#endif
}

}  // namespace

gpu::State& State() { return g_state; }
std::recursive_mutex& Lock() { return g_lock; }

// draws grow about the viewport's centre, depth stays
void ViewScale(float xy) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_view_scale = xy;
    UpdateViewportConstants();
}

}  // namespace d3d

using namespace d3d;

// device

namespace {
// D3DPRESENT_PARAMETERS fields
constexpr uint32_t kPpWidth = 0;
constexpr uint32_t kPpHeight = 4;
constexpr uint32_t kPpFormat = 8;
constexpr uint32_t kPpCount = 12;
constexpr uint32_t kPpAutoDepth = 0x20;
constexpr uint32_t kPpDepthFormat = 0x24;
constexpr uint32_t kPpFlags = 0x28;
constexpr uint32_t kPpInterval = 0x30;

struct PresentParams {
    uint32_t width;
    uint32_t height;
    uint32_t format;
    uint32_t count;
    uint32_t auto_depth;
    uint32_t depth_format;
    uint32_t interval;
};

PresentParams ReadPresentParams(uint32_t pp) {
    PresentParams p;
    p.width = R32(pp + kPpWidth);
    p.height = R32(pp + kPpHeight);
    p.format = R32(pp + kPpFormat);
    p.count = std::max<uint32_t>(R32(pp + kPpCount), 1);
    p.auto_depth = R32(pp + kPpAutoDepth);
    p.depth_format = R32(pp + kPpDepthFormat);
    p.interval = R32(pp + kPpInterval);
    if (!p.width) p.width = 640;
    if (!p.height) p.height = 480;
    return p;
}

void CreateBuffers(const PresentParams& p) {
    uint32_t color_fmt = gpu::LinearColorFormat(p.format);
    g_buffer_count = std::min<uint32_t>(p.count + 1, 3);
    for (uint32_t i = 0; i < g_buffer_count; i++) g_buffers[i] = NewSurface(p.width, p.height, color_fmt, 4);
    g_depth = 0;
    if (p.auto_depth) {
        uint32_t zf = gpu::LinearDepthFormat(p.depth_format);
        g_depth = NewSurface(p.width, p.height, zf, zf == 0x30 || zf == 0x31 ? 2 : 4);  // 0x30 LIN_D16, 0x31 LIN_F16
    }
}

void EnsureBackend(uint32_t w, uint32_t h) {
    if (g_backend) return;
    g_backend = gpu::CreateBackend();
    if (!g_backend->Init(w, h)) LOGE("d3d: renderer init failed");
    if (kRenderThread) g_backend = gpu::CreateThreadedBackend(std::move(g_backend));
}

// the device fields the recompiled getters read: targets, super sampling and depth scale
void ApplyDeviceTargets() {
    SetDev(kDevRenderTarget, g_buffers[1]);
    SetDev(kDevDepth, g_depth);
    SetDev(kDevBackBuffer, g_buffers[1]);
    SetDev(kDevFrontBuffer, g_buffers[1]);
    float one = 1.0f;
    uint32_t depth_format = g_depth ? R32(g_depth + kContainerFormat) >> 8 & 0xFF : 0;
    float zs = depth_format == 0x30 ? 65535.0f : 16777215.0f;
    std::memcpy(HostPtr(kDevice + kDevSuperX), &one, 4);
    std::memcpy(HostPtr(kDevice + kDevSuperY), &one, 4);
    std::memcpy(HostPtr(kDevice + kDevZScale), &zs, 4);
}
}  // namespace

HLE_STDCALL(Direct3D_CreateDevice, 6) {
    XDK_REQUIRE("d3d", XDK_DATA(D3D_Device), XDK_DATA(D3D_pDevice), XDK_DATA(D3D_DirtyFlags),
                XDK_DATA(D3D_DeferredTextureState), XDK_DATA(D3D_RenderState), XDK_DATA(D3D_Streams),
                XDK_DATA(D3D_SimpleRenderStateEncode));
    XDK_REQUIRE("d3d", XDK_KEY(CDevice_Push), XDK_KEY(CDevice_PushThreshold), XDK_KEY(CDevice_BaseVertex),
                XDK_KEY(CDevice_VertexShader),
                XDK_KEY(CDevice_IndexBuffer), XDK_KEY(CDevice_ZScale), XDK_KEY(CDevice_SuperSampleX),
                XDK_KEY(CDevice_SuperSampleY), XDK_KEY(CDevice_Transforms), XDK_KEY(CDevice_Textures),
                XDK_KEY(CDevice_RenderTarget), XDK_KEY(CDevice_Depth), XDK_KEY(CDevice_BackBuffer),
                XDK_KEY(CDevice_FrontBuffer), XDK_KEY(CDevice_SwapCount), XDK_KEY(CDevice_Size),
                XDK_KEY(DirtyFlags_Texture), XDK_KEY(TextureState_Stage), XDK_KEY(Stream_Size),
                XDK_KEY(Stream_Stride), XDK_KEY(Stream_Buffer));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t pp = a[4];  // D3DPRESENT_PARAMETERS
    PresentParams p = ReadPresentParams(pp);
    LOGI("d3d: CreateDevice %ux%u format %X buffers %u depth %u format %X interval %X flags %X", p.width, p.height,
         p.format, p.count, p.auto_depth, p.depth_format, p.interval, R32(pp + kPpFlags));
    std::memset(HostPtr(kDevice), 0, XDK_CDevice_Size);
    W32(kDevicePtr, kDevice);
    // USM fix 26 Okt 2026: guest D3D helpers (sub_00407370, SetVertexShader 0x407490)
    // dereference Device+0x794 (current vertex shader) without a null check.
    // Real hardware device init stores the FVF shader object there; HLE
    // CreateDevice only memsets Device to 0, so the first touch faulted at
    // guest VA 4 (host 0x100000004, SIGSEGV). A zeroed dummy object makes
    // those helpers read flag byte 0 and return / take the FVF path.
    {
        uint32_t dummy_vs = mem::AllocSystem(32, 16);
        if (dummy_vs) SetDev(kDevVertexShader, dummy_vs);
    }
    // USM dummy miniport 27 Okt 2026: Device+0x1C28 is the miniport pointer
    // (layout.toml line 29 comment). No XBE code and no HLE CreateDevice ever
    // sets it; guest D3D (sub_0040D2A7 via sub_0040CFFF/sub_004058D0) reads
    // [miniport+0x3214] without a null check and crashed at guest VA 0x3214.
    // The object is used as a base up to offset ~0x400980, so allocate
    // 0x402000 bytes. Flag logic in sub_0040D2A7 (traced): it returns only
    // when [0x3214] and [0x2400] have bit 0x10 set AND [0x3220] does NOT;
    // all three set -> wait loop forever, all zero -> wait loop forever.
    // So set 0x3214 and 0x2400 to 0x10, leave 0x3220 at 0: first call exits
    // immediately with output 0.
    {
        uint32_t dummy_mp = mem::AllocSystem(0x402000, 16);
        if (dummy_mp) {
            W32(kDevice + 0x1C28, dummy_mp);
            W32(dummy_mp + 0x3214, 0x10);  // byte 0x10, rest zero (dummy was zeroed)
            W32(dummy_mp + 0x2400, 0x10);
        }
    }
    ScratchPush();

    CreateBuffers(p);
    EnsureBackend(p.width, p.height);
    g_state = gpu::State{};
    for (size_t idx : {256, 2, 3}) {
        std::memset(g_state.transforms[idx].data(), 0, 64);
        g_state.transforms[idx][0] = 1.0f;
        g_state.transforms[idx][5] = 1.0f;
        g_state.transforms[idx][10] = 1.0f;
        g_state.transforms[idx][15] = 1.0f;
    }
    for (size_t i = 0; i < 3; ++i) g_state.api_transforms[i] = g_state.transforms[i == 0 ? 256 : i + 1];
    g_state.viewport = {0, 0, p.width, p.height, 0.0f, 1.0f};
    ApplyDeviceTargets();
    g_state.rt = SurfaceOf(g_buffers[1]);
    g_state.zs = SurfaceOf(g_depth);
    UpdateViewportConstants();
    ApplyDefaultStates(ctx);
    if (a[5]) W32(a[5], kDevice);
    return 0;
}

HLE_STDCALL(D3DDevice_Release, 0) { return 1; }

// synchronisation, the renderer never runs behind

namespace {
// perf diagnostic: who blocks on which surface, once each
void LogBlockOnce(X86Context& ctx, uint32_t data) {
    static std::unordered_set<uint32_t> seen;
    if (!diag::Perf() || !seen.insert(data).second) return;
    uint32_t code[4] = {};
    uint32_t n = 0;
    for (uint32_t i = 0; i < 32 && n < 4; i++) {
        uint32_t v = R32(ctx.esp + i * 4);
        if (v >= X86CodeBase && v < X86CodeEnd) code[n++] = v;
    }
    LOGI("d3d: BlockOnResource on surface %08X, stack %08X %08X %08X %08X", data, code[0], code[1], code[2], code[3]);
}
}  // namespace


HLE_STDCALL(D3D_BlockOnResource, 1) { g_cnt_blockres++;
    uint32_t res = a[0];
    if (res && g_backend) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        uint32_t type = R32(res + kResCommon) & kTypeMask;
        if (type == kTypeTexture || type == kTypeSurface) {
            uint32_t data = mem::VirtualFromPhysical(R32(res + kResData));
            LogBlockOnce(ctx, data);
            g_backend->Sync(data, 0);
        } else {
            g_backend->WaitResource(res);
        }
    }
    gpu::MarkDirty(res);
    return 0;
}
// lock(resource, face, level, locked, rect, flags): D3DLOCK_NOOVERWRITE skips the block above, yet a
// title may read what the GPU drew
HLE_WRAP(Lock2DSurface, 6) {
    uint32_t res = a[0];
    if ((a[5] & 0x20) && res && g_backend) {  // D3DLOCK_NOOVERWRITE
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        g_backend->SyncLate(mem::VirtualFromPhysical(R32(res + kResData)));
    }
}
HLE_STDCALL(D3DResource_BlockUntilNotBusy, 1) {
    if (a[0] && g_backend) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        g_backend->WaitResource(a[0]);
    }
    gpu::MarkDirty(a[0]);
    return 0;
}
HLE_STDCALL(D3DResource_IsBusy, 1) { g_cnt_isbusy++;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t res = ctx.ecx ? ctx.ecx : a[0];
    uint32_t r = res && g_backend && g_backend->Busy(res) ? 1 : 0;
    return r;
}
HLE_STDCALL(D3D_BlockOnTime, 2) { g_cnt_blocktime++; return 0; }
HLE_STDCALL(D3DDevice_BlockOnFence, 1) { g_cnt_blockfence++;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_backend) g_backend->WaitFence(a[0]);
    return 0;
}
HLE_STDCALL(D3DDevice_InsertFence, 0) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return g_backend ? g_backend->Fence() : 0;
}
HLE_STDCALL(D3DDevice_IsFencePending, 1) { g_cnt_isfence++;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return g_backend && g_backend->FencePending(a[0]) ? 1 : 0;
}
HLE_STDCALL(D3D_SetFence, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return g_backend ? g_backend->Fence() : 0;
}
HLE_STDCALL(D3D_KickOffAndWaitForIdle, 0) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_backend) g_backend->Flush();
    return 0;
}
HLE_FASTCALL(CDevice_KickOff, 0) { return 0; }

HLE_STDCALL(D3DDevice_MakeSpace, 0) {
    LOG_FIRST(16, "d3d: MakeSpace from %08X, some caller still pushes hardware commands", R32(ctx.esp));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return ScratchPush();
}
HLE_STDCALL(D3D_MakeRequestedSpace, 2) {
    LOG_FIRST(16, "d3d: MakeRequestedSpace from %08X", R32(ctx.esp));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return ScratchPush();
}

HLE_STDCALL(D3DDevice_BlockUntilVerticalBlank, 0) {
    USM_PERF_SCOPE(Vblank);
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
    return 0;
}
HLE_STDCALL(D3DDevice_SetFlickerFilter, 1) { return 0; }
HLE_STDCALL(D3DDevice_SetSoftDisplayFilter, 1) { return 0; }
HLE_STDCALL(D3DDevice_EnableOverlay, 1) { return 0; }
// the front buffer, read back at the guest size, is kept for the next instance after a quick reboot, which may
// fade from it at its first frames
HLE_STDCALL(D3DDevice_PersistDisplay, 0) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t front = g_buffers[0];
    uint32_t size = R32(front + kContainerSize);
    uint32_t pitch = ((size >> 24 & 0xFF) + 1) * 64;
    uint32_t height = (size >> 12 & 0xFFF) + 1;
    uint32_t bytes = pitch * height;
    uint32_t data = mem::VirtualFromPhysical(R32(front + kResData));
    if (g_backend) g_backend->Sync(data, bytes);
    uint32_t common = R32(front + kResCommon);
    kernel::SavePersistedDisplay(common, R32(front + kContainerFormat), size, HostPtr(data), bytes);
    LOGI("d3d: PersistDisplay, %u bytes", bytes);
    return 0;
}
HLE_STDCALL(D3DDevice_FlushVertexCache, 0) { return 0; }

namespace {
constexpr uint32_t kGammaRampBytes = 3 * 256;  // D3DGAMMARAMP: red, green, blue
constexpr uint32_t kGammaRampWordBytes = 3 * 256 * 2;  // guest WORD ramp size
}  // namespace

HLE_STDCALL(D3DDevice_SetGammaRamp, 2) {
    const uint16_t* w = static_cast<const uint16_t*>(HostPtr(a[1]));
    uint8_t ramp[kGammaRampBytes];
    for (uint32_t i = 0; i < kGammaRampBytes; i++) ramp[i] = uint8_t(w[i] >> 8);
    if (g_backend) g_backend->SetGamma(ramp);
    return 0;
}

// targets and presentation

static uint32_t s_r15_rt_frame = 0;
static uint32_t s_r15_draw_count_on_rt = 0;
static uint32_t s_r15_current_rt = 0;
static uint32_t s_r15_current_zs = 0;

HLE_STDCALL(D3DDevice_SetRenderTarget, 2) {
    g_cnt_setrt++;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t rt = a[0];
    uint32_t zs = a[1];
    uint32_t caller = g_last_d3d_caller_pc;

    s_r15_current_rt = rt;
    s_r15_current_zs = zs;
    s_r15_draw_count_on_rt = 0;
    if (rt) AddRef(ctx, rt);
    uint32_t old_rt = Dev(kDevRenderTarget);
    uint32_t old_zs = Dev(kDevDepth);
    SetDev(kDevRenderTarget, rt);
    SetDev(kDevDepth, zs);
    if (zs) AddRef(ctx, zs);
    if (old_rt) Release(ctx, old_rt);
    if (old_zs) Release(ctx, old_zs);
    g_state.rt = SurfaceOf(rt);
    g_state.zs = SurfaceOf(zs);

    // SetRenderTarget resets the viewport to the whole target
    uint32_t w = 640, h = 480;
    if (g_state.rt.header) {
        gpu::SurfaceSize(g_state.rt, w, h);
    } else if (g_state.zs.header) {
        gpu::SurfaceSize(g_state.zs, w, h);
    }
    g_state.viewport = {0, 0, w, h, 0.0f, 1.0f};
    UpdateViewportConstants();

    #ifdef __ANDROID__
    static uint64_t s_last_diag_rt_log = 0;
    static uint32_t s_diag_rt_call_count = 0;
    s_diag_rt_call_count++;
    uint64_t now_diag_ms = NowMs();
    if (rt == 0 || (now_diag_ms - s_last_diag_rt_log >= 2000)) {
        s_last_diag_rt_log = now_diag_ms;
        uint32_t rw = 0, rh = 0, zw = 0, zh = 0;
        if (g_state.rt.header) gpu::SurfaceSize(g_state.rt, rw, rh);
        if (g_state.zs.header) gpu::SurfaceSize(g_state.zs, zw, zh);
        __android_log_print(ANDROID_LOG_INFO, "USM",
            "[VK-DIAG-RT] SetRT #%u caller=0x%08X rt=0x%08X(%ux%u,fmt=0x%02X) zs=0x%08X(%ux%u,fmt=0x%02X) depth_only=%d",
            s_diag_rt_call_count, caller, rt, rw, rh, g_state.rt.format, zs, zw, zh, g_state.zs.format, (int)(rt == 0));
    }
    #endif

    return 0;
}

HLE_STDCALL(D3DDevice_GetBackBuffer2, 1) {
    int32_t i = int32_t(a[0]);
    // -1 the front buffer, 0 and up the back buffers
    uint32_t back = std::min<uint32_t>(uint32_t(i) + 1, g_buffer_count - 1);
    uint32_t s = i < 0 ? g_buffers[0] : g_buffers[back];
    W32(s, R32(s) + 1);
    return s;
}

HLE_STDCALL(D3DDevice_GetRenderTarget2, 0) {
    uint32_t s = Dev(kDevRenderTarget);
    if (s) W32(s, R32(s) + 1);
    return s;
}

HLE_STDCALL(D3DDevice_GetDepthStencilSurface2, 0) {
    uint32_t s = Dev(kDevDepth);
    if (s) W32(s, R32(s) + 1);
    return s;
}

namespace {
std::atomic<uint32_t> g_presents{0};
uint64_t g_backend_presents = 0;

constexpr bool kGammaKnown = XDK_CDevice_GammaPending != xdk::kUnknown && XDK_CDevice_GammaRamps != xdk::kUnknown;

// the ramp an inlined SetGammaRamp left for the vertical blank that shows this swap
void ApplyPendingGamma() {
    if (!g_backend || !kGammaKnown) return;
    uint32_t i = Dev(kDevSwapCount) & 1;
    uint32_t pending = XDK_CDevice_GammaPending + i * 4;
    if (Dev(pending) != 1) return;
    SetDev(pending, 0);
    const uint16_t* w = static_cast<const uint16_t*>(HostPtr(kDevice + XDK_CDevice_GammaRamps + i * kGammaRampWordBytes));
    uint8_t ramp[kGammaRampBytes];
    for (uint32_t i = 0; i < kGammaRampBytes; i++) ramp[i] = uint8_t(w[i] >> 8);
    g_backend->SetGamma(ramp);
}

// like the XDK, the surfaces stay put and their memory rotates: titles keep back buffer pointers and copy its data
void RotateBuffers() {
    uint32_t last = g_buffers[g_buffer_count - 1];
    uint32_t data = R32(last + kResData);
    uint32_t lock = R32(last + kResLock);
    for (uint32_t i = g_buffer_count - 1; i > 0; i--) {
        W32(g_buffers[i] + kResData, R32(g_buffers[i - 1] + kResData));
        W32(g_buffers[i] + kResLock, R32(g_buffers[i - 1] + kResLock));
    }
    W32(g_buffers[0] + kResData, data);
    W32(g_buffers[0] + kResLock, lock);
}
}  // namespace


void USM_DrawSwapBeacon();
void USM_FlushPendingQuads(uint32_t pres_target = 0, const float* before_depth = nullptr);

HLE_STDCALL(D3DDevice_Swap, 1) { g_cnt_swap++;
    game::WaitWhileUnfocused();
    app::SplashFirstFrame();
    // handed over from the previous instance: the window opens on the second frame, the first picture with
    // anything drawn over it right after
    if (app::HandingOver() && g_presents >= 2) {
        {
            std::lock_guard<std::recursive_mutex> lock(g_lock);
            if (g_backend) g_backend->Flush();
        }
        app::FinishHandover();
    }
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_presents++;
    if (!g_menu_t0set) { g_menu_t0set = true; g_menu_t0 = std::chrono::steady_clock::now(); }
    {
        // HEARTBEAT D: every 5 seconds, independent of menu path (GATE 1/2)
        static auto _hb_last = std::chrono::steady_clock::now();
        auto _hb_now = std::chrono::steady_clock::now();
        auto _hb_elapsed = std::chrono::duration_cast<std::chrono::seconds>(_hb_now - _hb_last).count();
        if (_hb_elapsed >= 5) {
            _hb_last = _hb_now;
            const char* _menu = getenv("USM_IN_MENU");
            const char* _ic = getenv("INJECT_COUNT");
            LOGE("HEARTBEAT frame=%llu menu=%s inject=%s draw_up=%llu draw_vtx=%llu draw_idx=%llu",
                 (unsigned long long)g_presents.load(), _menu ? _menu : "0", _ic ? _ic : "0",
                 (unsigned long long)g_cnt_drawup.load(), (unsigned long long)g_cnt_drawvtx.load(),
                 (unsigned long long)g_cnt_drawidx.load());
        }
    }
    { /* file trigger disabled for crash isolation */ }
    // the kept display is shown until the title presents its own
    kernel::SetSavedDataAddress(0);
    ApplyPendingGamma();
    bool was_gameplay = (g_frame_draws_3d > 0 && g_frame_last_3d_rt != 0);
    bool was_quad = (g_frame_draws_quad > 0 && g_frame_last_quad_rt != 0);
    uint32_t pres_target = was_gameplay ? g_frame_last_3d_rt : g_buffers[1];
    USM_FlushPendingQuads(pres_target);
    was_quad = (g_frame_draws_quad > 0 && g_frame_last_quad_rt != 0);
    if (!was_gameplay && was_quad) pres_target = g_frame_last_quad_rt;
    if (g_backend) {
        g_backend->Present(SurfaceOf(pres_target));
        g_frame_draws_3d = 0;
        g_frame_draws_quad = 0;
        g_frame_last_3d_rt = 0;
        g_frame_last_quad_rt = 0;
        // the title records one frame while the GPU draws the one before it: a GPU bound frame rate then paces the
        // game like a frame rate cap, and the frame times the game measures match the frames shown
        // Linux native: skip GPU frame wait (RADV timeline sync can stall; frame pacing via PaceFrame below)
#ifndef __ANDROID__
        // no-op on Linux: avoid indefinite block if GPU timeline doesn't signal
#else
        if (g_backend_presents) gpu::WaitGpuFrame(g_backend_presents - 1);
#endif
        g_backend_presents++;
    } else {
        g_frame_draws_3d = 0;
        g_frame_draws_quad = 0;
        g_frame_last_3d_rt = 0;
        g_frame_last_quad_rt = 0;
    }
    app::PaceFrame();
    USM_PERF_FRAME(was_gameplay);
    RotateBuffers();
    if (was_gameplay && Dev(kDevRenderTarget)) {
        g_state.rt = SurfaceOf(Dev(kDevRenderTarget));
    } else {
        g_state.rt = SurfaceOf(g_buffers[1]);
    }
    uint32_t swp_w = g_state.rt.size ? ((g_state.rt.size & 0xFFF) + 1) : 640;
    uint32_t swp_h = g_state.rt.size ? (((g_state.rt.size >> 12) & 0xFFF) + 1) : 480;
    if (swp_w > 1920 || swp_h > 1080 || swp_w < 16 || swp_h < 16) { swp_w = 640; swp_h = 480; }
    g_state.viewport = {0, 0, swp_w, swp_h, 0.0f, 1.0f};
    g_state.scissor_count = 0;
    UpdateViewportConstants();
    uint32_t n = Dev(kDevSwapCount) + 1;
    SetDev(kDevSwapCount, n);
    return n;
}

HLE_STDCALL(D3DDevice_Clear, 6) {
    g_cnt_clear++;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    const uint8_t* rects = a[0] && a[1] ? static_cast<const uint8_t*>(HostPtr(a[1])) : nullptr;
    if (g_backend) g_backend->Clear(g_state, a[0], rects, a[2], a[3], ArgF(a, 4), a[5]);
    return 0;
}

HLE_STDCALL(D3DDevice_CopyRects, 5) {
    g_cnt_copy++;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_backend) g_backend->Copy(SurfaceOf(a[0]), SurfaceOf(a[3]), a[2], a[1], a[4]);
    return 0;
}

HLE_STDCALL(D3DDevice_SetViewport, 1) {
    g_cnt_setvp++;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t v = a[0];
    if (v == 0) {
        static uint64_t s_last_null_vp = 0;
        uint64_t now_ms = NowMs();
        if (const char* dump = std::getenv("USM_FRAME_DUMP"); dump && std::strcmp(dump, "1") == 0 && now_ms - s_last_null_vp >= 2000) {
            s_last_null_vp = now_ms;
            #ifdef __ANDROID__
            __android_log_print(ANDROID_LOG_INFO, "USM", "[VK-DIAG-RT] SetViewport(NULL) caller=0x%08X rt_hdr=0x%08X zs_hdr=0x%08X",
                g_last_d3d_caller_pc, g_state.rt.header, g_state.zs.header);
            #endif
        }
        uint32_t sz = g_state.rt.size ? g_state.rt.size : g_state.zs.size;
        uint32_t w = sz ? ((sz & 0xFFF) + 1) : 640;
        uint32_t h = sz ? (((sz >> 12) & 0xFFF) + 1) : 480;
        g_state.viewport = {0, 0, w, h, 0.0f, 1.0f};
        g_state.scissor_count = 0;
        UpdateViewportConstants();
        return 0;
    }
    uint32_t vx = R32(v), vy = R32(v + 4), vw = R32(v + 8), vh = R32(v + 12);
    uint32_t sz = g_state.rt.size ? g_state.rt.size : g_state.zs.size;
    if (vw == 0) vw = sz ? ((sz & 0xFFF) + 1) : 640;
    if (vh == 0) vh = sz ? (((sz >> 12) & 0xFFF) + 1) : 480;
    g_state.viewport = {vx, vy, vw, vh, GF(v + 16), GF(v + 20)};
    g_state.scissor_count = 0;
    UpdateViewportConstants();
    return 0;
}

HLE_STDCALL(D3DDevice_SetScissors, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_state.scissor_exclusive = a[1] != 0;
    g_state.scissor_count = std::min<uint32_t>(a[0], 8);
    for (uint32_t i = 0; i < g_state.scissor_count * 4; i++) g_state.scissors[i] = R32(a[2] + i * 4);
    return 0;
}

HLE_STDCALL(D3DDevice_SetScreenSpaceOffset, 2) {
    g_state.ss_offset_x = ArgF(a, 0);
    g_state.ss_offset_y = ArgF(a, 1);
    UpdateViewportConstants();
    return 0;
}

// render states

HLE_FASTCALL(D3DDevice_SetRenderState_Simple, 0) {
    uint32_t method = a[0] & 0x1FFC;
    uint32_t value = a[1];
    g_state.simple[method >> 2] = value;
    return 0;
}

HLE_STDCALL(D3DDevice_SetRenderStateNotInline, 2) {
    uint32_t rs = a[0];
    uint32_t v = a[1];
    if (rs < gpu::kRsDeferredFirst) {
        uint32_t method = R32(kSimpleEncode + rs * 4) & 0x1FFC;
        g_state.simple[method >> 2] = v;
    } else if (rs < gpu::kRsMax) {
        SetComplex(rs, v);
    }
    return 0;
}

#define COMPLEX_STATE(name, rs)                       \
    HLE_STDCALL(D3DDevice_SetRenderState_##name, 1) { \
        SetComplex(rs, a[0]);                         \
        return 0;                                     \
    }
COMPLEX_STATE(PSTextureModes, gpu::kRsPsTextureModes)
COMPLEX_STATE(VertexBlend, gpu::kRsVertexBlend)
COMPLEX_STATE(FogColor, gpu::kRsFogColor)
COMPLEX_STATE(FillMode, gpu::kRsFillMode)
COMPLEX_STATE(BackFillMode, gpu::kRsBackFillMode)
COMPLEX_STATE(TwoSidedLighting, gpu::kRsTwoSidedLighting)
COMPLEX_STATE(NormalizeNormals, gpu::kRsNormalizeNormals)
COMPLEX_STATE(ZEnable, gpu::kRsZEnable)
COMPLEX_STATE(StencilEnable, gpu::kRsStencilEnable)
COMPLEX_STATE(StencilFail, gpu::kRsStencilFail)
COMPLEX_STATE(FrontFace, gpu::kRsFrontFace)
COMPLEX_STATE(CullMode, gpu::kRsCullMode)
COMPLEX_STATE(TextureFactor, gpu::kRsTextureFactor)
COMPLEX_STATE(LogicOp, gpu::kRsLogicOp)
COMPLEX_STATE(EdgeAntiAlias, gpu::kRsEdgeAntiAlias)
COMPLEX_STATE(MultiSampleAntiAlias, gpu::kRsMultiSampleAntiAlias)
COMPLEX_STATE(MultiSampleMask, gpu::kRsMultiSampleMask)
COMPLEX_STATE(MultiSampleMode, gpu::kRsMultiSampleMode)
COMPLEX_STATE(MultiSampleRenderTargetMode, gpu::kRsMultiSampleRenderTargetMode)
COMPLEX_STATE(ShadowFunc, gpu::kRsShadowFunc)
COMPLEX_STATE(LineWidth, gpu::kRsLineWidth)
COMPLEX_STATE(SampleAlpha, gpu::kRsSampleAlpha)
COMPLEX_STATE(Dxt1NoiseEnable, gpu::kRsDxt1NoiseEnable)
COMPLEX_STATE(YuvEnable, gpu::kRsYuvEnable)
COMPLEX_STATE(OcclusionCullEnable, gpu::kRsOcclusionCullEnable)
COMPLEX_STATE(StencilCullEnable, gpu::kRsStencilCullEnable)
COMPLEX_STATE(RopZCmpAlwaysRead, gpu::kRsRopZCmpAlwaysRead)
COMPLEX_STATE(RopZRead, gpu::kRsRopZRead)
COMPLEX_STATE(DoNotCullUncompressed, gpu::kRsDoNotCullUncompressed)

HLE_STDCALL(D3DDevice_SetTextureState_TexCoordIndex, 2) {
    g_state.tss[a[0] & 3][gpu::kTssTexCoordIndex] = a[1];
    W32(kTextureState + ((a[0] & 3) * kStageStates + gpu::kTssTexCoordIndex) * 4, a[1]);
    return 0;
}
HLE_STDCALL(D3DDevice_SetTextureState_BumpEnv, 3) {
    if (a[1] >= gpu::kTssBumpEnvMat00 && a[1] <= gpu::kTssBumpEnvLOffset) g_state.tss[a[0] & 3][a[1]] = a[2];
    return 0;
}
HLE_STDCALL(D3DDevice_SetTextureState_BorderColor, 2) {
    g_state.tss[a[0] & 3][gpu::kTssBorderColor] = a[1];
    return 0;
}
HLE_STDCALL(D3DDevice_SetTextureState_ColorKeyColor, 2) {
    g_state.tss[a[0] & 3][gpu::kTssColorKeyColor] = a[1];
    return 0;
}
HLE_STDCALL(D3DDevice_SetTextureStageStateNotInline, 3) {
    uint32_t stage = a[0] & 3;
    uint32_t type = a[1];
    uint32_t v = a[2];
    if (type < gpu::kTssCount) {
        g_state.tss[stage][type] = v;
        W32(kTextureState + (stage * kStageStates + type) * 4, v);
    }
    return 0;
}

namespace {
// the XDK's transform types: view 0, projection 1, texture 2 to 5, world 6 to 9; the renderer keeps Direct3D 8's
// numbers (view 2, projection 3, texture 16, world 256)
uint32_t D3D8TransformType(uint32_t t) {
    if (t < 2) return t + 2;
    if (t < 6) return t + 14;
    return t + 250;
}
}  // namespace

// the device copy is what GetTransform reads
HLE_STDCALL(D3DDevice_SetTransform, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t t = (ctx.eax < 10) ? ctx.eax : a[0];
    uint32_t pmatrix_addr = ctx.edx ? ctx.edx : a[1];
    uint32_t pc;
    uint32_t xbox_t;
    if (t >= 256 && t <= 259) {
        pc = t;
        xbox_t = 6 + (t - 256);
    } else if (t < 10) {
        xbox_t = t;
        pc = (t < 2) ? (t + 2) : (t < 6) ? (t + 14) : (t + 250);
    } else {
        return 0;
    }
    if (pmatrix_addr) {
        std::memcpy(HostPtr(kDevice + kDevTransforms + xbox_t * 64), HostPtr(pmatrix_addr), 64);
        if (pc < g_state.transforms.size()) {
            std::memcpy(g_state.transforms[pc].data(), HostPtr(pmatrix_addr), 64);
            if (pc == 256 || pc == 2 || pc == 3)
                g_state.api_transforms[pc == 256 ? 0 : pc - 1] = g_state.transforms[pc];
        }
    }
    return 0;
}

HLE_STDCALL(D3DDevice_SetMaterial, 1) {
    std::memcpy(g_state.material.data(), HostPtr(a[0]), 17 * 4);
    return 0;
}

// the XDK keeps its own light lists, the renderer gets a copy
HLE_WRAP(D3DDevice_SetLight, 2) {
    uint32_t i = a[0];
    uint32_t l = a[1];
    if (i < 8 && l) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        std::memcpy(g_state.lights[i].data(), HostPtr(l), 26 * 4);
    }
}
HLE_WRAP(D3DDevice_LightEnable, 2) {
    uint32_t i = a[0];
    uint32_t on = a[1];
    if (i < 8) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        g_state.light_enable = on ? g_state.light_enable | 1u << i : g_state.light_enable & ~(1u << i);
    }
}

// resources in use

HLE_STDCALL(D3DDevice_SetTexture, 2) {
    g_cnt_settex++;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t stage = a[0] & 3;
    uint32_t tex = a[1];
    uint32_t old = Dev(kDevTextures + stage * 4);
    // bound again: the AddRef and Release would cancel out
    bool same = tex == old;
    if (!same) AddRef(ctx, tex);
    SetDev(kDevTextures + stage * 4, tex);
    if (!same) Release(ctx, old);
    g_state.textures[stage] = tex;
    W32(kDirtyFlags, R32(kDirtyFlags) | XDK_DirtyFlags_Texture);
    return 0;
}

// SetPalette(stage, palette): the colours a P8 texture of the stage looks up
HLE_STDCALL(D3DDevice_SetPalette, 2) {
    XDK_REQUIRE("d3d", XDK_KEY(CDevice_Palettes));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t stage = a[0] & 3;
    uint32_t pal = a[1];
    uint32_t old = Dev(kDevPalettes + stage * 4);
    AddRef(ctx, pal);
    SetDev(kDevPalettes + stage * 4, pal);
    Release(ctx, old);
    g_state.palettes[stage] = pal;
    return 0;
}

// SwitchTexture(method, data, format), fastcall: a swizzled texture of the bound one's shape replaces it. It is
// bound through a header of the stage's own holding the bound texture's fields with the new data and format.
HLE_FASTCALL(D3DDevice_SwitchTexture, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    struct SwitchKey {
        uint32_t stage, data, fmt;
        bool operator==(const SwitchKey& o) const { return stage == o.stage && data == o.data && fmt == o.fmt; }
    };
    struct SwitchKeyHash {
        std::size_t operator()(const SwitchKey& k) const {
            return (size_t(k.stage) << 60) ^ (size_t(k.data) << 16) ^ size_t(k.fmt);
        }
    };
    static std::unordered_map<SwitchKey, uint32_t, SwitchKeyHash> s_switch_header_pool;

    // texture methods from 0x1B00, 0x40 per stage
    uint32_t stage = (((a[0] & 0x1FFC) - 0x1B00) >> 6) & 3;
    uint32_t cur = g_state.textures[stage];
    SwitchKey skey{stage, a[1], a[2]};
    uint32_t& h = s_switch_header_pool[skey];
    if (!h) {
        h = mem::AllocSystem(kHeaderBytes);
        if (cur && cur != h) std::memcpy(HostPtr(h), HostPtr(cur), kHeaderBytes);
        W32(h + kResCommon, 0x00040001); // D3DResourceType_Texture, 1 ref
        W32(h + kResData, a[1]);
        W32(h + kResLock, 0);
        W32(h + kContainerFormat, a[2]);
        W32(h + kContainerSize, 0); // Swizzled texture from SwitchTexture uses log2 dimensions from Format
    }
    g_state.textures[stage] = h;
    SetDev(kDevTextures + stage * 4, h);
    return 0;
}

HLE_STDCALL(D3DDevice_SetStreamSource, 3) {
    g_cnt_stream++;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t n = a[0] & 15;
    uint32_t vb = a[1];
    uint32_t stride = a[2];
    uint32_t stream = kStreams + n * kStreamSize;
    uint32_t old = R32(stream + XDK_Stream_Buffer);
    bool same = vb == old;
    if (!same) AddRef(ctx, vb);
    W32(stream + XDK_Stream_Stride, stride);
    W32(stream + XDK_Stream_Buffer, vb);
    if (!same) Release(ctx, old);
    g_state.streams[n] = {vb, stride};
    return 0;
}

HLE_STDCALL(D3DDevice_SetIndices, 2) {
    g_cnt_indices++;
    XDK_REQUIRE("d3d", XDK_DATA(D3D_IndexData));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t ib = a[0];
    uint32_t old = Dev(kDevIndexBuffer);
    bool same = ib == old;
    if (!same) AddRef(ctx, ib);
    W32(kIndexData, ib ? R32(ib + kResData) : 0);
    SetDev(kDevIndexBuffer, ib);
    SetDev(kDevBaseVertex, a[1]);
    if (!same) Release(ctx, old);
    g_state.index_buffer = ib;
    g_state.index_data = ib ? R32(ib + kResData) : 0;
    g_state.base_vertex = a[1];
    return 0;
}

// shaders

HLE_STDCALL(D3DDevice_CreateVertexShader, 4) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t decl = a[0];
    uint32_t func = a[1];
    uint32_t out = a[2];
    auto vs = std::make_shared<gpu::VertexShader>();
    if (decl) {
        for (uint32_t i = 0; i < 1024; i++) {
            uint32_t t = R32(decl + i * 4);
            vs->decl.push_back(t);
            if (t == 0xFFFFFFFF) break;
        }
    }
    if (func) {
        uint32_t hdr = R32(func);
        vs->program_type = hdr & 0xFFFF;
        uint32_t n = hdr >> 16;
        for (uint32_t i = 0; i < n * 4; i++) vs->program.push_back(R32(func + 4 + i * 4));
    }
    gpu::ParseDeclaration(*vs);
    uint32_t rec = mem::AllocSystem(16, 16);
    vs->handle = rec | 1;
    g_vs[vs->handle] = vs;
    W32(out, vs->handle);
    LOG_FIRST(64, "d3d: vertex shader %08X, %zu decl tokens, %zu instructions, type %X", vs->handle, vs->decl.size(),
              vs->program.size() / 4, vs->program_type);
    return 0;
}

HLE_STDCALL(D3DDevice_DeleteVertexShader, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    auto it = g_vs.find(a[0]);
    if (it != g_vs.end()) {
        mem::FreeSystem(a[0] & ~1u);
        g_vs.erase(it);
    }
    return 0;
}

HLE_STDCALL(D3DDevice_SetVertexShader, 1) {
    g_cnt_setvs++;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t h = a[0];
    g_state.vs_handle = h;
    g_state.vs = nullptr;
    if (h & 1) {
        auto it = g_vs.find(h);
        if (it != g_vs.end()) {
            g_state.vs = it->second;
            // constants declared with the shader load when it is selected
            for (auto& [reg, v] : it->second->constants) {
                if (reg < kVsConstants) g_state.vsc[reg] = v;
            }
        } else {
            LOG_FIRST(8, "d3d: SetVertexShader with unknown handle %08X", h);
        }
    }
    return 0;
}

HLE_FASTCALL(D3DDevice_SetVertexShaderConstant1Fast, 0) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t reg = a[0];
    if (reg < kVsConstants) std::memcpy(g_state.vsc[reg].data(), HostPtr(a[1]), 16);
    return 0;
}

HLE_FASTCALL(D3DDevice_SetVertexShaderConstant1, 0) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t reg = a[0];
    if (reg < kVsConstants) std::memcpy(g_state.vsc[reg].data(), HostPtr(a[1]), 16);
    return 0;
}

HLE_FASTCALL(D3DDevice_SetVertexShaderConstant4, 0) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t reg = a[0];
    uint32_t src = a[1];
    for (uint32_t i = 0; i < 4 && reg + i < kVsConstants; i++) {
        std::memcpy(g_state.vsc[reg + i].data(), HostPtr(src + i * 16), 16);
    }
    return 0;
}

HLE_FASTCALL(D3DDevice_SetVertexShaderConstantNotInlineFast, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t reg = ctx.ecx;
    uint32_t src = ctx.edx;
    uint32_t dwords = a[2] ? a[2] : (R32(ctx.esp + 4));
    for (uint32_t i = 0; i < dwords / 4 && reg + i < kVsConstants; i++) {
        std::memcpy(g_state.vsc[reg + i].data(), HostPtr(src + i * 16), 16);
    }
    return 0;
}

HLE_STDCALL(D3DDevice_LoadVertexShader, 2) {
    LOG_FIRST(4, "d3d: LoadVertexShader %08X at %u is not supported", a[0], a[1]);
    return 0;
}
HLE_WRAP(D3DDevice_SelectVertexShader, 2) {
    // Original XDK code consumes eax/ebx, updates the declaration and pushes START.
    // A no-op here discarded every shader selection made by inline XDK code.
    g_cnt_selvs++;
}
HLE_STDCALL(D3DDevice_SetShaderConstantMode, 1) { return 0; }

HLE_STDCALL(D3DDevice_CreatePixelShader, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    auto ps = std::make_shared<gpu::PixelShader>();
    std::memcpy(ps->def, HostPtr(a[0]), sizeof(ps->def));
    uint32_t rec = mem::AllocSystem(16, 16);
    ps->handle = rec;
    g_ps[rec] = ps;
    W32(a[1], rec);
    return 0;
}

HLE_STDCALL(D3DDevice_DeletePixelShader, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_ps.erase(a[0])) mem::FreeSystem(a[0]);
    return 0;
}

HLE_STDCALL(D3DDevice_SetPixelShader, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    // Recompiled sub_00411E30 reads this field to decide whether fixed-function
    // combiners may be generated. Mirror binding/unbinding just like the XDK.
    SetDev(XDK_CDevice_PixelShader, a[0]);
    g_state.ps = nullptr;
    if (!a[0]) return 0;
    auto it = g_ps.find(a[0]);
    if (it != g_ps.end()) {
        g_state.ps = it->second;
    } else if (XDK_PixelShader_Definition != xdk::kUnknown) {
        // made by library code the title inlined: the object points at its definition, handles are reused
        static std::unordered_map<uint32_t, std::shared_ptr<gpu::PixelShader>> made;
        const void* def = HostPtr(R32(a[0] + XDK_PixelShader_Definition));
        auto& ps = made[a[0]];
        if (!ps || std::memcmp(ps->def, def, sizeof(ps->def))) {
            ps = std::make_shared<gpu::PixelShader>();
            ps->handle = a[0];
            std::memcpy(ps->def, def, sizeof(ps->def));
        }
        g_state.ps = ps;
    } else {
        LOG_FIRST(8, "d3d: SetPixelShader with unknown handle %08X", a[0]);
        return 0;
    }
    // the definition loads the combiner state like the XDK pushes it
    const uint32_t* d = g_state.ps->def;
    auto put = [&](uint32_t method, uint32_t v) { g_state.simple[method >> 2] = v; };
    for (int i = 0; i < 8; i++) {
        put(gpu::kMPsAlphaInputs + i * 4, d[0 + i]);
        put(gpu::kMPsConstant0 + i * 4, d[10 + i]);
        put(gpu::kMPsConstant1 + i * 4, d[18 + i]);
        put(gpu::kMPsAlphaOutputs + i * 4, d[26 + i]);
        put(gpu::kMPsRgbInputs + i * 4, d[34 + i]);
        put(gpu::kMPsRgbOutputs + i * 4, d[45 + i]);
    }
    put(gpu::kMPsFinalAbcd, d[8]);
    put(gpu::kMPsFinalEfgh, d[9]);
    put(gpu::kMPsCompareMode, d[42]);
    put(gpu::kMPsFinalConstant0, d[43]);
    put(gpu::kMPsFinalConstant1, d[44]);
    put(gpu::kMPsCombinerCount, d[53]);
    put(gpu::kMPsDotMapping, d[55]);
    put(gpu::kMPsInputTexture, d[56]);
    SetComplex(gpu::kRsPsTextureModes, d[54]);
    return 0;
}

HLE_STDCALL(D3DDevice_SetPixelShaderConstant, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t reg = ctx.ecx;
    uint32_t src = a[1] ? a[1] : a[0];
    uint32_t n = ctx.eax ? ctx.eax : a[2];
    for (uint32_t i = 0; i < n && reg + i < kPsConstants; i++) {
        std::memcpy(g_state.psc[reg + i].data(), HostPtr(src + i * 16), 16);
    }
    gpu::ApplyPixelConstants(g_state, reg, n);
    return 0;
}

// drawing

// menu-probe-v2: LOGGING ONLY runtime probe (Addendum 89 / Q10 final design, v1).
// At HLE Draw entry, for menu-dispatcher callers only (guest return 00304890
// indexed / 003048A1 non-indexed, via R32(ctx.esp) — the caller pattern the
// existing vs0/devvs logs already use), log the guest state that decides
// whether menu attributes exist: DirtyFlags, the 0x407770 table
// (device+0xB08) + recomputed 0x1720/0x1760 params from the 256-byte block
// (0x416F48+0x14 = 0x416F5C) + pointee, VS object/handle, device+0x1C/+0x20,
// texture stage 0 (g_state vs guest), and the first 4 vertices of every
// active slot (count = (param_1760>>4)&0x0F > 0 — NOT Gemini's low-byte test).
// Writes NOTHING: no g_state writes, no Draw changes, no guest calls
// (calling guest 0x40F9B0 is deferred to v2, if bit 30 turns out clear).
// Called with g_lock held (both Draw paths lock first).
// Guest reads are guarded: always-mapped .data/.bss addresses (DirtyFlags,
// device struct, 256-byte block, DeferredTextureState) are read directly,
// as existing code does; table/pointee/vertex reads are bounded (count
// 1..64, idx < count, pointee != 0, param != 0, stride 1..4096) and skipped
// with 'unreadable' otherwise. MmQueryAddressProtect is NOT used: it is
// only reachable from recompiled guest code via the x86_kernel ordinal-179
// trampoline (no header declaration for project HLE), and the bounds +
// refcount-liveness + dispatcher-cache semantics make the gated reads safe
// (a count>0 table's pointees are live by refcount; the table/block are
// current for the draw's triple by 0x123D0 cache semantics).
// Sampling: first 16 gated draws (full detail) + every 300th gated draw.
// 0x407FC0-path items are NOT covered (they do not go through HLE Draw).
// Last-0x1E94 method is not tracked by HLE (logged as n/a).
static void LogMenuProbeV1(uint32_t caller) {
    (void)caller;
}

// menu-bridge-v1: HLE bridge for menu draws (Addendum 89 / Q10 final design, v1).
// Gate: menu-dispatcher caller (00304890/003048A1) + DirtyFlags bit 30 +
// vs_handle==0 + table count 1..64 + >=1 active slot. Decodes the 0x407770
// emission (device+0xB08 table + 256-byte block 0x416F5C + pointee, stage-5
// formulas, same reads as probe v2) into g_state ARRAY slots + synthesizes
// a gpu::VertexShader declaration when vs_handle==0 (SDK Assemble rejects
// nregs==0 otherwise). Vertex fetch is left to the SDK assembler
// (VirtualFromPhysical(R32(vb+4)) then HostPtr(data + offset) — NEVER a
// raw deref of param_1720, which crashed probe v1 as tombstone_22).
// Save/restore around backend Draw (EndPrimitive precedent). Logging only
// besides the g_state fill; probe v2 is kept untouched.
static bool IsWorldMeshLayoutStride32(uint32_t vb_hdr, uint32_t offset) {
    if (vb_hdr < 0x10000 || vb_hdr >= 0x80000000) return false;
    uint32_t data_phys = R32(vb_hdr + kResData);
    if (!data_phys) return false;
    uint32_t virt_addr = mem::VirtualFromPhysical(data_phys);
    if (!virt_addr) return false;
    const uint8_t* base = static_cast<const uint8_t*>(HostPtr(virt_addr + offset));
    if (!base) return false;

    bool all_world_like = true;

    for (int vi = 0; vi < 4; ++vi) {
        const uint8_t* vp = base + vi * 32;
        if (!gpu::IsWorldStride32Vertex(vp)) all_world_like = false;
    }
    return all_world_like;
}

struct MenuBridgeSaved {
    uint32_t vs_handle = 0;
    std::shared_ptr<gpu::VertexShader> vs;
    uint32_t vb[16] = {};
    uint32_t stride[16] = {};
    bool acted = false;
};
static MenuBridgeSaved ApplyMenuBridgeV1(uint32_t caller) {
    MenuBridgeSaved s;
    s.vs_handle = g_state.vs_handle;
    s.vs = g_state.vs;
    for (int i = 0; i < 16; i++) { s.vb[i] = g_state.streams[i].vb; s.stride[i] = g_state.streams[i].stride; }
    if (caller != 0x00304890 && caller != 0x003048A1) return s;
    uint32_t df = R32(kDirtyFlags);
    if (!(df & 0x40000000)) {
        return s;
    }
    if (g_state.vs_handle != 0) {
        return s;
    }
    uint32_t cnt = Dev(0xB04);
    if (cnt == 0 || cnt > 64) {
        return s;
    }
    std::shared_ptr<gpu::VertexShader> vs;
    uint32_t dev_vsobj = Dev(kDevVertexShader);
    uint32_t dev_vsval = R32(kDevice + 0x798);
    uint32_t candidate = dev_vsval ? dev_vsval : (dev_vsobj ? (dev_vsobj | 1) : 0);
    if (candidate) {
        auto it = g_vs.find(candidate);
        if (it == g_vs.end()) it = g_vs.find(dev_vsobj);
        if (it == g_vs.end() && dev_vsval) it = g_vs.find(dev_vsval);
        if (it != g_vs.end()) {
            vs = std::make_shared<gpu::VertexShader>(*it->second);
            vs->handle = it->first;
            for (auto& [reg, v] : it->second->constants) {
                if (reg < kVsConstants) g_state.vsc[reg] = v;
            }
        }
    }
    if (!vs) {
        vs = std::make_shared<gpu::VertexShader>();
        vs->handle = 1;
        // Keep vs->program empty so that FixedVertexHlsl runs with the game-supplied transform matrices
    }
    int nslots = 0;
    uint32_t declaration = Dev(0xB00);
    uint32_t blk = (declaration & ~1u) + 0x14;
    if (!declaration || !HostPtr(blk)) return s;
    for (int i = 0; i < 16; i++) {
        uint32_t rec = blk + i * 16;
        uint32_t rf0 = R32(rec + 0);
        uint32_t rf4 = R32(rec + 4);
        uint32_t rf8 = R32(rec + 8);
        if (rf0 >= cnt) continue;
        uint32_t ent = kDevice + 0xB08 + rf0 * 12;
        uint32_t pvb = R32(ent + 0);
        uint32_t estr = R32(ent + 4);
        uint32_t eoff = R32(ent + 8);
        if (pvb == 0) continue;
        uint32_t pdata = R32(pvb + 4);
        uint32_t p1720 = rf4 + pdata + eoff;
        uint32_t p1760 = (estr << 8) + rf8;
        uint32_t scnt = (p1760 >> 4) & 0x0F;
        if (scnt == 0) continue;
        if (p1720 == 0) continue;
        if (estr == 0 || estr > 4096) continue;
        uint32_t off = eoff + rf4;
        if (off >= 0x10000) continue;
        if (rf0 >= 16) {
            continue;
        }
        // The guest emits register i verbatim to NV097_ARRAY_FORMAT. Its stream
        // descriptor is already the NV2A type: 0=BGRA, 4=RGBA, 6=packed normal.
        // Remapping by semantic/stride loses blend weights and texture registers.
        vs->inputs[i] = {int(rf0), off, rf8 & 0xFF};
        vs->stream_stride[rf0] = estr;
        g_state.streams[rf0].vb = pvb;
        g_state.streams[rf0].stride = estr;
        nslots++;
    }
    if (nslots == 0) {
        return s;
    }
    auto program = g_pb_program.Program();
    if (!program.empty()) { vs->program = std::move(program); vs->program_type = 0x2078; vs->hash = 0; }
    g_state.vs = vs;
    g_state.vs_handle = vs->handle ? vs->handle : (s.vs_handle | 1);
    s.acted = true;
    return s;
}
static void RestoreMenuBridgeV1(const MenuBridgeSaved& s) {
    if (!s.acted) return;
    g_state.vs_handle = s.vs_handle;
    g_state.vs = s.vs;
    for (int i = 0; i < 16; i++) { g_state.streams[i].vb = s.vb[i]; g_state.streams[i].stride = s.stride[i]; }
}

static void MatMul4x4(const float* a, const float* b, float* out) {
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            out[r * 4 + c] = a[r * 4 + 0] * b[0 * 4 + c] +
                             a[r * 4 + 1] * b[1 * 4 + c] +
                             a[r * 4 + 2] * b[2 * 4 + c] +
                             a[r * 4 + 3] * b[3 * 4 + c];
        }
    }
}

constexpr size_t kTsWorld = 256;
constexpr size_t kTsView = 2;
constexpr size_t kTsProjection = 3;

static float s_last_valid_c6_proj[16] = {};
static bool s_has_last_c6_proj = false;

static void DumpVscNonZeroR32(const char* tag, const gpu::State& state) {
    (void)tag; (void)state;
}

static void LogProbeVbLayoutR32(const char* caller_name, uint32_t stride, uint32_t vb_hdr, const void* idx_ptr, bool is_indexed) {
    (void)caller_name; (void)stride; (void)vb_hdr; (void)idx_ptr; (void)is_indexed;
}

static bool g_current_draw_has_3d_cam = false;

static void SyncTransformsFromConstants(gpu::State& state) {
    state.transform_source = 0;
    bool is_3d = (state.vs_handle == 0 || state.vs_handle == 1);
    if (!is_3d) return;

    // Reset 3D camera status for this draw
    g_current_draw_has_3d_cam = false;

    // TARGET 1: kTsWorld = Identity, kTsView = Identity (absolute)
    std::memset(state.transforms[kTsWorld].data(), 0, 64);
    state.transforms[kTsWorld][0] = 1.0f; state.transforms[kTsWorld][5] = 1.0f;
    state.transforms[kTsWorld][10] = 1.0f; state.transforms[kTsWorld][15] = 1.0f;

    std::memset(state.transforms[kTsView].data(), 0, 64);
    state.transforms[kTsView][0] = 1.0f; state.transforms[kTsView][5] = 1.0f;
    state.transforms[kTsView][10] = 1.0f; state.transforms[kTsView][15] = 1.0f;

    auto check_valid = [&](int base) -> bool {
        for (int r = 0; r < 4; r++) {
            for (int c = 0; c < 4; c++) {
                float v = state.vsc[base + r][c];
                if (!std::isfinite(v) || std::fabs(v) > 1e12f) return false;
            }
        }
        for (int r = 0; r < 3; r++) {
            float row_len = std::fabs(state.vsc[base + r][0]) +
                            std::fabs(state.vsc[base + r][1]) +
                            std::fabs(state.vsc[base + r][2]);
            if (row_len <= 1e-4f) return false;
        }
        return true;
    };

    bool c6_valid = check_valid(6);
    float c6_len2 = c6_valid ? (state.vsc[6][0]*state.vsc[6][0] + state.vsc[6][1]*state.vsc[6][1] + state.vsc[6][2]*state.vsc[6][2]) : 0.0f;
    float c8_len2 = c6_valid ? (state.vsc[8][0]*state.vsc[8][0] + state.vsc[8][1]*state.vsc[8][1] + state.vsc[8][2]*state.vsc[8][2]) : 0.0f;

    bool c17_valid = check_valid(17);
    float c17_len2 = c17_valid ? (state.vsc[17][0]*state.vsc[17][0] + state.vsc[17][1]*state.vsc[17][1] + state.vsc[17][2]*state.vsc[17][2]) : 0.0f;
    float c19_len2 = c17_valid ? (state.vsc[19][0]*state.vsc[19][0] + state.vsc[19][1]*state.vsc[19][1] + state.vsc[19][2]*state.vsc[19][2]) : 0.0f;

    static float s_last_valid_c6_proj[16] = {};
    static bool s_has_last_c6_proj = false;
    static bool s_last_was_screenspace = false;

    int mat_base = -1;

    float vp_hw = (state.viewport.w > 0) ? (float(state.viewport.w) * 0.5f) : 320.0f;
    float vp_hh = (state.viewport.h > 0) ? (float(state.viewport.h) * 0.5f) : 240.0f;
    float vp_cx = float(state.viewport.x) + vp_hw;
    float vp_cy = float(state.viewport.y) + vp_hh;

    // An affine post-viewport matrix is HUD/local screen space, not a camera.
    // Decode it before perspective heuristics, without updating their world cache.
    std::array<float,16> affine_projection{};
    if (gpu::DecodeAffineViewportProjection(state, 6, affine_projection)) {
        state.transforms[kTsProjection] = affine_projection;
        state.transform_source = 5;
        g_current_draw_has_3d_cam = true;  // legacy draw gate: transform is available
        return;
    }

    // Prioritas 1 (c[6..9] adalah Screen-Space 3D Camera Matrix):
    if (c6_valid && c6_len2 > 2500.0f && std::fabs(state.vsc[9][3]) > 2.0f) {
        float ndc_c[4][4];
        for (int i = 0; i < 4; i++) {
            ndc_c[0][i] = (state.vsc[6][i] - vp_cx * state.vsc[9][i]) / vp_hw;
            ndc_c[1][i] = -(state.vsc[7][i] - vp_cy * state.vsc[9][i]) / vp_hh;
            ndc_c[2][i] = (c8_len2 > 1000000.0f || std::fabs(state.vsc[8][3]) > 1000000.0f) ? (state.vsc[8][i] / 16777216.0f) : state.vsc[8][i];
            ndc_c[3][i] = state.vsc[9][i];
        }
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                state.transforms[kTsProjection][r * 4 + c] = ndc_c[c][r];
            }
        }
        std::memcpy(s_last_valid_c6_proj, state.transforms[kTsProjection].data(), 64);
        s_has_last_c6_proj = true;
        s_last_was_screenspace = true;
        g_current_draw_has_3d_cam = true;
        mat_base = 6;
        state.transform_source = 1;
    }
    // Prioritas 2 (c[17..20] adalah Screen-Space 3D Camera Matrix - NEVER for stride 32 bone palettes!):
    else if (state.streams[0].stride != 32 && c17_valid && c17_len2 > 2500.0f && std::fabs(state.vsc[20][3]) > 2.0f) {
        float ndc_c[4][4];
        for (int i = 0; i < 4; i++) {
            ndc_c[0][i] = (state.vsc[17][i] - vp_cx * state.vsc[20][i]) / vp_hw;
            ndc_c[1][i] = -(state.vsc[18][i] - vp_cy * state.vsc[20][i]) / vp_hh;
            ndc_c[2][i] = (c19_len2 > 1000000.0f || std::fabs(state.vsc[19][3]) > 1000000.0f) ? (state.vsc[19][i] / 16777216.0f) : state.vsc[19][i];
            ndc_c[3][i] = state.vsc[20][i];
        }
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                state.transforms[kTsProjection][r * 4 + c] = ndc_c[c][r];
            }
        }
        std::memcpy(s_last_valid_c6_proj, state.transforms[kTsProjection].data(), 64);
        s_has_last_c6_proj = true;
        s_last_was_screenspace = true;
        g_current_draw_has_3d_cam = true;
        mat_base = 17;
        state.transform_source = 2;
    }
    // Prioritas 3 (c[6..9] adalah Clip-Space 3D Camera Matrix non-screen-space):
    else if (c6_valid && std::fabs(state.vsc[9][3]) > 0.05f) {
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                state.transforms[kTsProjection][r * 4 + c] = state.vsc[6 + c][r];
            }
        }
        g_current_draw_has_3d_cam = true;
        mat_base = 6;
        state.transform_source = 3;
        if (!s_has_last_c6_proj || !s_last_was_screenspace) {
            std::memcpy(s_last_valid_c6_proj, state.transforms[kTsProjection].data(), 64);
            s_has_last_c6_proj = true;
            s_last_was_screenspace = false;
        }
    }
    // Prioritas 4 (Bukan Matriks Kamera 3D — |c[9].w| <= 2.0f dan c17_len2 <= 2500.0f):
    else {
        g_current_draw_has_3d_cam = false;
        if (state.streams[0].stride == 14 || state.streams[0].stride == 32 || state.rt.header == 0x005E49F0) {
            if (s_has_last_c6_proj) {
                std::memcpy(state.transforms[kTsProjection].data(), s_last_valid_c6_proj, 64);
                g_current_draw_has_3d_cam = true;
                mat_base = 6;
                state.transform_source = 4;
            }
        }
    }

    (void)mat_base;
}

uint32_t g_vulkan_last_draw_status = 0;

static void LogProbeStreamsR32(const char* caller_name, uint32_t caller_pc) {
    (void)caller_name; (void)caller_pc;
}

HLE_STDCALL(D3DDevice_DrawVertices, 3) {
    g_cnt_draw++;
    g_cnt_drawvtx.fetch_add(1);
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    SyncDeferred();
    Walk(Dev(kDevPush));
    uint32_t caller_pc = R32(ctx.esp);
    g_last_d3d_caller_pc = caller_pc;
    LogMenuProbeV1(caller_pc);

    gpu::State::Stream saved_s0 = g_state.streams[0];
    bool stream_rescued = false;
    if (!g_state.streams[0].vb) {
        uint32_t ent0 = kDevice + 0xB08;
        uint32_t dev_vb = R32(ent0 + 0);
        uint32_t dev_str = R32(ent0 + 4);
        if (dev_vb && dev_str) {
            g_state.streams[0] = {dev_vb, dev_str};
            stream_rescued = true;
        } else {
            uint32_t gvb = R32(kStreams + XDK_Stream_Buffer);
            uint32_t gst = R32(kStreams + XDK_Stream_Stride);
            if (gvb && gst) {
                g_state.streams[0] = {gvb, gst};
                stream_rescued = true;
            }
        }
    }

    float el_s = MenuElapsed();
    bool is_gameplay_3d = (g_frame_draws_3d > 10 || el_s >= 35.0f);

    bool vsc_all_zero = (g_state.vsc[0][0] == 0.0f && g_state.vsc[0][1] == 0.0f && g_state.vsc[0][2] == 0.0f && g_state.vsc[0][3] == 0.0f &&
                         g_state.vsc[1][0] == 0.0f && g_state.vsc[1][1] == 0.0f && g_state.vsc[1][2] == 0.0f && g_state.vsc[1][3] == 0.0f &&
                         g_state.vsc[2][0] == 0.0f && g_state.vsc[2][1] == 0.0f && g_state.vsc[2][2] == 0.0f && g_state.vsc[2][3] == 0.0f &&
                         g_state.vsc[3][0] == 0.0f && g_state.vsc[3][1] == 0.0f && g_state.vsc[3][2] == 0.0f && g_state.vsc[3][3] == 0.0f);
    std::array<std::array<float, 4>, 4> saved_vsc;
    bool vsc_rescued = false;
    if (!is_gameplay_3d && (caller_pc == 0x00304890 || caller_pc == 0x003048A1) && vsc_all_zero) {
        for (int i = 0; i < 4; i++) saved_vsc[i] = g_state.vsc[i];
        g_state.vsc[0] = { 2.0f / 640.0f,  0.0f,            0.0f, -1.0f };
        g_state.vsc[1] = { 0.0f,          -2.0f / 480.0f,   0.0f,  1.0f };
        g_state.vsc[2] = { 0.0f,           0.0f,            1.0f,  0.0f };
        g_state.vsc[3] = { 0.0f,           0.0f,            0.0f,  1.0f };
        vsc_rescued = true;
    }

    if (caller_pc == 0x00304890 || caller_pc == 0x003048A1) {
        static bool _menu_env = false;
        if (!_menu_env && touch::IsAutoTestEnabled()) { _menu_env = true; setenv("USM_IN_MENU", "1", 1); }
    }

    auto _mb = ApplyMenuBridgeV1(caller_pc);
    SyncTransformsFromConstants(g_state);

    if (g_state.vs_handle == 1 && (!g_state.vs || g_state.vs->program.empty()) && !g_current_draw_has_3d_cam && g_state.rt.header != 0x005E49F0) {
        RestoreMenuBridgeV1(_mb);
        if (stream_rescued) g_state.streams[0] = saved_s0;
        if (vsc_rescued) {
            for (int i = 0; i < 4; i++) g_state.vsc[i] = saved_vsc[i];
        }
        return 0;
    }

    // Target 2: Ensure vs and vs->inputs[9] (tc0) is ALWAYS active for 3D draws with stride 24 or 32
    if (!g_state.vs && (g_state.vs_handle <= 1 || g_current_draw_has_3d_cam)) {
        g_state.vs = std::make_shared<gpu::VertexShader>();
        g_state.vs->handle = 1;
        g_state.vs_handle = 1;
    }
    if (g_state.vs && g_state.vs->program.empty() && (g_state.vs_handle <= 1 || g_current_draw_has_3d_cam)) {
        uint32_t s0_stride = g_state.streams[0].stride ? g_state.streams[0].stride : g_state.vs->stream_stride[0];
        if (s0_stride == 24) {
            g_state.vs->inputs[0] = {0, 0, (3 << 4) | 2};   // pos: offset 0, FLOAT3
            g_state.vs->inputs[9] = {0, 12, (2 << 4) | 2};  // tc0: offset 12, FLOAT2
            g_state.vs->inputs[3] = {0, 20, (4 << 4) | 0};  // col: offset 20, D3DCOLOR
        } else if (s0_stride == 32) {
            uint32_t check_vb = g_state.streams[0].vb ? g_state.streams[0].vb : R32(kDevice + 0xB08);
            bool is_world = IsWorldMeshLayoutStride32(check_vb, 0);
            if (is_world) {
                g_state.vs->inputs[0] = {0, 0, (3 << 4) | 2};
                g_state.vs->inputs[2] = {0, 12, (3 << 4) | 2};
                g_state.vs->inputs[9] = {0, 24, (2 << 4) | 2};
                g_state.vs->inputs[3] = {-1, 0, 0};
            } else {
                g_state.vs->inputs[0] = {0, 0, (3 << 4) | 2};
                g_state.vs->inputs[2] = {0, 12, (1 << 4) | 6};
                g_state.vs->inputs[9] = {0, 16, (2 << 4) | 2};
                g_state.vs->inputs[3] = {-1, 0, 0};
            }
        }
    }

    // Target 1: Force address mode stage 0..3 to D3DTADDRESS_WRAP (1) for 3D draws
    uint32_t saved_tss_u[4], saved_tss_v[4], saved_tss_w[4];
    for (int st = 0; st < 4; st++) {
        saved_tss_u[st] = g_state.tss[st][0];
        saved_tss_v[st] = g_state.tss[st][1];
        saved_tss_w[st] = g_state.tss[st][2];
        g_state.tss[st][0] = 1; // D3DTADDRESS_WRAP = 1
        g_state.tss[st][1] = 1;
        g_state.tss[st][2] = 1;
    }

    g_frame_draws_3d++;
    s_r15_draw_count_on_rt++;
    g_frame_last_3d_rt = g_state.rt.header;
    if (g_state.transform_source == 5) {
        const float mesh_depth = g_state.transforms[kTsProjection][14] / g_state.transforms[kTsProjection][15];
        USM_FlushPendingQuads(g_state.rt.header, &mesh_depth);
    }
    g_state.draw_call_type = 1;
    if (g_backend) g_backend->Draw(g_state, a[0], a[1], a[2], nullptr);

    for (int st = 0; st < 4; st++) {
        g_state.tss[st][0] = saved_tss_u[st];
        g_state.tss[st][1] = saved_tss_v[st];
        g_state.tss[st][2] = saved_tss_w[st];
    }

    RestoreMenuBridgeV1(_mb);
    if (vsc_rescued) {
        for (int i = 0; i < 4; i++) g_state.vsc[i] = saved_vsc[i];
    }
    if (stream_rescued) {
        g_state.streams[0] = saved_s0;
    }
    return 0;
}

HLE_STDCALL(D3DDevice_DrawIndexedVertices, 3) {
    g_cnt_drawidx++;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    SyncDeferred();
    Walk(Dev(kDevPush));
    uint32_t caller_pc = R32(ctx.esp);
    g_last_d3d_caller_pc = caller_pc;
    LogMenuProbeV1(caller_pc);

    gpu::State::Stream saved_s0 = g_state.streams[0];
    bool stream_rescued = false;
    if (!g_state.streams[0].vb) {
        uint32_t ent0 = kDevice + 0xB08;
        uint32_t dev_vb = R32(ent0 + 0);
        uint32_t dev_str = R32(ent0 + 4);
        if (dev_vb && dev_str) {
            g_state.streams[0] = {dev_vb, dev_str};
            stream_rescued = true;
        } else {
            uint32_t gvb = R32(kStreams + XDK_Stream_Buffer);
            uint32_t gst = R32(kStreams + XDK_Stream_Stride);
            if (gvb && gst) {
                g_state.streams[0] = {gvb, gst};
                stream_rescued = true;
            }
        }
    }

    float el_s = MenuElapsed();
    bool is_gameplay_3d = (g_frame_draws_3d > 10 || el_s >= 35.0f);

    bool vsc_all_zero = (g_state.vsc[0][0] == 0.0f && g_state.vsc[0][1] == 0.0f && g_state.vsc[0][2] == 0.0f && g_state.vsc[0][3] == 0.0f &&
                         g_state.vsc[1][0] == 0.0f && g_state.vsc[1][1] == 0.0f && g_state.vsc[1][2] == 0.0f && g_state.vsc[1][3] == 0.0f &&
                         g_state.vsc[2][0] == 0.0f && g_state.vsc[2][1] == 0.0f && g_state.vsc[2][2] == 0.0f && g_state.vsc[2][3] == 0.0f &&
                         g_state.vsc[3][0] == 0.0f && g_state.vsc[3][1] == 0.0f && g_state.vsc[3][2] == 0.0f && g_state.vsc[3][3] == 0.0f);
    std::array<std::array<float, 4>, 4> saved_vsc;
    bool vsc_rescued = false;
    if (!is_gameplay_3d && (caller_pc == 0x00304890 || caller_pc == 0x003048A1) && vsc_all_zero) {
        for (int i = 0; i < 4; i++) saved_vsc[i] = g_state.vsc[i];
        g_state.vsc[0] = { 2.0f / 640.0f,  0.0f,            0.0f, -1.0f };
        g_state.vsc[1] = { 0.0f,          -2.0f / 480.0f,   0.0f,  1.0f };
        g_state.vsc[2] = { 0.0f,           0.0f,            1.0f,  0.0f };
        g_state.vsc[3] = { 0.0f,           0.0f,            0.0f,  1.0f };
        vsc_rescued = true;
    }

    if (caller_pc == 0x00304890 || caller_pc == 0x003048A1) {
        static bool _menu_env = false;
        if (!_menu_env && touch::IsAutoTestEnabled()) { _menu_env = true; setenv("USM_IN_MENU", "1", 1); }
    }

    const uint8_t* indices = a[2] ? static_cast<const uint8_t*>(HostPtr(a[2])) : nullptr;
    auto _mb = ApplyMenuBridgeV1(caller_pc);
    SyncTransformsFromConstants(g_state);

    if (g_state.vs_handle == 1 && (!g_state.vs || g_state.vs->program.empty()) && !g_current_draw_has_3d_cam && g_state.rt.header != 0x005E49F0) {
        RestoreMenuBridgeV1(_mb);
        if (stream_rescued) g_state.streams[0] = saved_s0;
        if (vsc_rescued) {
            for (int i = 0; i < 4; i++) g_state.vsc[i] = saved_vsc[i];
        }
        return 0;
    }

    // Target 2: Ensure vs and vs->inputs[9] (tc0) is ALWAYS active for 3D draws with stride 24 or 32
    if (!g_state.vs && (g_state.vs_handle <= 1 || g_current_draw_has_3d_cam)) {
        g_state.vs = std::make_shared<gpu::VertexShader>();
        g_state.vs->handle = 1;
        g_state.vs_handle = 1;
    }
    if (g_state.vs && g_state.vs->program.empty() && (g_state.vs_handle <= 1 || g_current_draw_has_3d_cam)) {
        uint32_t s0_stride = g_state.streams[0].stride ? g_state.streams[0].stride : g_state.vs->stream_stride[0];
        if (s0_stride == 24) {
            g_state.vs->inputs[0] = {0, 0, (3 << 4) | 2};   // pos: offset 0, FLOAT3
            g_state.vs->inputs[9] = {0, 12, (2 << 4) | 2};  // tc0: offset 12, FLOAT2
            g_state.vs->inputs[3] = {0, 20, (4 << 4) | 0};  // col: offset 20, D3DCOLOR
        } else if (s0_stride == 32) {
            uint32_t check_vb = g_state.streams[0].vb ? g_state.streams[0].vb : R32(kDevice + 0xB08);
            bool is_world = IsWorldMeshLayoutStride32(check_vb, 0);
            if (is_world) {
                g_state.vs->inputs[0] = {0, 0, (3 << 4) | 2};
                g_state.vs->inputs[2] = {0, 12, (3 << 4) | 2};
                g_state.vs->inputs[9] = {0, 24, (2 << 4) | 2};
                g_state.vs->inputs[3] = {-1, 0, 0};
            } else {
                g_state.vs->inputs[0] = {0, 0, (3 << 4) | 2};
                g_state.vs->inputs[2] = {0, 12, (1 << 4) | 6};
                g_state.vs->inputs[9] = {0, 16, (2 << 4) | 2};
                g_state.vs->inputs[3] = {-1, 0, 0};
            }
        }
    }

    // Target 1: Force address mode stage 0..3 to D3DTADDRESS_WRAP (1) for 3D draws
    uint32_t saved_tss_u[4], saved_tss_v[4], saved_tss_w[4];
    for (int st = 0; st < 4; st++) {
        saved_tss_u[st] = g_state.tss[st][0];
        saved_tss_v[st] = g_state.tss[st][1];
        saved_tss_w[st] = g_state.tss[st][2];
        g_state.tss[st][0] = 1; // D3DTADDRESS_WRAP = 1
        g_state.tss[st][1] = 1;
        g_state.tss[st][2] = 1;
    }

    g_frame_draws_3d++;
    s_r15_draw_count_on_rt++;
    g_frame_last_3d_rt = g_state.rt.header;
    if (g_state.transform_source == 5) {
        const float mesh_depth = g_state.transforms[kTsProjection][14] / g_state.transforms[kTsProjection][15];
        USM_FlushPendingQuads(g_state.rt.header, &mesh_depth);
    }
    g_state.draw_call_type = 2;
    if (g_backend) g_backend->Draw(g_state, a[0], 0, a[1], indices);

    for (int st = 0; st < 4; st++) {
        g_state.tss[st][0] = saved_tss_u[st];
        g_state.tss[st][1] = saved_tss_v[st];
        g_state.tss[st][2] = saved_tss_w[st];
    }

    RestoreMenuBridgeV1(_mb);
    if (vsc_rescued) {
        for (int i = 0; i < 4; i++) g_state.vsc[i] = saved_vsc[i];
    }
    if (stream_rescued) {
        g_state.streams[0] = saved_s0;
    }
    return 0;
}

// DrawVerticesUP(prim, count, vertices, stride): the vertices are copied to a ring the render thread reads, stream 0
// points there through a vertex buffer header for the draw. A half of the ring is written again once the draws
// that read it are done.
namespace {
constexpr uint32_t kUpRing = 4u << 20;
constexpr uint32_t kUpHalf = kUpRing / 2;
uint32_t g_up_ring = 0;
uint32_t g_up_pos = 0;
uint32_t g_up_header = 0;
uint32_t g_up_fence[2] = {};

uint32_t UpVertices(const void* src, uint32_t bytes) {
    if (!g_up_ring) {
        g_up_ring = mem::AllocContiguous(kUpRing, 0, 0xFFFFFFFF, 0x1000);
        g_up_header = mem::AllocSystem(kHeaderBytes);
        std::memset(HostPtr(g_up_header), 0, kHeaderBytes);
        W32(g_up_header + kResCommon, 1);  // a vertex buffer, one reference
    }
    bytes = std::min(bytes, kUpHalf);
    uint32_t room = (bytes + 63) & ~63u;
    uint32_t pos = g_up_pos + room > kUpRing ? 0 : g_up_pos;
    // the halves the last copy ended in and this one ends in
    uint32_t from = g_up_pos ? (g_up_pos - 1) / kUpHalf : 1;
    uint32_t to = (pos + room - 1) / kUpHalf;
    if (to != from) {
        g_up_fence[from] = g_backend->Fence();
        g_backend->WaitFence(g_up_fence[to]);
    }
    std::memcpy(HostPtr(g_up_ring + pos), src, bytes);
    g_up_pos = pos + room;
    W32(g_up_header + kResData, mem::PhysicalFromVirtual(g_up_ring + pos));
    return g_up_header;
}

void DrawUp(uint32_t prim, uint32_t count, const void* vertices, uint32_t stride) {
    g_cnt_drawup.fetch_add(1);  // Step 2: count ALL DrawUp calls (incl. HLE sub_USM_DrawQuad)
    // FIX 2026-11-02: no time window (Title appears at t~124s in VM, not 60-95s!)
    // + USM_TITLE_READY trigger when large quad (w>200 && h>200) reaches DrawUp
    {
        static int _dqbig = 0;
        double _elapsed = MenuElapsed();
        if (_dqbig < 30 && stride >= 28 && count >= 2) {
            const uint8_t* _v = static_cast<const uint8_t*>(vertices);
            float x0, y0, x1, x2, y2;
            uint32_t c0;
            __builtin_memcpy(&x0, _v+0, 4); __builtin_memcpy(&y0, _v+4, 4);
            __builtin_memcpy(&c0, _v+16, 4);
            const uint8_t* _v1 = _v + stride;
            __builtin_memcpy(&x1, _v1+0, 4);
            const uint8_t* _v2 = _v + 2*stride;
            __builtin_memcpy(&x2, _v2+0, 4); __builtin_memcpy(&y2, _v2+4, 4);
            // TRIANGLESTRIP: v0=(x,y) v1=(x+w,y) v2=(x,y+h) -> width from v1, height from v2
            float _w = x1 - x0; if (_w < 0) _w = -_w;
            float _h = y2 - y0; if (_h < 0) _h = -_h;
            // FIX 2026-11-02: filter by size ONLY, no y0 restriction (fullscreen quad has y0=0!)
            // LANGKAH 2: USM_TITLE_READY trigger for large quads (Title Screen detection)
            if (_w > 200.0f && _h > 200.0f) {
                static bool _tr = false;
                if (!_tr && touch::IsAutoTestEnabled()) { _tr = true; setenv("USM_TITLE_READY", "1", 1); LOGE("TITLE-READY-DETECTED t=%.1f wh=(%.0f,%.0f)", _elapsed, _w, _h); }
            }
        }
    }
    if (!g_backend || !count || !stride) return;
    SyncDeferred();
    if (g_state.vs_handle == 0x144u) {
        if (g_state.textures[0]) {
            g_state.tss[0][gpu::kTssColorOp] = 4;      // MODULATE
            g_state.tss[0][gpu::kTssColorArg1] = 2;    // TEXTURE
            g_state.tss[0][gpu::kTssColorArg2] = 0;    // DIFFUSE
            g_state.tss[0][gpu::kTssAlphaOp] = 4;      // MODULATE
            g_state.tss[0][gpu::kTssAlphaArg1] = 2;    // TEXTURE
            g_state.tss[0][gpu::kTssAlphaArg2] = 0;    // DIFFUSE
            g_state.tss[0][gpu::kTssResultArg] = 1;    // CURRENT
        } else {
            g_state.tss[0][gpu::kTssColorOp] = 1;      // DISABLE
            g_state.tss[0][gpu::kTssAlphaOp] = 1;      // DISABLE
        }
        g_state.tss[1][gpu::kTssColorOp] = 1;      // DISABLE stage 1
    }
    auto stream = g_state.streams[0];
    g_state.streams[0] = {UpVertices(vertices, count * stride), stride};
    SyncTransformsFromConstants(g_state);
    if (g_state.vs_handle == 0x144u) {
        g_frame_draws_quad++;
        g_frame_last_quad_rt = g_state.rt.header;
    } else {
        g_frame_draws_3d++;
        g_frame_last_3d_rt = g_state.rt.header;
    }
    g_state.draw_call_type = 3;
    g_backend->Draw(g_state, prim, 0, count, nullptr);
    g_state.streams[0] = stream;
}

// bytes per vertex of the bound format: stream 0 of the FVF or of the shader's declaration
uint32_t VertexBytes() {
    if (g_state.vs_handle & 1) return g_state.vs ? g_state.vs->stream_stride[0] : 0;
    gpu::VertexShader fvf;
    gpu::FvfInputs(g_state.vs_handle, fvf);
    return fvf.stream_stride[0];
}

uint32_t g_push_begin = 0;
}  // namespace

// Begin/End immediate mode. Titles inline Begin and the vertex data calls, so their commands are read from the
// scratch buffer.
namespace d3d {
namespace {
// push buffer methods: begin/end, inline vertices, vertex data of 2 floats, 4 bytes and 4 floats per slot
constexpr uint32_t kMBeginEnd = 0x17FC;
constexpr uint32_t kMInlineArray = 0x1818;
constexpr uint32_t kMVertexData2F = 0x1880;
constexpr uint32_t kMVertexData2FEnd = 0x1900;
constexpr uint32_t kMVertexData4UB = 0x1940;
constexpr uint32_t kMVertexData4UBEnd = 0x1980;
constexpr uint32_t kMVertexData4F = 0x1A00;
constexpr uint32_t kMVertexData4FEnd = 0x1B00;

constexpr uint32_t kImSlots = 16;
constexpr uint32_t kImFloats = kImSlots * 4;

uint32_t g_im_prim = 0;           // open primitive
uint32_t g_im_mask = 0;           // slots it wrote
float g_im_attr[kImFloats];       // 16 slots of x y z w
std::vector<float> g_im_vertices;  // every slot per vertex

// draws the open primitive: the slots it wrote are FLOAT4 inputs of the bound program, or of the fixed pipeline
void EndPrimitive() {
    struct Made {
        std::shared_ptr<gpu::VertexShader> from;
        std::shared_ptr<gpu::VertexShader> vs;
    };
    // the render thread tells shaders apart by pointer: one object per program and slot set, the program kept alive
    static std::map<std::pair<gpu::VertexShader*, uint32_t>, Made> made;
    static std::vector<float> packed;
    uint32_t prim = g_im_prim;
    uint32_t count = uint32_t(g_im_vertices.size() / kImFloats);
    uint32_t handle = g_state.vs_handle;
    g_im_prim = 0;
    if (!prim || !count) return;
    bool pretransformed = !(handle & 1) && (handle & 0xE) == 4;  // D3DFVF_XYZRHW
    if (pretransformed) LOG_FIRST(1, "d3d: pretransformed immediate mode vertices are not supported");
    auto bound = g_state.vs;
    auto from = handle & 1 ? bound : nullptr;
    Made& m = made[{from.get(), g_im_mask}];
    if (!m.vs) {
        m.from = from;
        m.vs = std::make_shared<gpu::VertexShader>();
        if (from) {
            m.vs->program = from->program;
            m.vs->program_type = from->program_type;
        }
        for (uint32_t s = 0; s < kImSlots; s++) {
            if (!(g_im_mask >> s & 1)) continue;
            m.vs->inputs[s] = {0, m.vs->stream_stride[0], 0x42};  // FLOAT4
            m.vs->stream_stride[0] += 16;
        }
    }
    packed.clear();
    for (uint32_t v = 0; v < count; v++) {
        for (uint32_t s = 0; s < kImSlots; s++) {
            const float* slot = &g_im_vertices[v * kImFloats + s * 4];
            if (g_im_mask >> s & 1) packed.insert(packed.end(), slot, slot + 4);
        }
    }
    g_state.vs = m.vs;
    g_state.vs_handle = handle | 1;
    DrawUp(prim, count, packed.data(), m.vs->stream_stride[0]);
    g_state.vs = bound;
    g_state.vs_handle = handle;
}

static gpu::Nv2aConstants g_pb_constants;

// Decode NV097 data windows before ordinary state. Combiner words are not floats.
void ApplyImmediateMethod(uint32_t m, uint32_t v) {
    if (m == 0x1E94 || m == 0x1EA0) g_state.simple[m >> 2] = v;
    if (g_pb_constants.Apply(g_state, m, v) || g_pb_program.Apply(m, v)) return;
    float f;
    float* a = g_im_attr;
    bool last = true;
    std::memcpy(&f, &v, 4);
    if (m < g_state.simple.size()*4) g_state.simple[m>>2] = v;

    if (m == kMBeginEnd) {  // 0 ends
        if (v) {
            g_im_prim = v;
            g_im_mask = 0;
            g_im_vertices.clear();
        } else {
            EndPrimitive();
        }
        return;
    }
    if (m >= kMVertexData2F && m < kMVertexData2FEnd) {  // 2 floats, z = 0 and w = 1
        a += (m - kMVertexData2F) / 8 * 4;
        last = (m - kMVertexData2F) / 4 & 1;
        a[last] = f;
        a[2] = 0;
        a[3] = 1;
    } else if (m >= kMVertexData4UB && m < kMVertexData4UBEnd) {  // 4 bytes
        a += (m - kMVertexData4UB) / 4 * 4;
        for (int c = 0; c < 4; c++) a[c] = (v >> c * 8 & 0xFF) / 255.0f;
    } else if (m >= kMVertexData4F && m < kMVertexData4FEnd) {  // 4 floats
        uint32_t component = (m - kMVertexData4F) / 4 & 3;
        a += (m - kMVertexData4F) / 16 * 4;
        last = component == 3;
        a[component] = f;
    } else {
        return;
    }
    if (!g_im_prim) return;
    g_im_mask |= 1u << (a - g_im_attr) / 4;
    // slot 0, the position, completes a vertex
    if (a == g_im_attr && last) g_im_vertices.insert(g_im_vertices.end(), g_im_attr, g_im_attr + kImFloats);
}

// reads the commands pushed since the last call: vertex data between a begin and an end is drawn, the rest is skipped
void Walk(uint32_t end) {
    if (!g_walk) return;
    if (end < g_walk) {
        if (end >= g_scratch_push && end <= g_scratch_push + g_scratch_size) {
            g_walk = g_scratch_push;
        } else {
            return;
        }
    }
    if (end > g_scratch_push + g_scratch_size) return;
    for (uint32_t p = g_walk; p + 4 <= end;) {
        // count in bits 18 to 28, bit 30 keeps the method for every value
        uint32_t head = R32(p);
        uint32_t method = head & 0x1FFC;
        uint32_t n = (head >> 18) & 0x7FF;
        p += 4;
        if ((head & 0xA0030003) || n * 4 > end - p) break;  // anything but a method header
        for (uint32_t i = 0; i < n; i++, p += 4) {
            uint32_t m = head & 0x40000000 ? method : method + i * 4;
            ApplyImmediateMethod(m, R32(p));
        }
    }
    g_walk = end;
}
}  // namespace
}  // namespace d3d

HLE_STDCALL(D3DDevice_DrawVerticesUP, 4) {
    g_cnt_drawup++;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_last_d3d_caller_pc = R32(ctx.esp);
    Walk(Dev(kDevPush));
    DrawUp(a[0], a[1], HostPtr(a[2]), a[3]);
    return 0;
}
// USM 311B90 host replacement, v1 (color-only quads). Called from the
// generated 311B90 body in place of the push-buffer emission. The caller
// pushed one arg (the draw item pointer) then a return-address slot;
// emulate the guest ret by popping that slot. Caller pops the arg.
// Item layout: 4 corners x stride 0x14,
// each (x, y, u, v, color); corner order TL, TR, BL, BR -> triangle strip.
// USM 311B90 host replacement, v2 (textured quads + beacon). See v1 note;
// v1 fired but the screen stayed black, so v2 forces depth/blend/
// color-write to known-good values and uses the item's real UVs.
// USM Swap-time beacon (diagnostic, v5). Same magenta quad as the
// walk-time beacon, drawn just before Present to isolate timing.
void USM_DrawSwapBeacon() {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t save_vs = g_state.vs_handle;
    uint32_t save_cull = g_state.rs[gpu::kRsCullMode];
    uint32_t save_z = g_state.rs[gpu::kRsZEnable];
    uint32_t save_zf = g_state.simple[gpu::kMZFunc >> 2];
    uint32_t save_zw = g_state.simple[gpu::kMZWriteEnable >> 2];
    uint32_t save_cw = g_state.simple[gpu::kMColorWriteEnable >> 2];
    uint32_t save_at = g_state.simple[gpu::kMAlphaTestEnable >> 2];
    uint32_t save_be = g_state.simple[gpu::kMBlendEnable >> 2];
    uint32_t save_sb = g_state.simple[gpu::kMSrcBlend >> 2];
    uint32_t save_db = g_state.simple[gpu::kMDestBlend >> 2];
    uint32_t save_sc = g_state.scissor_count;
    uint32_t save_tx = g_state.textures[0];
    gpu::Surface save_rt = g_state.rt;
    g_state.rs[gpu::kRsCullMode] = 1;
    g_state.rs[gpu::kRsZEnable] = 1;
    g_state.simple[gpu::kMZFunc >> 2] = 8;
    g_state.simple[gpu::kMZWriteEnable >> 2] = 0;
    g_state.simple[gpu::kMColorWriteEnable >> 2] = 0x01010101;
    g_state.simple[gpu::kMAlphaTestEnable >> 2] = 0;
    g_state.simple[gpu::kMBlendEnable >> 2] = 1;
    g_state.simple[gpu::kMSrcBlend >> 2] = 5;
    g_state.simple[gpu::kMDestBlend >> 2] = 6;
    g_state.scissor_count = 0;
    g_state.textures[0] = 0;
    g_state.rt = SurfaceOf(g_buffers[1]);
    g_state.vs_handle = 0x044u;  // XYZRHW | DIFFUSE
    struct B { float x, y, z, rhw; uint32_t color; };
    B b[4] = {{10, 10, 0, 1, 0xFFFF00FF}, {210, 10, 0, 1, 0xFFFF00FF},
              {10, 110, 0, 1, 0xFFFF00FF}, {210, 110, 0, 1, 0xFFFF00FF}};
    Walk(Dev(kDevPush));
    DrawUp(6u, 4u, b, sizeof(B)); // menu-quad-prim6
    g_state.vs_handle = save_vs;
    g_state.rs[gpu::kRsCullMode] = save_cull;
    g_state.rs[gpu::kRsZEnable] = save_z;
    g_state.simple[gpu::kMZFunc >> 2] = save_zf;
    g_state.simple[gpu::kMZWriteEnable >> 2] = save_zw;
    g_state.simple[gpu::kMColorWriteEnable >> 2] = save_cw;
    g_state.simple[gpu::kMAlphaTestEnable >> 2] = save_at;
    g_state.simple[gpu::kMBlendEnable >> 2] = save_be;
    g_state.simple[gpu::kMSrcBlend >> 2] = save_sb;
    g_state.simple[gpu::kMDestBlend >> 2] = save_db;
    g_state.scissor_count = save_sc;
    g_state.textures[0] = save_tx;
    g_state.rt = save_rt;
}
struct QuadCmd {
    uint32_t item;
    float min_x, min_y, qw, qh;
    float f50;
    float clip_depth = 0;
    bool has_clip_depth = false;
    uint32_t f54, f58, f5C, f60;
    uint32_t pxa;
    uint32_t fmt;
    uint32_t tw, th;
    bool has_valid_tex;
    bool is_backdrop;
    bool is_text;
    uint32_t tex0;
    uint32_t pal0;
    uint8_t tex_hdr_backup[32];
    struct V2 { float x, y, z, rhw; uint32_t color; float u, v; } tri[6];
    uint32_t bucket;      // 1: Fullscreen, 2: Ribbons, 3: Panels/Logo/Icons/Bars, 4: h308 Real Text
    uint32_t traversal_idx;
};

static std::vector<QuadCmd> g_pending_quads;
static uint32_t g_quad_traversal_counter = 0;

void USM_FlushPendingQuads(uint32_t pres_target, const float* before_depth) {
    if (g_pending_quads.empty()) return;

    // Stable sort:
    // Primary key: bucket (1=Fullscreen, 2=Ribbons, 3=Panels/Logo/Icons/Bars, 4=h308 Text)
    // Within bucket 4 text: preserve FIFO emission order.
    // Within h304 UI items (buckets 1..3): back-to-front by f50 DESCENDING, tie-breaking by
    // traversal_idx DESCENDING because h304 traverses front-to-back.
    std::stable_sort(g_pending_quads.begin(), g_pending_quads.end(),
        [](const QuadCmd& a, const QuadCmd& b) {
            if (a.bucket != b.bucket) return a.bucket < b.bucket;
            if (a.is_text != b.is_text) return !a.is_text;
            if (a.is_text && b.is_text) return a.traversal_idx < b.traversal_idx;
            if (std::fabs(a.f50 - b.f50) > 1e-4f) return a.f50 > b.f50;
            return a.traversal_idx > b.traversal_idx;
        });

    // Preserve the current mesh state while submitting only the queued layers behind it.
    // The backend snapshots each call; no guest shader/viewport state leaks back.
    const gpu::State saved_state = g_state;
    uint32_t save_vs = g_state.vs_handle;
    uint32_t save_cull = g_state.rs[gpu::kRsCullMode];
    uint32_t save_fill = g_state.rs[gpu::kRsFillMode];
    uint32_t save_z = g_state.rs[gpu::kRsZEnable];
    uint32_t save_zf = g_state.simple[gpu::kMZFunc >> 2];
    uint32_t save_zw = g_state.simple[gpu::kMZWriteEnable >> 2];
    uint32_t save_cw = g_state.simple[gpu::kMColorWriteEnable >> 2];
    uint32_t save_at = g_state.simple[gpu::kMAlphaTestEnable >> 2];
    uint32_t save_be = g_state.simple[gpu::kMBlendEnable >> 2];
    uint32_t save_sb = g_state.simple[gpu::kMSrcBlend >> 2];
    uint32_t save_db = g_state.simple[gpu::kMDestBlend >> 2];
    uint32_t save_bo = g_state.simple[gpu::kMBlendOp >> 2];
    uint32_t save_tx[4];
    uint32_t save_dev_tx[4];
    uint32_t save_pal[4];
    uint32_t save_dev_pal[4];
    for (int s = 0; s < 4; s++) {
        save_tx[s] = g_state.textures[s];
        save_dev_tx[s] = Dev(kDevTextures + s * 4);
        save_pal[s] = g_state.palettes[s];
        save_dev_pal[s] = Dev(kDevPalettes + s * 4);
        if (s > 0) {
            g_state.palettes[s] = 0;
            SetDev(kDevPalettes + s * 4, 0);
        }
    }
    uint32_t save_sc = g_state.scissor_count;
    gpu::Viewport save_vp = g_state.viewport;
    gpu::Surface save_rt = g_state.rt;
    auto save_ps = g_state.ps;
    auto save_tss0 = g_state.tss[0];
    auto save_tss1 = g_state.tss[1];

    g_state.vs_handle = 0x144u;  // XYZRHW | DIFFUSE | TEX1
    g_state.ps = nullptr;
    g_state.rs[gpu::kRsCullMode] = 0; // NONE (0 in NV2A / Vulkan)
    g_state.rs[gpu::kRsFillMode] = 3; // SOLID
    g_state.rs[gpu::kRsZEnable] = 1;
    g_state.simple[gpu::kMZFunc >> 2] = 8; // ALWAYS
    g_state.simple[gpu::kMZWriteEnable >> 2] = 0;
    g_state.simple[gpu::kMColorWriteEnable >> 2] = 0x01010101;
    g_state.scissor_count = 0;

    // Use presented backbuffer as render target
    uint32_t target_rt = pres_target ? pres_target : g_buffers[1];
    g_state.rt = SurfaceOf(target_rt);
    g_state.viewport.x = 0;
    g_state.viewport.y = 0;
    g_state.viewport.w = 640;
    g_state.viewport.h = 480;
    g_state.viewport.min_z = 0.0f;
    g_state.viewport.max_z = 1.0f;

    // Alpha blend enabled for all UI quads with NV2A/OpenGL constants
    g_state.simple[gpu::kMBlendEnable >> 2] = 1;
    g_state.simple[gpu::kMSrcBlend >> 2] = 770;   // GL_SRC_ALPHA (0x302)
    g_state.simple[gpu::kMDestBlend >> 2] = 771;  // GL_ONE_MINUS_SRC_ALPHA (0x303)
    g_state.simple[gpu::kMBlendOp >> 2] = 32774;  // GL_FUNC_ADD (0x8006)
    g_state.simple[gpu::kMAlphaTestEnable >> 2] = 0;

    for (const auto& cmd : g_pending_quads) {
        if (before_depth && (!cmd.has_clip_depth || !gpu::UiPrecedesMesh(cmd.clip_depth, *before_depth))) continue;
        if (cmd.has_valid_tex && cmd.tex0) {
            std::memcpy(HostPtr(cmd.tex0), cmd.tex_hdr_backup, 32);
            g_state.textures[0] = cmd.tex0;
            g_state.palettes[0] = cmd.pal0;
            SetDev(kDevPalettes + 0, cmd.pal0);
            g_state.tss[0][gpu::kTssColorOp] = 4;      // MODULATE
            g_state.tss[0][gpu::kTssColorArg1] = 2;    // TEXTURE
            g_state.tss[0][gpu::kTssColorArg2] = 0;    // DIFFUSE
            g_state.tss[0][gpu::kTssAlphaOp] = 4;      // MODULATE
            g_state.tss[0][gpu::kTssAlphaArg1] = 2;    // TEXTURE
            g_state.tss[0][gpu::kTssAlphaArg2] = 0;    // DIFFUSE
            g_state.tss[0][gpu::kTssResultArg] = 1;    // CURRENT
        } else {
            g_state.textures[0] = 0;
            g_state.palettes[0] = 0;
            SetDev(kDevPalettes + 0, 0);
            g_state.tss[0][gpu::kTssColorOp] = 1;      // DISABLE stage 0 -> output diffuse
            g_state.tss[0][gpu::kTssAlphaOp] = 1;
        }
        g_state.tss[1][gpu::kTssColorOp] = 1;          // DISABLE stage 1

        static int s_r35_quad_log_title = 0;
        static int s_r35_quad_log_menu1 = 0;
        static int s_r35_quad_log_menu2 = 0;
        DrawUp(5u /* D3DPT_TRIANGLELIST (Xbox) */, 6u, cmd.tri, sizeof(QuadCmd::V2));
        g_frame_draws_quad++;
        g_frame_last_quad_rt = g_state.rt.header;
    }

    g_state.ps = save_ps;
    g_state.tss[0] = save_tss0;
    g_state.tss[1] = save_tss1;
    g_state.vs_handle = save_vs;
    g_state.rs[gpu::kRsCullMode] = save_cull;
    g_state.rs[gpu::kRsFillMode] = save_fill;
    g_state.rs[gpu::kRsZEnable] = save_z;
    g_state.simple[gpu::kMZFunc >> 2] = save_zf;
    g_state.simple[gpu::kMZWriteEnable >> 2] = save_zw;
    g_state.simple[gpu::kMColorWriteEnable >> 2] = save_cw;
    g_state.simple[gpu::kMAlphaTestEnable >> 2] = save_at;
    g_state.simple[gpu::kMBlendEnable >> 2] = save_be;
    g_state.simple[gpu::kMSrcBlend >> 2] = save_sb;
    g_state.simple[gpu::kMDestBlend >> 2] = save_db;
    g_state.simple[gpu::kMBlendOp >> 2] = save_bo;
    for (int s = 0; s < 4; s++) {
        g_state.textures[s] = save_tx[s];
        SetDev(kDevTextures + s * 4, save_dev_tx[s]);
        g_state.palettes[s] = save_pal[s];
        SetDev(kDevPalettes + s * 4, save_dev_pal[s]);
    }
    g_state.scissor_count = save_sc;
    g_state.viewport = save_vp;
    UpdateViewportConstants();
    g_state.rt = save_rt;

    g_state = saved_state;
    if (before_depth) {
        g_pending_quads.erase(std::remove_if(g_pending_quads.begin(), g_pending_quads.end(),
            [&](const QuadCmd& cmd) { return cmd.has_clip_depth && gpu::UiPrecedesMesh(cmd.clip_depth, *before_depth); }), g_pending_quads.end());
    } else {
        g_pending_quads.clear();
        g_quad_traversal_counter = 0;
    }
}

extern "C" void USM_SubmitTextPushBuffer(uint32_t pb_start, uint32_t pb_end) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (!pb_start || !pb_end || pb_end <= pb_start + 16) return;

    uint32_t tex0 = g_state.textures[0];
    uint32_t ab_tex0 = R32(0x004ABB60u);
    gpu::TextureDesc td{};
    if (ab_tex0 && ab_tex0 != tex0 && gpu::Describe(ab_tex0, td)) {
        tex0 = ab_tex0;
    }
    bool d_ok = tex0 && gpu::Describe(tex0, td);
    uint32_t pxa = (d_ok && td.data) ? td.data : 0;
    bool has_valid_tex = (pxa != 0) && (td.width > 1) && (td.height > 1);
    uint32_t pal0 = (d_ok && td.format == 0x0Bu) ? (Dev(kDevPalettes + 0) ? Dev(kDevPalettes + 0) : g_state.palettes[0]) : 0;

    uint32_t data_end = pb_end - 8;
    uint32_t p = pb_start + 8; // skip 0x417FC, 8
    int emitted = 0;
    float first_x = 0.0f, first_y = 0.0f, first_u = 0.0f, first_v = 0.0f;
    uint32_t first_col = 0;

    while (p + 4 <= data_end) {
        uint32_t head = R32(p);
        p += 4;
        if ((head & 0xE003FFFFu) != 0x40001818u) {
            break;
        }
        uint32_t dwords = (head >> 18) & 0x7FFu;
        uint32_t n_quads = dwords / 24u;
        uint32_t avail_quads = (data_end >= p) ? ((data_end - p) / 96u) : 0;
        uint32_t count = std::min(n_quads, avail_quads);

        for (uint32_t q = 0; q < count; q++) {
            const uint8_t* qp = static_cast<const uint8_t*>(HostPtr(p + q * 96u));
            if (!qp) break;
            QuadCmd::V2 v[4];
            uint8_t max_a = 0;
            bool finite_ok = true;
            for (int k = 0; k < 4; k++) {
                const uint8_t* vp = qp + k * 24;
                std::memcpy(&v[k].x, vp + 0, 4);
                std::memcpy(&v[k].y, vp + 4, 4);
                v[k].z = 0.0f;
                v[k].rhw = 1.0f;
                std::memcpy(&v[k].color, vp + 12, 4);
                std::memcpy(&v[k].u, vp + 16, 4);
                std::memcpy(&v[k].v, vp + 20, 4);
                if (!std::isfinite(v[k].x) || !std::isfinite(v[k].y) ||
                    !std::isfinite(v[k].u) || !std::isfinite(v[k].v)) {
                    finite_ok = false;
                }
                uint8_t ca = uint8_t(v[k].color >> 24);
                if (ca > max_a) max_a = ca;
            }
            if (!finite_ok || max_a == 0) continue;

            float min_x = std::min({v[0].x, v[1].x, v[2].x, v[3].x});
            float max_x = std::max({v[0].x, v[1].x, v[2].x, v[3].x});
            float min_y = std::min({v[0].y, v[1].y, v[2].y, v[3].y});
            float max_y = std::max({v[0].y, v[1].y, v[2].y, v[3].y});
            float qw = max_x - min_x;
            float qh = max_y - min_y;
            if (qw <= 0.1f || qh <= 0.1f) continue;

            if (emitted == 0) {
                first_x = min_x; first_y = min_y;
                first_u = v[0].u; first_v = v[0].v;
                first_col = v[0].color;
            }

            QuadCmd cmd{};
            cmd.item = pb_start;
            cmd.min_x = min_x;
            cmd.min_y = min_y;
            cmd.qw = qw;
            cmd.qh = qh;
            cmd.f50 = -1000.0f;
            cmd.f54 = 0;
            cmd.f58 = 0;
            cmd.f5C = 0;
            cmd.f60 = 0;
            cmd.is_text = true;
            cmd.pxa = pxa;
            cmd.fmt = td.format;
            cmd.tw = td.width;
            cmd.th = td.height;
            cmd.has_valid_tex = has_valid_tex;
            cmd.is_backdrop = !has_valid_tex;
            cmd.pal0 = pal0;
            cmd.tex0 = tex0;
            if (has_valid_tex && tex0) {
                std::memcpy(cmd.tex_hdr_backup, HostPtr(tex0), 32);
            } else {
                std::memset(cmd.tex_hdr_backup, 0, 32);
            }
            cmd.bucket = 4;
            cmd.traversal_idx = g_quad_traversal_counter++;
            // sub_00311400 emits TL(0), TR(1), BR(2), BL(3)
            cmd.tri[0] = v[0];
            cmd.tri[1] = v[1];
            cmd.tri[2] = v[2];
            cmd.tri[3] = v[0];
            cmd.tri[4] = v[2];
            cmd.tri[5] = v[3];
            g_pending_quads.push_back(cmd);
            emitted++;
        }
        p += n_quads * 96u;
    }
}

extern "C" void sub_USM_DrawQuad(X86Context& __restrict ctx, uint8_t* base) {
    (void)base;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t item = R32(ctx.esp + 4);
    const uint8_t* p = static_cast<const uint8_t*>(HostPtr(item));
    struct V { float x, y, z, rhw; uint32_t color; float u, v; };
    V verts[4];
    const uint32_t off[4] = {0x00, 0x14, 0x28, 0x3C};
    uint8_t max_alpha = 0;
    for (int i = 0; i < 4; i++) {
        std::memcpy(&verts[i].x, p + off[i] + 0x00, 4);
        std::memcpy(&verts[i].y, p + off[i] + 0x04, 4);
        verts[i].z = 0.0f;
        verts[i].rhw = 1.0f;
        std::memcpy(&verts[i].color, p + off[i] + 0x10, 4);
        std::memcpy(&verts[i].u, p + off[i] + 0x08, 4);
        std::memcpy(&verts[i].v, p + off[i] + 0x0C, 4);
        uint8_t ca = uint8_t(verts[i].color >> 24);
        if (ca > max_alpha) max_alpha = ca;
    }

    // Drop completely transparent quads (e.g., faded-out col=00FFFFFF behind active portrait)
    if (max_alpha == 0) {
        ctx.esp += 4;
        return;
    }

    uint32_t f50_u32 = R32(item + 0x50u);
    uint32_t f54 = R32(item + 0x54u);
    uint32_t f58 = R32(item + 0x58u);
    uint32_t f5C = R32(item + 0x5Cu);
    uint32_t f60 = R32(item + 0x60u);
    float f50 = 0.0f;
    std::memcpy(&f50, &f50_u32, 4);

    float min_x = std::min({verts[0].x, verts[1].x, verts[2].x, verts[3].x});
    float max_x = std::max({verts[0].x, verts[1].x, verts[2].x, verts[3].x});
    float min_y = std::min({verts[0].y, verts[1].y, verts[2].y, verts[3].y});
    float max_y = std::max({verts[0].y, verts[1].y, verts[2].y, verts[3].y});
    float qw = max_x - min_x;
    float qh = max_y - min_y;

    gpu::TextureDesc td{};
    uint32_t tex0 = 0;
    uint32_t pal0 = 0;
    uint32_t pxa = 0;
    bool has_valid_tex = false;
    if (f60 != 0) {
        tex0 = g_state.textures[0];
        uint32_t ab_tex0 = R32(0x004ABB60u);
        if (ab_tex0 && ab_tex0 != tex0 && gpu::Describe(ab_tex0, td)) {
            tex0 = ab_tex0;
        }
        bool d_ok = tex0 && gpu::Describe(tex0, td);
        pxa = (d_ok && td.data) ? td.data : 0;
        has_valid_tex = (pxa != 0) && (td.width > 1) && (td.height > 1) && (verts[0].color != 0xC0000000u);
        if (has_valid_tex && td.format == 0x0000000Bu) {
            pal0 = Dev(kDevPalettes + 0) ? Dev(kDevPalettes + 0) : g_state.palettes[0];
        }
    }

    // Clean static noise buffer (fmt == 0x12 / pxa == 0x8386C000u / tex0 == 0x005207B4u)
    if (has_valid_tex && (td.format == 0x00000012 || pxa == 0x8386C000u || tex0 == 0x005207B4u)) {
        uint32_t c0 = verts[0].color & 0x00FFFFFFu;
        if (c0 == 0x00FFFFFFu || c0 == 0) {
            ctx.esp += 4;
            return;
        } else {
            has_valid_tex = false;
            pxa = 0;
            pal0 = 0;
            tex0 = 0;
            td = {};
        }
    }

    // Filter stray spider logo watermark during 3D in-game only
    if (has_valid_tex && (pxa == 0x81BA5680u || (pxa & 0x0FFFFFFFu) == 0x01BA5680u ||
        (pxa & 0x003FFFFFu) == 0x003A5680u ||
        pxa == 0x81105580u || (pxa & 0x0FFFFFFFu) == 0x01105580u ||
        tex0 == 0x00537710u ||
        tex0 == 0xB04B34A0u || tex0 == 0xB04BBAA0u)) {
        if (g_frame_draws_3d > 20 && min_y >= 200.0f) {
            ctx.esp += 4;
            return;
        }
    }

    // In-game bottom-left artifact filter
    bool is_ingame_phase = (g_frame_draws_3d > 20);
    if (is_ingame_phase) {
        if (has_valid_tex && td.format == 0x0000000Bu && min_y >= 350.0f && min_y <= 435.0f && qh >= 40.0f && qh <= 75.0f) {
            ctx.esp += 4;
            return;
        }
        if (min_y >= 320.0f && qw >= 250.0f && qh <= 120.0f) {
            if (td.format == 0x00000012 || td.format == 0x00000006 || td.format == 0x00000007 ||
                pxa == 0x8386C000u || !has_valid_tex || (verts[0].color & 0x00FFFFFFu) == 0x00FFFFFFu ||
                (verts[0].color & 0x00FFFFFFu) == 0) {
                ctx.esp += 4;
                return;
            }
        }
    }

    // Only drop squashed font filler strip (stretched red/black artifact strip at bottom)
    float min_u = std::min({verts[0].u, verts[1].u, verts[2].u, verts[3].u});
    float max_u = std::max({verts[0].u, verts[1].u, verts[2].u, verts[3].u});
    float u_range = max_u - min_u;
    if (qh <= 10.0f && qw >= 100.0f && u_range > 0.5f) {
        ctx.esp += 4;
        return;
    }

    uint32_t pxa_phys = pxa & 0x0FFFFFFFu;
    // Drop ALL placeholder "X" sprites (fmt=0x0E 512x512, small quads) while preserving main artwork 006304DC (even during zoom-in)
    if (has_valid_tex && !is_ingame_phase && item != 0x006304DCu &&
        td.format == 0x0Eu && td.width == 512u && td.height == 512u &&
        (qw < 200.0f || qh < 200.0f)) {
        ctx.esp += 4;
        return;
    }

    // Skip accidental fullscreen font sheet dump (never affects Bink video fmt=0x24)
    if (has_valid_tex && td.format == 0x0Eu && td.width == 512u && (td.height == 256u || td.height == 512u) &&
        qw >= 500.0f && qh >= 400.0f) {
        ctx.esp += 4;
        return;
    }

    // Drop top/bottom gray menu watermark ribbons heap-independently while preserving middle skyline (f50=937.5, y=138)
    bool is_menu_watermark_ribbon = has_valid_tex && !is_ingame_phase &&
        td.format == 0x0Cu && td.width == 512u && qw >= 600.0f &&
        std::isfinite(f50) && f50 > 900.0f && f50 < 937.0f &&
        (min_y < 50.0f || min_y > 250.0f);
    if (is_menu_watermark_ribbon ||
        (has_valid_tex && (pxa_phys == 0x01325880u || pxa_phys == 0x01335980u ||
         pxa_phys == 0x0132D900u || pxa_phys == 0x01345A00u))) {
        ctx.esp += 4;
        return;
    }

    // Trigger USM_TITLE_READY when qw > 200 && qh > 200 or MenuElapsed > 90s (only if autotest enabled)
    if (touch::IsAutoTestEnabled() && ((qw > 200.0f && qh > 200.0f) || (MenuElapsed() > 90.0f))) {
        static bool _tr = false;
        if (!_tr) {
            _tr = true;
            setenv("USM_TITLE_READY", "1", 1);
            LOGE("TITLE-READY-DETECTED t=%.1f item=%08X wh=(%.0f,%.0f)", (float)MenuElapsed(), item, qw, qh);
        } else {
            setenv("USM_TITLE_READY", "1", 1);
        }
    }

    QuadCmd cmd{};
    cmd.item = item;
    cmd.min_x = min_x;
    cmd.min_y = min_y;
    cmd.qw = qw;
    cmd.qh = qh;
    cmd.f50 = std::isfinite(f50) ? f50 : 0.0f;
    // sub_003118A0 already calculated the original window Z. At the HLE
    // callsite it resides at esp+0x1C (three stdcall arguments plus item/return).
    float window_z = 0;
    const uint32_t window_z_bits = R32(ctx.esp + 0x1C);
    std::memcpy(&window_z, &window_z_bits, 4);
    cmd.has_clip_depth = gpu::DecodeUiWindowDepth(window_z, g_state.vsc[58][2], g_state.vsc[59][2], cmd.clip_depth);
    cmd.f54 = f54;
    cmd.f58 = f58;
    cmd.f5C = f5C;
    cmd.f60 = f60;
    cmd.is_text = false;
    cmd.pxa = pxa;
    cmd.fmt = td.format;
    cmd.tw = td.width;
    cmd.th = td.height;
    cmd.has_valid_tex = has_valid_tex;
    cmd.is_backdrop = !has_valid_tex;
    cmd.pal0 = pal0;
    cmd.traversal_idx = g_quad_traversal_counter++;

    // Assign bucket:
    // Bucket 1: Fullscreen background quad
    if (qw >= 600.0f && qh >= 400.0f) {
        cmd.bucket = 1;
    }
    // Bucket 2: Wide textured horizontal comic strip ribbons (untextured menu bars use f50 in bucket 3)
    else if (has_valid_tex && qw >= 600.0f && qh < 400.0f) {
        cmd.bucket = 2;
    }
    // Bucket 3: All other h304 UI panels, Logo (006304DC), Menu selection bars, HUD portraits/bars
    else {
        cmd.bucket = 3;
    }

    cmd.tex0 = tex0;
    if (has_valid_tex && cmd.tex0) {
        std::memcpy(cmd.tex_hdr_backup, HostPtr(cmd.tex0), 32);
    } else {
        std::memset(cmd.tex_hdr_backup, 0, 32);
    }

    cmd.tri[0] = *(QuadCmd::V2*)&verts[0];
    cmd.tri[1] = *(QuadCmd::V2*)&verts[1];
    cmd.tri[2] = *(QuadCmd::V2*)&verts[3];
    cmd.tri[3] = *(QuadCmd::V2*)&verts[0];
    cmd.tri[4] = *(QuadCmd::V2*)&verts[3];
    cmd.tri[5] = *(QuadCmd::V2*)&verts[2];

    g_pending_quads.push_back(cmd);

    ctx.esp += 4;  // emulate ret
}

static void DrawPushedPrimitive(uint32_t prim, const std::vector<uint32_t>& vertices) {
    uint32_t stride = VertexBytes();
    uint32_t bytes = uint32_t(vertices.size()) * 4;
    if (stride && bytes % stride == 0) {
        DrawUp(prim, bytes / stride, vertices.data(), stride);
    } else {
        LOG_FIRST(8, "d3d: EndPush primitive %u dropped, %u bytes of vertices of %u", prim, bytes, stride);
    }
}

// BeginPush(dwords) hands out room for raw hardware commands, EndPush(end) runs what the title wrote there:
// a primitive between two begin/end writes with its vertices inline, any other method as a simple state.
// USM push-buffer quad forwarder (guideline 3, 1 Nov 2026).
// Called from 0x40A070 hook with pointer to 4 vertices in screen pixel coords.
// Each vertex: float x, y, z, uint32_t color, float uv (5 dwords, from NV097 inline array).
extern "C" void sub_USM_DrawPbQuad(X86Context& __restrict ctx, uint8_t* base) {
    (void)base;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t vptr = R32(ctx.esp); // pointer to block (pushed directly, no ret addr)
    const uint8_t* p = static_cast<const uint8_t*>(HostPtr(vptr));
    if (!p) return;
    struct V { float x, y, z, rhw; uint32_t color; float u, v; };
    // Loop through ALL 40601818 packets in block (guideline 1: not just first quad).
    // Block: [000417FC 00000008] [40601818 quad1] [40601818 quad2] ... [000417FC 00000000]
    const uint32_t* dw = reinterpret_cast<const uint32_t*>(p);
    int quad_count = 0;
    // Skip initial 000417FC 00000008 (2 dwords)
    int idx = 2;
    // Max 16 quads per block (safety limit)
    for (int q = 0; q < 16; q++) {
        if (dw[idx] == 0x000417FCu && dw[idx+1] == 0x00000000u) break; // End marker
        if (dw[idx] != 0x40601818u) break; // Not a quad packet, stop
        // Parse 4 vertices at dw[idx+1] (24 dwords = 96 bytes, 6 dwords/vertex stride)
        V verts[4];
        const uint8_t* vbase = reinterpret_cast<const uint8_t*>(&dw[idx+1]);
        for (int i = 0; i < 4; i++) {
            const uint8_t* vp = vbase + i * 24; // 6 dwords stride
            memcpy(&verts[i].x, vp + 0, 4);
            memcpy(&verts[i].y, vp + 4, 4);
            memcpy(&verts[i].z, vp + 8, 4);
            verts[i].rhw = 1.0f; // Insert RHW (push buffer has XYZ, not XYZRHW)
            memcpy(&verts[i].color, vp + 12, 4);
            memcpy(&verts[i].u, vp + 16, 4);
            verts[i].v = 0.0f;
        }
        quad_count++;
        idx += 1 + 24; // 1 header dword + 24 data dwords
    }
}

HLE_STDCALL(D3DDevice_BeginPush, 1) {
    g_cnt_push++;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_push_begin = ScratchPush(a[0] * 4);
    return g_push_begin;
}

HLE_STDCALL(D3DDevice_EndPush, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    static std::vector<uint32_t> vertices;
    uint32_t prim = 0;
    uint32_t end = a[0];
    for (uint32_t p = g_push_begin; g_push_begin && p + 4 <= end;) {
        // count in bits 18 to 28, bit 30 keeps the method for every value
        uint32_t head = R32(p);
        uint32_t method = head & 0x1FFC;
        uint32_t n = (head >> 18) & 0x7FF;
        p += 4;
        if ((head & 0xA0030003) || n * 4 > end - p) {  // anything but a method header
            LOG_FIRST(8, "d3d: EndPush stops at command %08X, %u bytes before the end", head, end - p);
            break;
        }
        for (uint32_t i = 0; i < n; i++, p += 4) {
            uint32_t m = head & 0x40000000 ? method : method + i * 4;
            uint32_t v = R32(p);
            if (m == kMInlineArray) {
                if (prim) vertices.push_back(v);
            } else if (m != kMBeginEnd) {
                if (m >> 2 < g_state.simple.size()) g_state.simple[m >> 2] = v;
            } else if (v) {
                prim = v;
                vertices.clear();
            } else if (prim) {
                g_cnt_pushdraw++; DrawPushedPrimitive(prim, vertices);
                prim = 0;
            }
        }
    }
    g_push_begin = 0;
    ScratchPush();
    return a[0];
}

// frame buffer compression tiles are the console's memory controller's business
HLE_STDCALL(D3DDevice_SetTile, 2) { return 0; }

HLE_STDCALL(D3DDevice_Begin, 1) {
    g_cnt_begin++;
    LOG_FIRST(4, "d3d: Begin/End immediate mode is not supported");
    return 0;
}
// the library's End pushes the end of the primitive, here it is drawn
HLE_STDCALL(D3DDevice_End, 0) {
    g_cnt_end++;
    XDK_REQUIRE("d3d", XDK_KEY(CDevice_Flags));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Walk(Dev(kDevPush));
    EndPrimitive();
    SetDev(XDK_CDevice_Flags, Dev(XDK_CDevice_Flags) & ~0x1800u);
    return 0;
}

// [[hook]] behind an End the title inlined
void EndImmediate(X86Context&, uint8_t*) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Walk(Dev(kDevPush));
}
