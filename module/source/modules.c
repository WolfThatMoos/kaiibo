// SPDX-License-Identifier: GPL-2.0-only
// Adapted from KaiCheat 0.6.1 (github.com/Bryce4643/KaiCheat): the game's
// modules, found from the memory map, and their imports and exports.
#include "probe.h"

u32 npModulesList(NpModule* out, u32 max) {
    u32 count = 0;
    NpModule* current = NULL;
    u64 address = 0;
    for (u32 guard = 0; guard < 0x20000; guard++) {
        MemoryInfo info;
        u32 page_info;
        if (R_FAILED(svcQueryMemory(&info, &page_info, address)))
            break;
        const u32 type = info.type & 0xFF;
        if (type == MemType_CodeStatic && (info.perm & Perm_X)) {
            // Text in two parts, if no read-only data has come between.
            if (current && info.addr == current->end && !current->ro_base) {
                current->end = current->text_end = info.addr + info.size;
                current->execute_only |= !(info.perm & Perm_R);
                address = current->end;
                continue;
            }
            current = NULL;
            if (count < max) {
                current = &out[count++];
                current->base = info.addr;
                current->text_end = info.addr + info.size;
                current->ro_base = current->ro_end = 0;
                current->execute_only = !(info.perm & Perm_R);
                current->readable_header = false;
                current->end = current->text_end;
            }
        } else if (current && info.addr == current->end &&
                   (type == MemType_CodeStatic || type == MemType_CodeMutable)) {
            if (type == MemType_CodeStatic && info.perm == Perm_R && !current->ro_base) {
                current->ro_base = info.addr;
                current->ro_end = info.addr + info.size;
            }
            current->end = info.addr + info.size;
        } else {
            current = NULL;
        }
        const u64 next = info.addr + info.size;
        if (next <= address)
            break;
        address = next;
    }
    return count;
}

bool npModuleAt(u64 base, NpModule* out) {
    u64 address = base;
    *out = (NpModule){.base = base, .end = base};
    for (u32 guard = 0; guard < 16; guard++) {
        MemoryInfo info;
        u32 page_info;
        if (R_FAILED(svcQueryMemory(&info, &page_info, address)) || info.addr != address)
            break;
        const u32 type = info.type & 0xFF;
        const u64 end = info.addr + info.size;
        if (type == MemType_ModuleCodeStatic && (info.perm & Perm_X)) {
            if (out->text_end)
                break; // The next module.
            out->text_end = end;
            out->execute_only = !(info.perm & Perm_R);
        } else if (type == MemType_ModuleCodeStatic && info.perm == Perm_R) {
            // Before the text, this is the header's page, which RO makes
            // read-only if the module asks for it. After it, the constants.
            if (!out->text_end) {
                if (address != base)
                    return false;
                out->readable_header = true;
            } else if (!out->ro_base) {
                out->ro_base = info.addr;
                out->ro_end = end;
            } else if (out->end != out->ro_end) {
                break; // Past the data: the next module's header.
            }
        } else if (type != MemType_ModuleCodeMutable || !out->text_end) {
            break;
        }
        address = out->end = end;
    }
    return out->text_end && out->ro_base;
}

u64 npModuleNext(u64 address, NpModule* out) {
    for (u32 guard = 0; guard < 0x20000; guard++) {
        MemoryInfo info;
        u32 page_info;
        if (R_FAILED(svcQueryMemory(&info, &page_info, address)))
            break;
        if ((info.type & 0xFF) == MemType_ModuleCodeStatic && npModuleAt(info.addr, out))
            return out->end;
        const u64 next = info.addr + info.size;
        if (next <= address)
            break;
        address = next;
    }
    return 0;
}

bool npModuleBuildId(const NpModule* m, u8* out, u32* out_size, u32 max) {
    if (!m->ro_base)
        return false;
    // An ELF note: namesz = 4, descsz, type = NT_GNU_BUILD_ID (3), "GNU\0".
    for (u64 p = m->ro_base; p + 16 + 0x20 <= m->ro_end; p += 4) {
        const volatile u32* w = (const volatile u32*)p;
        if (w[3] != 0x00554E47 || w[0] != 4 || w[2] != 3)
            continue;
        const u32 size = w[1];
        if (size < 8 || size > 0x20)
            continue;
        const u32 n = size < max ? size : max;
        for (u32 i = 0; i < n; i++)
            out[i] = ((const volatile u8*)(p + 16))[i];
        *out_size = n;
        return true;
    }
    return false;
}

// --------------------------------------------------------------- dynamic

typedef struct {
    s64 tag;
    u64 value;
} ElfDyn;

