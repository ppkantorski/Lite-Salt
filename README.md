# ☆ Lite Salt (kaiHEN 1.0.0+)

[![platform](https://img.shields.io/badge/platform-Switch%202-898c8c?logo=C.svg)](https://gbatemp.net/forums/nintendo-switch.283/?prefix_id=44)
[![language](https://img.shields.io/badge/language-C-ba1632?logo=C.svg)](https://github.com/topics/c)
[![GPLv2 License](https://img.shields.io/badge/license-GPLv2-189c11.svg)](https://www.gnu.org/licenses/old-licenses/gpl-2.0.en.html)
[![Latest Version](https://img.shields.io/github/v/release/ppkantorski/lite-salt?label=latest&color=blue)](https://github.com/ppkantorski/lite-salt/releases/latest)
[![GitHub Downloads](https://img.shields.io/github/downloads/ppkantorski/lite-salt/total?color=6f42c1)](https://github.com/ppkantorski/lite-salt/releases)
[![GitHub issues](https://img.shields.io/github/issues/ppkantorski/lite-salt?color=222222)](https://github.com/ppkantorski/lite-salt/issues)
[![GitHub stars](https://img.shields.io/github/stars/ppkantorski/lite-salt)](https://github.com/ppkantorski/lite-salt/stargazers)

**Lite Salt** is a [kaiHEN](https://github.com/ouncebrew/kaihen) system module for the Nintendo Switch 2 that runs code inside games. Its core measures a game's frame rate and the resolutions it draws at, so overlays such as [Status Monitor](https://github.com/ppkantorski/Status-Monitor-Overlay) can show them. It also loads other people's plugins for games.

The name is a nod to [SaltyNX](https://github.com/masagrator/SaltyNX), whose NX-FPS does the same job on the original Switch. The rules for which resolutions count come from there, and so does the folder layout on the SD card.

---

## Features

- **Game FPS:** counts the frames the game shows and publishes the frame rate, along with the last ten frame times. A frame that the game shows again right away, as some do below 40 FPS, counts once.
- **Game resolution:** publishes the sizes the game draws at, and how often it uses each one.
- **Switch 1 and Switch 2 games:** made for 64-bit games of both consoles, running on Switch 2.
- **Plugins for games:** loads modules from `/SaltySD/plugins/`, for every game or for one ([below](#plugins)).
- **The real game under a homebrew loader:** finds the game that a loader runs, so other programs can use its own settings ([below](#homebrew-loaders)).
- **Light on the system:** the system module wakes once a second for a moment, and otherwise only waits. Most games get no extra thread, and resolutions are only counted for one picture in eight.
- **Only measures:** Lite Salt itself doesn't change a game's frame rate or resolution.
- **A normal system module:** start and stop it in [ovl-sysmodules](https://github.com/ppkantorski/ovl-sysmodules) in [Ultrahand](https://github.com/ppkantorski/Ultrahand-Overlay). It replaces no kaiHEN file.

---

## Requirements

- A Switch 2 with a [kaiHEN](https://github.com/ouncebrew/kaihen) version that lets plugins add modules to games ([kaiHEN PR 86](https://github.com/ouncebrew/kaihen/pull/86)).
- `[modules] attach` turned on in kaiHEN's settings, which is the default.
- An overlay that reads Lite Salt, such as a Status Monitor version that supports it. Lite Salt shows nothing on its own.

On an older kaiHEN, Lite Salt closes itself right after it starts, and games run unchanged.

---

## Installation

1. Download the latest release zip from [Releases](https://github.com/ppkantorski/lite-salt/releases/latest) and extract it to the root of your SD card.
    - It already has the right folder layout (`kaihen/plugins/lite-salt/` and `SaltySD/`).
2. Restart the console, or start `lite-salt` in ovl-sysmodules.
3. Start a game and open Status Monitor. The game's FPS and resolution show up there.

A game goes by what is on when it starts. If one was already running, close it and open it again.

### Turning it off

Stop `lite-salt` in ovl-sysmodules. Turn its auto start off there too to keep it off after a restart. A running game keeps the core until it is closed.

To uninstall it, close the game, stop Lite Salt, and delete `/kaihen/plugins/lite-salt/` and `/SaltySD/core.nso`.

---

## File Layout

```
sdmc:/
├── kaihen/plugins/lite-salt/
│   ├── lite-salt.nso            ← the system module
│   └── flags/manual.flag        ← only there while auto start is off
└── SaltySD/
    ├── core.nso                 ← runs in games: FPS, resolutions, plugins
    ├── exceptions.txt           ← optional: games to leave alone
    ├── loaders/                 ← optional: homebrew loaders that run games
    │   └── my-loader.ini
    └── plugins/                 ← optional
        ├── example.nso          ← for every game
        └── 0100000000010000/
            └── example.nso      ← for one game
```

`/SaltySD/` is laid out as SaltyNX has it, so tools and habits carry over. Lite Salt only reads the files above (`loaders/` is its own). SaltyNX's own files and its Switch 1 plugins (`.elf`) can stay there, and are left alone.

The folder for one game has its title ID, 16 digits with the last three zero, as in `/kaihen/contents/`.

### Exceptions

Each line of `exceptions.txt` starts with a title ID, as in SaltyNX's. You can write a note after it. SaltyNX's own file works; its `R` lines are ignored.

```
0100000000010000 This game gets the core, but no plugins
X0100000000011000 This game gets nothing from Lite Salt
```

### Homebrew loaders

A homebrew loader runs a game inside another title, and the console reports that title instead of the game. Lite Salt can find the real game and tell the programs that ask. Sky OC then uses the game's own profile, and sys-tune its volume and start settings.

A loader adds support by putting one file in `/SaltySD/loaders/`, named after itself:

```ini
[loader]
title_id=/switch/my-loader/*/running
build_id=/switch/my-loader/*/log.txt
```

- **`title_id`:** a file the loader writes when a game starts and deletes when the game ends. `*` stands for the folder named by the game's title ID. Without a `*`, the file holds the title ID itself, such as `0100000000010000`.
- **`build_id`** (optional): a text file with the build ID of the game's main module, on a line of its own. It is only read when a program asks for it, so write it before the `title_id` file. A log works too, if it has a line with `main:` and then `build` and the ID.

For example, a loader that keeps to one folder can write two small text files:

```ini
[loader]
title_id=/switch/my-loader/title_id.txt
build_id=/switch/my-loader/build_id.txt
```

Changes are read when you return to the HOME Menu. Other sections are ignored, and up to 16 loaders are used.

If you start Lite Salt while such a game is already running, it knows the next one, not that one. Lite Salt's core and plugins don't run in these games.

---

## Good to Know

- **32-bit games** aren't supported.
- **Homebrew** doesn't run Lite Salt. kaiHEN's own homebrew loader keeps the frame rate for homebrew.
- **Some games may show no resolution** if they set up their graphics in a way Lite Salt doesn't recognize.
- **Full module slots:** a game has ten `subsdk` slots. The game's own modules and its mods come first, then one of kaiHEN's, Lite Salt's core and the plugins. Those that find no free slot are left out, and the game still starts.
- **FPS Unlocker:** don't use it together with Lite Salt. It installs its own frame counter.

---

## How It Works

When Lite Salt starts, it asks kaiHEN to add `core.nso` and the plugins to games. kaiHEN does so for as long as Lite Salt runs: they become `subsdk` modules, which the game loads like its own. The core sets itself up before the game's own code starts, calls each plugin, then returns.

SaltyNX does this with the kernel's debugger functions. Switch 2 doesn't let kaiHEN's plugins use those, and this way the game's memory layout stays as it is.

- **Frame rate:** Lite Salt points the game's calls to the SDK's "show this picture" function at a small counter, which then calls the real function. If a game has no such calls, it looks for NVN's present functions instead. Some games only fill those in later, and they get one low-priority thread that checks for them every 50 ms.
- **Resolution:** the NVN functions that set render targets, viewports and scissors are watched the same way. The real functions always get the game's own arguments.
- **Safety:** a game module that doesn't look as expected is left alone.

### Reading the data

The core publishes two blocks at the start of its read-write data. Other tools can find them by their magic and read them through `ro:dmnt`.

| Block | Magic | Version | Contents | Layout |
|---|---|---|---|---|
| Frame rate | `HKFPS001` | 2 | FPS, picture count, last ten frame times | [`source/core/fps.h`](source/core/fps.h) |
| Resolution | `GAMRES01` | 4 | Render target and viewport sizes, with how often each is used | [`source/core/res.h`](source/core/res.h) |

The resolution block is `0x80` bytes after the frame rate block, whose `res_offset` says so. `seq` is odd while a block is being written, so read it before and after.

---

## Plugins

A plugin is a small module (NSO) that Lite Salt starts in a game. [`include/lite_salt.h`](include/lite_salt.h) has everything it needs, and [`plugin/example`](plugin/example/main.c) is a complete one:

```c
#include <lite_salt.h>

LITE_SALT_PLUGIN {
    api->replaceImport("_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci", openFile, (void**)&realOpenFile);
}
```

| Function | What it does |
|---|---|
| `findSymbol` | finds a function or variable that the game or its SDK exports |
| `replaceImport` | has the game call your function instead of one it imports. Several plugins can replace the same one: each calls the one before it |
| `writeCode` | changes the game's code, if it is what you expect |

- `make example` builds the example. Copy `build/example.nso` to `/SaltySD/plugins/`.
- The functions work while your entry point runs, before the game starts.
- New functions are only ever added at the end, so plugins keep working with later versions.
- The system module has an IPC service, `lite-salt` ([`include/lite_salt_service.h`](include/lite_salt_service.h)), for overlays, other system modules and loaders. `liteSaltLoadedGame` gives the real game under a homebrew loader, and `liteSaltGetLoadedBuildId` its build ID. A loader can also say which game it runs with `liteSaltSetLoadedGame`, and then needs no file in `loaders/`.

### Where SaltyNX's parts would go

For anyone who brings SaltyNX to Switch 2: the folder is the same, and kaiHEN's request to add modules (`henAddGameModules`) works for any system module, not only this one. Only one module can have the folder at a time, so Lite Salt closes itself if SaltyNX has it.

| SaltyNX | Lite Salt |
|---|---|
| `saltysd_proc`: finding the game, injecting the bootstrap | not needed: kaiHEN adds the modules |
| `/SaltySD/plugins/`, `exceptions.txt` | the same |
| `saltysd_proc`: settings, refresh rates, its service | [`source/module`](source/module/main.c) |
| `saltysd_core`: symbols, replaced imports | [`source/core/modules.c`](source/core/modules.c), [`api.c`](source/core/api.c) |
| `saltysd_core`: NX-FPS | [`source/core/fps.c`](source/core/fps.c), [`res.c`](source/core/res.c), without the FPS limit |
| `saltysd_core`: ReverseNX, patches, the shared memory | not ported |
| plugins (`.elf`) | [plugins](#plugins) (`.nso`), rebuilt for `lite_salt.h` |
| 32-bit games | not supported |

---

## Building from Source

### Prerequisites

- [devkitPro](https://devkitpro.org) with `devkitA64`
- `libounce`, installed in `$DEVKITPRO/libounce`
- kaiHEN's `libkaihen_plugin`, from the devkit or a built kaiHEN (`make KAIHEN_LIB=<kaihen>/libkaihen`)

### 1. Clone

```sh
git clone https://github.com/ppkantorski/Lite-Salt.git
cd Lite-Salt
```

### 2. Build

```sh
export DEVKITPRO=/opt/devkitpro
make -j10
```

`make ounce` does the same. The output is in `out/`, laid out like the SD card. Copy its contents to the root of your card.

---

## Contributing

Contributions are welcome. Open an [issue](https://github.com/ppkantorski/lite-salt/issues/new) or send a [pull request](https://github.com/ppkantorski/lite-salt/compare).

[![ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/X8X3VR194) [![sponsor](https://github.com/ppkantorski/ppkantorski/raw/refs/heads/main/.pics/sponsor-icon.png)](https://github.com/sponsors/ppkantorski)

---

## Credits

- [SaltyNX and NX-FPS](https://github.com/masagrator/SaltyNX) by masagrator, for the idea and the resolution rules.
- [kaiHEN](https://github.com/ouncebrew/kaihen) by ouncebrew, whose attach module Lite Salt is based on.

---

## License

Copyright © 2026 ouncebrew

Copyright © 2026 ppkantorski

Licensed under the [GPLv2 License](LICENSE). The kaiHEN headers in `include/` are under the [ISC License](include/LICENSE).
