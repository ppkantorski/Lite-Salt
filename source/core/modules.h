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

// The game's modules, as rtld loaded them, and the links between them.
#pragma once
#include <switch/types.h>
#include <switch/sf/service.h>
#include "res.h"

typedef struct { u32 name; u8 info, other; u16 shndx; u64 value, size; } Sym;
typedef struct { u64 offset, info; s64 addend; } Rela;

typedef struct {
    uintptr_t base, end;
    const Sym* syms;  u64 nsyms;
    const char* strs; u64 strsz;
    const Rela* rela; u64 nrela;
    const Rela* plt;  u64 nplt;
} Module;

/// The game's own modules (its mod's and kaiHEN's too, not this one or Lite Salt's plugins); their
/// count. Read once.
u32 gameModules(const Module** out);
/// The entry points of Lite Salt's plugins in this game (LITE_SALT_PLUGIN_MAIN); their count.
u32 pluginEntries(const uintptr_t** out);

bool inModule(const Module* m, uintptr_t a, u64 len);
const char* symName(const Module* m, u64 index);
/// The module's defined function whose name contains part: its address (and *full, its name), or 0.
uintptr_t definedLike(const Module* m, const char* part, const char** full);
/// The module's own definition of name (a function: an SDK variable can have its name): its address, or 0.
uintptr_t definedIn(const Module* m, const char* name);
/// As definedIn, also a variable's.
uintptr_t definedAny(const Module* m, const char* name);

/// Points the module's links to name at to; their count. A link on a page the game can't write (rtld
/// made it read-only) is written through RO, when ro is given; stats, if given, counts them.
u32 relink(const Module* m, const char* name, uintptr_t to, Service* ro, KaihenLinkStats* stats);

/// What the game's links to name were pointed at last (setReplaced), or 0. A later replacement
/// calls this one instead of the real function, so that both work. name is kept: it must stay.
uintptr_t replacedBy(const char* name);
/// False when there is no room for another name.
bool setReplaced(const char* name, uintptr_t to);