typedef struct {
    u32 name;
    u8 info;
    u8 other;
    u16 shndx;
    u64 value;
    u64 size;
} ElfSym;

typedef struct {
    u64 offset;
    u64 info;
    s64 addend;
} ElfRela;

enum {
    NP_DT_NULL = 0, NP_DT_PLTRELSZ = 2, NP_DT_HASH = 4, NP_DT_STRTAB = 5, NP_DT_SYMTAB = 6,
    NP_DT_RELA = 7, NP_DT_RELASZ = 8, NP_DT_STRSZ = 10, NP_DT_JMPREL = 23,
    NP_DT_GNU_HASH = 0x6ffffef5,
    NP_R_ABS64 = 257, NP_R_GLOB_DAT = 1025, NP_R_JUMP_SLOT = 1026,
    NP_STT_FUNC = 2,
};

typedef struct {
    u64 strtab, strsz, symtab, hash, gnu_hash;
    u64 rela, relasz, jmprel, pltrelsz;
} Dynamic;

/// Whether the bytes are the module's and can be read. The main program of
/// Ocarina of Time (Switch 2) has execute-only text.
static bool inModule(const NpModule* m, u64 address, u64 size) {
    return address >= (m->execute_only ? m->text_end : m->base) && address + size >= address && address + size <= m->end;
}

/// A dynamic-section pointer: an offset from the module's base, or, if rtld
/// rewrote it in place, an address.
static u64 dynPointer(const NpModule* m, u64 value) {
    return value >= m->base && value < m->end ? value : m->base + value;
}

static bool readDynamicAt(const NpModule* m, u64 mod0, Dynamic* d) {
    memset(d, 0, sizeof(*d));
    if ((mod0 & 3) || !inModule(m, mod0, 8) || *(const volatile u32*)mod0 != 0x30444F4D) // MOD0
        return false;
    const u64 dynamic = mod0 + (s64)*(const volatile s32*)(mod0 + 4);
    if (dynamic & 7)
        return false;
    for (u64 at = dynamic; inModule(m, at, sizeof(ElfDyn)); at += sizeof(ElfDyn)) {
        const ElfDyn* e = (const ElfDyn*)at;
        if (e->tag == NP_DT_NULL)
            break;
        switch (e->tag) {
            case NP_DT_STRTAB: d->strtab = dynPointer(m, e->value); break;
            case NP_DT_SYMTAB: d->symtab = dynPointer(m, e->value); break;
            case NP_DT_HASH: d->hash = dynPointer(m, e->value); break;
            case NP_DT_GNU_HASH: d->gnu_hash = dynPointer(m, e->value); break;
            case NP_DT_RELA: d->rela = dynPointer(m, e->value); break;
            case NP_DT_JMPREL: d->jmprel = dynPointer(m, e->value); break;
            case NP_DT_RELASZ: d->relasz = e->value; break;
            case NP_DT_PLTRELSZ: d->pltrelsz = e->value; break;
            case NP_DT_STRSZ: d->strsz = e->value; break;
        }
    }
    return d->strtab && d->symtab && d->strsz && inModule(m, d->strtab, d->strsz) &&
           ((const char*)d->strtab)[d->strsz - 1] == '\0';
}

static bool readDynamic(const NpModule* m, Dynamic* d) {
    if (!m->execute_only || m->readable_header)
        return readDynamicAt(m, m->base + *(const volatile u32*)(m->base + 4), d);
    // The text says where MOD0 is, but cannot be read. It is near the start
    // of the read-only data.
    for (u64 at = m->ro_base; at && at + 8 <= m->ro_end; at += 4)
        if (*(const volatile u32*)at == 0x30444F4D && readDynamicAt(m, at, d))
            return true;
    return false;
}

// --------------------------------------------------------------- imports

static void eachInTable(const NpModule* m, const Dynamic* d, u64 table, u64 size,
                        NpImportCallback cb, void* ctx) {
    if (!size || !inModule(m, table, size))
        return;
    for (u64 at = table; at + sizeof(ElfRela) <= table + size; at += sizeof(ElfRela)) {
        const ElfRela* rela = (const ElfRela*)at;
        const u32 type = (u32)rela->info;
        const u32 sym_index = (u32)(rela->info >> 32);
        if ((type != NP_R_GLOB_DAT && type != NP_R_JUMP_SLOT && type != NP_R_ABS64) || !sym_index)
            continue;
        const u64 sym_address = d->symtab + (u64)sym_index * sizeof(ElfSym);
        if (!inModule(m, sym_address, sizeof(ElfSym)))
            continue;
        const ElfSym* sym = (const ElfSym*)sym_address;
        if (sym->shndx != 0 || sym->name >= d->strsz) // Defined here: not an import.
            continue;
        const u64 slot = m->base + rela->offset;
        if ((slot & 7) || !inModule(m, slot, 8))
            continue;
        cb(m, (const char*)(d->strtab + sym->name), slot, type == NP_R_ABS64 ? rela->addend : 0,
           ctx);
    }
}

