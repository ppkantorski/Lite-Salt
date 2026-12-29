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

// Each loader has a file in /SaltySD/loaders/ (<any name>.ini), with the file it writes as a game starts
// and removes as the game ends: in a folder named by the game's title ID, or one file with the title ID
// in it. A game closed from HOME or by a crash leaves it behind, so it counts only when it is new or
// rewritten since the HOME Menu, where no game runs and every one is a leftover.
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

#define LOADERS   LITE_SALT_FOLDER "/loaders"
#define NOT_FOUND MAKERESULT(2, 1)   /* FS: no such file or folder */

static const u64 kFastNs    = 2000000000ULL;
static const u64 kSlowNs    = 10000000000ULL;    // a game started as itself, most likely
static const u64 kFastForNs = 300000000000ULL;
enum { kMaxLoaders = 16, kMaxLeftovers = 128, kEntries = 4 };

typedef struct {
    char path[192];     // title_id=, from the SD card's root
    char log[192];      // build_id=, or ""
    u32  star;          // where the asterisk is in path; 0: none, the title ID is in the file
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
static u64      s_titleStamp;
static u64      s_since, s_next;         // ticks: the application opened or its last game ended; the next read
static FsDirectoryEntry s_entries[kEntries];
static char     s_text[4096];
static char     s_path[FS_MAX_PATH];     // (fs reads FS_MAX_PATH bytes of a path)

// Between the threads
static Mutex s_lock;
static u64   s_found, s_foundIn;         // by its file, and the title it was loaded in
static u64   s_told, s_toldIn;           // by its loader
static char  s_foundLog[FS_MAX_PATH];    // where s_found's build ID is; "" for nowhere
static u32   s_foundCount;               // the games found so far: s_found's number

// loadersBuildId's only
static u32   s_buildOf;                  // the number of the game s_build is of, or 0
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

/// A path of an ini, from the SD card's root: whole, or with one folder that is an asterisk (where it
/// is in *star, else 0).
static bool readPath(const char* value, char out[192], u32* star) {
    if (!strncmp(value, "sdmc:", 5)) value += 5;
    const char* at = strchr(value, '*');
    if (value[0] != '/' || !value[1] || strlen(value) >= 192) return false;
    if (at && (at < value + 2 || at[-1] != '/' || at[1] != '/' || !at[2] || strchr(at + 1, '*'))) return false;
    strcpy(out, value);
    *star = at ? (u32)(at - value) : 0;
    return true;
}

/// The path with the title ID in place of its asterisk, if it has one
static void titlePath(char out[FS_MAX_PATH], const char* path, u64 title) {
    const char* star = strchr(path, '*');
    if (star) snprintf(out, FS_MAX_PATH, "%.*s%016llx%s", (int)(star - path), path, (unsigned long long)title, star + 1);
    else snprintf(out, FS_MAX_PATH, "%s", path);
}

/// Adds the loader of an ini's text: title_id= and build_id= in its [loader] section (or before any).
static void addLoader(char* text) {
    Loader* l = &s_loaders[s_loaderCount];
    u32 logStar;
    memset(l, 0, sizeof(*l));
    if (!strncmp(text, "\xEF\xBB\xBF", 3)) text += 3;   /* (some editors' mark) */
    bool ours = true;
    for (char* line = text; *line;) {
        char* end = line + strcspn(line, "\r\n");
        const bool last = !*end;
        *end = '\0';
        char* key = trimmed(line);
        char* value = strchr(key, '=');
        if (key[0] == '[') {
            ours = !strncasecmp(key, "[loader]", 8);
        } else if (ours && value && key[0] != ';' && key[0] != '#') {
            *value++ = '\0';
            key = trimmed(key);
            value = trimmed(value);
            if (!strcasecmp(key, "title_id")) {
                if (!readPath(value, l->path, &l->star)) return;
            } else if (!strcasecmp(key, "build_id")) {
                if (!readPath(value, l->log, &logStar)) l->log[0] = '\0';
            }
        }
        line = last ? end : end + 1;
    }
    if (!l->path[0]) return;
    for (u32 i = 0; i < s_loaderCount; i++) {
        Loader* same = &s_loaders[i];   /* (in two files: once, with the build_id= either has) */
        if (strcasecmp(same->path, l->path)) continue;
        if (!same->log[0]) strcpy(same->log, l->log);
        return;
    }
    s_loaderCount++;
}

/// Reads the ini files in LOADERS. One that can't be read is left out. False: try again.
static bool readLoaders(void) {
    s_loaderCount = 0;
    strcpy(s_path, LOADERS);
    FsDir dir;
    Result rc = fsFsOpenDirectory(&s_sd, s_path, FsDirOpenMode_ReadFiles | FsDirOpenMode_NoFileSize, &dir);
    if (R_FAILED(rc)) return rc == NOT_FOUND;
    s64 count = 0;
    while (s_loaderCount < kMaxLoaders && R_SUCCEEDED(rc = fsDirRead(&dir, &count, kEntries, s_entries)) && count > 0) {
        for (s64 i = 0; i < count && s_loaderCount < kMaxLoaders; i++) {
            const char* name = s_entries[i].name;
            const size_t length = strlen(name);
            // (a name that starts with a dot is macOS's)
            if (name[0] == '.' || length < 5 || length > 255 || strcasecmp(name + length - 4, ".ini")) continue;
            snprintf(s_path, sizeof(s_path), LOADERS "/%.255s", name);
            FsFile file;
            if (R_FAILED(fsFsOpenFile(&s_sd, s_path, FsOpenMode_Read, &file))) continue;
            u64 size = 0;
            const Result read = fsFileRead(&file, 0, s_text, sizeof(s_text) - 1, FsReadOption_None, &size);
            fsFileClose(&file);
            if (R_FAILED(read)) continue;
            s_text[size] = '\0';
            addLoader(s_text);
        }
    }
    fsDirClose(&dir);
    return R_SUCCEEDED(rc);
}

static int hexDigit(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/// The title ID a text starts with (16 hex digits, and no more of them), or 0. *end: what is after it.
static u64 parseTitle(const char* text, const char** end) {
    u64 title = 0;
    for (u32 i = 0; i < 16; i++) {
        const int digit = hexDigit(text[i]);
        if (digit < 0) return 0;
        title = title << 4 | (u64)digit;
    }
    *end = text + 16;
    return hexDigit(text[16]) >= 0 ? 0 : title;
}

/// The start of a small file; false when it can't be read.
static Result readStart(const char* path, char* text, size_t size) {
    FsFile file;
    Result rc = fsFsOpenFile(&s_sd, path, FsOpenMode_Read, &file);
    if (R_FAILED(rc)) return rc;
    u64 got = 0;
    rc = fsFileRead(&file, 0, text, size - 1, FsReadOption_None, &got);
    fsFileClose(&file);
    text[R_SUCCEEDED(rc) ? got : 0] = '\0';
    return rc;
}

/// The title ID in a loader's file without an asterisk, or 0 (not written yet)
static u64 readTitle(u32 loader) {
    char text[64];
    strcpy(s_path, s_loaders[loader].path);
    if (R_FAILED(readStart(s_path, text, sizeof(text)))) return 0;
    const char* at = text;
    if (!strncmp(at, "\xEF\xBB\xBF", 3)) at += 3;
    while (*at == ' ' || *at == '\t' || *at == '\r' || *at == '\n' || *at == '"') at++;
    if (at[0] == '0' && (at[1] == 'x' || at[1] == 'X')) at += 2;
    return parseTitle(at, &at);
}

/// When a title's file was written. Its date, which opens nothing: the loader's own write or removal
/// can't fail because of this. Without dates, the number the loader wrote in it. (title: not used
/// without an asterisk)
static Result readStamp(u32 loader, u64 title, u64* stamp) {
    *stamp = 0;
    titlePath(s_path, s_loaders[loader].path, title);

    FsTimeStampRaw date = {0};
    Result rc = fsFsGetFileTimeStampRaw(&s_sd, s_path, &date);
    if (rc == NOT_FOUND) return rc;
    if (R_SUCCEEDED(rc) && date.is_valid && date.modified) {
        *stamp = date.modified;
        return 0;
    }

    char text[24];
    rc = readStart(s_path, text, sizeof(text));
    if (R_SUCCEEDED(rc)) *stamp = strtoull(text, NULL, s_loaders[loader].star ? 10 : 16);
    return rc;
}

static bool isLeftover(u32 loader, u64 title, u64 stamp) {
    for (u32 i = 0; i < s_leftoverCount; i++)
        if (s_leftovers[i].title == title && s_leftovers[i].loader == loader)
            return s_leftovers[i].stamp == stamp;
    return false;
}

/// One file. note: keeps it as a leftover, false when it can't. Else whether it is a game's, in s_title.
static bool look(u32 loader, u64 title, bool note) {
    u64 stamp;
    const Result rc = readStamp(loader, title, &stamp);
    if (rc == NOT_FOUND) return note;
    if (note) {
        if (R_FAILED(rc) || s_leftoverCount == kMaxLeftovers) return false;
        s_leftovers[s_leftoverCount++] = (Leftover){ title, stamp, loader };
        return true;
    }
    if (R_FAILED(rc) || !stamp || isLeftover(loader, title, stamp)) return false;
    if (!s_loaders[loader].star) title = readTitle(loader);
    if (!title) return false;
    s_title = title;
    s_titleLoader = loader;
    s_titleStamp = stamp;
    return true;
}

/// note: keeps every file there is, true once all are (else: try again).
/// Otherwise whether one is a game's, in s_title.
static bool scan(bool note) {
    for (u32 loader = 0; loader < s_loaderCount; loader++) {
        const Loader* l = &s_loaders[loader];
        if (!l->star) {
            if (look(loader, 0, note) != note) return !note;
            continue;
        }

        snprintf(s_path, sizeof(s_path), "%.*s", (int)(l->star - 1), l->path);
        FsDir dir;
        Result rc = fsFsOpenDirectory(&s_sd, s_path, FsDirOpenMode_ReadDirs | FsDirOpenMode_NoFileSize, &dir);
        if (R_FAILED(rc)) {
            if (note && rc != NOT_FOUND) return false;
            continue;   /* (that loader isn't installed) */
        }

        bool done = false;   // (a game, or one that couldn't be noted)
        s64 count = 0;
        while (!done && R_SUCCEEDED(rc = fsDirRead(&dir, &count, kEntries, s_entries)) && count > 0) {
            for (s64 i = 0; i < count && !done; i++) {
                const char* end;
                const u64 title = parseTitle(s_entries[i].name, &end);
                if (title && !*end) done = look(loader, title, note) != note;
            }
        }
        fsDirClose(&dir);
        if (done) return !note;
        if (note && R_FAILED(rc)) return false;
    }
    return note;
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
        s_noted = readLoaders() && scan(true);
        s_next = now + armNsToTicks(kFastNs);
        return;
    }
    if (!application || !s_loaderCount) return;

    if (s_title) {
        u64 stamp;
        const Result rc = readStamp(s_titleLoader, s_title, &stamp);
        if (rc == NOT_FOUND) {
            s_title = 0;   /* ended, back in the loader's menu */
            s_since = now;
        } else if (R_SUCCEEDED(rc) && stamp && stamp != s_titleStamp && !s_loaders[s_titleLoader].star) {
            const u64 title = readTitle(s_titleLoader);   /* (one file for all: another game's now) */
            if (title) {
                s_title = title;
                s_titleStamp = stamp;
            }
        }
    } else {
        scan(false);
    }
    s_next = now + armNsToTicks(s_title || armTicksToNs(now - s_since) < kFastForNs ? kFastNs : kSlowNs);
}

void loadersUpdate(void) {
    const u64 application = pluginRunningApplication();
    if (s_sdOpen) findGame(application);

    mutexLock(&s_lock);
    if (s_found != s_title) {
        s_foundLog[0] = '\0';
        s_foundCount++;
        if (s_title && s_loaders[s_titleLoader].log[0]) titlePath(s_foundLog, s_loaders[s_titleLoader].log, s_title);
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

/// The hex digits text starts with, as bytes with zeros after them; how many bytes
static u32 parseBuild(const char* text, u8 id[32]) {
    memset(id, 0, 32);
    u32 n = 0;
    for (; n < 32 && hexDigit(text[2 * n]) >= 0 && hexDigit(text[2 * n + 1]) >= 0; n++)
        id[n] = (u8)(hexDigit(text[2 * n]) << 4 | hexDigit(text[2 * n + 1]));
    return n;
}

/// The build ID in a line that is only that, or in a log's such as
/// "[game] main: 41360 KB (code 1a2b3c, ..., build 0123...EF); 12 system calls"
static bool buildInLine(const char* line, u8 id[32]) {
    while (*line == ' ' || *line == '\t') line++;
    const u32 n = parseBuild(line, id);
    if (n >= 8 && !line[2 * n + strspn(line + 2 * n, " \t\r")]) return true;

    const char* at = strstr(line, "main:");
    return at && (at = strstr(at, "build ")) && parseBuild(at + 6, id) >= 8;
}

/// Looks for it in the start of s_logPath (a log has the modules before the game starts).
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
        s_logText[kept] = '\0';
    }
    if (!found && kept) found = buildInLine(s_logText, id);   /* (a last line without its end) */
    fsFileClose(&file);
    return found;
}

bool loadersBuildId(u64 application, u8 id[32]) {
    const u64 game = loadersGame(application);
    mutexLock(&s_lock);
    const bool known = game && game == s_found && s_foundLog[0];
    const u32 number = s_foundCount;
    if (known) memcpy(s_logPath, s_foundLog, sizeof(s_logPath));
    mutexUnlock(&s_lock);
    if (!known) {
        s_buildOf = 0;
        return false;
    }
    if (s_buildOf != number) s_buildOf = readBuild(s_build) ? number : 0;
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
