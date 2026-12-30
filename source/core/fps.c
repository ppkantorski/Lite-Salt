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

// The game's frame rate, for Status Monitor.
//
// At the module's initializer (after rtld bound every module), the game's
// modules are read from their dynamic sections (modules.c). The first module that defines
// the SDK's window present (nn::gs::sdk::PresentNativeWindowBuffer, else
// nn::vi's LayerNativeWindow::PresentBuffer), which the graphics driver calls
// once per picture, has every link to it (a JUMP_SLOT, GLOB_DAT or ABS64
// relocation's slot, in a module's read-write data) pointed at
// windowPresentWatched: it notes the picture and calls the real function.
// Only without such links, two fallbacks: the links to nvnBootstrapLoader,
// whose present functions are handed out watched, and the SDK's own
// function-pointer variables for those functions (pollVars). The functions that
// set the drawing's size (res.c) are reached the same two ways in every game.
// Only the variables need a thread: a game without them gets none.
// Nothing is called on a guess: a module whose tables don't check out is left
// alone, and only defined symbols are used as the real functions.
//
// The count goes into kaihenFps (fps.h), at the start of the module's data;
// Status Monitor reads it through ro:dmnt.
#include <string.h>
#include <switch/types.h>
#include <switch/result.h>
#include <switch/kernel/svc.h>
#include "fps.h"
#include "res.h"
#include "modules.h"
#include "trace.h"

typedef void* (*BootstrapFn)(const char* name);
typedef void* (*GetProcFn)(void* device, const char* name);
// The watched functions take their arguments in registers; all eight argument registers are passed
// on as they came, and the watchers use no floating-point or vector register (GENERAL_REGS), so a
// function with more arguments, or with some in vector registers, gets them unchanged.
typedef u64 (*PresentFn)(u64, u64, u64, u64, u64, u64, u64, u64);
#define GENERAL_REGS __attribute__((target("general-regs-only")))

/// First in the module's data (module.ld): the start of its read-write region.
__attribute__((section(".data.kaihen_fps"), aligned(64)))
static volatile KaihenFps kaihenFps = { 0 };

_Static_assert(sizeof(KaihenFps) <= KAIHEN_RES_OFFSET, "kaihenRes follows kaihenFps");

static BootstrapFn s_realBootstrap;
static GetProcFn   s_realGetProc;
static PresentFn   s_realPresent, s_realPresentSync;
static u64         s_secondStart, s_freq;

static inline u64 systemTick(void) {
    u64 tick;
    __asm__ __volatile__("mrs %0, cntpct_el0" : "=r"(tick));
    return tick;
}

static inline u64 tickFrequency(void) {
    u64 f;
    __asm__ __volatile__("mrs %0, cntfrq_el0" : "=r"(f));
    return f;
}

/// One picture shown on window key: per window, the pictures of the last second. fps is the
/// window that shows the most (a game with two windows, or one that presents a window twice,
/// is not added up); the frame times are that window's.
enum { kWindows = 4 };
static u64 s_winKey[kWindows], s_winLast[kWindows];
static u32 s_winLists[kWindows];   /* kaihenResLists at the window's last picture */
static u32 s_winCount[kWindows], s_wins, s_primary;

GENERAL_REGS static void notePresent(u64 key) {
    const u64 now = systemTick();
    u32 w = 0;
    while (w < s_wins && s_winKey[w] != key) w++;
    if (w == s_wins) {
        if (s_wins < kWindows) s_winKey[s_wins++] = key;
        else w = kWindows - 1;   /* (more windows than tracked: the last slot) */
    }
    // Not a new frame: a game that runs below the screen's lowest refresh rate can copy its frame and
    // show it again right after (Cyberpunk 2077, The Witcher 3: 0.1 ms later, one command list; a
    // frame of theirs has 7 or more). Both are asked for: a frame that is only early has its drawing,
    // and one made from others (frame generation) its own time. Never without the lists' count.
    const u32 lists = kaihenResLists();
    const bool copied = lists && lists - s_winLists[w] <= 1;
    s_winLists[w] = lists;
    if (copied && s_winLast[w] && now - s_winLast[w] < s_freq / 500) return;   /* (2 ms) */
    __atomic_add_fetch(&kaihenFps.seq, 1, __ATOMIC_RELEASE);   /* odd: writing */
    s_winCount[w]++;
    if (w == s_primary) {
        if (s_winLast[w]) {
            const u64 d = now - s_winLast[w];
            const u32 at = kaihenFps.ticks_pos % KAIHEN_FPS_TICKS;
            kaihenFps.ticks[at] = d > 0xFFFFFFFFull ? 0xFFFFFFFFu : (u32)d;
            kaihenFps.ticks_pos = (at + 1) % KAIHEN_FPS_TICKS;
        }
        kaihenFps.frames++;
    }
    s_winLast[w] = now;
    kaihenFps.last_tick = now;
    if (!s_secondStart) s_secondStart = now;
    if (now - s_secondStart >= s_freq) {
        u32 best = 0;
        for (u32 i = 0; i < kWindows; i++) {
            kaihenFps.window_fps[i] = s_winCount[i];
            if (s_winCount[i] > s_winCount[best]) best = i;
        }
        kaihenFps.fps = s_winCount[best];
        kaihenFps.windows = s_wins;
        s_primary = best;
        for (u32 i = 0; i < kWindows; i++) s_winCount[i] = 0;
        s_secondStart = now;
    }
    kaihenFps.status |= KAIHEN_FPS_PRESENTING;
    __atomic_add_fetch(&kaihenFps.seq, 1, __ATOMIC_RELEASE);   /* even: done */
    if (w == s_primary) kaihenResPicture();
}

