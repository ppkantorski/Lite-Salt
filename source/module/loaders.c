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

// The loaders are listed in /SaltySD/loaders.ini: the file each one writes as a game starts, in a
// folder named by the game's title ID, and removes as the game ends. A game closed from HOME or by a
// crash leaves its file behind, so one counts only when it is new or rewritten since the HOME Menu,
// where no game runs and every one is a leftover.
//
// The SD card is read once per return to the HOME Menu, then every kFastNs to kSlowNs in an
// application, and not at all with no loader listed. Nothing is kept open. A loader's log is read only
// when someone asks for the game's build ID (a loader that can't open it meanwhile tries again).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <switch.h>
#include <kaihen/plugin.h>
#include <lite_salt.h>
#include "loaders.h"

#define LOADERS_INI LITE_SALT_FOLDER "/loaders.ini"
#define NOT_FOUND   MAKERESULT(2, 1)   /* FS: no such file or folder */

static const u64 kFastNs    = 2000000000ULL;
static const u64 kSlowNs    = 10000000000ULL;    // a game started as itself, most likely
static const u64 kFastForNs = 300000000000ULL;
enum { kMaxLoaders = 8, kMaxLeftovers = 64, kEntries = 4 };

typedef struct {
    char folder[128];   // the folder of the title folders
    char file[64];      // the file in one of them ("/running")
    char log[192];      // the file with the build ID, whole, with its asterisk; "" for none
} Loader;
typedef struct { u64 title, stamp; u32 loader; } Leftover;

static FsFileSystem s_sd;
static bool s_sdOpen;

// loadersUpdate's only
static Loader   s_loaders[kMaxLoaders];
static u32      s_loaderCount;
static Leftover s_leftovers[kMaxLeftovers];
static u32      s_leftoverCount;
static bool     s_started, s_noted;      // (noted: the leftovers are in s_leftovers)
static u64      s_application;
static u64      s_title;                 // found, or 0
static u32      s_titleLoader;
static u64      s_since, s_next;         // ticks: the application opened or its last game ended; the next read
static FsDirectoryEntry s_entries[kEntries];
static char     s_text[4096];
static char     s_path[FS_MAX_PATH];     // (fs reads FS_MAX_PATH bytes of a path)

// Between the threads
static Mutex s_lock;
static u64   s_found, s_foundIn;         // by its file, and the title it was loaded in
static u64   s_told, s_toldIn;           // by its loader
static char  s_foundLog[FS_MAX_PATH];    // where s_found's build ID is; "" for nowhere

// loadersBuildId's only
static u64   s_buildOf;                  // the game s_build is of, or 0
static u8    s_build[32];
static char  s_logPath[FS_MAX_PATH];
static char  s_logText[4096 + 1];

Result loadersInit(void) {
    Result rc = fsInitialize();
    if (R_FAILED(rc)) return rc;
    rc = fsOpenSdCardFileSystem(&s_sd);
    if (R_FAILED(rc)) fsExit();
    s_sdOpen = R_SUCCEEDED(rc);
    return rc;
}

void loadersExit(void) {
    if (!s_sdOpen) return;
    s_sdOpen = false;
    fsFsClose(&s_sd);
    fsExit();
}

/// The text without the spaces and quotes around it (changed in place).
static char* trimmed(char* s) {
    while (*s == ' ' || *s == '\t' || *s == '"') s++;
    char* end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '"')) *--end = '\0';
    return s;
}

/// One loader's path: <folder>/<asterisk>/<file>, from the SD card's root
static void addLoader(const char* path) {
    if (!strncmp(path, "sdmc:", 5)) path += 5;
    const char* star = strstr(path, "/*/");
    if (path[0] != '/' || !star || star == path || s_loaderCount == kMaxLoaders) return;
    const size_t folder = (size_t)(star - path), file = strlen(star + 2);
    Loader* l = &s_loaders[s_loaderCount];
    if (folder >= sizeof(l->folder) || file < 2 || file >= sizeof(l->file)) return;
    memcpy(l->folder, path, folder);
    l->folder[folder] = '\0';
    memcpy(l->file, star + 2, file + 1);
    l->log[0] = '\0';
    s_loaderCount++;
}

/// The last loader's build_id=, a path of the same kind
static void addLog(const char* path) {
    if (!strncmp(path, "sdmc:", 5)) path += 5;
    Loader* l = &s_loaders[s_loaderCount - 1];
    if (path[0] == '/' && strstr(path, "/*/") && strlen(path) < sizeof(l->log)) strcpy(l->log, path);
}

