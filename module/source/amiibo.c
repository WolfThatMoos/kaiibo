// SPDX-License-Identifier: GPL-2.0-only
// The virtual amiibo.
//
// A scan goes from StartDetection to StopDetection. In between, a game waits
// for the activate event or polls the device state, then mounts and reads. It
// may attach its events for each scan (Bananza), once for many (Hyrule
// Warriors: Age of Imprisonment) or never (Ocarina of Time). The SD card says
// what is on the reader:
//   /kaihen/kaiibo/once.bin    this figure, for one read; then it is renamed
//                              to once-used.bin, or once-used-2.bin and so on:
//                              no file is ever replaced or deleted
//   /kaihen/kaiibo/active.bin  this figure, until the file is gone
//   neither, or not a figure   the console's own reader
// With a figure there, the rest of the scan is answered here, and the console's
// NFC service does not hear of it. Most games stop detection soon after they
// have read a figure. Some do so only once it is lifted off (Mario Tennis
// Fever), so once.bin is lifted off a few seconds after it is read, and either
// figure when its file is gone or another takes its place. It must not be
// sooner: Bananza, told so at Unmount, did not stop detection as it does after
// a real scan.
//
// A game may wait for a figure for as long as it runs (Mario Tennis Fever), so
// a helper thread looks for a file during real scans too. If there is one, it
// stops the real scan and goes on with the virtual one. For this the game's
// events are always the module's: the real ones are attached to objects here,
// and the helper passes their signals on.
#include "probe.h"

#define ONCE_PATH "/kaihen/kaiibo/once.bin"
#define USED_PATH "/kaihen/kaiibo/once-used"
#define KEEP_PATH "/kaihen/kaiibo/active.bin"
#define OWNER_PATH "/kaihen/kaiibo/owner.bin"
// Asks for the owner of the next real figure scanned (the overlay's owner
// setup), and its result: "ok", "not-registered" or "failed <code>".
#define CAPTURE_PATH "/kaihen/kaiibo/owner-capture"
#define CAPTURE_RESULT_PATH "/kaihen/kaiibo/owner-result.txt"
#define SAVES_DIR "/kaihen/kaiibo/saves"
#define TAG_SIZE 540        // An NTAG215's 135 pages.
#define TAG_FILE_MAX 2048   // A v3 figure's NTAG I2C plus 2K, such as Kirby Air Riders'.
#define TAG_MODEL 0x54      // Pages 21 and 22: the model number, not encrypted.
#define MODEL_INFO_SIZE 0x40
#define TAG_INFO_SIZE 0x58
#define COMMON_INFO_SIZE 0x40
// RegisterInfo: 0xEC bytes by nnheaders, 0x100 by Longshot. Copying the
// smaller never writes past the game's buffer; the rest is reserved.
#define REGISTER_INFO_SIZE 0xEC
#define AREA_SIZE 0xD8      // A game's saved data on the figure.
#define EXTENDED_SIZE 0x60  // More of it on a format 3 figure, as Kirby Air Riders logged it.
#define TAG_WRITES 0x11     // In page 4, big-endian.
#define HELPER_PERIOD_MS 16
#define HELPER_FILE_PERIODS 30 // About twice a second.
#define FIND_PERIODS 6 // A figure that is there at the start is found 0.1 s later, as a real one.
#ifndef HELD_MS
#define HELD_MS 3000 // The games seen so far stop within 2.3 s if they do it by themselves.
#endif

// nn::nfp results (module 115), as the console gives them.
#define RESULT_WRONG_STATE 0x9273u // 2115-0073
#define RESULT_TAG_REMOVED 0xC273u // 2115-0097
#define RESULT_NOT_REGISTERED 0xF073u // 2115-0120: no owner or nickname.
#define RESULT_NO_AREA 0x10073u // 2115-0128: no game has saved data on it.
#define RESULT_OTHER_GAME 0x13073u // 2115-0152: another game's data is on it.
#define RESULT_AREA_EXISTS 0x15073u // 2115-0168

enum { State_Initialized, State_Searching, State_Found, State_Removed, State_Mounted };

static bool g_ready;    ///< The SDK has what a virtual scan needs.
static u8 g_tag[TAG_FILE_MAX];
static bool g_once;     ///< g_tag is from ONCE_PATH.
static bool g_read;     ///< The game has read g_tag.

// The SDK's functions.
static Result (*g_create_event)(void* event, u32 clear_mode, bool inter_process);
static void (*g_signal_event)(void* event);
static void (*g_destroy_event)(void* event);
static void (*g_clear_event)(void* event);
static bool (*g_try_wait_event)(void* event);
static Result (*g_create_thread)(void* thread, void (*function)(void*), void* arg, void* stack,
                                 size_t stack_size, s32 priority);
