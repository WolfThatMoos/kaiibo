// SPDX-License-Identifier: GPL-2.0-only
// Adapted from KaiCheat 0.6.1 (github.com/Bryce4643/KaiCheat).
// The start of a module that rtld loads as a game's subsdk: the word at
// offset 4 locates MOD0, which tells rtld where the module's dynamic section,
// BSS and module object are. rtld relocates the module, binds its imports
// and runs its DT_INIT (npInit); this entry is never called.
// (As kaiHEN's attach module, attach/source/crt0.s.)

.section ".text.crt0", "ax"
.global __module_start
.hidden __module_start
__module_start:
    b .
    .word __nx_mod0 - __module_start

// MOD0 has the fields of the SDK's own modules (as in Ben216k/kaihen bca88ec,
// from Nintendo's modules). After the module object come three ranges, from
// MOD0: RELRO (empty here), the module's name and its build ID note. The game
// SDK reads them when it walks the loaded modules (nn::diag::GetAllModuleInfo,
// which Unity games call at start): when text followed the module object,
// Big Walk crashed there (2168-0002). The SDK's own modules have their SDK
// version after the ranges; here that and the rest are zeros, 64 bytes after
// the module object in all.
.section ".rodata.mod0", "a"
.align 2
// The name record just before MOD0, as in every Nintendo module (nnSdk and
// nnrtld keep theirs at -0x10): u32 0, u32 length, the name.
__module_name:
    .word 0
    .word __module_name_end - __module_name_start
__module_name_start:
    .ascii "kaiibo"
__module_name_end:
.align 2
__nx_mod0:
    .ascii "MOD0"
    .word __dynamic_start__ - __nx_mod0
    .word __bss_start__ - __nx_mod0
    .word __bss_end__ - __nx_mod0
    .word __eh_frame_hdr_start__ - __nx_mod0
    .word __eh_frame_hdr_end__ - __nx_mod0
    .word npModuleObject - __nx_mod0
    .word 0
    .word 0
    .word __module_name - __nx_mod0
    .word __module_name_end - __nx_mod0
    .word __note_build_id_start__ - __nx_mod0
    .word __note_build_id_end__ - __nx_mod0
    .rept 10
    .word 0
    .endr
