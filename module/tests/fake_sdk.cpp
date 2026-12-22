// SPDX-License-Identifier: GPL-2.0-only
// A pretended SDK for tests/host_test.c: functions with the real SDK's names.
// It is not Nintendo's code; each one only writes values the test can check.
typedef unsigned int u32; typedef unsigned long u64; typedef int s32;
extern "C" { __attribute__((visibility("hidden"))) char npModuleObject[0x400] = {1}; }
extern "C" __attribute__((visibility("hidden"))) char __module_start[];
namespace nn {
namespace os {
enum EventClearMode : u32 {};
struct SystemEventType { u64 state; unsigned char signalled; unsigned char rest[0x3F]; };
u32 CreateSystemEvent(SystemEventType* e, EventClearMode, bool ipc) {
    if (ipc) __builtin_trap(); // svcCreateEvent: the kernel ends a game that calls it.
    e->state = 1; e->signalled = 0; return 0;
}
void SignalSystemEvent(SystemEventType* e) { if (!e->state) __builtin_trap(); __atomic_store_n(&e->signalled, 1, __ATOMIC_RELEASE); }
void ClearSystemEvent(SystemEventType* e) { if (!e->state) __builtin_trap(); __atomic_store_n(&e->signalled, 0, __ATOMIC_RELEASE); }
struct ThreadType { void (*f)(void*); void* arg; };
static void (*start_thread)(void (*)(void*), void*); // The test's. None: no threads to be had.
u32 CreateThread(ThreadType* t, void (*f)(void*), void* arg, void* stack, u64 size, s32 priority) {
    if (!start_thread || ((u64)stack & 0xFFF) || (size & 0xFFF) || priority != 16) return 0x1203;
    t->f = f; t->arg = arg; return 0;
}
void StartThread(ThreadType* t) { start_thread(t->f, t->arg); }
void DestroySystemEvent(SystemEventType* e) { if (!e->state) __builtin_trap(); e->state = 0; }
bool TryWaitSystemEvent(SystemEventType* e) { if (!e->state) __builtin_trap(); return __atomic_exchange_n(&e->signalled, 0, __ATOMIC_ACQ_REL); }
}
namespace nfp {
struct DeviceHandle { u64 id; };
struct ModelInfo { unsigned char b[0x40]; };
struct TagInfo { unsigned char id[10], len, pad[0x15]; u32 protocol, type; char r[0x30]; };
enum ModelType : u32 {}; enum MountTarget : u32 {}; enum DeviceState : u32 {}; enum State : u32 {};
struct Wide { u64 v[5]; };
int g_data = 77;
static bool manual; // A figure comes only when the test taps one.
static bool slow; // As the console: a search takes time, and events outlast a scan.
static u32 state, real_calls; static os::SystemEventType *act, *deact;
u32 Initialize() { state = 0; return 0; }
State GetState() { return State(1); }
DeviceState GetDeviceState(const DeviceHandle& h) {
    if (slow && !manual && state == 1) { state = 2; if (act) os::SignalSystemEvent(act); return DeviceState(1); }
    return DeviceState(h.id == 0x1234 ? state : 5);
}
u32 ListDevices(DeviceHandle* out, s32* n, s32 max) {
    if (max < 1) return 0x8073;
    out[0].id = 0x1234; *n = 1; return 0;
}
u32 StartDetection(const DeviceHandle&) { real_calls++; if (slow) { state = 1; return 0; } state = 2; if (act) os::SignalSystemEvent(act); return 0; }
u32 StopDetection(const DeviceHandle&) {
    if (slow && !state) return 0x9273;
    real_calls++; state = 0; if (!slow) act = deact = nullptr; return 0;
}
u32 Unmount(const DeviceHandle&) { real_calls++; state = 2; return 0; }
void Finalize() { state = 0; act = deact = nullptr; }
u32 GetNpadId(u32* out, const DeviceHandle&) { *out = 0x20; return 0; }
static u32 mounted; // The mount's target: 1 the model, 3 with the saved data.
u32 Mount(const DeviceHandle& h, ModelType m, MountTarget t) {
    if (h.id != 0x1234 || u32(m) != 0 || (u32(t) != 1 && u32(t) != 3)) return 0x9273;
    state = 4; mounted = u32(t); return 0;
}
struct CommonInfo { unsigned char b[0x40]; }; struct RegisterInfo { unsigned char b[0x100]; };
u32 Mount(const DeviceHandle& h, ModelType m) { if (h.id != 0x1234 || u32(m)) return 0x9273; state = 4; mounted = 3; return 0; }
u32 GetCommonInfo(CommonInfo* out, const DeviceHandle&) { if (state != 4) return 0x9273; *out = {}; out->b[0] = 9; return 0; }
static bool registered; // The real figure has an owner: a pattern stands for the Mii and the nickname.
u32 GetRegisterInfo(RegisterInfo* out, const DeviceHandle&) {
    if (state != 4 || !(mounted & 2)) return 0x9273;
    if (!registered) return 0xF073;
    for (int i = 0; i < 0x100; i++) out->b[i] = (unsigned char)(i ^ 0x5A);
    return 0;
}
u32 OpenApplicationArea(const DeviceHandle&, u32) { return state == 4 ? 0x10073 : 0x9273; }
struct ApplicationAreaCreateInfo; struct ExtendedApplicationAreaInfo;
u32 CreateApplicationArea(const DeviceHandle&, const ApplicationAreaCreateInfo&) { return 0x9273; } u32 GetApplicationArea(void*, u64*, const DeviceHandle&, u64) { return 0x9273; }
u32 SetApplicationArea(const DeviceHandle&, const void*, u64) { return 0x9273; } u32 GetExtendedApplicationAreaInfo(ExtendedApplicationAreaInfo*, const DeviceHandle&) { return 0x9273; }
u32 GetExtendedApplicationArea(void*, u64*, const DeviceHandle&, u64) { return 0x9273; } u32 SetExtendedApplicationArea(const DeviceHandle&, const void*, u64) { return 0x9273; }
u32 Flush(const DeviceHandle&) { return 0x9273; }
u32 GetModelInfo(ModelInfo* out, const DeviceHandle& h) {
    if (h.id != 0x1234 || state != 4) return 0x9273;
    for (int i = 0; i < 0x40; i++) out->b[i] = (unsigned char)(i * 3 + 1);
    return 0;
}
u32 GetTagInfo(TagInfo* out, const DeviceHandle&) {
    if (state != 2 && state != 4) return 0x9273;
    *out = {}; out->id[0] = 0xAA; out->len = 7; return 0;
}
u32 AttachActivateEvent(os::SystemEventType* e, const DeviceHandle&) { act = e; return os::CreateSystemEvent(e, os::EventClearMode(1), false); }
u32 AttachDeactivateEvent(os::SystemEventType* e, const DeviceHandle&) { deact = e; return os::CreateSystemEvent(e, os::EventClearMode(1), false); }
// Not in the probe's table: floats, stack arguments and a returned struct.
Wide NewFunction(double a, float b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h, u64 i, u64 j, u64 k,
                 u64 l) {
    return Wide{{(u64)(a * 4) + (u64)(b * 2), c ^ d, e ^ f ^ g, h ^ i, j * 1000 + k * 10 + l}};
}
}
// Returns a Module with its mapped address third, as the real one has it.
namespace ro { struct Module { u64 v[0x28]; }; static bool hide_base;
u32 LoadModule(Module* out, const void* nro, void*, u64 size, s32 flags) {
    if (!nro || size != 0x1234 || flags != 1) return 0x416;
    out->v[0] = 0x10; out->v[1] = 1; out->v[2] = hide_base ? 0 : (u64)nro; return 0;
} }
namespace nfc { double Ratio(double a, double b) { return a / b; } }
namespace hid { int Other(int a) { return a + 1; } }
}
// Not the SDK's: for the test itself.
extern "C" u32 testRealCalls() { u32 n = nn::nfp::real_calls; nn::nfp::real_calls = 0; return n; }
extern "C" void testSlow() { nn::nfp::slow = true; }
extern "C" bool* testHideBase() { return &nn::ro::hide_base; }
extern "C" void testManual() { nn::nfp::slow = nn::nfp::manual = true; }
extern "C" void testRegistered(bool on) { nn::nfp::registered = on; }
extern "C" u32 testMounted() { return nn::nfp::mounted; }
extern "C" u32 testState() { return nn::nfp::state; }
extern "C" void testTap() { nn::nfp::state = 2; nn::os::SignalSystemEvent(nn::nfp::act); }
extern "C" void testThreads(void (*start)(void (*)(void*), void*)) { nn::os::start_thread = start; }
