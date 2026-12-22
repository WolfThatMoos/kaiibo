// SPDX-License-Identifier: GPL-2.0-only
// The libounce types and calls that modules.c, hook.c, log.c and util.c use.
#pragma once
#include <stdint.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
typedef u32 Result;
typedef u32 Handle;
typedef struct {
    Handle session;
} Service;

typedef struct {
    u64 addr, size;
    u32 type, attr, perm, device_refcount, ipc_refcount, padding;
} MemoryInfo;

enum { Perm_R = 1, Perm_W = 2, Perm_X = 4, Perm_Rw = 3, Perm_Rx = 5 };
enum { MemType_Unmapped = 0, MemType_CodeStatic = 3, MemType_CodeMutable = 4,
       MemType_ModuleCodeStatic = 8, MemType_ModuleCodeMutable = 9 };

#define R_FAILED(rc) ((rc) != 0)
#define R_SUCCEEDED(rc) ((rc) == 0)
void svcSleepThread(s64 ns);
Result svcSetMemoryPermission(void* address, u64 size, u32 permission);
Result svcQueryMemory(MemoryInfo* info, u32* page_info, u64 address);
