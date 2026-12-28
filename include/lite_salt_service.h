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

// Lite Salt's IPC service, "lite-salt" in HEN's list of plugins (henOpenPlugin). For overlays.
#pragma once
#include <switch/types.h>

#define LITE_SALT_SERVICE_VERSION 1u

typedef enum {
    /// Returns LiteSaltStatus.
    LiteSaltCommand_GetStatus = 0,
} LiteSaltCommand;

typedef struct {
    u32 version;        ///< LITE_SALT_SERVICE_VERSION
    u32 result;         ///< HEN's answer: 0, the games that start get the core and the plugins
    u64 runningGame;    ///< the running game's program ID; 0 at the HOME Menu
} LiteSaltStatus;
