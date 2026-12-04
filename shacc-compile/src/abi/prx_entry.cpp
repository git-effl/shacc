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

// Cap newlib PRX heap so libshacccg.suprx does not reserve too much free Vita user RAM.
int _newlib_heap_size_user = 2 * 1024 * 1024;

extern void _init_vita_newlib(void);
extern void _free_vita_newlib(void);
extern void __libc_init_array(void);
extern void __libc_fini_array(void);

static bool s_module_initialized = false;

int module_start(SceSize argc, const void *args) {
    (void)argc;
    (void)args;
    if (!s_module_initialized) {
        s_module_initialized = true;
        _init_vita_newlib();
        __libc_init_array();
        sceShaccCgInitializeCompiler();
    }
    return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize argc, const void *args) {
    (void)argc;
    (void)args;
    if (s_module_initialized) {
        s_module_initialized = false;
        sceShaccCgReleaseCompiler();
        __libc_fini_array();
        _free_vita_newlib();
    }
    return SCE_KERNEL_STOP_SUCCESS;
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    return 0;
}

} // extern "C"
#endif