static void (*g_start_thread)(void* thread);
static Result (*g_real_attach[2])(void* event, const u64* device);
static u32 (*g_real_state)(const u64* device);
static Result (*g_real_stop)(const u64* device);
static Result (*g_real_register_info)(void* info, const u64* device);

static u32 g_lock;      ///< For all that follows.
static enum { Scan_None, Scan_Real, Scan_Virtual } g_scan;
static u64 g_device;    ///< The handle that the scan is on.
static u32 g_state;     ///< What a virtual scan says it is.
static bool g_all;      ///< It is mounted with its saved data.

/// A virtual figure's saved data, kept in SAVES_DIR/<its ID>.bin as it is here.
typedef struct {
    char magic[4];       ///< "AGS1"
    u32 access_id;       ///< The game's, set when it created its data.
    u32 flags;           ///< Save_Area, Save_Extended
    u32 writes;
    u8 area[AREA_SIZE];
    u8 extended[EXTENDED_SIZE];
} Save;
enum { Save_Area = 1, Save_Extended = 2 };
static Save g_save;     ///< The mounted figure's, as the game changed it.
static bool g_open;     ///< The game opened its data.
static u8 g_owner[REGISTER_INFO_SIZE];
static bool g_has_owner; ///< OWNER_PATH was read at the mount.
static u32 g_finding;   ///< Helper periods until the figure is found.
static u64 g_read_at;   ///< When the game read g_tag.
// Activate, then deactivate.
static u64 g_game_event[2];   ///< The game's object, if the module made it, or 0.
static bool g_attached[2];    ///< The real service signals g_real_event.
static _Alignas(16) u8 g_real_event[2][0x100]; // nn::os::SystemEventType, with room to spare.
static bool g_game_has_real;  ///< Without the helper: the service signals the game itself.

static bool g_helper;
static _Alignas(64) u8 g_helper_thread[0x1000]; // nn::os::ThreadType, with room to spare.
static _Alignas(0x1000) u8 g_helper_stack[0x8000];

bool npTagParse(const u8* data, size_t size) {
    // The capability container of a tag that is an amiibo. The model's last
    // byte is its format: 2, or 3 for the larger figures of Kirby Air Riders and
    // later. The pages read here are where they are in both.
    static const u8 container[4] = {0xF1, 0x10, 0xFF, 0xEE};
    const bool sized = size == TAG_SIZE || size == 532 || size == 572 ||
                       (size > 572 && size <= TAG_FILE_MAX && data[TAG_MODEL + 7] == 0x03);
    return sized && !memcmp(data + 12, container, 4) &&
           (data[TAG_MODEL + 7] == 0x02 || data[TAG_MODEL + 7] == 0x03);
}

void npAmiiboInit(const NpModule* modules, u32 count) {
#define EVENT "EPNS0_15SystemEventTypeE"
#define DEVICE "ERKNS0_12DeviceHandleE"
    const struct {
        void* pointer;
        const char* symbol;
    } wanted[] = {
        {&g_create_event, "_ZN2nn2os17CreateSystemEventEPNS0_15SystemEventTypeENS0_14EventClearModeEb"},
        {&g_signal_event, "_ZN2nn2os17SignalSystemEvent" EVENT},
        {&g_destroy_event, "_ZN2nn2os18DestroySystemEvent" EVENT},
        {&g_clear_event, "_ZN2nn2os16ClearSystemEvent" EVENT},
        {&g_try_wait_event, "_ZN2nn2os18TryWaitSystemEvent" EVENT},
        {&g_create_thread, "_ZN2nn2os12CreateThreadEPNS0_10ThreadTypeEPFvPvES3_S3_mi"},
        {&g_start_thread, "_ZN2nn2os11StartThreadEPNS0_10ThreadTypeE"},
        {&g_real_attach[0], "_ZN2nn3nfp19AttachActivateEventEPNS_2os15SystemEventType" DEVICE},
        {&g_real_attach[1], "_ZN2nn3nfp21AttachDeactivateEventEPNS_2os15SystemEventType" DEVICE},
        {&g_real_state, "_ZN2nn3nfp14GetDeviceState" DEVICE},
        {&g_real_stop, "_ZN2nn3nfp13StopDetection" DEVICE},
        {&g_real_register_info, "_ZN2nn3nfp15GetRegisterInfoEPNS0_12RegisterInfo" DEVICE},
    };
#undef EVENT
#undef DEVICE
    for (u32 w = 0; w < NP_ARRAY_SIZE(wanted); w++)
        for (u32 i = 0; i < count; i++) {
            const u64 at = npModuleFindFunction(&modules[i], wanted[w].symbol);
            if (at) {
                memcpy(wanted[w].pointer, &at, sizeof(at));
                break;
            }
        }
    g_ready = g_create_event && g_signal_event;
    if (!g_ready)
        npLog("the game's SDK lacks an event function: only real amiibo work");
}

