// SPDX-License-Identifier: GPL-2.0-only
// The logging hooks. Each amiibo function that the game imports gets a stub
// (stubs.S), which calls npHookEnter before the real function and, for the
// functions known here, npHookLeave after it. They change nothing the game
// passes or gets back, unless amiibo.c answers the call itself.
#include "probe.h"

static const struct {
    const char* symbol;
    const char* name;
    NpFunction kind;
} g_known[] = {
#define H "ERKNS0_12DeviceHandleE"
    {"_ZN2nn3nfp10InitializeEv", "Initialize", Fn_Void},
    {"_ZN2nn3nfp8FinalizeEv", "Finalize", Fn_Finalize},
    {"_ZN2nn3nfp8GetStateEv", "GetState", Fn_State},
    {"_ZN2nn3nfp14GetDeviceState" H, "GetDeviceState", Fn_DeviceState},
    {"_ZN2nn3nfp11ListDevicesEPNS0_12DeviceHandleEPii", "ListDevices", Fn_ListDevices},
    {"_ZN2nn3nfp14StartDetection" H, "StartDetection", Fn_Start},
    {"_ZN2nn3nfp13StopDetection" H, "StopDetection", Fn_Stop},
    {"_ZN2nn3nfp5MountERKNS0_12DeviceHandleENS0_9ModelTypeENS0_11MountTargetE", "Mount", Fn_Mount},
    {"_ZN2nn3nfp5MountERKNS0_12DeviceHandleENS0_9ModelTypeE", "Mount", Fn_MountAll},
    {"_ZN2nn3nfp7Unmount" H, "Unmount", Fn_Unmount},
    {"_ZN2nn3nfp5Flush" H, "Flush", Fn_Flush},
    {"_ZN2nn3nfp7Restore" H, "Restore", Fn_Handle},
    {"_ZN2nn3nfp12GetModelInfoEPNS0_9ModelInfo" H, "GetModelInfo", Fn_ModelInfo},
    {"_ZN2nn3nfp10GetTagInfoEPNS0_7TagInfo" H, "GetTagInfo", Fn_TagInfo},
    {"_ZN2nn3nfp13GetCommonInfoEPNS0_10CommonInfo" H, "GetCommonInfo", Fn_CommonInfo},
    {"_ZN2nn3nfp15GetRegisterInfoEPNS0_12RegisterInfo" H, "GetRegisterInfo", Fn_RegisterInfo},
    {"_ZN2nn3nfp9GetNpadIdEPj" "RKNS0_12DeviceHandleE", "GetNpadId", Fn_NpadId},
    {"_ZN2nn3nfp19AttachActivateEventEPNS_2os15SystemEventType" H, "AttachActivateEvent",
     Fn_Activate},
    {"_ZN2nn3nfp21AttachDeactivateEventEPNS_2os15SystemEventType" H, "AttachDeactivateEvent",
     Fn_Deactivate},
    {"_ZN2nn3nfp29AttachAvailabilityChangeEventEPNS_2os15SystemEventTypeE",
     "AttachAvailabilityChangeEvent", Fn_AttachAvailability},
    {"_ZN2nn3nfp19OpenApplicationAreaERKNS0_12DeviceHandleEj", "OpenApplicationArea", Fn_OpenArea},
    {"_ZN2nn3nfp18GetApplicationAreaEPvPjRKNS0_12DeviceHandleEm", "GetApplicationArea",
     Fn_GetArea32},
    {"_ZN2nn3nfp18GetApplicationAreaEPvPmRKNS0_12DeviceHandleEm", "GetApplicationArea",
     Fn_GetArea},
    {"_ZN2nn3nfp18SetApplicationAreaERKNS0_12DeviceHandleEPKvm", "SetApplicationArea", Fn_SetArea},
    {"_ZN2nn3nfp37InitializeWithExtendedApplicationAreaEv", "InitializeWithExtendedApplicationArea",
     Fn_Void},
#define SETTINGS "_ZN2nn3nfp29StartNicknameAndOwnerSettingsEPNS0_12DeviceHandleEPbPNS0_12RegisterInfoE" \
                 "RKNS0_24AmiiboSettingsStartParamERKNS0_7TagInfoE"
    {SETTINGS, "StartNicknameAndOwnerSettings", Fn_Settings},
    {SETTINGS "RKS4_", "StartNicknameAndOwnerSettings", Fn_Settings},
#undef SETTINGS
    {"_ZN2nn3nfp21CreateApplicationAreaERKNS0_12DeviceHandleERKNS0_25ApplicationAreaCreateInfoE",
     "CreateApplicationArea", Fn_CreateArea},
    {"_ZN2nn3nfp30GetExtendedApplicationAreaInfoEPNS0_27ExtendedApplicationAreaInfo" H,
     "GetExtendedApplicationAreaInfo", Fn_ExtendedInfo},
    {"_ZN2nn3nfp26GetExtendedApplicationAreaEPvPmRKNS0_12DeviceHandleEm",
     "GetExtendedApplicationArea", Fn_GetExtended},
    {"_ZN2nn3nfp26SetExtendedApplicationAreaERKNS0_12DeviceHandleEPKvm",
     "SetExtendedApplicationArea", Fn_SetExtended},
#undef H
};

