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

// The game a homebrew loader runs (main.c asks). A loader puts the game in the process of the title
// the homebrew menu was opened on, and that title is what the console and HEN report.
#pragma once
#include <switch.h>

/// Opens the SD card. Without it, only what the loaders say themselves is known.
Result loadersInit(void);
void loadersExit(void);

/// Looks for the loaded game when it is time to. For one thread, about once a second.
void loadersUpdate(void);

/// The title ID of the game loaded in the running application, or 0. For any thread.
u64 loadersGame(u64 application);

/// That game's build ID (its main module's, zeros after it), read from the loader's log when first
/// asked. False while it isn't known. For the service's thread only.
bool loadersBuildId(u64 application, u8 id[32]);

/// What a loader says of its own game: its title ID as it starts, 0 as it ends. For any thread.
void loadersSetGame(u64 title);
