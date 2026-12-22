// SPDX-License-Identifier: GPL-2.0-only
// A pretended game for tests/host_test.c. It is linked against fake_sdk.cpp.
typedef unsigned int u32; typedef unsigned long u64; typedef int s32;
extern "C" { __attribute__((visibility("hidden"))) char npModuleObject[0x400] = {1}; }
namespace nn {
namespace os { struct SystemEventType { u64 v[9]; }; bool TryWaitSystemEvent(SystemEventType*); void ClearSystemEvent(SystemEventType*); void DestroySystemEvent(SystemEventType*); }
namespace nfp {
struct DeviceHandle { u64 id; };
struct ModelInfo { unsigned char b[0x40]; };
struct TagInfo { unsigned char b[0x58]; };
u32 GetTagInfo(TagInfo*, const DeviceHandle&);
enum ModelType : u32 {}; enum MountTarget : u32 {}; enum DeviceState : u32 {}; enum State : u32 {};
struct Wide { u64 v[5]; };
extern int g_data;
u32 Initialize(); State GetState(); DeviceState GetDeviceState(const DeviceHandle&);
u32 ListDevices(DeviceHandle*, s32*, s32); u32 StartDetection(const DeviceHandle&);
u32 Mount(const DeviceHandle&, ModelType, MountTarget); u32 GetModelInfo(ModelInfo*, const DeviceHandle&);
struct CommonInfo { unsigned char b[0x40]; }; struct RegisterInfo { unsigned char b[0x100]; };
u32 Mount(const DeviceHandle&, ModelType); struct ApplicationAreaCreateInfo { u32 id; u32 pad; const void* data; u32 size; unsigned char r[0x30]; }; struct ExtendedApplicationAreaInfo { u32 size; unsigned char r[0x3C]; };
u32 CreateApplicationArea(const DeviceHandle&, const ApplicationAreaCreateInfo&); u32 GetApplicationArea(void*, u64*, const DeviceHandle&, u64);
u32 SetApplicationArea(const DeviceHandle&, const void*, u64); u32 GetExtendedApplicationAreaInfo(ExtendedApplicationAreaInfo*, const DeviceHandle&);
u32 GetExtendedApplicationArea(void*, u64*, const DeviceHandle&, u64); u32 SetExtendedApplicationArea(const DeviceHandle&, const void*, u64); u32 Flush(const DeviceHandle&);
u32 GetCommonInfo(CommonInfo*, const DeviceHandle&); u32 GetRegisterInfo(RegisterInfo*, const DeviceHandle&); u32 OpenApplicationArea(const DeviceHandle&, u32);
u32 AttachActivateEvent(os::SystemEventType*, const DeviceHandle&);
u32 AttachDeactivateEvent(os::SystemEventType*, const DeviceHandle&);
u32 StopDetection(const DeviceHandle&); u32 Unmount(const DeviceHandle&); void Finalize(); u32 GetNpadId(u32*, const DeviceHandle&);
Wide NewFunction(double, float, u64, u64, u64, u64, u64, u64, u64, u64, u64, u64);
}
namespace ro { struct Module { u64 v[0x28]; }; u32 LoadModule(Module*, const void*, void*, u64, s32); }
namespace nfc { double Ratio(double, double); }
namespace hid { int Other(int); }
}
using namespace nn::nfp;
// Waits for an event, for a second at most.
static bool waitEvent(nn::os::SystemEventType* e) {
    u64 hz, start, now; asm volatile("mrs %0, cntfrq_el0" : "=r"(hz)); asm volatile("isb; mrs %0, cntvct_el0" : "=r"(start));
    do { if (nn::os::TryWaitSystemEvent(e)) return true; asm volatile("isb; mrs %0, cntvct_el0" : "=r"(now)); } while (now - start < hz);
    return false;
}
// Polls until a figure is found, for a second at most.
static bool waitFound(const DeviceHandle& h) {
    u64 hz, start, now; asm volatile("mrs %0, cntfrq_el0" : "=r"(hz)); asm volatile("isb; mrs %0, cntvct_el0" : "=r"(start));
    do { if (u32(GetDeviceState(h)) == 2) return true; asm volatile("isb; mrs %0, cntvct_el0" : "=r"(now)); } while (now - start < hz);
    return false;
}
typedef u32 (*Start)(const DeviceHandle&);
__attribute__((visibility("hidden"))) Start volatile g_start = StartDetection; // An ABS64 relocation.
// 0 if everything came back right, else the number of the failed check.
extern "C" __attribute__((visibility("default"))) u64 gameRun() {
    DeviceHandle h[2] = {}; s32 n = 0; nn::os::SystemEventType event = {};
    if (Initialize()) return 1;
    if (u32(GetState()) != 1) return 2;
    if (ListDevices(h, &n, 0) != 0x8073) return 3;
    if (ListDevices(h, &n, 2) || n != 1 || h[0].id != 0x1234) return 4;
    if (AttachActivateEvent(&event, h[0]) || !event.v[0]) return 5;
    ModelInfo m = {};
    if (GetModelInfo(&m, h[0]) != 0x9273) return 6;
    if (g_start(h[0])) return 7;
    for (int i = 0; i < 1000; i++) if (u32(GetDeviceState(h[0])) != 2) return 8;
    if (Mount(h[0], ModelType(0), MountTarget(1))) return 9;
    if (u32(GetDeviceState(h[0])) != 4) return 10;
    if (GetModelInfo(&m, h[0])) return 11;
    for (int i = 0; i < 0x40; i++) if (m.b[i] != (unsigned char)(i * 3 + 1)) return 12;
    Wide w = NewFunction(2.5, 1.5f, 3, 5, 0x100, 0x20, 4, 8, 16, 7, 6, 5);
    if (w.v[0] != 13 || w.v[1] != 6 || w.v[2] != 0x124 || w.v[3] != 24 || w.v[4] != 7065) return 13;
    if (nn::nfc::Ratio(1.0, 4.0) != 0.25) return 14;
    if (nn::hid::Other(41) != 42) return 15;
    if (g_data != 77) return 16;
    if (StopDetection(h[0])) return 17;
    return 0;
}
// One scan as Bananza does it (nfp-probe's log of a real console). Returns 0
// with the figure's ModelInfo in out, or the number of the failed step.
extern "C" __attribute__((visibility("default"))) u64 gameScan(unsigned char* out, bool cancel) {
    static nn::os::SystemEventType on, off; // The same objects for every scan.
    DeviceHandle h[8] = {}; s32 n = 0; u32 npad = 0; ModelInfo m;
    for (int i = 0; i < 0x40; i++) m.b[i] = 0xEE;
    if (ListDevices(h, &n, 8) || n != 1) return 1;
    if (GetNpadId(&npad, h[0]) || npad != 0x20) return 2;
    if (AttachActivateEvent(&on, h[0]) || AttachDeactivateEvent(&off, h[0])) return 3;
    if (nn::os::TryWaitSystemEvent(&on)) return 4;
    if (StartDetection(h[0])) return 5;
    if (cancel) { if (StopDetection(h[0])) return 6; nn::os::DestroySystemEvent(&on); nn::os::DestroySystemEvent(&off); return 0; }
    if (!waitEvent(&on) || nn::os::TryWaitSystemEvent(&on)) return 7;
    if (nn::os::TryWaitSystemEvent(&off)) return 8;
    if (Mount(h[0], ModelType(0), MountTarget(1))) return 9;
    if (GetModelInfo(&m, h[0])) return 10;
    if (u32(GetDeviceState(h[0])) != 4) return 11;
    if (Unmount(h[0])) return 12;
    if (u32(GetDeviceState(h[0])) != 2 || nn::os::TryWaitSystemEvent(&off)) return 13; // Still there.
    if (StopDetection(h[0])) return 14;
    nn::os::DestroySystemEvent(&on); nn::os::DestroySystemEvent(&off);
    for (int i = 0; i < 0x40; i++) out[i] = m.b[i];
    return 0;
}
// A scan without events, as Longshot's notes say Ocarina of Time does it.
extern "C" __attribute__((visibility("default"))) u64 gamePoll(unsigned char* model, unsigned char* tag) {
    DeviceHandle h[8] = {}; s32 n = 0; ModelInfo m; TagInfo t;
    if (ListDevices(h, &n, 8) || n != 1) return 1;
    if (StartDetection(h[0])) return 2;
    if (!waitFound(h[0])) return 3;
    if (GetTagInfo(&t, h[0])) return 4;
    if (Mount(h[0], ModelType(0), MountTarget(1))) return 5;
    if (GetModelInfo(&m, h[0])) return 6;
    if (StopDetection(h[0])) return 7;
    if (u32(GetDeviceState(h[0])) != 0) return 8;
    for (int i = 0; i < 0x40; i++) model[i] = m.b[i];
    for (int i = 0; i < 0x58; i++) tag[i] = t.b[i];
    return 0;
}
// Hyrule Warriors: Age of Imprisonment, as logged: the events once when its
// screen opens, then a stop, then any number of scans. The real service and
// the event must both say that a figure is there.
static nn::os::SystemEventType g_on, g_off;
extern "C" __attribute__((visibility("default"))) u64 gameOpen() {
    DeviceHandle h[9] = {}; s32 n = 0;
    if (Initialize() || ListDevices(h, &n, 9) || n != 1) return 1;
    if (AttachActivateEvent(&g_on, h[0]) || AttachDeactivateEvent(&g_off, h[0])) return 2;
    if (StopDetection(h[0]) != 0x9273) return 3;
    if (u32(GetDeviceState(h[0])) != 0) return 4;
    return 0;
}
extern "C" __attribute__((visibility("default"))) u64 gameNext(unsigned char* model, bool need_event) {
    DeviceHandle h[9] = {}; s32 n = 0; ModelInfo m; TagInfo t;
    if (ListDevices(h, &n, 9) || StartDetection(h[0])) return 5;
    if (!waitFound(h[0])) return 6;
    if (need_event && !waitEvent(&g_on)) return 7;
    if (GetTagInfo(&t, h[0]) || Mount(h[0], ModelType(0), MountTarget(1)) || GetModelInfo(&m, h[0])) return 8;
    if (Unmount(h[0]) || StopDetection(h[0])) return 9;
    if (u32(GetDeviceState(h[0])) != 0) return 10;
    for (int i = 0; i < 0x40; i++) model[i] = m.b[i];
    return 0;
}
// Mario Tennis Fever, as logged: starts once and waits for the event alone.
extern "C" __attribute__((visibility("default"))) u64 gameWait() {
    DeviceHandle h[9] = {}; s32 n = 0;
    return ListDevices(h, &n, 9) || StartDetection(h[0]) ? 1 : 0;
}
extern "C" __attribute__((visibility("default"))) u64 gameRead(unsigned char* model) {
    DeviceHandle h[9] = {}; s32 n = 0; ModelInfo m;
    if (ListDevices(h, &n, 9) || !waitEvent(&g_on)) return 2;
    if (Mount(h[0], ModelType(0), MountTarget(1)) || GetModelInfo(&m, h[0]) || Unmount(h[0]) || StopDetection(h[0])) return 3;
    for (int i = 0; i < 0x40; i++) model[i] = m.b[i];
    return 0;
}
extern "C" __attribute__((visibility("default"))) u64 gameReadOnly(unsigned char* model) {
    DeviceHandle h[9] = {}; s32 n = 0; ModelInfo m;
    if (ListDevices(h, &n, 9) || !waitEvent(&g_on) || Mount(h[0], ModelType(0), MountTarget(1)) || GetModelInfo(&m, h[0])) return 1;
    for (int i = 0; i < 0x40; i++) model[i] = m.b[i];
    return 0;
}
// As it goes on after the read, without an unmount, until the figure is lifted off.
extern "C" __attribute__((visibility("default"))) u64 gameReadHeld(unsigned char* model, bool lifts) {
    DeviceHandle h[9] = {}; s32 n = 0; ModelInfo m;
    if (ListDevices(h, &n, 9) || !waitEvent(&g_on)) return 2;
    if (Mount(h[0], ModelType(0), MountTarget(1)) || GetModelInfo(&m, h[0])) return 3;
    for (int i = 0; i < 0x40; i++) model[i] = m.b[i];
    const bool off = waitEvent(&g_off);
    if (off != lifts) return 4;
    if (lifts && (u32(GetDeviceState(h[0])) != 3 || GetModelInfo(&m, h[0]) != 0xC273)) return 5;
    return lifts && StopDetection(h[0]) ? 6 : 0;
}
extern "C" __attribute__((visibility("default"))) u32 gameCancel() {
    DeviceHandle h[9] = {}; s32 n = 0; ListDevices(h, &n, 9); const u32 r = StopDetection(h[0]);
    nn::os::DestroySystemEvent(&g_on); nn::os::DestroySystemEvent(&g_off); return r;
}
extern "C" __attribute__((visibility("default"))) u32 gameLoad(const void* nro) {
    static nn::ro::Module module; return nn::ro::LoadModule(&module, nro, nullptr, 0x1234, 1);
}
extern "C" __attribute__((visibility("default"))) void gameEnd() { Finalize(); }

