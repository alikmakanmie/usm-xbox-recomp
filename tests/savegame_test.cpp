// Run from repo: c++ -std=c++20 -Wall -Wextra -Werror -I sdk/runtime tests/savegame_test.cpp sdk/runtime/kernel/crypto.cpp -pthread -o /path/savegame_test
#include <cassert>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <unordered_map>
#include "../sdk/runtime/kernel/crypto.h"
#include "../sdk/runtime/kernel/files.cpp"

namespace kernel {
uint8_t* g_base;
static std::unordered_map<uint32_t, ObjectRef> handles;
static uint32_t next_handle = 4;
void RegisterExport(uint32_t, const char*, KernelFn) {}
uint32_t NewHandle(ObjectRef obj) { auto h = next_handle++; handles[h] = std::move(obj); return h; }
ObjectRef FromHandle(uint32_t h) { auto i = handles.find(h); return i == handles.end() ? nullptr : i->second; }
bool CloseHandle(uint32_t h) { return handles.erase(h) != 0; }
int32_t SetEvent(Object&) { return 0; }
int32_t ResetEvent(Object&) { return 0; }
Thread* Current() { return nullptr; }
void QueueApc(Thread&, uint32_t, uint32_t, uint32_t, uint32_t) {}
const Disc* MountedDisc() { return nullptr; }
const Disc::Entry* Disc::Find(const std::vector<std::string>&) const { return nullptr; }
uint32_t Disc::Read(const Entry&, uint64_t, void*, uint32_t) const { return 0; }
}
namespace mem { bool IsCommitted(uint32_t) { return false; } }
namespace logx {
void Write(Level, const char* fmt, ...) { va_list a; va_start(a, fmt); std::vfprintf(stderr, fmt, a); std::fputc('\n', stderr); va_end(a); }
}

