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

// TEST BUILDS ONLY: see trace.h.
#if LITE_SALT_TRACE
#include <string.h>
#include "trace.h"

#define GENERAL_REGS __attribute__((target("general-regs-only")))
typedef u64 (*Fn)(u64, u64, u64, u64, u64, u64, u64, u64);

static volatile KaihenTrace s_trace;
static volatile uintptr_t s_real[8];
static u32 s_presentsNow, s_acquiresNow, s_submitsNow, s_listsNow;   /* since the last picture */

GENERAL_REGS static void add(volatile u32* total, u32* now, u32 n) {
    __atomic_add_fetch(total, n, __ATOMIC_RELAXED);
    if (now) __atomic_add_fetch(now, n, __ATOMIC_RELAXED);
}

#define WATCHER(i, fn, what) \
    GENERAL_REGS static u64 fn(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) { \
        what; \
        return ((Fn)s_real[i])(a, b, c, d, e, f, g, h); \
    }
WATCHER(0, presentTraced,     add(&s_trace.present, &s_presentsNow, 1))
WATCHER(1, presentSyncTraced, add(&s_trace.present_sync, &s_presentsNow, 1))
WATCHER(2, acquireTraced,     add(&s_trace.acquires, &s_acquiresNow, 1))
WATCHER(3, windowAcqTraced,   add(&s_trace.acquires, &s_acquiresNow, 1))
WATCHER(4, submitTraced,      add(&s_trace.submits, &s_submitsNow, 1); add(&s_trace.lists, &s_listsNow, (u32)b))
WATCHER(5, intervalTraced,    s_trace.interval = (u32)b; add(&s_trace.interval_sets, 0, 1))
WATCHER(6, builderIntTraced,  s_trace.interval = (u32)b; add(&s_trace.interval_sets, 0, 1))

static const struct { const char* name; uintptr_t watcher; } s_watch[] = {
    { "nvnQueuePresentTexture",             (uintptr_t)presentTraced },
    { "nvnQueuePresentTextureSync",         (uintptr_t)presentSyncTraced },
    { "nvnQueueAcquireTexture",             (uintptr_t)acquireTraced },
    { "nvnWindowAcquireTexture",            (uintptr_t)windowAcqTraced },
    { "nvnQueueSubmitCommands",             (uintptr_t)submitTraced },
    { "nvnWindowSetPresentInterval",        (uintptr_t)intervalTraced },
    { "nvnWindowBuilderSetPresentInterval", (uintptr_t)builderIntTraced },
};

/// Where the trace is, from fps.
u32 traceInit(uintptr_t fps) {
    s_trace.interval = ~0u;
    __atomic_store_n(&s_trace.magic, KAIHEN_TRACE_MAGIC, __ATOMIC_RELEASE);
    const uintptr_t at = (uintptr_t)&s_trace;
    return at > fps ? (u32)(at - fps) : 0;
}

static void keepName(const char* name) {
    static const char* const kParts[] = { "Present", "Window", "Acquire", "Interval", "Refresh", "Vrr", "VRR", "Vsync", "FrameRate" };
    bool about = false;
    for (u32 i = 0; i < sizeof kParts / sizeof kParts[0] && !about; i++) about = strstr(name, kParts[i]) != NULL;
    if (!about) return;
    const u32 have = s_trace.names < KAIHEN_TRACE_NAMES ? s_trace.names : KAIHEN_TRACE_NAMES;
    for (u32 i = 0; i < have; i++)
        if (!strncmp((const char*)s_trace.name[i], name, 47)) return;
    const u32 at = __atomic_fetch_add(&s_trace.names, 1, __ATOMIC_RELAXED);
    if (at >= KAIHEN_TRACE_NAMES) return;
    for (u32 i = 0; i < 47 && name[i]; i++) s_trace.name[at][i] = name[i];
}

void* traceWatched(const char* name, void* p) {
    keepName(name);
    for (u32 i = 0; i < sizeof s_watch / sizeof s_watch[0]; i++) {
        if (strcmp(name, s_watch[i].name)) continue;
        if ((uintptr_t)p == s_watch[i].watcher) return p;
        __atomic_store_n(&s_real[i], (uintptr_t)p, __ATOMIC_RELEASE);
        __atomic_or_fetch(&s_trace.hooked, 1u << i, __ATOMIC_RELAXED);
        return (void*)s_watch[i].watcher;
    }
    return p;
}

GENERAL_REGS void tracePicture(u64 window, u64 index) {
    static u64 s_windows[4], s_last;
    u64 now;
    __asm__ __volatile__("mrs %0, cntpct_el0" : "=r"(now));
    u32 w = 0;
    while (w < 3 && s_windows[w] && s_windows[w] != window) w++;
    s_windows[w] = window;
    volatile KaihenTraceEvent* e = &s_trace.events[s_trace.pictures % KAIHEN_TRACE_EVENTS];
    e->ticks    = s_last ? (u32)(now - s_last) : 0;
    e->index    = (u8)index;
    e->window   = (u8)w;
    e->presents = (u8)__atomic_exchange_n(&s_presentsNow, 0, __ATOMIC_RELAXED);
    e->acquires = (u8)__atomic_exchange_n(&s_acquiresNow, 0, __ATOMIC_RELAXED);
    e->submits  = (u16)__atomic_exchange_n(&s_submitsNow, 0, __ATOMIC_RELAXED);
    e->lists    = (u16)__atomic_exchange_n(&s_listsNow, 0, __ATOMIC_RELAXED);
    s_last = now;
    __atomic_add_fetch(&s_trace.pictures, 1, __ATOMIC_RELEASE);
}
#endif