// One scan as Kirby Air Riders does it: with the saved data.
extern "C" __attribute__((visibility("default"))) u64 gameFull(unsigned char* common, unsigned char* model) {
    DeviceHandle h[9] = {}; s32 n = 0; ModelInfo m; TagInfo t; CommonInfo c; RegisterInfo r;
    if (ListDevices(h, &n, 9) || StartDetection(h[0]) || !waitFound(h[0]) || GetTagInfo(&t, h[0])) return 1;
    if (Mount(h[0], ModelType(0), MountTarget(1)) || Unmount(h[0]) || Mount(h[0], ModelType(0))) return 2;
    if (GetCommonInfo(&c, h[0]) || GetModelInfo(&m, h[0])) return 3;
    if (GetRegisterInfo(&r, h[0]) != 0xF073 || OpenApplicationArea(h[0], 1) != 0x10073) return 4;
    for (int i = 0; i < 0x40; i++) common[i] = c.b[i], model[i] = m.b[i];
    return StopDetection(h[0]) ? 5 : 0;
}

// Pragmata, as logged: it clears its event once detection has started, then waits for it.
extern "C" __attribute__((visibility("default"))) u64 gamePragmata(unsigned char* model) {
    static nn::os::SystemEventType on, off;
    DeviceHandle h[9] = {}; s32 n = 0; ModelInfo m; TagInfo t;
    if (ListDevices(h, &n, 9) || AttachActivateEvent(&on, h[0]) || AttachDeactivateEvent(&off, h[0])) return 1;
    if (u32(GetDeviceState(h[0])) != 0 || StartDetection(h[0])) return 2;
    nn::os::ClearSystemEvent(&on);
    if (!waitEvent(&on) || u32(GetDeviceState(h[0])) != 2) return 3;
    if (GetTagInfo(&t, h[0]) || Mount(h[0], ModelType(0), MountTarget(1)) || GetModelInfo(&m, h[0]) || StopDetection(h[0])) return 4;
    nn::os::DestroySystemEvent(&on); nn::os::DestroySystemEvent(&off);
    for (int i = 0; i < 0x40; i++) model[i] = m.b[i];
    return 0;
}