typedef struct {
    const char* symbol; ///< In the SDK's string table: an importing module may be unloaded.
    const char* name;
    NpFunction kind;
    u64 real;
    u32 calls;
    u32 reported;
    u32 lines;
    u64 last; ///< A digest of the last line, so that polling logs once.
} Hook;

#define MAX_LINES 150 // Per function; after that only counts.

static Hook g_hooks[NP_MAX_HOOKS];
static u32 g_hook_count;
static u32 g_lock;
static u32 g_install_lock;

static void onModuleLoaded(const u64* object);

extern NP_HIDDEN const char npStubs[];
#define STUB_SIZE 16

/// What the stub does after npHookEnter; stubs.S knows the layout.
typedef struct {
    u32 mode; ///< 0: branch to the real function, 1: call it, 2: return result.
    u32 pad;
    u64 result;
} NpOutcome;

NP_HIDDEN u64 npHookEnter(u32 index, const u64* args, NpOutcome* out);
NP_HIDDEN void npHookLeave(u32 index, const u64* args, u64 result, bool answered);

// --------------------------------------------------------------- logging

/// Counts a line of a function. False if it repeats the last one or the
/// function has logged enough.
static bool wantLine(Hook* h, const char* text, bool repeat) {
    u64 digest = 0xcbf29ce484222325ull;
    for (const char* p = text; *p; p++)
        digest = (digest ^ (u8)*p) * 0x100000001b3ull;
    npLock(&g_lock);
    const bool want = (repeat || digest != h->last) && h->lines < MAX_LINES;
    h->last = digest;
    if (want)
        h->lines++;
    npUnlock(&g_lock);
    return want;
}

static const char* deviceState(u32 s) {
    static const char* const names[] = {"Initialized", "SearchingForTag", "TagFound",
                                        "TagRemoved", "TagMounted", "Unavailable", "Finalized"};
    return s < NP_ARRAY_SIZE(names) ? names[s] : "?";
}

static void formatResult(char* out, size_t cap, u32 rc) {
    if (!rc)
        npSnprintf(out, cap, "ok");
    else
        npSnprintf(out, cap, "error %u-%04u (0x%x)", 2000 + (rc & 0x1FF), (rc >> 9) & 0x1FFF, rc);
}

static void hexBytes(char* out, size_t cap, const u8* p, u32 n) {
    size_t at = 0;
    out[0] = '\0';
    for (u32 i = 0; i < n && at + 4 < cap; i++)
        at += npSnprintf(out + at, cap - at, i ? " %02x" : "%02x", p[i]);
}

u64 npHookEnter(u32 index, const u64* args, NpOutcome* out) {
    Hook* h = &g_hooks[index];
    __atomic_add_fetch(&h->calls, 1, __ATOMIC_RELAXED);
    out->mode = h->kind != Fn_Unknown;
    if (h->kind == Fn_Unknown) {
        char text[160];
        npSnprintf(text, sizeof(text), "x0=%lx x1=%lx x2=%lx x3=%lx", (unsigned long)args[0],
                   (unsigned long)args[1], (unsigned long)args[2], (unsigned long)args[3]);
        if (wantLine(h, text, false))
            npLog("CALL %s %s", h->name, text);
    } else if (npAmiiboAnswer(h->kind, args, &out->result)) {
        out->mode = 2;
    } else if (h->kind == Fn_Mount || h->kind == Fn_MountAll) {
        npAmiiboMountEnter(h->kind, (u64*)args); // (the stub passes these on)
    }
    return h->real;
}

/// The bytes of a device handle that the game passes by reference.
static unsigned long handleAt(u64 address) {
    return address ? *(const u64*)address : 0;
}