static bool loadFrom(const char* path, u8* tag, bool log) {
    size_t size = 0;
    const Result rc = npFsReadFile(path, tag, sizeof(g_tag), &size);
    if (R_FAILED(rc)) {
        if (log && rc != 0x202) // 2002-0001: there is no such file.
            npLog("cannot read %s: 0x%x", path, rc);
        return false;
    }
    if (!npTagParse(tag, size)) {
        if (log)
            npLog("%s is not an amiibo dump (%lu bytes)", path, (unsigned long)size);
        return false;
    }
    return true;
}

/// Reads what the SD card puts on the reader. False: nothing.
static bool loadTag(u8* tag, bool* once, bool log) {
    *once = loadFrom(ONCE_PATH, tag, log);
    return *once || loadFrom(KEEP_PATH, tag, log);
}

static void logTag(const char* when) {
    const u8* m = g_tag + TAG_MODEL;
    npLog("%s: %s, model %02x%02x%02x%02x %02x%02x%02x%02x", when, g_once ? ONCE_PATH : KEEP_PATH,
          m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7]);
}

/// Takes a figure for one read off the reader, once the game has read it.
static void finishOnce(void) {
    // Whoever comes second, such as the next scan, waits until the file is away.
    static u32 renaming;
    npLock(&renaming);
    npLock(&g_lock);
    const bool used_up = g_once && g_read;
    if (used_up)
        g_once = g_read = false;
    npUnlock(&g_lock);
    if (!used_up) {
        npUnlock(&renaming);
        return;
    }
    // Another figure may have taken its place already: that one is still to come.
    static u8 now[sizeof(g_tag)];
    if (loadFrom(ONCE_PATH, now, false) && memcmp(now, g_tag, 532)) {
        npLog("%s was read, and is another figure now", ONCE_PATH);
        npUnlock(&renaming);
        return;
    }
    char used[64];
    Result rc = 0;
    for (u32 i = 1; i <= 999; i++) {
        if (i == 1)
            npSnprintf(used, sizeof(used), "%s.bin", USED_PATH);
        else
            npSnprintf(used, sizeof(used), "%s-%u.bin", USED_PATH, i);
        rc = npFsRenameFile(ONCE_PATH, used);
        if (rc != 0x402) // 2002-0002: there is such a file. A rename never replaces one.
            break;
    }
    if (R_FAILED(rc))
        npLog("cannot rename %s: 0x%x", ONCE_PATH, rc);
    else
        npLog("%s was read: it is now %s", ONCE_PATH, used);
    npUnlock(&renaming);
}

/// Logs a step the first time, and has it on the SD card before going on: if
/// the game dies in the step, the log says where.
static void step(u32 number, const char* what) {
    static u32 done;
    if (__atomic_fetch_or(&done, 1u << number, __ATOMIC_RELAXED) & (1u << number))
        return;
    npLog("step %u: %s", number, what);
    npLogFlush();
}

/// Makes the game's event object one that the module can signal. The last
/// argument must stay false: an event between processes needs svcCreateEvent,
/// which the kernel does not let a game call. It ends the game's process.
/// This kind lives in the game's memory, and the SDK's functions take both.
static bool createEvent(u64 event) {
    const Result rc = g_create_event((void*)(uintptr_t)event, 1 /* auto clear */, false);
    if (R_FAILED(rc))
        npLog("cannot create an event: 0x%x", rc);
    return R_SUCCEEDED(rc);
}

// --------------------------------------------------------------- helper

/// With g_lock held, and between a scan's start and its stop: outside that, a
/// game may have destroyed its event.
static void signalGame(u32 which) {
    if (g_game_event[which])
        g_signal_event((void*)(uintptr_t)g_game_event[which]);
}