GENERAL_REGS static u64 presentWatched(u64 queue, u64 window, u64 index, u64 x3, u64 x4, u64 x5, u64 x6, u64 x7) {
    if (!(kaihenFps.status & KAIHEN_FPS_WINDOW)) notePresent(window);   /* (counted once: the window's present if watched) */
    return s_realPresent(queue, window, index, x3, x4, x5, x6, x7);
}

GENERAL_REGS static u64 presentSyncWatched(u64 queue, u64 window, u64 index, u64 x3, u64 x4, u64 x5, u64 x6, u64 x7) {
    if (!(kaihenFps.status & KAIHEN_FPS_WINDOW)) notePresent(window);   /* (counted once: the window's present if watched) */
    return s_realPresentSync(queue, window, index, x3, x4, x5, x6, x7);
}

static void* getProcWatched(void* device, const char* name);

// The SDK's window present: what the graphics driver calls once per picture to hand the window's
// buffer to the display (nn::gs::sdk::PresentNativeWindowBuffer, else nn::vi's
// LayerNativeWindow::PresentBuffer). The SDK exports them and calls them through its own links,
// which are pointed here. Their arguments are a pointer, a number and a reference: passed through.
static PresentFn s_realWindowPresent;
GENERAL_REGS static u64 windowPresentWatched(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    notePresent(a);   /* (a: the native window) */
    tracePicture(a, b);
    return s_realWindowPresent(a, b, c, d, e, f, g, h);
}

static void* watchedFunction(const char* name, void* p);

/// What a name resolves to, with the present functions and the getter watched.
static void* watched(const char* name, void* p) {
    if (!p || !name)
        return p;
    return traceWatched(name, watchedFunction(name, p));
}

static void* watchedFunction(const char* name, void* p) {
    if (!strcmp(name, "nvnDeviceGetProcAddress")) {
        if ((GetProcFn)p != getProcWatched) s_realGetProc = (GetProcFn)p;
        return (void*)getProcWatched;
    }
    if (kaihenFps.status & KAIHEN_FPS_WINDOW)
        return (void*)kaihenResWatched(name, (uintptr_t)p);   /* (pictures are counted at the window) */
    if (!strcmp(name, "nvnQueuePresentTexture")) {
        if ((PresentFn)p != presentWatched) s_realPresent = (PresentFn)p;
        return (void*)presentWatched;
    }
    if (!strcmp(name, "nvnQueuePresentTextureSync")) {
        if ((PresentFn)p != presentSyncWatched) s_realPresentSync = (PresentFn)p;
        return (void*)presentSyncWatched;
    }
    return (void*)kaihenResWatched(name, (uintptr_t)p);
}

static void* getProcWatched(void* device, const char* name) {
    if (!s_realGetProc)
        return NULL;
    kaihenResAsked();
    // The texture's functions that the render targets' watcher asks, in case the game never does
    static bool s_asked;
    if (device && !__atomic_exchange_n(&s_asked, true, __ATOMIC_ACQ_REL)) {
        const KaihenResHook* hooks;
        const u32 n = kaihenResHooks(&hooks);
        for (u32 i = 0; i < n; i++)
            if (!hooks[i].watcher) kaihenResWatched(hooks[i].name, (uintptr_t)s_realGetProc(device, hooks[i].name));
    }
    return watched(name, s_realGetProc(device, name));
}

static void* bootstrapWatched(const char* name) {
    if (!s_realBootstrap)
        return NULL;
    kaihenFps.status |= KAIHEN_FPS_ASKED;
    kaihenResStatus(KAIHEN_RES_ASKED);
    return watched(name, s_realBootstrap(name));
}

