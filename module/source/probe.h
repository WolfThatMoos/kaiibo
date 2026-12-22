// SPDX-License-Identifier: GPL-2.0-only
// kaiibo: virtual amiibo for kaiHEN. Records how a Switch 2 game uses amiibo
// (nn::nfp / nn::nfc), and answers its scans with a virtual one if the SD card
// has one (amiibo.c).
#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifndef NP_HOST_TEST
#include <switch.h>
#else
#include "host_shim.h"
#endif

#define NP_HIDDEN __attribute__((visibility("hidden")))
#define NP_ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

// ---------------------------------------------------------------- util.c
size_t npStrlen(const char* s);
int npStrcmp(const char* a, const char* b);
bool npStrCaseEqN(const char* a, const char* b, size_t n);
void npStrlcpy(char* dst, const char* src, size_t cap);
bool npIsSpace(char c);
int npHexValue(char c);
int npVsnprintf(char* out, size_t cap, const char* fmt, va_list ap);
int npSnprintf(char* out, size_t cap, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
u64 npTicksToMs(u64 ticks);
u64 npMsToTicks(u64 ms);
u64 npNowTicks(void);
void npLock(u32* lock);
void npUnlock(u32* lock);

// ----------------------------------------------------------------- log.c
/// Any thread may log: lines go to memory only.
void npLog(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void npLogSetProgram(u64 program_id);
/// Writes the buffered lines to the SD card before it returns. Any thread.
void npLogFlush(void);

// ------------------------------------------------------------------ ro.c
/// Opens and attaches the RO session that setup uses.
Result npRoInit(void);
/// Gives the session back, so that it does not take one of ldr:ro's few
/// slots while the game runs. Later code writes reopen it for each write.
void npRoRelease(void);
bool npRoReady(void);
Result npRoWriteCode(u64 address, const void* data, u32 size);
Result npRoOpenHen(Service* out);

// ------------------------------------------------------------------ fs.c
typedef void (*NpDirCallback)(const char* name, s64 size, void* ctx);
Result npFsInit(void);
bool npFsReady(void);
Result npFsReadFile(const char* path, void* buf, size_t cap, size_t* out_size);
Result npFsWriteFile(const char* path, const void* data, size_t size);
Result npFsWriteAt(const char* path, s64 offset, const void* data, size_t size);
Result npFsCreateFile(const char* path);
Result npFsDeleteFile(const char* path);
Result npFsRenameFile(const char* from, const char* to);
Result npFsCreateDirectory(const char* path);
Result npFsListFiles(const char* path, NpDirCallback cb, void* ctx);

// ------------------------------------------------------------- modules.c
#define NP_MAX_MODULES 16

typedef struct {
    u64 base;     ///< Start of its text.
    u64 text_end;
    u64 ro_base;  ///< Its read-only data, or 0.
    u64 ro_end;
    u64 end;      ///< End of its data and BSS.
    bool readable_header; ///< Its first page is apart from its text, and can be read.
    bool execute_only; ///< Its text cannot be read: doing so ends the game.
} NpModule;

/// Lists the static modules in address order.
u32 npModulesList(NpModule* out, u32 max);
/// The module that nn::ro mapped at an address. False if there is none.
bool npModuleAt(u64 base, NpModule* out);
/// The next one at or after an address. Returns where to go on, or 0.
u64 npModuleNext(u64 address, NpModule* out);
bool npModuleBuildId(const NpModule* m, u8* out, u32* out_size, u32 max);

/// Calls cb for each GOT slot of m that binds an imported symbol.
typedef void (*NpImportCallback)(const NpModule* m, const char* name, u64 slot, s64 addend,
                                 void* ctx);
bool npModuleEachImport(const NpModule* m, NpImportCallback cb, void* ctx);
/// How many slots bind any import at all.
u32 npModuleImportCount(const NpModule* m);
/// The address of a function that m defines and exports, or 0.
u64 npModuleFindFunction(const NpModule* m, const char* name);
/// The same, with the name as it is in m's own string table.
u64 npModuleFindExport(const NpModule* m, const char* name, const char** out_name);
/// Stores an address in a GOT slot: directly, or through RO if read-only.
bool npWriteSlot(u64 slot, u64 value);

// -------------------------------------------------------------- amiibo.c
typedef enum {
    Fn_Unknown, ///< Signature unknown: only the call is logged.
    Fn_Plain,   ///< Returns a Result; nothing else of interest.
    Fn_Void,    ///< Returns nothing.
    Fn_Finalize, Fn_State, Fn_DeviceState, Fn_ListDevices, Fn_Start, Fn_Stop, Fn_Mount, Fn_Unmount,
    Fn_MountAll, ///< Mount without a target: the model and the saved data.
    Fn_Handle, Fn_ModelInfo, Fn_TagInfo, Fn_CommonInfo, Fn_RegisterInfo, Fn_NpadId, Fn_Activate, Fn_Deactivate,
    Fn_AttachAvailability, Fn_OpenArea, Fn_GetArea, Fn_SetArea,
    Fn_GetArea32, Fn_Flush, Fn_Settings, Fn_CreateArea, Fn_ExtendedInfo, Fn_GetExtended, Fn_SetExtended,
    Fn_LoadModule, ///< nn::ro::LoadModule: the game loads more code.
} NpFunction;

/// Finds the SDK functions that a virtual scan needs.
void npAmiiboInit(const NpModule* modules, u32 count);
/// Whether the bytes are a dump of an amiibo.
bool npTagParse(const u8* data, size_t size);
/// Answers a call for the virtual amiibo. False: call the real function.
bool npAmiiboAnswer(NpFunction function, const u64* args, u64* out_result);
/// A real figure's register info (owner and nickname) has just been read.
void npAmiiboOwnerSeen(const u8* register_info);
/// A real Mount is about to be called (it may change its target), and has returned.
void npAmiiboMountEnter(NpFunction f, u64* args);
void npAmiiboMountLeave(const u64* args, u32 result);
/// The real StartDetection has just succeeded.
void npAmiiboStarted(void);

// ---------------------------------------------------------------- hook.c
#define NP_MAX_HOOKS 64 // As many stubs as stubs.S has.

/// Redirects every nn::nfp and nn::nfc import of the modules (except self,
/// the module at self_base) to the logging stubs, and does the same for each
/// module that the game loads later. Returns the amiibo slots redirected. The
/// modules must stay where they are.
u32 npHooksInstall(const NpModule* modules, u32 count, u64 self_base);
/// Logs how often each function was called, if that changed.
void npHooksReport(void);