void npHookLeave(u32 index, const u64* a, u64 result, bool answered) {
    Hook* h = &g_hooks[index];
    const u32 rc = (u32)result;
    char status[40], text[256];
    bool repeat = true; // False for what games poll.
    formatResult(status, sizeof(status), rc);
    if (!answered && (h->kind == Fn_Mount || h->kind == Fn_MountAll))
        npAmiiboMountLeave(a, rc);
    switch (h->kind) {
        case Fn_State:
            repeat = false;
            npSnprintf(text, sizeof(text), "-> %u", rc);
            break;
        case Fn_DeviceState:
            repeat = false;
            npSnprintf(text, sizeof(text), "device=%lx -> %u %s", handleAt(a[0]), rc,
                       deviceState(rc));
            break;
        case Fn_ListDevices: {
            repeat = false;
            const s32 count = !rc && a[1] ? *(const s32*)a[1] : 0;
            size_t n = npSnprintf(text, sizeof(text), "max=%d -> %s, count=%d", (s32)a[2], status,
                                  count);
            for (s32 i = 0; i < count && i < (s32)a[2] && i < 8 && a[0]; i++)
                n += npSnprintf(text + n, sizeof(text) - n, " %lx", handleAt(a[0] + i * 8));
            break;
        }
        case Fn_Void:
        case Fn_Finalize: // What x0 holds after it means nothing.
            npSnprintf(text, sizeof(text), "called");
            break;
        case Fn_Start:
            if (!answered && !rc)
                npAmiiboStarted();
            // fall through
        case Fn_Stop:
        case Fn_Unmount:
        case Fn_Handle:
        case Fn_Flush:
            npSnprintf(text, sizeof(text), "device=%lx -> %s", handleAt(a[0]), status);
            break;
        case Fn_Mount:
            npSnprintf(text, sizeof(text), "device=%lx model=%u target=%u -> %s", handleAt(a[0]),
                       (u32)a[1], (u32)a[2], status);
            break;
        case Fn_MountAll:
            npSnprintf(text, sizeof(text), "device=%lx model=%u with saved data -> %s",
                       handleAt(a[0]), (u32)a[1], status);
            break;
        case Fn_CommonInfo: // Date of the last write, write count, version, size: nothing personal.
        case Fn_ModelInfo: {
            // The first bytes are the figure's public model number.
            char bytes[64] = "";
            if (!rc && a[0])
                hexBytes(bytes, sizeof(bytes), (const u8*)a[0], 16);
            npSnprintf(text, sizeof(text), "device=%lx -> %s [%s]", handleAt(a[1]), status, bytes);
            break;
        }
        case Fn_TagInfo:
            // Not the tag's own ID, which is unique to the figure.
            if (!rc && a[0])
                npSnprintf(text, sizeof(text), "device=%lx -> %s, id length %u, protocol %x, type %x",
                           handleAt(a[1]), status, ((const u8*)a[0])[10],
                           ((const u32*)a[0])[8], ((const u32*)a[0])[9]);
            else
                npSnprintf(text, sizeof(text), "device=%lx -> %s", handleAt(a[1]), status);
            break;
        case Fn_RegisterInfo: // The owner's Mii and the nickname: whether there is one.
            if (!answered && !rc && a[0])
                npAmiiboOwnerSeen((const u8*)a[0]);
            npSnprintf(text, sizeof(text), "device=%lx -> %s%s", handleAt(a[1]), status,
                       !rc && a[0] ? ", nickname set" : "");
            break;
        case Fn_Settings: { // The console's amiibo settings, for owner and nickname.
            const u8* info = (const u8*)a[2];
            u32 filled = 0;
            for (u32 i = 0; info && i < 0x100; i++)
                filled += info[i] != 0;
            npSnprintf(text, sizeof(text), "-> %s, changed=%u, register info %u of 256 bytes set",
                       status, a[1] ? *(const u8*)a[1] : 0, filled);
            break;
        }
        case Fn_CreateArea: { // Access ID, then where the first data is and its size.
            char bytes[80] = "";
            if (a[1])
                hexBytes(bytes, sizeof(bytes), (const u8*)a[1], 24);
            npSnprintf(text, sizeof(text), "device=%lx -> %s [%s]", handleAt(a[0]), status, bytes);
            break;
        }
        case Fn_ExtendedInfo: { // Unknown layout: its first bytes, likely sizes.
            char bytes[112] = "";
            if (!rc && a[0])
                hexBytes(bytes, sizeof(bytes), (const u8*)a[0], 32);
            npSnprintf(text, sizeof(text), "device=%lx -> %s [%s]", handleAt(a[1]), status, bytes);
            break;
        }
        case Fn_GetExtended:
            npSnprintf(text, sizeof(text), "device=%lx capacity=%lx -> %s, size=%lx",
                       handleAt(a[2]), (unsigned long)a[3], status,
                       !rc && a[1] ? *(const unsigned long*)a[1] : 0ul);
            break;
        case Fn_SetExtended:
            npSnprintf(text, sizeof(text), "device=%lx size=%lx -> %s", handleAt(a[0]),
                       (unsigned long)a[2], status);
            break;
        case Fn_NpadId:
            npSnprintf(text, sizeof(text), "device=%lx -> %s, npad=%x", handleAt(a[1]), status,
                       !rc && a[0] ? *(const u32*)a[0] : 0);
            break;
        case Fn_Activate:
        case Fn_Deactivate:
            npSnprintf(text, sizeof(text), "event=%lx device=%lx -> %s", (unsigned long)a[0],
                       handleAt(a[1]), status);
            break;
        case Fn_AttachAvailability:
            npSnprintf(text, sizeof(text), "event=%lx", (unsigned long)a[0]); // Returns nothing.
            break;
        case Fn_OpenArea:
            npSnprintf(text, sizeof(text), "device=%lx id=%08x -> %s", handleAt(a[0]), (u32)a[1],
                       status);
            break;
        case Fn_GetArea:
        case Fn_GetArea32:
            npSnprintf(text, sizeof(text), "device=%lx capacity=%lx -> %s, size=%x", handleAt(a[2]),
                       (unsigned long)a[3], status, !rc && a[1] ? *(const u32*)a[1] : 0);
            break;
        case Fn_LoadModule:
            if (rc)
                npLog("LoadModule -> %s", status);
            else if (a[0])
                onModuleLoaded((const u64*)a[0]);
            return;
        case Fn_SetArea:
            npSnprintf(text, sizeof(text), "device=%lx size=%lx -> %s", handleAt(a[0]),
                       (unsigned long)a[2], status);
            break;
        default:
            npSnprintf(text, sizeof(text), "-> %s", status);
            break;
    }
    if (wantLine(h, text, repeat))
        npLog("%s%s %s",
              !answered ? "" : h->kind == Fn_Activate || h->kind == Fn_Deactivate ? "[relayed] "
                                                                                  : "[virtual] ",
              h->name, text);
}