int main(int argc, char** argv) {
    namespace fs = std::filesystem;
    using namespace kernel;
    std::vector<uint8_t> memory(1 << 20);
    g_base = memory.data();
    const char* tmp = std::getenv("TMPDIR");
    auto root = fs::path(tmp ? tmp : ".") / "usm-savegame-test";
    fs::create_directories(root / "disc");
    MountDefaults((root / "disc").string(), (root / "hdd").string());
    const std::string selected = argc > 1 ? argv[1] : "mapping";
    if (selected == "mapping") {
        const auto mapped = ResolvePath("E:\\UDATA\\41560035", 0);
        std::cerr << "mapping E: host=" << mapped << '\n';
        assert(mapped == (root / "hdd/E/UDATA/41560035").string());
        CreateSymbolicLink("\\??\\U:", "\\Device\\Harddisk0\\Partition1\\UDATA\\41560035");
        fs::create_directories(root / "hdd/E/UDATA/41560035/SaveSlot");
        std::ofstream(root / "hdd/E/UDATA/41560035/SaveSlot/SaveMeta.xbx") << "payload";
        const auto meta = ResolvePath("u:\\saveslot\\savemeta.XBX", 0);
        assert(meta == (root / "hdd/E/UDATA/41560035/SaveSlot/SaveMeta.xbx").string());
        assert(QuerySymbolicLink("\\??\\D:") == "\\Device\\CdRom0");
        assert(ResolvePath("\\Device\\Harddisk0\\Partition1\\UDATA\\41560035", 0) == mapped);
    } else if (selected == "capacity") {
        X86Context ctx{}; ctx.esp = 0x100;
        W32(0x104, 0); W32(0x108, 0x200); W32(0x10c, 0x300); W32(0x110, 0x40); W32(0x114, 3);
        assert(kimpl_NtQueryVolumeInformationFile(ctx, Args{ctx}) == kSuccess);
        const uint64_t free = R64(0x308) * R32(0x310) * R32(0x314);
        std::cerr << "volume free=" << free << '\n';
        assert(free > 0 && free <= 0x7fff0000ULL);
    } else if (selected == "flush") {
        CreateSymbolicLink("\\??\\U:", "\\Device\\Harddisk0\\Partition1\\UDATA\\41560035");
        fs::create_directories(root / "hdd/E/UDATA/41560035/Slot");
        const std::string guest = "U:\\Slot\\Progress.bin";
        std::memcpy(HostPtr(0x500), guest.c_str(), guest.size());
        W16(0x400, uint16_t(guest.size())); W32(0x404, 0x500);
        W32(0x300, 0); W32(0x304, 0x400);
        X86Context ctx{}; ctx.esp = 0x100;
        const uint32_t create[] = {0x200, 0xC0100080, 0x300, 0x220, 0, 0x80, 3, 2, 0x40};
        for (size_t i = 0; i < std::size(create); ++i) W32(0x104 + uint32_t(i) * 4, create[i]);
        assert(kimpl_NtCreateFile(ctx, Args{ctx}) == kSuccess);
        const uint32_t h = R32(0x200);
        std::memcpy(HostPtr(0x600), "saved", 5);
        const uint32_t write[] = {h, 0, 0, 0, 0x220, 0x600, 5, 0};
        for (size_t i = 0; i < std::size(write); ++i) W32(0x104 + uint32_t(i) * 4, write[i]);
        assert(kimpl_NtWriteFile(ctx, Args{ctx}) == kSuccess);
        // Independent reader while the guest handle remains open: completed writes must be visible.
        assert(fs::file_size(root / "hdd/E/UDATA/41560035/Slot/Progress.bin") == 5);
        W32(0x104, h); W32(0x108, 0x220);
        assert(kimpl_NtFlushBuffersFile(ctx, Args{ctx}) == kSuccess);
        assert(CloseHandle(h));
        W32(0x104, h);
        assert(kimpl_NtFlushBuffersFile(ctx, Args{ctx}) == kInvalidHandle);
    } else if (selected == "signature") {
        // RFC 2202 test case 1; verify SHA-1 HMAC and multipart concatenation.
        uint8_t key[20]; std::fill(std::begin(key), std::end(key), uint8_t(0x0b));
        const uint8_t message[] = "Hi There";
        const uint8_t part_a[] = "Hi ";
        const uint8_t part_b[] = "There";
        const uint8_t expected[] = {0xb6,0x17,0x31,0x86,0x55,0x05,0x72,0x64,0xe2,0x8b,
                                    0xc0,0xb6,0xfb,0x37,0x8c,0x8e,0xf1,0x46,0xbe,0x00};
        uint8_t whole[20], split[20], repeat[20];
        crypto::Hmac(key, sizeof(key), message, sizeof(message) - 1, nullptr, 0, whole);
        crypto::Hmac(key, sizeof(key), part_a, sizeof(part_a) - 1, part_b, sizeof(part_b) - 1, split);
        crypto::Hmac(key, sizeof(key), message, sizeof(message) - 1, nullptr, 0, repeat);
        assert(std::equal(std::begin(whole), std::end(whole), std::begin(expected)));
        assert(std::equal(std::begin(split), std::end(split), std::begin(expected)));
        assert(std::equal(std::begin(repeat), std::end(repeat), std::begin(expected)));
    } else if (selected == "overlapped") {
        CreateSymbolicLink("\\??\\U:", "\\Device\\Harddisk0\\Partition1\\UDATA\\41560035");
        const auto title = root / "hdd/E/UDATA/41560035";
        fs::create_directories(title);
        std::ofstream(title / "Save.bin", std::ios::binary) << "abcd";
        X86Context ctx{}; ctx.esp = 0x100;
        auto call = [&](auto func, std::initializer_list<uint32_t> args) {
            uint32_t at = 0x104;
            for (auto value : args) { W32(at, value); at += 4; }
            return func(ctx, Args{ctx});
        };
        const std::string guest = "u:\\sAvE.BIN";
        std::memcpy(HostPtr(0x500), guest.data(), guest.size());
        W16(0x400, uint16_t(guest.size())); W32(0x404, 0x500);
        W32(0x300, 0); W32(0x304, 0x400);
        const uint32_t event = NewHandle(std::make_shared<Object>(ObjType::Event));
        for (const uint32_t options : {0x40u, 0x60u}) {
            assert(call(kimpl_NtCreateFile, {0x200, 0x80100080, 0x300, 0x220, 0, 0x80, 3, 1, options}) == kSuccess);
            const uint32_t handle = R32(0x200);
            W64(0x240, 0); W32(0x220, kPending);
            const auto status = call(kimpl_NtReadFile, {handle, event, 0, 0, 0x220, 0x600, 4, 0x240});
            assert(R32(0x220) == kSuccess && R32(0x224) == 4);
            assert(std::memcmp(HostPtr(0x600), "abcd", 4) == 0);
            assert(status == (options == 0x40 ? kPending : kSuccess));
            W64(0x240, 4);
            assert(call(kimpl_NtReadFile, {handle, event, 0, 0, 0x220, 0x600, 4, 0x240}) == kEndOfFile);
            assert(R32(0x220) == kEndOfFile && R32(0x224) == 0);
            assert(CloseHandle(handle));
        }
        assert(CloseHandle(event));
    } else if (selected == "cycle") {
        // Exercise the same NT file APIs used by the title: create, signed write, flush,
        // reopen, full readback, signature validation, and deletion.
        X86Context ctx{}; ctx.esp = 0x100;
        CreateSymbolicLink("\\??\\U:", "\\Device\\Harddisk0\\Partition1\\UDATA\\41560035");
        auto set_object = [&](const std::string& guest) {
            std::memcpy(HostPtr(0x500), guest.data(), guest.size());
            W16(0x400, uint16_t(guest.size())); W32(0x404, 0x500);
            W32(0x300, 0); W32(0x304, 0x400);
        };
        auto call = [&](auto func, std::initializer_list<uint32_t> args) {
            uint32_t at = 0x104;
            for (auto value : args) { W32(at, value); at += 4; }
            return func(ctx, Args{ctx});
        };
        const std::string slot = "U:\\\\CycleSlot";
        fs::create_directories(root / "hdd/E/UDATA/41560035");
        set_object(slot);
        assert(call(kimpl_NtCreateFile, {0x200, 0xC0100080, 0x300, 0x220, 0, 0x80, 3, 2, 0x21}) == kSuccess);
        assert(CloseHandle(R32(0x200)));

        set_object(slot + "\\\\Progress.bin");
        assert(call(kimpl_NtCreateFile, {0x200, 0xC0100080, 0x300, 0x220, 0, 0x80, 3, 2, 0x60}) == kSuccess);
        const uint32_t writer = R32(0x200);
        for (uint32_t i = 0; i < 0x7FE0; ++i) G<uint8_t>(0x10000 + i) = uint8_t(i * 37 + 11);
        std::memset(HostPtr(0x10000 + 0x7FF4), 0xA5, 12);
        uint8_t key[16]{}, expected[20];
        crypto::Hmac(key, sizeof(key), static_cast<uint8_t*>(HostPtr(0x10000)), 0x7FE0, nullptr, 0, expected);
        std::memcpy(HostPtr(0x10000 + 0x7FE0), expected, sizeof(expected));
        assert(call(kimpl_NtWriteFile, {writer, 0, 0, 0, 0x220, 0x10000, 0x8000, 0}) == kSuccess);
        assert(R32(0x224) == 0x8000);
        assert(fs::file_size(root / "hdd/E/UDATA/41560035/CycleSlot/Progress.bin") == 0x8000);
        assert(call(kimpl_NtFlushBuffersFile, {writer, 0x220}) == kSuccess);
        assert(CloseHandle(writer));

        set_object(slot + "\\\\Progress.bin");
        assert(call(kimpl_NtCreateFile, {0x200, 0x80100080, 0x300, 0x220, 0, 0x80, 3, 1, 0x60}) == kSuccess);
        const uint32_t reader = R32(0x200);
        std::memset(HostPtr(0x20000), 0, 0x8000);
        assert(call(kimpl_NtReadFile, {reader, 0, 0, 0, 0x220, 0x20000, 0x8000, 0}) == kSuccess);
        assert(R32(0x224) == 0x8000);
        assert(std::memcmp(HostPtr(0x10000), HostPtr(0x20000), 0x8000) == 0);
        uint8_t actual[20];
        crypto::Hmac(key, sizeof(key), static_cast<uint8_t*>(HostPtr(0x20000)), 0x7FE0, nullptr, 0, actual);
        assert(std::memcmp(actual, HostPtr(0x20000 + 0x7FE0), sizeof(actual)) == 0);
        G<uint8_t>(0x20000 + 123) ^= 1;
        crypto::Hmac(key, sizeof(key), static_cast<uint8_t*>(HostPtr(0x20000)), 0x7FE0, nullptr, 0, actual);
        assert(std::memcmp(actual, HostPtr(0x20000 + 0x7FE0), sizeof(actual)) != 0);
        assert(CloseHandle(reader));

        set_object(slot + "\\\\Progress.bin");
        assert(call(kimpl_NtDeleteFile, {0x300}) == kSuccess);
        set_object(slot);
        assert(call(kimpl_NtDeleteFile, {0x300}) == kSuccess);
        assert(!fs::exists(root / "hdd/E/UDATA/41560035/CycleSlot"));
    } else { return 2; }
    handles.clear();
    fs::remove_all(root);
    std::cout << "PASS " << selected << '\n';
}
