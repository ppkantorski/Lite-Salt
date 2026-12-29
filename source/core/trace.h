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

// TEST BUILDS ONLY (make TRACE=1): what the game does between two pictures, for a frame rate that
// reads too high. Status Monitor's logging build writes it to sdmc:/kaihen/vi2.log. In a normal
// build nothing of it is compiled in.
#pragma once
#include <switch/types.h>

#define KAIHEN_TRACE_MAGIC  0x314543415254534Cull   /* "LSTRACE1" */
#define KAIHEN_TRACE_EVENTS 64
#define KAIHEN_TRACE_NAMES  32

/// One picture handed to a window, and what came since the one before.
typedef struct {
    u32 ticks;                   ///< system ticks since then
    u8  index, window;           ///< the window's buffer; which window (0-3)
    u8  presents, acquires;      ///< the game's calls to present / to get the next buffer
    u16 submits, lists;          ///< its submissions, and the command lists in them
} KaihenTraceEvent;

typedef struct {
    u64 magic;
    u32 pictures;                ///< events written so far (a ring)
    u32 present, present_sync;   ///< calls since the start
    u32 acquires, submits, lists;
    u32 interval, interval_sets; ///< the last present interval set (~0: none), how often
    u32 names;                   ///< names kept
    u32 hooked;                  ///< bit per function watched, in the order of trace.c
    KaihenTraceEvent events[KAIHEN_TRACE_EVENTS];
    char name[KAIHEN_TRACE_NAMES][48];   ///< functions the game asked for that have to do with showing pictures
} KaihenTrace;

#if LITE_SALT_TRACE
u32  traceInit(uintptr_t fps);
void tracePicture(u64 window, u64 index);
void* traceWatched(const char* name, void* p);
#else
static inline void tracePicture(u64 window, u64 index) { (void)window; (void)index; }
static inline void* traceWatched(const char* name, void* p) { (void)name; return p; }
#endif