void npHooksReport(void) {
    const u32 count = __atomic_load_n(&g_hook_count, __ATOMIC_ACQUIRE);
    for (u32 i = 0; i < count; i++) {
        Hook* h = &g_hooks[i];
        const u32 calls = __atomic_load_n(&h->calls, __ATOMIC_RELAXED);
        if (calls == h->reported)
            continue;
        h->reported = calls;
        npLog("count %s: %u", h->name, calls);
    }
}

// ------------------------------------------------------------ installing

typedef struct {
    const NpModule* modules;
    u32 count;
    const char* where; ///< The module being scanned.
    u32 index;
    u64 self;
    u32 patched;
    bool loads_modules;
} Install;

#define LOAD_MODULE "_ZN2nn2ro10LoadModule"

static bool startsWith(const char* s, const char* prefix) {
    while (*prefix)
        if (*s++ != *prefix++)
            return false;
    return true;
}

/// The hook of a symbol, made when first seen. NULL if it cannot be hooked.
static Hook* hookFor(const Install* in, const char* symbol) {
    for (u32 i = 0; i < g_hook_count; i++)
        if (!npStrcmp(g_hooks[i].symbol, symbol))
            return &g_hooks[i];
    u64 real = 0;
    const char* own = NULL;
    for (u32 i = 0; i < in->count && !real; i++)
        if (in->modules[i].base != in->self)
            real = npModuleFindExport(&in->modules[i], symbol, &own);
    if (!real) {
        npLog("  %s: not hooked, no module exports it as a function", symbol);
        return NULL;
    }
    if (g_hook_count == NP_MAX_HOOKS) {
        npLog("  %s: not hooked, out of stubs", symbol);
        return NULL;
    }
    Hook* h = &g_hooks[g_hook_count];
    h->symbol = h->name = own;
    h->kind = Fn_Unknown;
    if (startsWith(own, LOAD_MODULE)) {
        h->name = "LoadModule";
        h->kind = Fn_LoadModule;
    }
    h->real = real;
    for (u32 i = 0; i < NP_ARRAY_SIZE(g_known); i++) {
        if (!npStrcmp(g_known[i].symbol, symbol)) {
            h->name = g_known[i].name;
            h->kind = g_known[i].kind;
        }
    }
    __atomic_store_n(&g_hook_count, g_hook_count + 1, __ATOMIC_RELEASE);
    return h;
}

