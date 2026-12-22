// SPDX-License-Identifier: GPL-2.0-only
// Adapted from KaiCheat 0.6.1 (github.com/Bryce4643/KaiCheat).
// the probe's session with kaiHEN's RO, as kaiHEN's attach module opens it:
// ldr:ro through the game SDK's own SM client, then AttachProcess, which
// binds the session to the game without making it the game's NRO context.
// On that session the probe writes the game's code (WriteCode) and opens a
// HEN homebrew session, through which it reaches the SD card.
//
// RO serves ldr:ro to only a few sessions at once (4 in kaiHEN 20261201.1),
// and the game's own nn::ro::Initialize needs one after this module's init.
// So the probe holds its session only for its setup and gives it back with
// npRoRelease; a later code write (a module the game loads afterwards)
// opens a session for that write alone.
#include "probe.h"
#include <kaihen.h>

// The game SDK's SM client. Weak: a game whose SDK lacks them gets the
// fallback below.
extern Result nnSmInitialize(void) __asm__("_ZN2nn2sm10InitializeEv")
    __attribute__((weak, visibility("default")));
extern void nnSmFinalize(void) __asm__("_ZN2nn2sm8FinalizeEv")
    __attribute__((weak, visibility("default")));
extern Result nnSmGetServiceHandle(Handle* out, const char* name, size_t length)
    __asm__("_ZN2nn2sm16GetServiceHandleEPNS_3svc6HandleEPKcm")
    __attribute__((weak, visibility("default")));

static Service g_ro;
static bool g_open;      ///< g_ro is open and attached.
static bool g_reachable; ///< RO answered once, so later writes may reopen it.
static u32 g_lock;

static Result openThroughSdk(Handle* out) {
    if (!nnSmInitialize || !nnSmFinalize || !nnSmGetServiceHandle)
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    Result rc = nnSmInitialize();
    if (R_FAILED(rc))
        return rc;
    static const char Name[] = "ldr:ro";
    rc = nnSmGetServiceHandle(out, Name, sizeof(Name) - 1);
    nnSmFinalize();
    return rc;
}

/// A connection of our own to sm: (TIPC, as SM speaks since 12.0.0), for an
/// SDK without the functions above. It is closed again right away.
static Result openThroughPort(Handle* out) {
    Handle sm = INVALID_HANDLE;
    Result rc = svcConnectToNamedPort(&sm, "sm:");
    if (R_FAILED(rc))
        return rc;
    TipcService s;
    tipcCreate(&s, sm);
    const u64 pid_placeholder = 0;
    rc = tipcDispatchIn(&s, 0, pid_placeholder, .in_send_pid = true);
    if (R_SUCCEEDED(rc)) {
        const SmServiceName name = smEncodeName("ldr:ro");
        rc = tipcDispatchIn(&s, 1, name,
                            .out_handle_attrs = {SfOutHandleAttr_HipcMove},
                            .out_handles = out);
    }
    tipcClose(&s);
    return rc;
}

/// Opens and attaches g_ro. Called with g_lock held.
static Result connect(void) {
    if (g_open)
        return 0;
    Handle session = INVALID_HANDLE;
    Result rc = openThroughSdk(&session);
    if (R_FAILED(rc)) {
        npLog("ldr:ro through the SDK failed (0x%x), trying sm: directly", rc);
        rc = openThroughPort(&session);
    }
    if (R_FAILED(rc)) {
        npLog("cannot open ldr:ro: 0x%x", rc);
        return rc;
    }
    serviceCreate(&g_ro, session);
    rc = kaihenAttachProcess(&g_ro);
    if (R_FAILED(rc)) {
        npLog("AttachProcess failed: 0x%x", rc);
        serviceClose(&g_ro);
        return rc;
    }
    g_open = true;
    g_reachable = true;
    return 0;
}

/// Called with g_lock held.
static void disconnect(void) {
    if (!g_open)
        return;
    serviceClose(&g_ro);
    g_open = false;
}

Result npRoInit(void) {
    npLock(&g_lock);
    const Result rc = connect();
    npUnlock(&g_lock);
    return rc;
}

void npRoRelease(void) {
    npLock(&g_lock);
    disconnect();
    npUnlock(&g_lock);
}

bool npRoReady(void) {
    return g_reachable;
}

Result npRoWriteCode(u64 address, const void* data, u32 size) {
    npLock(&g_lock);
    if (!g_reachable) {
        npUnlock(&g_lock);
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }
    const bool held = g_open;
    Result rc = connect();
    if (R_SUCCEEDED(rc)) {
        const KaihenCodeWrite write = {address, size, 0};
        rc = kaihenWriteCode(&g_ro, &write, 1, data, size, NULL);
        if (!held)
            disconnect();
    }
    npUnlock(&g_lock);
    return rc;
}

/// Only during setup, while npRoInit's session is held.
Result npRoOpenHen(Service* out) {
    npLock(&g_lock);
    const Result rc = g_open ? kaihenOpenHomebrewSession(&g_ro, out)
                             : MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    npUnlock(&g_lock);
    return rc;
}
