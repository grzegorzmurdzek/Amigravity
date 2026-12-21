CC       ?= m68k-elf-gcc
ELF2HUNK ?= elf2hunk
GCC_INC  ?= ./include
NDK_INC  ?= ./ndk/Include_H

CFLAGS   = -m68020 -O2 -Wall -Wextra -Wno-unused-parameter -fomit-frame-pointer -ffixed-a6 \
           -nostdlib -ffreestanding -fno-builtin -MMD -MP \
           -I$(GCC_INC) -I$(NDK_INC) -Isrc
LDFLAGS  = -m68020 -nostdlib -T amiga.ld -Wl,--emit-relocs

SRCS     = src/main.c src/amiga_rt.c src/mc_locale.c src/config.c src/gfx_scale.c src/win_mgr.c src/icon_cache.c src/overlay.c src/popup_menu.c src/dock.c src/screenbar.c src/prefs_mui.c src/app_ctl.c src/rmb_trap.c src/item.c src/docks.c src/dock_plug.c src/wb_watch.c
OBJS     = src/entry.o $(SRCS:.c=.o)
DEPS     = $(SRCS:.c=.d)

TARGET   = Amigravity
ELF      = build/$(TARGET).elf

PLUGINS  = dist/Plugins/clock.mcbar dist/Plugins/memory.mcbar \
           dist/Plugins/Zegar.mcdock dist/Plugins/ZegarCyfrowy.mcdock \
           dist/Plugins/Kalendarz.mcdock dist/Plugins/Ops.mcdock

all: $(TARGET) $(PLUGINS)

build/sdk_entry.o: sdk/mcbar_entry.S | build
	$(CC) -m68020 -c $< -o $@

build/sdk_lib.o: sdk/mcbar_lib.c sdk/mcbar.h | build
	$(CC) $(CFLAGS) -MF build/sdk_lib.d -Isdk -c $< -o $@

build/plugin_%.o: plugins/%.c sdk/mcbar.h | build
	$(CC) $(CFLAGS) -MF build/plugin_$*.d -Isdk -c $< -o $@

dist/Plugins/%.mcbar: build/sdk_entry.o build/sdk_lib.o build/plugin_%.o amiga.ld
	mkdir -p dist/Plugins
	$(CC) $(LDFLAGS) build/sdk_entry.o build/sdk_lib.o build/plugin_$*.o -o build/$*.elf
	$(ELF2HUNK) build/$*.elf $@ -s

build/dk_entry.o: sdk/mcdock_entry.S | build
	$(CC) -m68020 -c $< -o $@

build/dk_%.o: sdk/mcdock_%.c sdk/mcdock.h | build
	$(CC) $(CFLAGS) -MF build/dk_$*.d -Isdk -c $< -o $@

build/dkplugin_%.o: plugins/dock/%.c sdk/mcdock.h | build
	$(CC) $(CFLAGS) -MF build/dkplugin_$*.d -Isdk -c $< -o $@

dist/Plugins/%.mcdock: build/dk_entry.o build/dk_lib.o build/dk_draw.o build/dkplugin_%.o amiga.ld
	mkdir -p dist/Plugins
	$(CC) $(LDFLAGS) build/dk_entry.o build/dk_lib.o build/dk_draw.o build/dkplugin_$*.o -o build/$*.elf
	$(ELF2HUNK) build/$*.elf $@ -s

build:
	mkdir -p build

src/entry.o: src/entry.S
	$(CC) -m68020 -c $< -o $@

src/%.o: src/%.c
	$(CC) $(CFLAGS) -c $< -o $@

-include $(DEPS)

$(ELF): build $(OBJS) amiga.ld
	$(CC) $(LDFLAGS) $(OBJS) -o $(ELF)

$(TARGET): $(ELF)
	$(ELF2HUNK) $(ELF) $(TARGET) -s

clean:
	rm -rf build $(OBJS) $(DEPS) $(TARGET) $(PLUGINS)
