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

// For plugins that Lite Salt runs in games: modules (NSO) in
//   sdmc:/SaltySD/plugins/               every game
//   sdmc:/SaltySD/plugins/<program ID>/  one game
// The folder, the two plugins folders and exceptions.txt are SaltyNX's. Its own files and its
// plugins for Switch 1 (.elf) are left alone.
//
// A plugin is linked as plugin/example is. It defines one function:
//
//     LITE_SALT_PLUGIN {
//         // (const LiteSaltApi* api)
//     }
//
// Lite Salt calls it before the game's own code starts, after its own set-up, the plugins in the
// order the game loaded them. The game waits until it returns. The plugin stays loaded.
//
// C++ is fine, but objects with constructors outside functions are not: nothing runs them.
//
// The game's rtld also binds the plugin's own imports, such as the SDK's functions. Declare them
// weak and check them: a game that lacks one that isn't weak doesn't start.
#pragma once
#include <switch/types.h>
#include <switch/result.h>

/// Lite Salt's folder on the SD card: core.nso, plugins/ and exceptions.txt
#define LITE_SALT_FOLDER "/SaltySD"

/// Raised when functions are added at the end of LiteSaltApi. What is there never changes.
#define LITE_SALT_API_VERSION 1u
/// The most bytes of one writeCode.
#define LITE_SALT_WRITE_MAX 0x1000

/// Call its functions from the plugin's entry point only.
typedef struct {
    u32 version;     ///< LITE_SALT_API_VERSION of the installed Lite Salt
    u32 size;        ///< sizeof(LiteSaltApi) there
    u64 programId;   ///< the game's

    /// The address of a function or variable that one of the game's modules exports, by its
    /// (mangled) name, or NULL.
    void* (*findSymbol)(const char* name);

    /// Makes every module of the game call replacement instead of the exported function name.
    /// *previous is what to call for the original: the function itself, or an earlier replacement
    /// (Lite Salt's or another plugin's), so that all of them run. name must stay valid.
    /// Returns how many links were changed: with 0, replacement is never called.
    u32 (*replaceImport)(const char* name, void* replacement, void** previous);

    /// Replaces size bytes of the game's code or read-only data, if expected is what is there.
    Result (*writeCode)(void* address, const void* expected, const void* bytes, size_t size);
} LiteSaltApi;

#define LITE_SALT_PLUGIN_MAIN "liteSaltPluginMain"

#ifdef __cplusplus
#define LITE_SALT_EXTERN extern "C"
#else
#define LITE_SALT_EXTERN
#endif
#define LITE_SALT_PLUGIN \
    LITE_SALT_EXTERN __attribute__((visibility("default"), used)) \
    void liteSaltPluginMain(const LiteSaltApi* api)