/// A real scan waits: if the SD card has a figure now, goes on with that.
static void switchToVirtual(void) {
    static u8 tag[sizeof(g_tag)];
    static bool failed;
    bool once;
    if (!loadTag(tag, &once, false))
        return;
    npLock(&g_lock);
    // Not while a real figure is being read.
    if (g_scan == Scan_Real && g_real_state(&g_device) == State_Searching) {
        const Result rc = g_real_stop(&g_device);
        if (R_SUCCEEDED(rc)) {
            memcpy(g_tag, tag, sizeof(g_tag));
            g_once = once;
            g_read = false;
            g_state = State_Found;
            g_scan = Scan_Virtual;
            logTag("figure during the scan");
            signalGame(0);
        } else if (!failed) {
            failed = true;
            npLog("cannot stop the real scan: 0x%x", rc);
        }
    }
    npUnlock(&g_lock);
}

/// A virtual scan goes on: lifts the figure off the reader if it is time.
static void liftOff(void) {
    static u8 tag[sizeof(g_tag)];
    bool once;
    const bool any = loadTag(tag, &once, false);
    npLock(&g_lock);
    const bool there = any && once == g_once && !memcmp(tag, g_tag, TAG_MODEL + 8);
    const bool held = g_read && npTicksToMs(npNowTicks() - g_read_at) >= HELD_MS;
    // Not while the game reads it.
    const bool lift = g_scan == Scan_Virtual && g_state != State_Removed &&
                      ((!there && (g_state == State_Found || held)) || (g_once && held));
    npUnlock(&g_lock);
    if (!lift)
        return;
    finishOnce(); // First, so that the game's next scan does not find it again.
    npLock(&g_lock);
    if (g_scan == Scan_Virtual) { // The game has not stopped meanwhile.
        g_state = State_Removed;
        npLog("figure lifted off");
        signalGame(1);
    }
    npUnlock(&g_lock);
}

/// Runs on a thread of the SDK's own making, as its event functions need.
static void helperMain(void* arg) {
    (void)arg;
    for (u32 periods = 0;;) {
        svcSleepThread(HELPER_PERIOD_MS * 1000000ll);
        npLock(&g_lock);
        for (u32 i = 0; i < 2; i++) {
            if (!g_attached[i] || !g_try_wait_event(g_real_event[i]))
                continue;
            g_clear_event(g_real_event[i]); // In case it does not clear itself.
            if (g_scan == Scan_Real)
                signalGame(i);
        }
        // Pragmata misses a signal that comes before StartDetection returns.
        if (g_scan == Scan_Virtual && g_state == State_Searching && g_finding && !--g_finding) {
            g_state = State_Found;
            npLog("figure found");
            signalGame(0);
        }
        const u32 scan = g_scan;
        npUnlock(&g_lock);
        if (scan == Scan_None) {
            periods = 0;
        } else if (++periods == HELPER_FILE_PERIODS) {
            periods = 0;
            if (scan == Scan_Real)
                switchToVirtual();
            else
                liftOff();
        }
    }
}

/// Starts the helper, on the game's first use of a device. Not sooner: the SDK
/// may not be set up yet. Without it, figures count from the next scan only.
static void startHelper(void) {
    static bool tried;
    if (__atomic_exchange_n(&tried, true, __ATOMIC_ACQ_REL))
        return;
    if (!g_destroy_event || !g_clear_event || !g_try_wait_event || !g_create_thread ||
        !g_start_thread || !g_real_attach[0] || !g_real_attach[1] || !g_real_state ||
        !g_real_stop) {
        npLog("no helper: the game's SDK lacks a function");
        return;
    }
    step(5, "creating the helper thread");
    const Result rc = g_create_thread(g_helper_thread, helperMain, NULL, g_helper_stack,
                                      sizeof(g_helper_stack), 16 /* the SDK's default */);
    if (R_FAILED(rc)) {
        npLog("no helper: 0x%x", rc);
        return;
    }
    g_start_thread(g_helper_thread);
    g_helper = true;
    step(6, "helper started");
}

// -------------------------------------------------------------- answers

/// ModelInfo: the tag's model with the series moved before the number, and
/// the number little-endian. Confirmed against a real scan in Bananza. For a
/// format 3 figure the console adds 0x20 to the variant: a real Bandana Waddle
/// Dee (1F03010004C91E03) gave Kirby Air Riders 1f 03 21. Without it, the game
/// takes the figure for one that cannot race.
static void fillModelInfo(u8* out) {
    const u8* m = g_tag + TAG_MODEL;
    memset(out, 0, MODEL_INFO_SIZE);
    out[0] = m[0];
    out[1] = m[1];
    out[2] = m[2] | (m[7] == 0x03 ? 0x20 : 0);
    out[3] = m[6];
    out[4] = m[5];
    out[5] = m[4];
    out[6] = m[3];
}

