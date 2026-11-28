// Vita3K emulator project / shacc-compile clean-room port
// Copyright (C) 2026 Vita3K team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#include <shacccg/shacccg.h>

#ifdef __vita__
#include <psp2/kernel/modulemgr.h>

extern "C" {

void *__dso_handle = nullptr;

void _init(void) {}
void _fini(void) {}
void _free_vita_newlib(void) {}

extern void __libc_init_array(void);
extern void __libc_fini_array(void);

void _start() __attribute__((weak, alias("module_start")));

int module_start(SceSize argc, const void *args) {
    (void)argc;
    (void)args;
    __libc_init_array();
    sceShaccCgInitializeCompiler();
    return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize argc, const void *args) {
    (void)argc;
    (void)args;
    sceShaccCgReleaseCompiler();
    __libc_fini_array();
    return SCE_KERNEL_STOP_SUCCESS;
}

} // extern "C"
#endif
