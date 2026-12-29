# SPDX-License-Identifier: GPL-2.0-only
# Lite Salt (README.md), for Switch 2 with kaiHEN:
#   lite-salt.nso   the system module (source/module): has the next one added to games
#   core.nso         the module that runs in games (source/core): their frame rate and resolutions,
#                    and Lite Salt's plugins
#   make             both, laid out as the SD card in out/
#   make ounce       the same
#   make example     build/example.nso, the plugin in plugin/example
#   make TRACE=1     a test build, in build-trace/ and out-trace/ (source/core/trace.h)
#   make clean
# include/ has lite_salt.h, for plugins, and the headers of kaiHEN's libkaihen that are used.
.SUFFIXES:
DEVKITPRO ?= /opt/devkitpro
include $(DEVKITPRO)/libounce/switch2_rules
VERSION := 1.0.0
OUT := build$(if $(filter 1,$(TRACE)),-trace)
CARD := out$(if $(filter 1,$(TRACE)),-trace)
INCLUDES := -I$(LIBNX)/include -Iinclude
WARNINGS := -Wall -Wextra -Werror

# libkaihen from the kaiHEN tree beside this project once it is built, else the devkit's
KAIHEN_LIB ?= $(abspath $(CURDIR)/../kaihen-pr84-multicore/libkaihen)
LIBDIRS := -L$(PORTLIBS_SWITCH2)/lib -L$(LIBNX)/lib
ifneq ($(wildcard $(KAIHEN_LIB)/build/libkaihen_plugin.a),)
LIBDIRS := -L$(KAIHEN_LIB)/build $(LIBDIRS)
endif

# (make ounce clean only cleans, as in the other projects)
all ounce: $(if $(filter clean,$(MAKECMDGOALS)),,install)
	@:

$(OUT)/core $(OUT)/module $(OUT)/plugin:
	mkdir -p $@

#---------------------------------------------------------------------------------
# The system module: a kaiHEN plugin, without mimalloc (see <kaihen/plugin.h>)
#---------------------------------------------------------------------------------
MODULE_ARCH := $(SWITCH2_CPU) -mtp=soft -fPIE

$(OUT)/module/%.o: source/module/%.c Makefile | $(OUT)/module
	$(CC) $(MODULE_ARCH) -std=gnu11 -O2 $(WARNINGS) -ffunction-sections -fdata-sections -MMD -MP \
	    -D__SWITCH__ -D__SWITCH2__ -DVERSION=\"$(VERSION)\" $(INCLUDES) -c $< -o $@

$(OUT)/lite-salt.elf: $(patsubst source/module/%.c,$(OUT)/module/%.o,$(wildcard source/module/*.c))
	$(CC) -specs=$(LIBNX)/switch.specs $(MODULE_ARCH) -Wl,--gc-sections $^ $(LIBDIRS) \
	    -lkaihen_plugin -lounce_core -o $@

#---------------------------------------------------------------------------------
# In games: shared objects without startup files. rtld relocates them and binds their imports
# from the game's SDK. The core's DT_INIT is liteSaltInit; a plugin has none: the core calls it.
# The static libraries' symbols stay local to the module.
# -ffixed-x18: x18 is the platform's register (as kaiHEN's hbloader keeps it); the watchers run on
# the game's own threads, between the game and its SDK.
#---------------------------------------------------------------------------------
GAME_ARCH := $(SWITCH2_CPU) -mtp=soft -fPIC -ffixed-x18
GAME_CFLAGS := $(GAME_ARCH) -std=gnu11 -O2 $(WARNINGS) -fvisibility=hidden -ffunction-sections \
    -fno-stack-protector -MMD -MP -D__SWITCH__ -D__SWITCH2__ $(if $(filter 1,$(TRACE)),-DLITE_SALT_TRACE=1) $(INCLUDES)
GAME_LDFLAGS := $(GAME_ARCH) -nostartfiles -shared -Wl,-T,plugin/module.ld -Wl,--gc-sections \
    -Wl,-z,text -Wl,--build-id=sha1 -Wl,--hash-style=sysv -Wl,-Bsymbolic -Wl,--exclude-libs=ALL
GAME_LIBS := -L$(LIBNX)/lib -lounce_core -lc -lgcc

$(OUT)/core/%.o: source/core/%.c Makefile | $(OUT)/core
	$(CC) $(GAME_CFLAGS) -c $< -o $@

$(OUT)/plugin/%.o: plugin/example/%.c Makefile | $(OUT)/plugin
	$(CC) $(GAME_CFLAGS) -c $< -o $@

$(OUT)/plugin/crt0.o: plugin/crt0.s | $(OUT)/plugin
	$(CC) $(GAME_ARCH) -c $< -o $@

CORE_OBJECTS := $(OUT)/plugin/crt0.o $(patsubst source/core/%.c,$(OUT)/core/%.o,$(wildcard source/core/*.c))

$(OUT)/core.elf: $(CORE_OBJECTS) plugin/module.ld
	$(CC) $(GAME_LDFLAGS) -Wl,-init=liteSaltInit $(CORE_OBJECTS) $(GAME_LIBS) -o $@

$(OUT)/example.elf: $(OUT)/plugin/crt0.o $(OUT)/plugin/main.o plugin/module.ld
	$(CC) $(GAME_LDFLAGS) $(OUT)/plugin/crt0.o $(OUT)/plugin/main.o $(GAME_LIBS) -o $@

$(OUT)/%.nso: $(OUT)/%.elf
	$(DEVKITPRO)/tools/bin/elf2nso $< $@

example: $(OUT)/example.nso

install: $(OUT)/lite-salt.nso $(OUT)/core.nso
	rm -rf $(CARD)
	mkdir -p $(CARD)/kaihen/plugins/lite-salt $(CARD)/SaltySD/plugins $(CARD)/SaltySD/loaders
	cp $(OUT)/lite-salt.nso $(CARD)/kaihen/plugins/lite-salt/
	cp $(OUT)/core.nso $(CARD)/SaltySD/

clean:
	rm -rf build out build-trace out-trace

-include $(wildcard $(OUT)/*/*.d)

.PHONY: all ounce install example clean
