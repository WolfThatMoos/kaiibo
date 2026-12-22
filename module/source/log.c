// SPDX-License-Identifier: GPL-2.0-only
// Adapted from KaiCheat 0.6.1 (github.com/Bryce4643/KaiCheat).
// A log in memory that the probe's thread writes to
// sdmc:/kaihen/kaiibo/logs/<program id>-<run>.txt, a new file for each run.
#include "probe.h"

#define MAX_RUNS 99

static char g_buffer[0x8000];
static size_t g_length;
static u32 g_lost;
static u32 g_lock;
static char g_path[64];
static u32 g_flush_lock;
static u64 g_program_id;
static bool g_gave_up;
static s64 g_file_offset;
static u64 g_start_tick;

void npLog(const char* fmt, ...) {
    if (!g_start_tick)
        g_start_tick = npNowTicks();
    char line[320];
    const u64 ms = npTicksToMs(npNowTicks() - g_start_tick);
    int n = npSnprintf(line, sizeof(line), "[%5lu.%03lu] ", (unsigned long)(ms / 1000),
                       (unsigned long)(ms % 1000));
    va_list ap;
    va_start(ap, fmt);
    n += npVsnprintf(line + n, sizeof(line) - n, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof(line) - 2)
        n = sizeof(line) - 2;
    line[n++] = '\n';

    npLock(&g_lock);
    if (g_length + n <= sizeof(g_buffer)) {
        memcpy(g_buffer + g_length, line, n);
        g_length += n;
    } else {
        g_lost++;
    }
    npUnlock(&g_lock);
}

void npLogSetProgram(u64 program_id) {
    g_program_id = program_id;
}

static bool openFile(void) {
    npFsCreateDirectory("/kaihen");
    npFsCreateDirectory("/kaihen/kaiibo");
    npFsCreateDirectory("/kaihen/kaiibo/logs");
    for (u32 run = 1; run <= MAX_RUNS; run++) {
        npSnprintf(g_path, sizeof(g_path), "/kaihen/kaiibo/logs/%016lX-%02u.txt",
                   (unsigned long)g_program_id, run);
        if (R_SUCCEEDED(npFsCreateFile(g_path))) // Fails if the file exists.
            return true;
    }
    g_path[0] = '\0';
    return false;
}

static void flush(void) {
    if (g_gave_up || !npFsReady())
        return;
    if (!g_path[0] && !openFile()) {
        g_gave_up = true;
        return;
    }
    static char chunk[sizeof(g_buffer) + 64];
    npLock(&g_lock);
    size_t n = g_length;
    const u32 lost = g_lost;
    memcpy(chunk, g_buffer, n);
    npUnlock(&g_lock);
    const size_t kept = n;
    if (lost)
        n += npSnprintf(chunk + n, sizeof(chunk) - n, "(%u lines lost: buffer full)\n", lost);
    // If this fails, as while the file is being copied, the lines stay for the
    // next time.
    if (!n || R_FAILED(npFsWriteAt(g_path, g_file_offset, chunk, n)))
        return;
    g_file_offset += n;
    npLock(&g_lock);
    memmove(g_buffer, g_buffer + kept, g_length - kept);
    g_length -= kept;
    g_lost -= lost;
    npUnlock(&g_lock);
}

void npLogFlush(void) {
    npLock(&g_flush_lock);
    flush();
    npUnlock(&g_flush_lock);
}
