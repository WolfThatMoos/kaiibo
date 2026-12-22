// SPDX-License-Identifier: GPL-2.0-only
// Loads the pretended game and SDK (AArch64 NSO-like images) into this
// process as rtld would, hooks the game with the probe's own code, runs the
// game and checks that it saw no difference and that the log is right.
// Needs an AArch64 host, because it runs the images' code.
#include "../source/probe.h"
#include <elf.h>
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <sys/mman.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { printf("FAILED line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

typedef struct { u64 addr, size; u32 type, perm; } Region;
static Region g_regions[16];
static u32 g_region_count;
static char g_log[0x20000];
static u32 g_log_size;
static u32 g_ro_writes;
static bool g_readonly_slots, g_execute_only;

Result svcQueryMemory(MemoryInfo* info, u32* page_info, u64 address) {
    *page_info = 0;
    memset(info, 0, sizeof(*info));
    u64 next = ~0ull;
    for (u32 i = 0; i < g_region_count; i++) {
        const Region* r = &g_regions[i];
        if (address >= r->addr && address < r->addr + r->size) {
            info->addr = r->addr; info->size = r->size; info->type = r->type;
            info->perm = g_readonly_slots && r->perm == Perm_Rw ? Perm_R : r->perm;
            return 0;
        }
        if (r->addr > address && r->addr < next) next = r->addr;
    }
    info->addr = address; info->size = next - address;
    return 0;
}
Result svcSetMemoryPermission(void* a, u64 n, u32 p) { (void)a; (void)n; (void)p; return 0xD401; } // As if locked.
void svcSleepThread(s64 ns) { usleep((useconds_t)(ns / 1000)); }
typedef struct { void (*f)(void*); void* arg; } Start;
static void* threadMain(void* p) { Start s = *(Start*)p; s.f(s.arg); return NULL; }
static void startThread(void (*f)(void*), void* arg) {
    static Start s; s = (Start){f, arg}; pthread_t t; CHECK(!pthread_create(&t, NULL, threadMain, &s));
}
// The SD card's figure files.
typedef struct { const char* path; u8 data[0x900]; size_t size; } SdFile;
static SdFile g_once = {"/kaihen/kaiibo/once.bin", {0}, 0}, g_keep = {"/kaihen/kaiibo/active.bin", {0}, 0},
              g_used = {"/kaihen/kaiibo/once-used.bin", {0}, 0}, g_used2 = {"/kaihen/kaiibo/once-used-2.bin", {0}, 0};
// Other files the module may make: the owner, and the figures' saved data.
static struct { char path[96]; u8 data[0x200]; size_t size; } g_made[8];
static SdFile* sdFile(const char* p) {
    SdFile* const all[] = {&g_once, &g_keep, &g_used, &g_used2};
    for (int i = 0; i < 4; i++) if (!strcmp(all[i]->path, p)) return all[i];
    CHECK(!"an unknown file"); return NULL;
}
static bool madeName(const char* p) {
    return !strcmp(p, "/kaihen/kaiibo/owner.bin") || !strncmp(p, "/kaihen/kaiibo/saves/", 21) ||
           !strcmp(p, "/kaihen/kaiibo/owner-capture") || !strcmp(p, "/kaihen/kaiibo/owner-result.txt");
}
static int made(const char* p, bool create) {
    CHECK(madeName(p));
    for (int i = 0; i < 8; i++) if (!strcmp(g_made[i].path, p)) return i;
    if (!create) return -1;
    for (int i = 0; i < 8; i++) if (!g_made[i].path[0]) { snprintf(g_made[i].path, sizeof(g_made[i].path), "%s", p); return i; }
    CHECK(!"too many files"); return -1;
}
static u32 g_writes; // Files the module wrote.
// The owner setup's request, and whether its result is want (and the request gone).
static void request(void) {
    const int f = made("/kaihen/kaiibo/owner-capture", true);
    memcpy(g_made[f].data, "1", 1); g_made[f].size = 1;
}
static bool result(const char* want) {
    const int r = made("/kaihen/kaiibo/owner-result.txt", false);
    return r >= 0 && g_made[r].size == strlen(want) && !memcmp(g_made[r].data, want, strlen(want)) &&
           made("/kaihen/kaiibo/owner-capture", false) < 0;
}
Result npFsReadFile(const char* p, void* buf, size_t cap, size_t* out) {
    *out = 0;
    if (madeName(p)) {
        const int i = made(p, false);
        if (i < 0) return 0x202;
        if (g_made[i].size > cap) return 0x559;
        memcpy(buf, g_made[i].data, g_made[i].size); *out = g_made[i].size; return 0;
    }
    SdFile* f = sdFile(p);
    if (!f->size) return 0x202; // Path not found.
    if (f->size > cap) return 0x559; // Out of memory, as libounce says it.
    memcpy(buf, f->data, f->size); *out = f->size; return 0;
}
Result npFsWriteFile(const char* p, const void* d, size_t n) {
    const int i = made(p, true); CHECK(n <= sizeof(g_made[i].data));
    memcpy(g_made[i].data, d, n); g_made[i].size = n; g_writes++; return 0;
}
// The module may delete only its own saved data and the setup's request: never a figure's file, nor the owner.
Result npFsDeleteFile(const char* p) {
    CHECK(!strncmp(p, "/kaihen/kaiibo/saves/", 21) || !strcmp(p, "/kaihen/kaiibo/owner-capture") ||
          !strcmp(p, "/kaihen/kaiibo/owner-result.txt"));
    const int i = made(p, false); if (i < 0) return 0x202;
    memset(&g_made[i], 0, sizeof(g_made[i])); return 0;
}
Result npFsRenameFile(const char* a, const char* b) {
    if (madeName(a)) {
        const int x = made(a, false); if (x < 0) return 0x202;
        if (made(b, false) >= 0) return 0x402;
        const int y = made(b, true); memcpy(g_made[y].data, g_made[x].data, sizeof(g_made[y].data)); g_made[y].size = g_made[x].size;
        memset(&g_made[x], 0, sizeof(g_made[x])); return 0;
    }
    SdFile *x = sdFile(a), *y = sdFile(b);
    if (!x->size) return 0x202;
    if (y->size) return 0x402; // It exists.
    memcpy(y->data, x->data, sizeof(y->data)); y->size = x->size; x->size = 0; return 0;
}
Result npRoWriteCode(u64 address, const void* data, u32 size) {
    memcpy((void*)address, data, size); g_ro_writes++; return 0;
}
bool npFsReady(void) { return true; }
Result npFsCreateDirectory(const char* p) { (void)p; return 0; }
Result npFsCreateFile(const char* p) { return strstr(p, "-01.txt") ? 0x402 : 0; } // Run 1 exists.
Result npFsWriteAt(const char* p, s64 at, const void* d, size_t n) {
    CHECK(!strcmp(p, "/kaihen/kaiibo/logs/0400000000001000-02.txt"));
    static s64 end; CHECK(at == end); end += n; CHECK(g_log_size + n < sizeof(g_log));
    memcpy(g_log + g_log_size, d, n); g_log_size += n; return 0;
}

static u64 load(const char* path) {
    FILE* f = fopen(path, "rb"); CHECK(f);
    static u8 file[0x100000]; CHECK(fread(file, 1, sizeof(file), f) > sizeof(Elf64_Ehdr)); fclose(f);
    const Elf64_Ehdr* e = (void*)file; const Elf64_Phdr* p = (void*)(file + e->e_phoff);
    u64 size = 0;
    for (int i = 0; i < e->e_phnum; i++)
        if (p[i].p_type == PT_LOAD && p[i].p_vaddr + p[i].p_memsz > size) size = p[i].p_vaddr + p[i].p_memsz;
    size = (size + 0x3FFF) & ~0x3FFFull;
    u8* m = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0); CHECK(m != MAP_FAILED);
    for (int i = 0; i < e->e_phnum; i++) {
        if (p[i].p_type != PT_LOAD) continue;
        memcpy(m + p[i].p_vaddr, file + p[i].p_offset, p[i].p_filesz);
        const bool x = p[i].p_flags & PF_X, w = p[i].p_flags & PF_W;
        g_regions[g_region_count++] = (Region){(u64)m + p[i].p_vaddr, (p[i].p_memsz + 0x3FFF) & ~0x3FFFull,
            w ? MemType_CodeMutable : MemType_CodeStatic, x ? Perm_Rx : w ? Perm_Rw : Perm_R};
    }
    return (u64)m;
}

typedef struct { const NpModule* sdk; bool lazy; u32 count; } Bind;
static void bindImport(const NpModule* m, const char* name, u64 slot, s64 addend, void* ctx) {
    (void)m; Bind* b = ctx; b->count++;
    if (b->lazy && strstr(name, "nfp") && !strstr(name, "g_data")) { *(u64*)slot = 0xDEAD0000; return; } // As not bound yet.
    u64 real = npModuleFindFunction(b->sdk, name);
    if (!real) { // The data symbol, found through a pointer the test gets from the SDK's table.
        CHECK(strstr(name, "g_data")); extern u64 g_data_address; real = g_data_address;
    }
    *(u64*)slot = real + addend;
}
u64 g_data_address;

static void relocateSelf(const NpModule* m, const char* path) { // RELATIVE ones, from the file.
    FILE* f = fopen(path, "rb"); static u8 file[0x100000]; CHECK(fread(file, 1, sizeof(file), f)); fclose(f);
    const Elf64_Ehdr* e = (void*)file; const Elf64_Shdr* s = (void*)(file + e->e_shoff);
    for (int i = 0; i < e->e_shnum; i++) {
        if (s[i].sh_type == SHT_RELA)
            for (u64 k = 0; k < s[i].sh_size / sizeof(Elf64_Rela); k++) {
                const Elf64_Rela* r = (const Elf64_Rela*)(file + s[i].sh_offset) + k;
                if (ELF64_R_TYPE(r->r_info) == 1027) *(u64*)(m->base + r->r_offset) = m->base + r->r_addend;
            }
        if (s[i].sh_type == SHT_DYNSYM) {
            const Elf64_Sym* y = (void*)(file + s[i].sh_offset); const char* str = (char*)file + s[s[i].sh_link].sh_offset;
            for (u64 k = 0; k < s[i].sh_size / sizeof(*y); k++)
                if (y[k].st_shndx && strstr(str + y[k].st_name, "g_data")) g_data_address = m->base + y[k].st_value;
        }
    }
}

static u32 occurrences(const char* what) {
    u32 n = 0; for (const char* p = g_log; (p = strstr(p, what)); p++) n++; return n;
}

// Waits for the figure and reads it, without stopping the scan.
static u64 waitRead(const NpModule* game, u8* model) {
    return ((u64(*)(u8*))npModuleFindFunction(game, "gameReadOnly"))(model);
}

int main(int argc, char** argv) {
    CHECK(argc >= 4); g_readonly_slots = !strcmp(argv[3], "readonly"); g_execute_only = !strcmp(argv[3], "executeonly");
    load(argv[1]); load(argv[2]);
    NpModule m[NP_MAX_MODULES]; CHECK(npModulesList(m, NP_MAX_MODULES) == 2);
    int game = npModuleFindFunction(&m[0], "gameRun") ? 0 : 1; const NpModule* sdk = &m[!game];
    u64 run = npModuleFindFunction(&m[game], "gameRun"); CHECK(run);
    u8 id[0x20]; u32 idsize = 0; CHECK(npModuleBuildId(&m[game], id, &idsize, sizeof(id)) && idsize == 20);
    relocateSelf(&m[!game], argv[2]); relocateSelf(&m[game], argv[1]);
    Bind b = {sdk, false, 0}; CHECK(npModuleEachImport(&m[game], bindImport, &b)); CHECK(b.count == 34);
    for (u32 i = 0; i < g_region_count; i++)
        if (g_regions[i].perm == Perm_Rx)
            CHECK(!mprotect((void*)g_regions[i].addr, g_regions[i].size, PROT_READ | PROT_EXEC));
    CHECK(((u64(*)(void))run)() == 0); // The game works unhooked.

    b.lazy = true; CHECK(npModuleEachImport(&m[game], bindImport, &b));
    npLogSetProgram(0x0400000000001000);
    npAmiiboInit(m, 2); // No file: all the checks below are of the real path.
    if (g_execute_only) {
        // Its text must not be read: the word that locates MOD0 is spoiled. A
        // small loader's data ends where the game's text begins, as rtld's.
        const u64 base = m[game].base; Region* text = NULL;
        for (u32 i = 0; i < g_region_count; i++) if (g_regions[i].addr == base) text = &g_regions[i];
        CHECK(text && !mprotect((void*)base, text->size, PROT_READ | PROT_WRITE));
        ((u32*)base)[1] = 0x7FFFFFF0; CHECK(!mprotect((void*)base, text->size, PROT_READ | PROT_EXEC));
        text->perm = Perm_X;
        g_regions[g_region_count++] = (Region){base - 0xC000, 0x4000, MemType_CodeStatic, Perm_Rx};
        g_regions[g_region_count++] = (Region){base - 0x8000, 0x4000, MemType_CodeStatic, Perm_R};
        g_regions[g_region_count++] = (Region){base - 0x4000, 0x4000, MemType_CodeMutable, Perm_Rw};
        NpModule again[NP_MAX_MODULES]; const u32 n = npModulesList(again, NP_MAX_MODULES); u32 found = 0;
        CHECK(n == 3);
        for (u32 i = 0; i < n; i++)
            if (again[i].base == base) { CHECK(again[i].execute_only && again[i].end == m[game].end && again[i].ro_base == m[game].ro_base); m[game] = again[i]; found++; }
            else CHECK(!again[i].execute_only);
        CHECK(found == 1);
    }
    CHECK(npModuleImportCount(&m[game]) == 34);
    void (*threads)(void*) = (void (*)(void*))npModuleFindFunction(sdk, "testThreads"); CHECK(threads);
    if (!getenv("NOTHREADS")) threads((void*)startThread);
    const u32 patched = npHooksInstall(m, 2, 0x1000);
    CHECK(!occurrences("has redirected amiibo functions too") && patched == 28 && g_ro_writes == (g_readonly_slots ? patched + 1 : 0));
    if (getenv("WAIT")) { // A game that waits for a figure from the start.
        void (*manual)(void) = (void (*)(void))npModuleFindFunction(sdk, "testManual"), (*tap)(void) = (void (*)(void))npModuleFindFunction(sdk, "testTap");
        u32 (*state)(void) = (u32(*)(void))npModuleFindFunction(sdk, "testState"), (*cancel)(void) = (u32(*)(void))npModuleFindFunction(&m[game], "gameCancel");
        u64 (*open)(void) = (u64(*)(void))npModuleFindFunction(&m[game], "gameOpen"), (*wait)(void) = (u64(*)(void))npModuleFindFunction(&m[game], "gameWait");
        u64 (*rd)(u8*) = (u64(*)(u8*))npModuleFindFunction(&m[game], "gameRead"); void (*end)(void) = (void (*)(void))npModuleFindFunction(&m[game], "gameEnd");
        CHECK(manual && tap && state && cancel && open && wait && rd && end);
        static const u8 want[0x40] = {0x01, 0x00, 0x00, 0x09, 0x4B, 0x03};
        u8 model[0x40]; manual(); CHECK(!open());
        memcpy(g_keep.data + 12, "\xF1\x10\xFF\xEE", 4); memcpy(g_keep.data + 0x54, "\x01\x00\x00\x00\x03\x4B\x09\x02", 8);
        for (int round = 0; round < 3; round++) {
            CHECK(!wait()); usleep(100000); tap(); CHECK(!rd(model) && model[1] == 4); // Real, passed on.
            CHECK(!wait()); usleep(100000); CHECK(state() == 1);
            memcpy(g_once.data, g_keep.data, 540); __atomic_store_n(&g_once.size, 540, __ATOMIC_RELEASE); // While it waits.
            CHECK(!rd(model) && !memcmp(model, want, 0x40) && state() == 0 && !g_once.size);
            if (round) { g_used.size = 0; }
            g_used2.size = 0;
        }
        // Games that go on only once the figure is lifted off: one after another, with no new screen.
        u64 (*held)(u8*, bool) = (u64(*)(u8*, bool))npModuleFindFunction(&m[game], "gameReadHeld"); CHECK(held);
        g_used.size = g_used2.size = 0;
#define HELD(lifts) do { const u64 r = held(model, lifts); if (r) printf("held step %llu\n", (unsigned long long)r); CHECK(!r); } while (0)
        for (int round = 0; round < 2; round++) {
            CHECK(!wait()); memcpy(g_once.data, g_keep.data, 540); g_once.data[0x55] = (u8)round; g_once.size = 540;
            HELD(true); CHECK(model[1] == round && !g_once.size);
        }
        CHECK(g_used.size && g_used2.size); g_used.size = g_used2.size = 0;
        // Another once.bin right after the read is not put away unread.
        CHECK(!wait()); memcpy(g_once.data, g_keep.data, 540); g_once.size = 540; CHECK(!(waitRead(&m[game], model)));
        g_once.data[0x55] = 0x33; usleep(1300000); CHECK(g_once.size && !g_used.size); CHECK(!cancel()); end(); CHECK(!open());
        CHECK(!wait()); HELD(true); CHECK(model[1] == 0x33 && !g_once.size && g_used.size); g_used.size = 0;
        // active.bin stays on until its file goes, or once.bin comes.
        g_keep.size = 540; CHECK(!wait()); HELD(false); CHECK(!memcmp(model, want, 0x40)); CHECK(!cancel()); end(); CHECK(!open());
        CHECK(!wait()); HELD(false); npLogFlush(); { const u32 before = occurrences("figure lifted off"); CHECK(before == 4); // Two figures, then one and its replacement.
          g_keep.size = 0; usleep(700000); npLogFlush(); CHECK(occurrences("figure lifted off") == before + 1); } CHECK(!cancel()); end(); CHECK(!open());
        // A real figure that is being read is not interrupted.
        CHECK(!wait()); tap(); memcpy(g_once.data, g_keep.data, 540); g_once.size = 540; usleep(700000);
        CHECK(state() == 2 && !rd(model) && model[1] == 4 && g_once.size);
        g_once.size = 0;
        // Cancelled, and its events destroyed: nothing may signal them now (it would trap).
        CHECK(!wait()); CHECK(!cancel()); g_once.size = 540; usleep(700000); CHECK(g_once.size);
        end(); g_once.size = 0; CHECK(!open() && !wait()); usleep(50000); tap(); CHECK(!rd(model) && model[1] == 4);
        printf("passed (%s slots, waiting)\n", argv[3]);
        return 0;
    }
    if (getenv("LATE")) { // The game loads a module later, which has the amiibo code.
        u32 (*realCalls)(void) = (u32(*)(void))npModuleFindFunction(sdk, "testRealCalls");
        u32 (*loadLate)(const void*) = (u32(*)(const void*))npModuleFindFunction(&m[game], "gameLoad"); CHECK(realCalls && loadLate);
        CHECK(loadLate(NULL) == 0x416); // A failed load is passed on.
        bool* hideBase = ((bool*(*)(void))npModuleFindFunction(sdk, "testHideBase"))();
        for (int round = 0; round < 3; round++) { // Loaded, unloaded, and loaded elsewhere.
            const u32 first = g_region_count; const u64 base = load(argv[1]);
            for (u32 i = first; i < g_region_count; i++) g_regions[i].type = g_regions[i].type == MemType_CodeStatic ? MemType_ModuleCodeStatic : MemType_ModuleCodeMutable;
            NpModule late, list[NP_MAX_MODULES]; CHECK(npModuleAt(base, &late) && !npModuleAt(base + 0x4000, &late) && npModuleAt(base, &late));
            CHECK(npModulesList(list, NP_MAX_MODULES) == (g_execute_only ? 3 : 2)); // It is not one of the game's own.
            relocateSelf(&late, argv[1]); relocateSelf(sdk, argv[2]); // (The second finds the SDK's g_data again.)
            Bind lb = {sdk, false, 0}; CHECK(npModuleEachImport(&late, bindImport, &lb) && lb.count == 34);
            for (u32 i = first; i < g_region_count; i++)
                if (g_regions[i].perm == Perm_Rx) CHECK(!mprotect((void*)g_regions[i].addr, g_regions[i].size, PROT_READ | PROT_EXEC));
            if (round) { // As RO maps it when the module asks for a read-only header.
                g_regions[first].addr += 0x1000; g_regions[first].size -= 0x1000; CHECK(g_regions[first].addr == base + 0x1000 && g_regions[first].perm == Perm_Rx);
                g_regions[g_region_count++] = (Region){base, 0x1000, MemType_ModuleCodeStatic, Perm_R};
                NpModule apart, next; CHECK(npModuleAt(base, &apart) && apart.readable_header && apart.text_end == late.text_end && apart.ro_base == late.ro_base && apart.end == late.end);
                CHECK(npModuleNext(0, &next) && next.base == base);
            }
            if (round == 2) *hideBase = true;
            u64 (*poll)(u8*, u8*) = (u64(*)(u8*, u8*))npModuleFindFunction(&late, "gamePoll"); CHECK(poll);
            u8 model[0x40], tag[0x58]; g_keep.size = 0; realCalls();
            memcpy(g_once.data + 12, "\xF1\x10\xFF\xEE", 4);
            memcpy(g_once.data + 0x54, "\x01\x00\x00\x00\x03\x4B\x09\x02", 8); g_once.size = 540;
            CHECK(!poll(model, tag) && model[1] == 4 && g_once.size); // Not watched before the game loads it.
            realCalls(); CHECK(loadLate((const void*)base) == 0);
            CHECK(!poll(model, tag) && !memcmp(model, "\x01\x00\x00\x09\x4B\x03\x00", 8) && !realCalls() && !g_once.size);
            CHECK(!poll(model, tag) && model[1] == 4 && realCalls() == 2); // once.bin is used up: real.
            g_used.size = g_used2.size = 0;
            if (round) { g_region_count--; g_regions[first].addr -= 0x1000; g_regions[first].size += 0x1000; }
            for (u32 i = first; i < g_region_count; i++) CHECK(!munmap((void*)g_regions[i].addr, g_regions[i].size));
            g_region_count = first;
        }
        npHooksReport(); npLogFlush();
        CHECK(occurrences("loaded module 0:") == 1 && occurrences("header apart") == 2 && occurrences("loaded module 2:") == 2 && occurrences("LoadModule -> error") == 1);
        printf("passed (%s slots, loaded later)\n", argv[3]);
        return 0;
    }
    if (getenv("HOLD")) { // A game that attaches its events once for many scans.
        u32 (*realCalls)(void) = (u32(*)(void))npModuleFindFunction(sdk, "testRealCalls");
        void (*slow)(void) = (void (*)(void))npModuleFindFunction(sdk, "testSlow");
        u64 (*open)(void) = (u64(*)(void))npModuleFindFunction(&m[game], "gameOpen");
        u64 (*next)(u8*, bool) = (u64(*)(u8*, bool))npModuleFindFunction(&m[game], "gameNext");
        void (*end)(void) = (void (*)(void))npModuleFindFunction(&m[game], "gameEnd");
        CHECK(realCalls && slow && open && next && end);
        static const u8 want[0x40] = {0x01, 0x00, 0x00, 0x09, 0x4B, 0x03};
        u8 model[0x40]; slow();
        memcpy(g_keep.data + 12, "\xF1\x10\xFF\xEE", 4);
        memcpy(g_keep.data + 0x54, "\x01\x00\x00\x00\x03\x4B\x09\x02", 8);
        memcpy(g_once.data, g_keep.data, 540);
#define NEXT(event) do { const u64 r = next(model, event); if (r) printf("step %llu\n", (unsigned long long)r); CHECK(!r); } while (0)
        // Real figures; then once.bin appears while the screen is open; then real again.
        CHECK(!open()); NEXT(true); CHECK(model[1] == 4); NEXT(true); CHECK(model[1] == 4);
        realCalls(); g_once.size = 540; NEXT(false); CHECK(!memcmp(model, want, 0x40) && !realCalls() && !g_once.size);
        NEXT(true); CHECK(model[1] == 4 && realCalls());
        // once.bin is there when the screen opens (what 0.4.0 missed); then a real figure.
        end(); memcpy(g_once.data, g_keep.data, 540); g_once.size = 540; realCalls();
        CHECK(!open() && g_once.size); NEXT(true); CHECK(!memcmp(model, want, 0x40) && !realCalls() && !g_once.size);
        NEXT(true); CHECK(model[1] == 4 && realCalls());
        // active.bin, at every scan.
        end(); g_keep.size = 540; realCalls(); CHECK(!open());
        for (int i = 0; i < 3; i++) { NEXT(true); CHECK(!memcmp(model, want, 0x40)); }
        CHECK(!realCalls());
        printf("passed (%s slots, held events)\n", argv[3]);
        return 0;
    }
    if (getenv("POLL")) { // A game that never attaches events.
        u32 (*realCalls)(void) = (u32(*)(void))npModuleFindFunction(sdk, "testRealCalls"); CHECK(realCalls);
        u64 (*poll)(u8*, u8*) = (u64(*)(u8*, u8*))npModuleFindFunction(&m[game], "gamePoll"); CHECK(poll);
        u8 model[0x40], tag[0x58]; realCalls();
        CHECK(poll(model, tag) == 0 && model[1] == 4 && tag[0] == 0xAA && realCalls() == 2);
        for (int i = 0; i < 0x200; i++) g_once.data[i] = (u8)i;
        memcpy(g_once.data + 12, "\xF1\x10\xFF\xEE", 4);
        memcpy(g_once.data + 0x54, "\x01\x00\x00\x00\x03\x4B\x09\x02", 8); g_once.size = 540;
        CHECK(poll(model, tag) == 0 && !memcmp(model, "\x01\x00\x00\x09\x4B\x03\x00", 8) && realCalls() == 0);
        u8 want[0x58] = {0, 1, 2, 4, 5, 6, 7}; want[10] = 7; want[0x20] = 1; want[0x24] = 2;
        CHECK(!memcmp(tag, want, sizeof(want)) && !g_once.size && g_used.size);
        CHECK(poll(model, tag) == 0 && model[1] == 4 && tag[0] == 0xAA && realCalls() == 2); // Real again.
        // Kirby Air Riders also reads the saved data: a real figure, then a virtual one.
        u64 (*full)(u8*, u8*) = (u64(*)(u8*, u8*))npModuleFindFunction(&m[game], "gameFull"); CHECK(full);
        u8 common[0x40]; CHECK(full(common, model) == 0 && common[0] == 9 && model[1] == 4 && realCalls());
        g_used.size = 0; g_once.size = 540; memcpy(g_once.data + 0x10, "\xA5\x01\x02", 3);
        const u8 info[0x40] = {0xE4, 0x07, 1, 1, 0x02, 0x01, 0, 0, 0xD8};
        CHECK(full(common, model) == 0 && !memcmp(common, info, 0x40) && model[1] == 0 && model[3] == 9 && !realCalls() && !g_once.size);
        // A v3 figure (Kirby Air Riders): a 2048-byte dump, format 3. Too large a file is refused.
        memset(g_once.data, 0, sizeof(g_once.data)); memcpy(g_once.data + 12, "\xF1\x10\xFF\xEE", 4);
        memcpy(g_once.data + 0x54, "\x1F\x01\x00\x00\x04\xC6\x1E\x03", 8); g_once.size = 2049;
        CHECK(poll(model, tag) == 0 && model[1] == 4 && realCalls() == 2 && g_once.size);
        g_used.size = 0; g_once.size = 2048;
        CHECK(poll(model, tag) == 0 && !memcmp(model, "\x1F\x01\x20\x1E\xC6\x04\x00", 8) && !realCalls() && !g_once.size && g_used.size == 2048);
        // Set-up figures and saved data, as Kirby Air Riders does it. A real set-up figure gives its owner, once.
        u64 (*kirby)(u8*, u8*, u8*, u8) = (u64(*)(u8*, u8*, u8*, u8))npModuleFindFunction(&m[game], "gameKirby");
        void (*registered)(bool) = (void (*)(bool))npModuleFindFunction(sdk, "testRegistered"); CHECK(kirby && registered);
        u8 owner[0x100], area[0xd8], ext[0x60];
        registered(true); CHECK(kirby(owner, area, ext, 0) == 3); CHECK(kirby(owner, area, ext, 0) == 3); registered(false); realCalls();
        const int o = made("/kaihen/kaiibo/owner.bin", false); CHECK(o >= 0 && g_made[o].size == 0xEC);
        for (int i = 0; i < 0xEC; i++) CHECK(g_made[o].data[i] == (u8)(i ^ 0x5A));
        // A virtual figure: set up with that owner; the game creates its data, then reads back what it wrote.
        for (int round = 0; round < 2; round++) {
            memset(g_once.data, 0, sizeof(g_once.data)); memcpy(g_once.data, "\x04\x11\x22\x99\x33\x44\x55\x66", 8);
            memcpy(g_once.data + 12, "\xF1\x10\xFF\xEE", 4); memcpy(g_once.data + 0x54, "\x1F\x01\x00\x00\x04\xC6\x1E\x03", 8);
            g_once.size = 2048; g_used.size = g_used2.size = 0;
            const u64 r = kirby(owner, area, ext, (u8)(0x10 * (round + 1))); if (r) printf("kirby step %llu\n", (unsigned long long)r);
            CHECK(!r && !realCalls() && !g_once.size);
            for (int i = 0; i < 0x100; i++) CHECK(owner[i] == (i < 0xEC ? (u8)(i ^ 0x5A) : 0));
            for (int i = 0; i < 0xd8; i++) CHECK(area[i] == (u8)(round ? 0x10 + i : 0xC0 + i));
            for (int i = 0; i < 0x60; i++) CHECK(ext[i] == (u8)(round ? 0x10 ^ i : 0));
            CHECK(made("/kaihen/kaiibo/saves/04112233445566.bin", false) >= 0 && made("/kaihen/kaiibo/saves/04112233445566.bin.tmp", false) < 0);
        }
        npLogFlush(); CHECK(occurrences("copied this figure's owner") == 1 && occurrences("created its data") == 1);
        // The owner setup: with owner-capture there, the next real scan in any game (here one that
        // mounts the model only) is mounted with its saved data, and its owner replaces owner.bin.
        u32 (*mounted)(void) = (u32 (*)(void))npModuleFindFunction(sdk, "testMounted"); CHECK(mounted);
        g_once.size = g_used.size = g_used2.size = 0;
        memset(g_made[o].data, 0x11, 0xEC); // Someone else's owner, to be replaced.
        request(); registered(false);
        CHECK(poll(model, tag) == 0 && mounted() == 3 && result("not-registered") && g_made[o].data[0] == 0x11);
        request(); registered(true);
        CHECK(poll(model, tag) == 0 && mounted() == 3 && result("ok") && g_made[o].size == 0xEC);
        for (int i = 0; i < 0xEC; i++) CHECK(g_made[o].data[i] == (u8)(i ^ 0x5A));
        CHECK(poll(model, tag) == 0 && mounted() == 1); // Asked once: later scans are as the game asks.
        registered(false); realCalls();
        printf("passed (%s slots, polling)\n", argv[3]);
        return 0;
    }
    for (int i = 0; i < 3; i++) { const u64 r = ((u64(*)(void))run)(); if (r) { printf("game check %llu\n", (unsigned long long)r); } CHECK(!r); }
    npHooksReport(); npLogFlush();
    if (getenv("SHOW")) fwrite(g_log, 1, g_log_size, stdout);
    CHECK(occurrences("GetDeviceState device=1234 -> 2 TagFound") == 3); // 3000 polls, 3 lines.
    CHECK(occurrences("count GetDeviceState: 3003"));
    CHECK(occurrences("Mount device=1234 model=0 target=1 -> ok") == 3);
    CHECK(occurrences("GetModelInfo device=1234 -> ok [01 04 07 0a") == 3);
    CHECK(occurrences("error 2115-0073 (0x9273)") == 3);
    CHECK(occurrences("(NEW: unknown function)") == 2);
    CHECK(occurrences("CALL _ZN2nn3nfp11NewFunction") && occurrences("CALL _ZN2nn3nfc5Ratio"));
    CHECK(occurrences("g_dataE: not hooked") && !occurrences("hid"));
    CHECK(!occurrences("[virtual]"));

    // A scan without a figure's file reaches the real functions.
    u32 (*realCalls)(void) = (u32(*)(void))npModuleFindFunction(sdk, "testRealCalls");
    u64 (*scan)(u8*, bool) = (u64(*)(u8*, bool))npModuleFindFunction(&m[game], "gameScan");
    void (*end)(void) = (void (*)(void))npModuleFindFunction(&m[game], "gameEnd");
    CHECK(realCalls && scan && end);
    u8 model[0x40]; realCalls();
    CHECK(scan(model, false) == 0 && model[1] == 4 && realCalls() == 3);

    // Files that are not amiibo are refused, and the real path stays.
    g_once.size = g_keep.size = 540;
    CHECK(scan(model, false) == 0 && model[1] == 4 && realCalls() == 3 && g_once.size);

    // active.bin: a made-up tag with the recorded figure's public model number, or a real dump.
    g_once.size = 0;
    memcpy(g_keep.data + 12, "\xF1\x10\xFF\xEE", 4);
    memcpy(g_keep.data + 0x54, "\x01\x00\x00\x00\x03\x4B\x09\x02", 8);
    if (argc == 5) { FILE* f = fopen(argv[4], "rb"); CHECK(f); g_keep.size = fread(g_keep.data, 1, sizeof(g_keep.data), f); fclose(f); }
    // What the console gave Bananza for the real figure.
    u8 recorded[0x40] = {0x01, 0x00, 0x00, 0x09, 0x4B, 0x03};
    for (int i = 0; i < 4; i++) {
        const u64 r = scan(model, false); if (r) printf("scan step %llu\n", (unsigned long long)r);
        CHECK(!r && !memcmp(model, recorded, sizeof(model)));
        CHECK(scan(model, true) == 0); // Cancelled, then scanned again.
        CHECK(realCalls() == 0 && g_keep.size);
    }
    end(); CHECK(scan(model, false) == 0 && !memcmp(model, recorded, sizeof(model)));

    // once.bin goes first, for one read, while the game runs. A cancelled scan does not use it up.
    for (int round = 0; round < 2; round++) { // The second must not replace the first.
        const SdFile* used = round ? &g_used2 : &g_used;
        memcpy(&g_once.data, &g_keep.data, sizeof(g_once.data)); g_once.size = g_keep.size;
        g_once.data[0x55] = (u8)(0x22 + round);
        CHECK(scan(model, true) == 0 && g_once.size);
        CHECK(scan(model, false) == 0 && model[1] == 0x22 + round && !g_once.size && used->size && used->data[0x55] == 0x22 + round && g_used.data[0x55] == 0x22);
        CHECK(scan(model, false) == 0 && !memcmp(model, recorded, sizeof(model)));
    }
    CHECK(realCalls() == 0);

    // A figure that is there when the scan starts is found after StartDetection has returned.
    if (!getenv("NOTHREADS")) {
        u64 (*pragmata)(u8*) = (u64(*)(u8*))npModuleFindFunction(&m[game], "gamePragmata"); CHECK(pragmata);
        const u64 r = pragmata(model); if (r) printf("pragmata step %llu\n", (unsigned long long)r);
        CHECK(!r && !memcmp(model, recorded, sizeof(model)) && !realCalls());
    }
    // Taken off while the game runs: the next scan is the real reader's. Put back: virtual again.
    const size_t size = g_keep.size; g_keep.size = 0;
    CHECK(scan(model, false) == 0 && model[1] == 4 && realCalls() == 3);
    g_keep.size = size;
    CHECK(scan(model, false) == 0 && !memcmp(model, recorded, sizeof(model)) && realCalls() == 0);
    npLogFlush();
    if (getenv("SHOW")) fwrite(g_log, 1, g_log_size, stdout);
    for (int i = getenv("NOTHREADS") ? 3 : 1; i <= 4; i++) { char t[16]; snprintf(t, sizeof(t), "step %d:", i); CHECK(occurrences(t) == 1); }
    CHECK(occurrences("[virtual] GetModelInfo device=1234 -> ok [01 00 00 09 4b 03 00 00") == (getenv("NOTHREADS") ? 8 : 9));
    printf("passed (%s slots, %u redirected)\n", argv[3], patched);
    return 0;
}