// Kirby Air Riders with a set-up figure, as logged: its data is created the first time, then read
// and written. Returns 0, with the owner, the data and the extended data it read before writing.
extern "C" __attribute__((visibility("default"))) u64 gameKirby(unsigned char* owner, unsigned char* area, unsigned char* extended, unsigned char mark) {
    DeviceHandle h[9] = {}; s32 n = 0; TagInfo t; CommonInfo c; ModelInfo m; RegisterInfo r = {};
    if (ListDevices(h, &n, 9) || StartDetection(h[0]) || !waitFound(h[0]) || GetTagInfo(&t, h[0])) return 1;
    if (Mount(h[0], ModelType(0)) || GetCommonInfo(&c, h[0]) || GetModelInfo(&m, h[0]) || GetRegisterInfo(&r, h[0])) return 2;
    for (int i = 0; i < 0x100; i++) owner[i] = r.b[i];
    u32 rc = OpenApplicationArea(h[0], 0x42c40700);
    if (rc == 0x10073) {
        static unsigned char first[0xd8]; for (int i = 0; i < 0xd8; i++) first[i] = (unsigned char)(0xC0 + i);
        ApplicationAreaCreateInfo ci = {0x42c40700, 0, first, 0xd8, {}};
        if (CreateApplicationArea(h[0], ci) || CreateApplicationArea(h[0], ci) != 0x15073) return 3;
        rc = OpenApplicationArea(h[0], 0x42c40700);
    }
    if (rc || OpenApplicationArea(h[0], 0x1111) != 0x13073) return 4;
    u64 size = 0; ExtendedApplicationAreaInfo e = {};
    if (GetApplicationArea(area, &size, h[0], 0xd8) || size != 0xd8) return 5;
    if (GetExtendedApplicationAreaInfo(&e, h[0]) || e.size != 0x60) return 6;
    if (GetExtendedApplicationArea(extended, &size, h[0], 0x60) || size != 0x60) return 7;
    unsigned char next[0xd8], more[0x60];
    for (int i = 0; i < 0xd8; i++) next[i] = (unsigned char)(mark + i);
    for (int i = 0; i < 0x60; i++) more[i] = (unsigned char)(mark ^ i);
    if (SetApplicationArea(h[0], next, 0xd8) || SetExtendedApplicationArea(h[0], more, 0x60) || Flush(h[0])) return 8;
    return Unmount(h[0]) || StopDetection(h[0]) ? 9 : 0;
}