/// Says so if another module has already redirected a slot, such as an older
/// copy of this one in the game's own folder. This one takes over.
static void checkRival(const Install* in, const NpModule* m, u64 slot, u64 real) {
    const u64 now = *(const u64*)(uintptr_t)slot;
    for (u32 i = 0; i < in->count; i++) {
        const NpModule* other = &in->modules[i];
        if (now < other->base || now >= other->end || other->base == in->self ||
            other->base == m->base || (real >= other->base && real < other->end))
            continue;
        static bool said;
        if (!said)
            npLog("module %u has redirected amiibo functions too: is there an old subsdk9 in "
                  "this game's exefs folder? Delete it", i);
        said = true;
        return;
    }
}

static void onImport(const NpModule* m, const char* name, u64 slot, s64 addend, void* ctx) {
    Install* in = ctx;
    const bool loads = startsWith(name, LOAD_MODULE);
    if (!loads && !startsWith(name, "_ZN2nn3nfp") && !startsWith(name, "_ZN2nn3nfc") &&
        !startsWith(name, "_ZNK2nn3nfp") && !startsWith(name, "_ZNK2nn3nfc"))
        return;
    if (addend) {
        npLog("  %s: not hooked, unusual relocation", name);
        return;
    }
    Hook* h = hookFor(in, name);
    if (!h)
        return;
    const u64 stub = (u64)(uintptr_t)npStubs + (u64)(h - g_hooks) * STUB_SIZE;
    checkRival(in, m, slot, h->real);
    if (!npWriteSlot(slot, stub)) {
        npLog("  %s: cannot redirect %s %u's import", name, in->where, in->index);
        return;
    }
    if (loads)
        in->loads_modules = true;
    else
        in->patched++;
    npLog("  %s %u imports %s%s", in->where, in->index, name, h->kind == Fn_Unknown ? " (NEW: unknown function)" : "");
}

static const NpModule* g_modules; ///< The game's own, with the SDK.
static u32 g_module_count;
static u64 g_self;
static u32 g_loaded; ///< Modules loaded later.

u32 npHooksInstall(const NpModule* modules, u32 count, u64 self_base) {
    g_modules = modules;
    g_module_count = count;
    g_self = self_base;
    Install in = {modules, count, "module", 0, self_base, 0, false};
    npLock(&g_install_lock);
    for (in.index = 0; in.index < count; in.index++) {
        if (modules[in.index].base == self_base)
            continue;
        if (!npModuleEachImport(&modules[in.index], onImport, &in))
            npLog("  module %u: no readable import table", in.index);
    }
    npUnlock(&g_install_lock);
    if (in.loads_modules)
        npLog("the game can load more modules later: watching those too");
    return in.patched;
}

static void watchLoaded(const NpModule* m, u32 index) {
    npLog("loaded module %u: %lx-%lx%s%s, %u imports", index, (unsigned long)m->base,
          (unsigned long)m->end, m->readable_header ? " header apart" : "",
          m->execute_only ? " execute-only" : "", npModuleImportCount(m));
    Install in = {g_modules, g_module_count, "loaded module", index, g_self, 0, false};
    if (!npModuleEachImport(m, onImport, &in))
        npLog("  loaded module %u: no readable import table", index);
}

/// The game has just loaded a module, and has run none of it but its
/// constructors. One of the first words of nn::ro's Module is the address it
/// is mapped at. If none is, every module that is mapped gets its hooks again,
/// which changes nothing for those that have them.
static void onModuleLoaded(const u64* object) {
    NpModule m;
    bool found = false;
    for (u32 i = 0; i < 8 && !found; i++)
        found = object[i] && !(object[i] & 0xFFF) && npModuleAt(object[i], &m);
    npLock(&g_install_lock);
    const u32 index = g_loaded++;
    if (found) {
        watchLoaded(&m, index);
    } else {
        npLog("loaded module %u: its record does not say where it is, searching", index);
        u32 count = 0;
        for (u64 at = 0; count < 32 && (at = npModuleNext(at, &m)); count++)
            watchLoaded(&m, index);
        if (!count)
            npLog("loaded module %u: not found", index);
    }
    npUnlock(&g_install_lock);
}
