/*
 * Copyright (c) ouncebrew
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms and conditions of the GNU General Public License,
 * version 2, as published by the Free Software Foundation.
 *
 * This program is distributed in the hope it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

// An example plugin: it counts the files the game opens. Build with make example, and copy
// build/example.nso to sdmc:/SaltySD/plugins/ (or its <program ID>/ folder).
#include <lite_salt.h>

typedef Result (*OpenFile)(void* out, const char* path, int mode);
static OpenFile s_openFile;
static volatile u32 s_opened;

static Result openFile(void* out, const char* path, int mode) {
    __atomic_add_fetch(&s_opened, 1, __ATOMIC_RELAXED);
    return s_openFile(out, path, mode);
}

LITE_SALT_PLUGIN {
    api->replaceImport("_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci", (void*)openFile, (void**)&s_openFile);
}