bool npModuleEachImport(const NpModule* m, NpImportCallback cb, void* ctx) {
    Dynamic d;
    if (!readDynamic(m, &d))
        return false;
    eachInTable(m, &d, d.rela, d.relasz, cb, ctx);
    eachInTable(m, &d, d.jmprel, d.pltrelsz, cb, ctx);
    return true;
}

static void countImport(const NpModule* m, const char* name, u64 slot, s64 addend, void* ctx) {
    (void)m; (void)name; (void)slot; (void)addend;
    ++*(u32*)ctx;
}

u32 npModuleImportCount(const NpModule* m) {
    u32 count = 0;
    npModuleEachImport(m, countImport, &count);
    return count;
}

// --------------------------------------------------------------- exports

/// How many symbols the module's table has, which only its hash tables say.
static u32 symbolCount(const NpModule* m, const Dynamic* d) {
    if (d->hash && inModule(m, d->hash, 8))
        return ((const u32*)d->hash)[1]; // nchain
    if (!d->gnu_hash || !inModule(m, d->gnu_hash, 16))
        return 0;
    const u32* h = (const u32*)d->gnu_hash;
    const u32 nbuckets = h[0], symoffset = h[1], bloom = h[2];
    const u64 buckets = d->gnu_hash + 16 + (u64)bloom * 8;
    const u64 chains = buckets + (u64)nbuckets * 4;
    if (!inModule(m, buckets, (u64)nbuckets * 4))
        return 0;
    u32 last = 0;
    for (u32 i = 0; i < nbuckets; i++)
        if (((const u32*)buckets)[i] > last)
            last = ((const u32*)buckets)[i];
    if (last < symoffset)
        return symoffset;
    for (;; last++) {
        const u64 at = chains + (u64)(last - symoffset) * 4;
        if (!inModule(m, at, 4))
            return 0;
        if (*(const u32*)at & 1)
            return last + 1;
    }
}

u64 npModuleFindFunction(const NpModule* m, const char* name) {
    const char* own;
    return npModuleFindExport(m, name, &own);
}

u64 npModuleFindExport(const NpModule* m, const char* name, const char** out_name) {
    Dynamic d;
    if (!readDynamic(m, &d))
        return 0;
    const u32 count = symbolCount(m, &d);
    if (!inModule(m, d.symtab, (u64)count * sizeof(ElfSym)))
        return 0;
    const ElfSym* syms = (const ElfSym*)d.symtab;
    for (u32 i = 1; i < count; i++) {
        const ElfSym* s = &syms[i];
        if (!s->shndx || (s->info & 0xF) != NP_STT_FUNC || s->name >= d.strsz ||
            npStrcmp((const char*)(d.strtab + s->name), name))
            continue;
        const u64 address = m->base + s->value;
        *out_name = (const char*)(d.strtab + s->name);
        return address < m->text_end ? address : 0;
    }
    return 0;
}

// ----------------------------------------------------------------- slots

bool npWriteSlot(u64 slot, u64 value) {
    MemoryInfo info;
    u32 page_info;
    if (R_FAILED(svcQueryMemory(&info, &page_info, slot)) || slot + 8 > info.addr + info.size)
        return false;
    if (info.perm & Perm_W) {
        __atomic_store_n((u64*)slot, value, __ATOMIC_RELEASE);
        return true;
    }
    // Data that was made read-only after binding (RELRO) is the game's own to
    // change back. If it is locked, this fails and does no harm.
    const u32 type = info.type & 0xFF;
    if (type == MemType_CodeMutable || type == MemType_ModuleCodeMutable) {
        void* page = (void*)(uintptr_t)(slot & ~0xFFFull);
        if (R_SUCCEEDED(svcSetMemoryPermission(page, 0x1000, Perm_Rw))) {
            __atomic_store_n((u64*)slot, value, __ATOMIC_RELEASE);
            svcSetMemoryPermission(page, 0x1000, Perm_R);
            return true;
        }
    }
    const Result rc = npRoWriteCode(slot, &value, sizeof(value));
    if (R_FAILED(rc))
        npLog("RO refused the write at %lx: 0x%x", (unsigned long)slot, rc);
    return R_SUCCEEDED(rc);
}