/// Reads loaders.ini: each section's title_id= and build_id=. The sections' names are for the reader only.
static bool readLoaders(void) {
    s_loaderCount = 0;
    strcpy(s_path, LOADERS_INI);
    FsFile file;
    Result rc = fsFsOpenFile(&s_sd, s_path, FsOpenMode_Read, &file);
    if (R_FAILED(rc)) return rc == NOT_FOUND;
    u64 size = 0;
    rc = fsFileRead(&file, 0, s_text, sizeof(s_text) - 1, FsReadOption_None, &size);
    fsFileClose(&file);
    if (R_FAILED(rc)) return false;
    s_text[size] = '\0';

    bool added = false;             // this section's title_id=
    const char* log = NULL;         // its build_id=
    for (char* line = s_text; *line;) {
        char* end = line + strcspn(line, "\r\n");
        const bool last = !*end;
        *end = '\0';
        char* key = trimmed(line);
        char* value = strchr(key, '=');
        if (key[0] == '[') {
            added = false;
            log = NULL;
        } else if (value && key[0] != ';' && key[0] != '#') {
            *value++ = '\0';
            key = trimmed(key);
            if (!strcasecmp(key, "title_id")) {
                const u32 before = s_loaderCount;
                addLoader(trimmed(value));
                added = s_loaderCount != before;
            } else if (!strcasecmp(key, "build_id")) {
                log = trimmed(value);
            }
            if (added && log) addLog(log);
        }
        line = last ? end : end + 1;
    }
    return true;
}

/// The title ID a folder is named by (16 hex digits), or 0
static u64 parseTitle(const char* name) {
    u64 title = 0;
    for (u32 i = 0; i < 16; i++) {
        const char c = name[i];
        const int digit = c >= '0' && c <= '9' ? c - '0'
                        : c >= 'a' && c <= 'f' ? c - 'a' + 10
                        : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (digit < 0) return 0;
        title = title << 4 | (u64)digit;
    }
    return name[16] ? 0 : title;
}

/// When a title's file was written. Its date, which opens nothing: the loader's own write or removal
/// can't fail because of this. Without dates, the number the loader wrote in it.
static Result readStamp(u32 loader, u64 title, u64* stamp) {
    *stamp = 0;
    snprintf(s_path, sizeof(s_path), "%.127s/%016llx%.63s", s_loaders[loader].folder, (unsigned long long)title, s_loaders[loader].file);

    FsTimeStampRaw date = {0};
    Result rc = fsFsGetFileTimeStampRaw(&s_sd, s_path, &date);
    if (rc == NOT_FOUND) return rc;
    if (R_SUCCEEDED(rc) && date.is_valid && date.modified) {
        *stamp = date.modified;
        return 0;
    }

    FsFile file;
    rc = fsFsOpenFile(&s_sd, s_path, FsOpenMode_Read, &file);
    if (R_FAILED(rc)) return rc;
    char text[24] = {0};
    u64 size = 0;
    rc = fsFileRead(&file, 0, text, sizeof(text) - 1, FsReadOption_None, &size);
    fsFileClose(&file);
    if (R_SUCCEEDED(rc)) *stamp = strtoull(text, NULL, 10);
    return rc;
}

static bool isLeftover(u32 loader, u64 title, u64 stamp) {
    for (u32 i = 0; i < s_leftoverCount; i++)
        if (s_leftovers[i].title == title && s_leftovers[i].loader == loader)
            return s_leftovers[i].stamp == stamp;
    return false;
}

/// note: keeps every file there is, and returns 0 once all are (else nonzero: try again).
/// Otherwise the title of one that isn't a leftover, or 0.
static u64 scan(bool note) {
    for (u32 loader = 0; loader < s_loaderCount; loader++) {
        memcpy(s_path, s_loaders[loader].folder, sizeof(s_loaders[loader].folder));
        FsDir dir;
        Result rc = fsFsOpenDirectory(&s_sd, s_path, FsDirOpenMode_ReadDirs | FsDirOpenMode_NoFileSize, &dir);
        if (R_FAILED(rc)) {
            if (note && rc != NOT_FOUND) return 1;
            continue;   /* (that loader isn't installed) */
        }

        u64 found = 0;
        s64 count = 0;
        while (!found && R_SUCCEEDED(rc = fsDirRead(&dir, &count, kEntries, s_entries)) && count > 0) {
            for (s64 i = 0; i < count && !found; i++) {
                const u64 title = parseTitle(s_entries[i].name);
                u64 stamp;
                if (!title) continue;
                const Result read = readStamp(loader, title, &stamp);
                if (read == NOT_FOUND) continue;
                if (note) {
                    if (R_FAILED(read) || s_leftoverCount == kMaxLeftovers) found = 1;
                    else s_leftovers[s_leftoverCount++] = (Leftover){ title, stamp, loader };
                } else if (R_SUCCEEDED(read) && stamp && !isLeftover(loader, title, stamp)) {
                    found = title;
                    s_titleLoader = loader;
                }
            }
        }
        fsDirClose(&dir);
        if (found) return found;
        if (note && R_FAILED(rc)) return 1;
    }
    return 0;
}

