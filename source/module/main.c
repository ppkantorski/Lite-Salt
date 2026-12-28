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

// Lite Salt's system module, a kaiHEN plugin (sdmc:/kaihen/plugins/lite-salt/lite-salt.nso).
// It asks HEN to add /SaltySD's core.nso and the modules in its plugins/ to the games that start
// (SaltyNX's folder and layout, see lite_salt.h), and holds the session that keeps this so. When
// it ends, HEN takes them back: a running game keeps what it has.
//
// It also finds the game that a homebrew loader runs (loaders.c), and says so to those who ask on its
// service. That is main's work, once a second; the service's two threads only wait for a request.
#include <string.h>
#include <switch.h>
#include <kaihen.h>
#include <kaihen/plugin.h>
#include <lite_salt.h>
#include <lite_salt_service.h>
#include "loaders.h"

#define NAME "lite-salt"

u32 __nx_applet_type = AppletType_None;
void __appInit(void) {}
void __appExit(void) {}

/// The threads' stacks and a little for newlib: no heap from the kernel (2 MiB at least).
void __libnx_initheap(void) {
    static __attribute__((aligned(0x1000))) char s_heap[0x20000];
    extern char* fake_heap_start;
    extern char* fake_heap_end;
    fake_heap_start = s_heap;
    fake_heap_end = s_heap + sizeof(s_heap);
}

// The module's name and version, where Ultrahand and Sysmodules read them (ult::module::version)
typedef struct {
    u32  nameZero, nameLength;
    char name[12];                    // NUL, padding to 4
    char versionMagic[4];
    u32  versionLength;
    char version[sizeof(VERSION)];
} ModuleHeader;
__attribute__((section(".nx-module-name"), used, aligned(4)))
static const ModuleHeader s_header = {
    0, sizeof(NAME) - 1, NAME, { 'N', 'X', 'V', 'R' }, sizeof(VERSION) - 1, VERSION,
};

static Result s_result = MAKERESULT(Module_Libnx, LibnxError_NotInitialized);

static Result handleCommand(u32 command, const void* in, size_t inSize, void* out, size_t* outSize, void* context) {
    (void)context;
    switch (command) {
        case LiteSaltCommand_GetStatus: {
            const u64 running = pluginRunningApplication();
            const LiteSaltStatus status = {
                LITE_SALT_SERVICE_VERSION, __atomic_load_n(&s_result, __ATOMIC_ACQUIRE), running, loadersGame(running),
            };
            memcpy(out, &status, sizeof(status));
            *outSize = sizeof(status);
            return 0;
        }
        case LiteSaltCommand_SetLoadedGame: {
            u64 title;
            if (inSize < sizeof(title)) return MAKERESULT(Module_Libnx, LibnxError_BadInput);
            memcpy(&title, in, sizeof(title));
            loadersSetGame(title);
            return 0;
        }
        case LiteSaltCommand_GetLoadedBuildId: {
            LiteSaltBuildId build;
            build.game = loadersGame(pluginRunningApplication());
            if (!loadersBuildId(pluginRunningApplication(), build.id)) return MAKERESULT(Module_Libnx, LibnxError_NotFound);
            memcpy(out, &build, sizeof(build));
            *outSize = sizeof(build);
            return 0;
        }
        default: return KAIHEN_RESULT_UNKNOWN_COMMAND;
    }
}

/// HEN's homebrew session, through RO. RO's own session isn't needed after it.
static Result openHen(Service* out) {
    Service ro;
    Result rc = smGetService(&ro, "ldr:ro");
    if (R_FAILED(rc)) return rc;
    rc = kaihenAttachProcess(&ro);
    if (R_SUCCEEDED(rc)) rc = kaihenOpenHomebrewSession(&ro, out);
    serviceClose(&ro);
    return rc;
}

static int moduleMain(void* context) {
    (void)context;
    Handle ready = INVALID_HANDLE, control = INVALID_HANDLE, exitEvent = INVALID_HANDLE;
    Result rc = pluginRuntimeInitializeWithService(&ready, &control);
    if (R_FAILED(rc)) return rc;

    static PluginService s_service;
    rc = pluginServiceStart(&s_service, control, handleCommand, NULL);
    if (R_FAILED(rc)) {
        pluginRuntimeExit();
        return rc;
    }
    rc = pluginServiceAcceptExit(&s_service, &exitEvent);
    svcSignalEvent(ready);

    Service hen = {0};
    if (R_SUCCEEDED(rc)) rc = openHen(&hen);
    if (R_SUCCEEDED(rc)) {
        const HenGameModuleFolder folder = { LITE_SALT_FOLDER };
        rc = henAddGameModules(&hen, &folder);
    }
    __atomic_store_n(&s_result, rc, __ATOMIC_RELEASE);
    // (a kaiHEN without the command, or another module that has the folder, such as a SaltyNX for
    // Switch 2: it ends, so it doesn't show as running)
    if (R_SUCCEEDED(rc)) {
        loadersInit();
        do loadersUpdate();
        while (svcWaitSynchronizationSingle(exitEvent, 1000000000ULL) == KERNELRESULT(TimedOut));
    }

    serviceClose(&hen);
    pluginServiceStop(&s_service);
    loadersExit();
    pluginRuntimeExit();
    return rc;
}

/// A plugin's main thread has an 8 KiB stack.
int main(void) {
    return pluginRunWithStack(moduleMain, NULL, 0x4000);
}
