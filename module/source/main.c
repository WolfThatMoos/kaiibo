// SPDX-License-Identifier: GPL-2.0-only
// Parts adapted from KaiCheat 0.6.1 (github.com/Bryce4643/KaiCheat).
// The probe's entry: rtld runs npInit (DT_INIT) after relocating the game's
// modules and before the game's main. If anything it needs is missing it
// returns without having touched the game.
#include "probe.h"

/// rtld keeps its record of this module here; MOD0 points at it.
__attribute__((visibility("hidden"), aligned(16))) u8 npModuleObject[0x400];

extern char __module_start[];

static NpModule g_modules[NP_MAX_MODULES];
static u64 g_program_id;
static Handle g_thread;
static u8 g_thread_stack[0x8000] __attribute__((aligned(0x1000)));

static void threadMain(void* arg) {
    (void)arg;
    for (u32 seconds = 0;; seconds++) {
        if (seconds && seconds % 30 == 0)
            npHooksReport();
        npLogFlush();
        svcSleepThread(1000000000);
    }
}

NP_HIDDEN void npInit(void) {
    npLog("kaiibo " NP_VERSION);
    // Without RO there is no SD card and so no log: leave the game alone.
    if (R_FAILED(npRoInit()))
        return;
    if (R_FAILED(npFsInit())) {
        npRoRelease();
        return;
    }

    svcGetInfo(&g_program_id, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0);
    npLogSetProgram(g_program_id);
    npLog("program %016lX", (unsigned long)g_program_id);
    npLogFlush(); // If reading the modules ends the game, the log says so.
    const u64 self = (u64)(uintptr_t)__module_start;
    const u32 count = npModulesList(g_modules, NP_MAX_MODULES);
    for (u32 i = 0; i < count; i++) {
        u8 id[0x20];
        u32 size = 0;
        char hex[0x41] = "none";
        if (npModuleBuildId(&g_modules[i], id, &size, sizeof(id)))
            for (u32 k = 0; k < size; k++)
                npSnprintf(hex + k * 2, 3, "%02X", id[k]);
        npLog("module %u: %lx-%lx%s, %u imports, build %s%s", i, (unsigned long)g_modules[i].base,
              (unsigned long)g_modules[i].end, g_modules[i].execute_only ? " execute-only" : "",
              npModuleImportCount(&g_modules[i]), hex, g_modules[i].base == self ? " (probe)" : "");
    }

    // The log's thread first, so that nothing is hooked that cannot be logged.
    s32 priority = 44;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    Result rc = svcCreateThread(&g_thread, (void*)threadMain, NULL,
                                g_thread_stack + sizeof(g_thread_stack), priority, -2);
    if (R_SUCCEEDED(rc))
        rc = svcStartThread(g_thread);
    if (R_FAILED(rc)) {
        npRoRelease();
        return;
    }

    npAmiiboInit(g_modules, count);
    const u32 patched = npHooksInstall(g_modules, count, self);
    // The game's nn::ro::Initialize, after this, needs a slot of ldr:ro.
    npRoRelease();
    npLog("ready: watching %u amiibo import(s)%s", patched,
          patched ? "" : ". The game's own program has none");
}