/// TagInfo: the tag's ID and kind, as libnx describes it. Pages 0 and 1 hold
/// the ID's 7 bytes, with a check byte after the third.
static void fillTagInfo(u8* out) {
    const u32 kind[2] = {1 /* type A */, 2 /* type 2 */};
    memset(out, 0, TAG_INFO_SIZE);
    memcpy(out, g_tag, 3);
    memcpy(out + 3, g_tag + 4, 4);
    out[10] = 7;
    memcpy(out + 0x20, kind, sizeof(kind));
}

/// CommonInfo: date of the last write (u16 year, u8 month, u8 day), u16 write
/// count, u16 version, u32 size of a game's area. The date is encrypted in
/// the dump, so it is made up.
static void fillCommonInfo(u8* out) {
    const u16 year = 2020, writes = (u16)((g_tag[TAG_WRITES] << 8 | g_tag[TAG_WRITES + 1]) + g_save.writes);
    const u32 area = 0xD8;
    memset(out, 0, COMMON_INFO_SIZE);
    memcpy(out, &year, sizeof(year));
    out[2] = out[3] = 1;
    memcpy(out + 4, &writes, sizeof(writes));
    memcpy(out + 8, &area, sizeof(area));
}

/// SAVES_DIR/<the figure's 7-byte ID in hex>.bin
static void savePath(char* out, size_t cap, const u8* tag) {
    const u8 id[7] = {tag[0], tag[1], tag[2], tag[4], tag[5], tag[6], tag[7]};
    npSnprintf(out, cap, SAVES_DIR "/%02x%02x%02x%02x%02x%02x%02x.bin", id[0], id[1], id[2], id[3],
               id[4], id[5], id[6]);
}

/// What a mount finds: the owner and the figure's saved data. Read before the
/// lock is taken, since the SD card is slow.
static void loadMounted(const u8* tag, Save* save, u8* owner, bool* has_owner) {
    char path[64];
    size_t size = 0;
    savePath(path, sizeof(path), tag);
    memset(save, 0, sizeof(*save));
    if (R_FAILED(npFsReadFile(path, save, sizeof(*save), &size)) || size != sizeof(*save) ||
        memcmp(save->magic, "AGS1", 4))
        memset(save, 0, sizeof(*save));
    *has_owner = R_SUCCEEDED(npFsReadFile(OWNER_PATH, owner, REGISTER_INFO_SIZE, &size)) &&
                 size == REGISTER_INFO_SIZE;
}

/// Writes a figure's saved data: to a temporary file first, so that a figure
/// never has half of it.
static void writeSave(const u8* tag, const Save* save) {
    char path[64], temporary[72];
    savePath(path, sizeof(path), tag);
    npSnprintf(temporary, sizeof(temporary), "%s.tmp", path);
    npFsCreateDirectory(SAVES_DIR);
    Result rc = npFsWriteFile(temporary, save, sizeof(*save));
    if (R_SUCCEEDED(rc)) {
        npFsDeleteFile(path);
        rc = npFsRenameFile(temporary, path);
    }
    if (R_FAILED(rc))
        npLog("cannot save %s: 0x%x", path, rc);
    else
        npLog("saved the game's data to %s", path);
}

void npAmiiboOwnerSeen(const u8* info) {
    static bool done;
    if (__atomic_exchange_n(&done, true, __ATOMIC_ACQ_REL))
        return;
    u8 old[REGISTER_INFO_SIZE];
    size_t size = 0;
    if (R_SUCCEEDED(npFsReadFile(OWNER_PATH, old, sizeof(old), &size)))
        return; // There is one: it is never replaced.
    const Result rc = npFsWriteFile(OWNER_PATH, info, REGISTER_INFO_SIZE);
    npLog(R_SUCCEEDED(rc) ? "copied this figure's owner and nickname to " OWNER_PATH
                          : "cannot copy the owner to " OWNER_PATH);
}

