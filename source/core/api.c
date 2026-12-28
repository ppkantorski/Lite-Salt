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

// The functions Lite Salt gives the plugins in a game (lite_salt.h). All of them work from the
// plugins' entry points only, on the thread that starts the game: no lock is needed.
#include <string.h>
#include <switch/types.h>
#include <switch/result.h>
#include <switch/kernel/svc.h>
#include <kaihen.h>
#include <lite_salt.h>
#include "api.h"
#include "modules.h"

static Service* s_ro;   // while the plugins start

static void* findSymbol(const char* name) {
    const Module* mods;
    const u32 count = gameModules(&mods);
    for (u32 i = 0; i < count; i++) {
        const uintptr_t at = definedAny(&mods[i], name);
        if (at) return (void*)at;
    }
    return NULL;
}

static u32 replaceImport(const char* name, void* replacement, void** previous) {
    if (!name || !replacement || !previous) return 0;
    const Module* mods;
    const u32 count = gameModules(&mods);
    uintptr_t before = replacedBy(name);
    for (u32 i = 0; i < count && !before; i++)
        before = definedIn(&mods[i], name);
    if (!before) return 0;
    *previous = (void*)before;   /* (before the replacement can be called) */
    if (!setReplaced(name, (uintptr_t)replacement)) return 0;
    u32 n = 0;
    for (u32 i = 0; i < count; i++)
        n += relink(&mods[i], name, (uintptr_t)replacement, s_ro, NULL);
    if (!n) setReplaced(name, before);
    return n;
}

static Result writeCode(void* address, const void* expected, const void* bytes, size_t size) {
    if (!address || !expected || !bytes || !size || size > LITE_SALT_WRITE_MAX)
        return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    if (!s_ro) return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    static u8 s_payload[2 * LITE_SALT_WRITE_MAX];
    memcpy(s_payload, expected, size);
    memcpy(s_payload + size, bytes, size);
    const KaihenCodeWrite write = { (u64)address, (u32)size, KaihenCodeWriteFlag_CheckExpected };
    return kaihenWriteCode(s_ro, &write, 1, s_payload, 2 * size, NULL);
}

void startPlugins(Service* ro) {
    const uintptr_t* entries;
    const u32 count = pluginEntries(&entries);
    if (!count) return;
    static LiteSaltApi s_api = {
        .version = LITE_SALT_API_VERSION,
        .size = sizeof(LiteSaltApi),
        .findSymbol = findSymbol,
        .replaceImport = replaceImport,
        .writeCode = writeCode,
    };
    svcGetInfo(&s_api.programId, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0);
    s_ro = ro;
    for (u32 i = 0; i < count; i++)
        ((void (*)(const LiteSaltApi*))entries[i])(&s_api);
    s_ro = NULL;
}