/// s_title, for the application HEN reports (0: the HOME Menu)
static void findGame(u64 application) {
    const u64 now = armGetSystemTick();
    if (application != s_application || !s_started) {
        // (from the HOME Menu, what was noted there holds. A start in the middle of a game can't tell
        // its file from a leftover: that game stays unknown)
        if (!s_started || !application || s_application) s_noted = false;
        s_started = true;
        s_application = application;
        s_title = 0;
        s_since = now;
        s_next = 0;
    }
    if (now < s_next) return;

    if (!s_noted) {
        s_leftoverCount = 0;
        s_noted = readLoaders() && scan(true) == 0;
        s_next = now + armNsToTicks(kFastNs);
        return;
    }
    if (!application || !s_loaderCount) return;

    if (s_title) {
        u64 stamp;
        if (readStamp(s_titleLoader, s_title, &stamp) == NOT_FOUND) {
            s_title = 0;   /* ended, back in the loader's menu */
            s_since = now;
        }
    } else {
        s_title = scan(false);
    }
    s_next = now + armNsToTicks(s_title || armTicksToNs(now - s_since) < kFastForNs ? kFastNs : kSlowNs);
}

void loadersUpdate(void) {
    const u64 application = pluginRunningApplication();
    if (s_sdOpen) findGame(application);

    mutexLock(&s_lock);
    if (s_found != s_title) {
        s_foundLog[0] = '\0';
        const char* log = s_title ? s_loaders[s_titleLoader].log : "";
        if (log[0]) {
            // (the title ID in place of the asterisk)
            const size_t star = (size_t)(strstr(log, "/*/") + 1 - log), rest = strlen(log + star + 1);
            char title[17];
            snprintf(title, sizeof(title), "%016llx", (unsigned long long)s_title);
            memcpy(s_foundLog, log, star);
            memcpy(s_foundLog + star, title, 16);
            memcpy(s_foundLog + star + 16, log + star + 1, rest + 1);
        }
    }
    s_found = s_title;
    s_foundIn = application;
    if (s_told && s_toldIn != application) {
        // (said before HEN's notice of the application; else that application is gone)
        if (!s_toldIn) s_toldIn = application;
        else s_told = 0;
    }
    mutexUnlock(&s_lock);
}

u64 loadersGame(u64 application) {
    mutexLock(&s_lock);
    const u64 game = !application ? 0
                   : s_told && s_toldIn == application ? s_told
                   : s_foundIn == application ? s_found : 0;
    mutexUnlock(&s_lock);
    return game;
}

static int hexDigit(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/// The build ID in a line such as "[game] main: 41360 KB (code 1a2b3c, ..., build 0123...EF); 12 system calls"
static bool buildInLine(const char* line, u8 id[32]) {
    const char* at = strstr(line, "main:");
    if (!at || !(at = strstr(at, "build "))) return false;
    at += 6;
    memset(id, 0, 32);
    u32 n = 0;
    for (; n < 32 && hexDigit(at[2 * n]) >= 0 && hexDigit(at[2 * n + 1]) >= 0; n++)
        id[n] = (u8)(hexDigit(at[2 * n]) << 4 | hexDigit(at[2 * n + 1]));
    return n >= 8;
}

/// Looks for it in the start of s_logPath (the loader logs the modules before the game starts).
static bool readBuild(u8 id[32]) {
    FsFile file;
    Result rc = fsFsOpenFile(&s_sd, s_logPath, FsOpenMode_Read, &file);
    for (int i = 0; i < 5 && R_FAILED(rc) && rc != NOT_FOUND; i++) {   /* (the loader writes to it) */
        svcSleepThread(2000000);
        rc = fsFsOpenFile(&s_sd, s_logPath, FsOpenMode_Read, &file);
    }
    if (R_FAILED(rc)) return false;
    bool found = false;
    size_t kept = 0;   // of a line whose end isn't read yet
    for (s64 at = 0; !found && at < 0x40000;) {
        u64 got = 0;
        rc = fsFileRead(&file, at, s_logText + kept, sizeof(s_logText) - 1 - kept, FsReadOption_None, &got);
        if (R_FAILED(rc) || !got) break;
        at += (s64)got;
        s_logText[kept + got] = '\0';
        char* line = s_logText;
        for (char* end; !found && (end = strchr(line, '\n')); line = end + 1) {
            *end = '\0';
            found = buildInLine(line, id);
        }
        kept = strlen(line);
        if (kept == sizeof(s_logText) - 1) kept = 0;   /* (no line is that long) */
        memmove(s_logText, line, kept);
    }
    fsFileClose(&file);
    return found;
}

bool loadersBuildId(u64 application, u8 id[32]) {
    const u64 game = loadersGame(application);
    mutexLock(&s_lock);
    const bool known = game && game == s_found && s_foundLog[0];
    if (known) memcpy(s_logPath, s_foundLog, sizeof(s_logPath));
    mutexUnlock(&s_lock);
    if (!known) {
        s_buildOf = 0;
        return false;
    }
    if (s_buildOf != game) s_buildOf = readBuild(s_build) ? game : 0;
    memcpy(id, s_build, 32);
    return s_buildOf != 0;
}

void loadersSetGame(u64 title) {
    const u64 application = pluginRunningApplication();
    mutexLock(&s_lock);
    s_told = title;
    s_toldIn = application;
    mutexUnlock(&s_lock);
}