//-----------------------------------------------------------------------------
// The SDK's own function-pointer variables. A game that draws through the SDK's graphics
// library calls NVN through variables the SDK fills when its graphics starts (after this
// module's initializer), not through nvnBootstrapLoader. Each module's defined variable whose
// name ends with a watched function's is looked after by pollVars: once it holds a function, the
// function is kept and the variable pointed at the watcher.
//-----------------------------------------------------------------------------
enum { kMaxVars = 32 };
typedef struct { volatile uintptr_t* at; volatile uintptr_t* real; uintptr_t watcher; const char* name; } Var;
static Var s_vars[kMaxVars];
static u32 s_varCount;

static bool endsWith(const char* s, const char* end) {
    const size_t a = strlen(s), b = strlen(end);
    return a >= b && !strcmp(s + a - b, end);
}

static void findVars(const Module* m) {
    const KaihenResHook* hooks;
    const u32 nhooks = kaihenResHooks(&hooks);
    for (u64 i = 1; i < m->nsyms && s_varCount < kMaxVars; i++) {
        const Sym* sy = &m->syms[i];
        if (!sy->shndx || !sy->value || (sy->info & 0xF) != 1 /* STT_OBJECT */ || sy->size != 8) continue;
        const char* n = symName(m, i);
        if (!n) continue;
        Var v = { 0 };
        for (u32 k = 0; k < nhooks && !v.name; k++)
            if (endsWith(n, hooks[k].name)) { v.name = hooks[k].name; v.watcher = hooks[k].watcher; }
        if (!v.name && endsWith(n, "nvnDeviceGetProcAddress")) {
            v.name = n; v.real = (volatile uintptr_t*)&s_realGetProc; v.watcher = (uintptr_t)&getProcWatched;
        }
        if (!v.name && !(kaihenFps.status & KAIHEN_FPS_WINDOW)) {
            if (endsWith(n, "nvnQueuePresentTextureSync"))  { v.name = n; v.real = (volatile uintptr_t*)&s_realPresentSync; v.watcher = (uintptr_t)&presentSyncWatched; }
            else if (endsWith(n, "nvnQueuePresentTexture")) { v.name = n; v.real = (volatile uintptr_t*)&s_realPresent;     v.watcher = (uintptr_t)&presentWatched; }
        }
        if (!v.name) continue;
        const uintptr_t at = m->base + sy->value;
        if (!inModule(m, at, 8) || (at & 7)) continue;
        MemoryInfo mi; u32 page;
        if (R_FAILED(svcQueryMemory(&mi, &page, at)) || (mi.perm & Perm_Rw) != Perm_Rw) continue;
        v.at = (volatile uintptr_t*)at;
        s_vars[s_varCount++] = v;
    }
}

static void pollVars(void) {
    for (u32 i = 0; i < s_varCount; i++) {
        const Var* v = &s_vars[i];
        const uintptr_t cur = __atomic_load_n(v->at, __ATOMIC_ACQUIRE);
        if (!cur || cur == v->watcher) continue;
        if (v->real) {   /* a present function, or the getter */
            __atomic_store_n(v->real, cur, __ATOMIC_RELEASE);
            __atomic_store_n(v->at, v->watcher, __ATOMIC_RELEASE);
            if (v->watcher == (uintptr_t)&getProcWatched) kaihenResStatus(KAIHEN_RES_VARIABLE);
            else kaihenFps.status |= KAIHEN_FPS_VARIABLE;
        } else {
            const uintptr_t to = kaihenResWatched(v->name, cur);
            if (to == cur) continue;   /* (only asked by the watchers: left as it is) */
            __atomic_store_n(v->at, to, __ATOMIC_RELEASE);
            kaihenResStatus(KAIHEN_RES_VARIABLE);
        }
    }
}

#define POLL_NS 50000000LL   /* 50 ms */

static __attribute__((aligned(16))) u8 s_pollStack[0x1000];

/// Only system calls: the thread has no thread state of the game's SDK.
static void pollThread(void* arg) {
    (void)arg;
    for (;;) {
        pollVars();
        svcSleepThread(POLL_NS);
    }
}

/// Starts pollThread at the game's lowest priority, on its default core. Without the thread the
/// variables are not watched, and nothing else changes.
static void startPollThread(void) {
    u64 priorities = 0;
    if (R_FAILED(svcGetInfo(&priorities, InfoType_PriorityMask, CUR_PROCESS_HANDLE, 0)) || !priorities)
        return;
    int lowest = 63;   /* the highest number is the lowest priority */
    while (!(priorities & (1ull << lowest)))
        lowest--;
    Handle thread = INVALID_HANDLE;
    if (R_FAILED(svcCreateThread(&thread, (void*)pollThread, NULL, s_pollStack + sizeof(s_pollStack), lowest, -2)))
        return;
    svcStartThread(thread);
    svcCloseHandle(thread);   /* (a started thread runs on; only our handle goes) */
}