/// Answers a call on a mounted figure's saved data, with g_lock held. *flush:
/// the file is to be written.
static u32 answerSaved(NpFunction f, const u64* a, bool* flush) {
    const bool extended = g_tag[TAG_MODEL + 7] == 0x03; // Format 3: Kirby Air Riders' figures.
    void* out = (void*)(uintptr_t)a[0];
    switch (f) {
        case Fn_CommonInfo:
            if (out)
                fillCommonInfo(out);
            return 0;
        case Fn_RegisterInfo:
            if (!g_has_owner)
                return RESULT_NOT_REGISTERED;
            if (out)
                memcpy(out, g_owner, sizeof(g_owner));
            return 0;
        case Fn_OpenArea:
            if (!(g_save.flags & Save_Area))
                return RESULT_NO_AREA;
            if (g_save.access_id != (u32)a[1])
                return RESULT_OTHER_GAME;
            g_open = true;
            return 0;
        case Fn_CreateArea: {
            // ApplicationAreaCreateInfo: the access ID, the first data (at 8), its size (at 16).
            const u8* info = (const u8*)(uintptr_t)a[1];
            if (g_save.flags & Save_Area)
                return RESULT_AREA_EXISTS;
            if (!info)
                return RESULT_WRONG_STATE;
            u64 data;
            u32 id, size;
            memcpy(&id, info, 4);
            memcpy(&data, info + 8, 8);
            memcpy(&size, info + 16, 4);
            memcpy(g_save.magic, "AGS1", 4);
            g_save.access_id = id;
            g_save.flags |= Save_Area;
            memset(g_save.area, 0, AREA_SIZE);
            if (data)
                memcpy(g_save.area, (const void*)(uintptr_t)data, size < AREA_SIZE ? size : AREA_SIZE);
            g_open = true;
            *flush = true; // A real figure is written at once.
            npLog("the game created its data on the virtual figure (%u bytes)", size);
            return 0;
        }
        case Fn_GetArea:
        case Fn_GetArea32: {
            if (!g_open)
                return RESULT_WRONG_STATE;
            const u64 n = a[3] < AREA_SIZE ? a[3] : AREA_SIZE;
            if (out)
                memcpy(out, g_save.area, n);
            if (a[1] && f == Fn_GetArea)
                *(u64*)(uintptr_t)a[1] = n;
            else if (a[1])
                *(u32*)(uintptr_t)a[1] = (u32)n;
            return 0;
        }
        case Fn_SetArea: {
            if (!g_open || !a[1])
                return RESULT_WRONG_STATE;
            const u64 n = a[2] < AREA_SIZE ? a[2] : AREA_SIZE;
            memset(g_save.area, 0, AREA_SIZE);
            memcpy(g_save.area, (const void*)(uintptr_t)a[1], n);
            return 0;
        }
        // Only format 3 figures have more. What an older one answers is a guess.
        case Fn_ExtendedInfo:
            if (!g_open)
                return RESULT_WRONG_STATE;
            if (out) {
                const u32 size = extended ? EXTENDED_SIZE : 0;
                memcpy(out, &size, sizeof(size));
            }
            return 0;
        case Fn_GetExtended: {
            if (!g_open)
                return RESULT_WRONG_STATE;
            const u64 n = !extended ? 0 : a[3] < EXTENDED_SIZE ? a[3] : EXTENDED_SIZE;
            if (out && n)
                memcpy(out, g_save.extended, n);
            if (a[1])
                *(u64*)(uintptr_t)a[1] = n;
            return 0;
        }
        case Fn_SetExtended: {
            if (!g_open || !extended || !a[1])
                return RESULT_WRONG_STATE;
            const u64 n = a[2] < EXTENDED_SIZE ? a[2] : EXTENDED_SIZE;
            memset(g_save.extended, 0, EXTENDED_SIZE);
            memcpy(g_save.extended, (const void*)(uintptr_t)a[1], n);
            g_save.flags |= Save_Extended;
            return 0;
        }
        case Fn_Flush:
            if (g_save.flags & Save_Area) {
                g_save.writes++;
                *flush = true;
            }
            return 0;
        default: // Restore
            return 0;
    }
}

// The owner setup. With CAPTURE_PATH there, the next real figure the game
// mounts is mounted with its saved data as well (the game asked for its model
// at least, which this includes), and its register info is read from the SDK
// and written to OWNER_PATH, replacing any. So it works in any game, not only
// in those that read the owner themselves.
static bool g_capturing;

static void captureResult(const char* text) {
    npFsWriteFile(CAPTURE_RESULT_PATH, text, strlen(text));
    npFsDeleteFile(CAPTURE_PATH);
}

void npAmiiboMountEnter(NpFunction f, u64* a) {
    g_capturing = false;
    u8 flag[8];
    size_t size = 0;
    if (!g_real_register_info || R_FAILED(npFsReadFile(CAPTURE_PATH, flag, sizeof(flag), &size)))
        return;
    g_capturing = true;
    if (f == Fn_Mount)
        a[2] = 3; // MountTarget: 1 the model, 2 the saved data.
}

