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

// Lite Salt's IPC service, "lite-salt" in HEN's list of plugins (henOpenPlugin). For overlays, system
// modules and homebrew loaders.
#pragma once
#include <string.h>
#include <switch.h>
#include <kaihen.h>

#define LITE_SALT_SERVICE_VERSION 2u

typedef enum {
    /// Returns LiteSaltStatus.
    LiteSaltCommand_GetStatus = 0,
    /// Version 2. For a homebrew loader: takes the title ID (u64) of the game it starts, 0 as the game
    /// ends. It holds until the application it runs in closes.
    LiteSaltCommand_SetLoadedGame = 1,
    /// Version 2. Returns LiteSaltBuildId for loadedGame, or an error while it isn't known.
    LiteSaltCommand_GetLoadedBuildId = 2,
} LiteSaltCommand;

typedef struct {
    u32 version;        ///< LITE_SALT_SERVICE_VERSION
    u32 result;         ///< HEN's answer: 0, the games that start get the core and the plugins
    u64 runningGame;    ///< the running game's program ID; 0 at the HOME Menu
    /// Version 2: the game that a homebrew loader (nx2-flow) runs inside runningGame, or 0: then
    /// runningGame is the game itself.
    u64 loadedGame;
} LiteSaltStatus;

typedef struct {
    u64 game;           ///< LiteSaltStatus.loadedGame
    u8  id[32];         ///< its main module's build ID, zeros after it
} LiteSaltBuildId;

/// Opens the service, for overlays and system modules. The caller closes *out with serviceClose.
/// Fails when Lite Salt doesn't run.
NX_INLINE Result liteSaltOpen(Service* out) {
    // (an overlay is handed RO's session, a system module opens its own)
    Service ro = {0}, hen = {0};
    Result rc = kaihenGetRoSession(&ro);
    const bool own = R_FAILED(rc);
    if (own) {
        rc = smGetService(&ro, "ldr:ro");
        if (R_FAILED(rc)) return rc;
        rc = kaihenAttachProcess(&ro);
    }
    if (R_SUCCEEDED(rc)) rc = kaihenOpenHomebrewSession(&ro, &hen);
    if (own) serviceClose(&ro);
    if (R_FAILED(rc)) return rc;

    HenPluginName name;
    memset(&name, 0, sizeof(name));
    strcpy(name.name, "lite-salt");
    rc = henOpenPlugin(&hen, &name, out);
    serviceClose(&hen);
    return rc;
}

NX_INLINE Result liteSaltGetStatus(Service* s, LiteSaltStatus* out) {
    memset(out, 0, sizeof(*out));
    const Result rc = serviceDispatchOut(s, LiteSaltCommand_GetStatus, *out);
    if (R_SUCCEEDED(rc) && out->version < 2) out->loadedGame = 0;   /* (it doesn't send one) */
    return rc;
}

NX_INLINE Result liteSaltGetLoadedBuildId(Service* s, LiteSaltBuildId* out) {
    return serviceDispatchOut(s, LiteSaltCommand_GetLoadedBuildId, *out);
}

NX_INLINE Result liteSaltSetLoadedGame(Service* s, u64 title) {
    return serviceDispatchIn(s, LiteSaltCommand_SetLoadedGame, title);
}

/// For liteSaltLoadedGame: all zero at first, one per thread that asks.
typedef struct {
    Service service;
    u64 application, game, next;
} LiteSaltClient;

/**
 * @brief The game a homebrew loader runs inside the running application, or 0 (none, or Lite Salt
 *        doesn't run: application is the game).
 * @param application What HEN reports (pluginRunningApplication), 0 at the HOME Menu.
 * @note Call it as often as wanted: Lite Salt is asked once a second in an application, and never at
 *       the HOME Menu. While it doesn't run it is looked for every 10 seconds.
 */
NX_INLINE u64 liteSaltLoadedGame(LiteSaltClient* c, u64 application) {
    const u64 now = armGetSystemTick();
    if (application != c->application) {
        c->application = application;
        c->game = 0;
        c->next = 0;
    }
    if (!application || now < c->next) return c->game;

    LiteSaltStatus status;
    Result rc = serviceIsActive(&c->service) ? 0 : liteSaltOpen(&c->service);
    if (R_SUCCEEDED(rc)) {
        rc = liteSaltGetStatus(&c->service, &status);
        if (R_FAILED(rc)) serviceClose(&c->service);   /* (it was stopped) */
    }
    c->game = R_SUCCEEDED(rc) && status.runningGame == application ? status.loadedGame : 0;
    c->next = now + armNsToTicks(R_SUCCEEDED(rc) ? 1000000000ULL : 10000000000ULL);
    return c->game;
}