void kaihenFpsInit(Service* ro) {
    s_freq = tickFrequency();
    if (!s_freq) s_freq = 31250000;
    kaihenFps.version = KAIHEN_FPS_VERSION;
    kaihenFps.res_offset = KAIHEN_RES_OFFSET;
    kaihenResInit();
#if LITE_SALT_TRACE
    kaihenResTrace(traceInit((uintptr_t)&kaihenFps));
#endif
    __atomic_store_n(&kaihenFps.magic, KAIHEN_FPS_MAGIC, __ATOMIC_RELEASE);

    const Module* mods;
    const u32 count = gameModules(&mods);
    kaihenFps.modules = count;

    // The SDK's window present, then every link to it (the first of these that has links)
    static const char* const kWindowPresent[] = { "PresentNativeWindowBuffer", "LayerNativeWindow13PresentBuffer" };
    for (u32 c = 0; c < sizeof kWindowPresent / sizeof kWindowPresent[0] && !(kaihenFps.status & KAIHEN_FPS_WINDOW); c++) {
        for (u32 i = 0; i < count; i++) {
            const char* full = NULL;
            const uintptr_t fn = definedLike(&mods[i], kWindowPresent[c], &full);
            if (!fn) continue;
            s_realWindowPresent = (PresentFn)fn;
            u32 n = 0;
            for (u32 j = 0; j < count; j++)
                n += relink(&mods[j], full, (uintptr_t)&windowPresentWatched, NULL, NULL);
            kaihenFps.links = n;
            if (n) {
                kaihenFps.status |= KAIHEN_FPS_WINDOW;
                setReplaced(full, (uintptr_t)&windowPresentWatched);
            }
            break;
        }
    }

    // NVN's own functions: for the drawing's size (res.c) in every game, and for the pictures when
    // the window's present has no links. The SDK's variables (taken over by pollVars once filled)...
    for (u32 i = 0; i < count; i++)
        findVars(&mods[i]);
    kaihenResVariables(s_varCount);
    if (s_varCount)
        startPollThread();
    // ...and the SDK's nvnBootstrapLoader, then every link to it
    uintptr_t real = 0;
    u32 linked = 0, fromGame = 0;   /* (the SDK has a link to its own loader, too) */
    KaihenLinkStats stats = { 0 };
    for (u32 i = 0; i < count && !real; i++)
        real = definedIn(&mods[i], "nvnBootstrapLoader");
    if (real) {
        s_realBootstrap = (BootstrapFn)real;
        for (u32 i = 0; i < count; i++) {
            const u32 n = relink(&mods[i], "nvnBootstrapLoader", (uintptr_t)&bootstrapWatched, ro, &stats);
            linked += n;
            if (!inModule(&mods[i], real, 4)) fromGame += n;
        }
    } else {
        kaihenResStatus(KAIHEN_RES_NO_LOADER);
    }
    if (linked) {
        kaihenResStatus(KAIHEN_RES_LINKED);
        setReplaced("nvnBootstrapLoader", (uintptr_t)&bootstrapWatched);
    }
    kaihenResLinks(&stats);
    if (!(kaihenFps.status & KAIHEN_FPS_WINDOW)) {
        kaihenFps.links = linked;
        kaihenFps.status |= !real ? KAIHEN_FPS_NO_LOADER : linked ? KAIHEN_FPS_LINKED : 0;
    }
    if (fromGame)
        return;

    // No such links: the functions themselves, if a module exports them and others link to them
    const KaihenResHook* hooks;
    const u32 nhooks = kaihenResHooks(&hooks);
    u32 direct = 0;
    for (u32 k = 0; k < nhooks; k++) {
        uintptr_t fn = 0;
        for (u32 i = 0; i < count && !fn; i++)
            fn = definedIn(&mods[i], hooks[k].name);
        const uintptr_t to = kaihenResWatched(hooks[k].name, fn);
        if (!fn || to == fn) continue;
        u32 n = 0;
        for (u32 i = 0; i < count; i++)
            n += relink(&mods[i], hooks[k].name, to, ro, &stats);
        if (n) setReplaced(hooks[k].name, to);
        direct += n;
    }
    kaihenResLinks(&stats);
    if (direct) {
        kaihenResStatus(KAIHEN_RES_DIRECT);
        return;
    }
    // Still nothing: a symbol that looks like it, for the log
    for (u32 i = 0; i < count; i++) {
        for (u64 k = 1; k < mods[i].nsyms; k++) {
            const char* n = symName(&mods[i], k);
            if (n && strstr(n, "SetViewport")) { kaihenResHint(n); return; }
        }
    }
}