void npAmiiboMountLeave(const u64* a, u32 result) {
    if (!g_capturing)
        return;
    g_capturing = false;
    char text[48];
    if (result) {
        npSnprintf(text, sizeof(text), "failed 2%03u-%04u", result & 0x1FF, (result >> 9) & 0x1FFF);
        npLog("owner setup: the figure did not mount (0x%x)", result);
        captureResult(text);
        return;
    }
    static u8 info[0x100]; // (more than the SDK's 0xEC: it never writes past)
    memset(info, 0, sizeof(info));
    const Result rc = g_real_register_info(info, (const u64*)(uintptr_t)a[0]);
    if (rc == RESULT_NOT_REGISTERED) {
        npLog("owner setup: this figure has no owner");
        captureResult("not-registered");
    } else if (R_FAILED(rc)) {
        npSnprintf(text, sizeof(text), "failed 2%03u-%04u", rc & 0x1FF, (rc >> 9) & 0x1FFF);
        npLog("owner setup: cannot read the owner (0x%x)", rc);
        captureResult(text);
    } else if (R_FAILED(npFsWriteFile(OWNER_PATH, info, REGISTER_INFO_SIZE))) {
        npLog("owner setup: cannot write " OWNER_PATH);
        captureResult("failed writing owner.bin");
    } else {
        npLog("owner setup: copied this figure's owner and nickname to " OWNER_PATH);
        captureResult("ok");
    }
}

static u32 deviceOf(NpFunction f, const u64* a, u64* out) {
    const bool second = f == Fn_Activate || f == Fn_Deactivate || f == Fn_ModelInfo ||
                        f == Fn_TagInfo || f == Fn_CommonInfo || f == Fn_RegisterInfo ||
                        f == Fn_ExtendedInfo;
    const bool third = f == Fn_GetArea || f == Fn_GetArea32 || f == Fn_GetExtended;
    const u64 at = a[third ? 2 : second ? 1 : 0];
    *out = at ? *(const u64*)(uintptr_t)at : 0;
    return at != 0;
}

/// The game attaches an event. True if it is answered here.
static bool attach(u32 which, const u64* a, u64 device, u64* out_result) {
    if (!a[0])
        return false;
    Result rc = 0;
    if (g_helper) {
        step(1 + which, which ? "attaching the deactivate event" : "attaching the activate event");
        npLock(&g_lock);
        g_game_event[which] = 0;
        if (g_attached[which]) {
            g_attached[which] = false;
            g_destroy_event(g_real_event[which]);
        }
        rc = g_real_attach[which](g_real_event[which], &device);
        if (R_SUCCEEDED(rc)) {
            g_attached[which] = true;
            if (createEvent(a[0]))
                g_game_event[which] = a[0];
        }
        npUnlock(&g_lock);
        *out_result = rc;
        return true;
    }
    // Without the helper, the events are either the service's or the module's
    // for as long as the game keeps them: a figure that is there now decides.
    if (!which) {
        bool once;
        static u8 tag[sizeof(g_tag)];
        g_game_event[0] = g_game_event[1] = 0;
        g_game_has_real = !loadTag(tag, &once, false);
    }
    if (g_game_has_real || !createEvent(a[0]))
        return false;
    g_game_event[which] = a[0];
    *out_result = 0;
    return true;
}

bool npAmiiboAnswer(NpFunction f, const u64* a, u64* out_result) {
    if (!g_ready)
        return false;
    if (f == Fn_Finalize) {
        npLock(&g_lock);
        g_scan = Scan_None;
        g_game_has_real = false;
        for (u32 i = 0; i < 2; i++) {
            g_game_event[i] = 0;
            if (g_attached[i])
                g_destroy_event(g_real_event[i]);
            g_attached[i] = false;
        }
        npUnlock(&g_lock);
        finishOnce();
        return false; // The real service is finalized as well.
    }
    switch (f) {
        case Fn_Activate: case Fn_Deactivate: case Fn_Start: case Fn_Stop: case Fn_Mount:
        case Fn_Unmount: case Fn_ModelInfo: case Fn_TagInfo: case Fn_DeviceState:
        case Fn_MountAll: case Fn_CommonInfo: case Fn_RegisterInfo: case Fn_OpenArea:
        case Fn_GetArea: case Fn_GetArea32: case Fn_SetArea: case Fn_CreateArea: case Fn_Flush:
        case Fn_Handle: case Fn_ExtendedInfo: case Fn_GetExtended: case Fn_SetExtended: break;
        default: return false;
    }
    u64 device;
    if (!deviceOf(f, a, &device))
        return false;
    if (f == Fn_Activate || f == Fn_Deactivate || f == Fn_Start)
        startHelper();
    if (f == Fn_Activate || f == Fn_Deactivate)
        return attach(f == Fn_Deactivate, a, device, out_result);

    if (f == Fn_Start) {
        npLock(&g_lock);
        g_scan = Scan_None; // The helper leaves g_tag alone from here on.
        npUnlock(&g_lock);
        finishOnce(); // If the game did not stop the last scan.
        const bool loaded = loadTag(g_tag, &g_once, true);
        g_read = false;
        if (!loaded || g_game_has_real) {
            g_once = false;
            npLog("scan: the console's reader%s", loaded ? ", as the game awaits its events" : "");
            npLock(&g_lock);
            g_device = device;
            npUnlock(&g_lock);
            return false; // npAmiiboStarted is next.
        }
        logTag("scan");
        step(3, "finding the figure");
        npLock(&g_lock);
        g_device = device;
        g_scan = Scan_Virtual;
        if (g_helper) {
            g_state = State_Searching;
            g_finding = FIND_PERIODS;
        } else {
            g_state = State_Found;
            signalGame(0);
        }
        npUnlock(&g_lock);
        step(4, "scan answered");
        *out_result = 0;
        return true;
    }

    // A mount reads the owner and the figure's saved data first.
    static Save loaded, flushed;
    static u8 owner[REGISTER_INFO_SIZE];
    bool has_owner = false, flush = false;
    if (f == Fn_Mount || f == Fn_MountAll) {
        npLock(&g_lock);
        const bool virtual_scan = g_scan == Scan_Virtual;
        npUnlock(&g_lock);
        if (virtual_scan)
            loadMounted(g_tag, &loaded, owner, &has_owner);
    }
    u32 result = 0;
    npLock(&g_lock);
    const bool mine = g_scan == Scan_Virtual && device == g_device;
    if (f == Fn_Stop && device == g_device)
        g_scan = Scan_None; // The game may destroy its events next.
    if (!mine) {
        npUnlock(&g_lock);
        return false;
    }
    const u32 not_now = g_state == State_Removed ? RESULT_TAG_REMOVED : RESULT_WRONG_STATE;
    switch (f) {
        case Fn_Stop:
            break;
        case Fn_Mount:
        case Fn_MountAll:
            if (g_state == State_Found) {
                g_state = State_Mounted;
                g_all = f == Fn_MountAll || ((u32)a[2] & 2); // MountTarget: 1 model, 2 saved data.
                g_save = loaded;
                memcpy(g_owner, owner, sizeof(g_owner));
                g_has_owner = has_owner;
                g_open = false;
            } else {
                result = not_now;
            }
            break;
        case Fn_Unmount:
            if (g_state == State_Mounted)
                g_state = State_Found;
            else
                result = not_now;
            break;
        case Fn_ModelInfo:
            if (g_state != State_Mounted) {
                result = not_now;
            } else if (a[0]) {
                fillModelInfo((u8*)(uintptr_t)a[0]);
                g_read = true;
                g_read_at = npNowTicks();
            }
            break;
        // The saved data. The dump's is encrypted, so it is not used: the owner
        // is OWNER_PATH's (copied from a real figure), and each figure's game
        // data is its own file in SAVES_DIR. Without OWNER_PATH the figure
        // passes for one that was never set up.
        case Fn_CommonInfo:
        case Fn_RegisterInfo:
        case Fn_OpenArea:
        case Fn_CreateArea:
        case Fn_GetArea:
        case Fn_GetArea32:
        case Fn_SetArea:
        case Fn_ExtendedInfo:
        case Fn_GetExtended:
        case Fn_SetExtended:
        case Fn_Flush:
        case Fn_Handle: // Restore: nothing to restore.
            if (g_state != State_Mounted || !g_all)
                result = not_now;
            else
                result = answerSaved(f, a, &flush);
            if (flush)
                flushed = g_save;
            break;
        case Fn_TagInfo:
            if (g_state != State_Found && g_state != State_Mounted)
                result = not_now;
            else if (a[0])
                fillTagInfo((u8*)(uintptr_t)a[0]);
            break;
        default: // Fn_DeviceState
            result = g_state;
            break;
    }
    npUnlock(&g_lock);
    if (flush)
        writeSave(g_tag, &flushed);
    if (f == Fn_Stop)
        finishOnce();
    *out_result = result;
    return true;
}

void npAmiiboStarted(void) {
    npLock(&g_lock);
    g_scan = Scan_Real;
    npUnlock(&g_lock);
}
