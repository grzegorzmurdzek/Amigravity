CC       ?= m68k-elf-gcc
ELF2HUNK ?= elf2hunk
GCC_INC  ?= ./include
NDK_INC  ?= ./ndk/Include_H

# -m68020-60 and not -m68020: the 68060 has no 64-bit multiply and emulates it, slowly
CFLAGS   = -m68020-60 -O2 -Wall -Wextra -Wno-unused-parameter -fomit-frame-pointer -ffixed-a6 \
           -nostdlib -ffreestanding -fno-builtin -MMD -MP \
           -I$(GCC_INC) -I$(NDK_INC) -Isrc
LDFLAGS  = -m68020-60 -nostdlib -T amiga.ld -Wl,--emit-relocs

SRCS     = src/main.c src/amiga_rt.c src/mc_locale.c src/config.c src/gfx_scale.c src/win_mgr.c src/icon_cache.c src/overlay.c src/popup_menu.c src/dock.c src/screenbar.c src/prefs_mui.c src/app_ctl.c src/rmb_trap.c src/item.c src/docks.c src/dock_plug.c src/wb_watch.c src/perf.c src/sysinfo.c src/update.c src/sign.c
OBJS     = src/entry.o $(SRCS:.c=.o)
DEPS     = $(SRCS:.c=.d)

TARGET   = Amigravity
ELF      = build/$(TARGET).elf

PLUGINS  = dist/Plugins/clock.mcbar dist/Plugins/memory.mcbar \
           dist/Plugins/Clock.mcdock \
           dist/Plugins/Calendar.mcdock dist/Plugins/Ops.mcdock \
           dist/Plugins/Loupe.mcdock dist/Plugins/Reboot.mcdock \
           $(PLUGINS3:%=dist/Plugins/%.mcdock)

# those written for API 2 of sdk/mcdock.h
PLUGINS2 = Loupe Reboot
# for API 3, with a process of their own and smooth writing
PLUGINS3 = DigitalClock Monitor Disks Timer Trash Screenshot Clipboard Note

all: $(TARGET) $(PLUGINS)

build/sdk_entry.o: sdk/mcbar_entry.S | build
	$(CC) -m68020-60 -c $< -o $@

build/sdk_lib.o: sdk/mcbar_lib.c sdk/mcbar.h | build
	$(CC) $(CFLAGS) -MF build/sdk_lib.d -Isdk -c $< -o $@

build/plugin_%.o: plugins/%.c sdk/mcbar.h | build
	$(CC) $(CFLAGS) -MF build/plugin_$*.d -Isdk -c $< -o $@

# bar_: clock.elf and Clock.elf are one file on a Mac
dist/Plugins/%.mcbar: build/sdk_entry.o build/sdk_lib.o build/plugin_%.o amiga.ld
	mkdir -p dist/Plugins
	$(CC) $(LDFLAGS) build/sdk_entry.o build/sdk_lib.o build/plugin_$*.o -o build/bar_$*.elf
	$(ELF2HUNK) build/bar_$*.elf $@ -s

build/dk_entry.o: sdk/mcdock_entry.S | build
	$(CC) -m68020-60 -c $< -o $@

build/dk_entry2.o: sdk/mcdock_entry.S | build
	$(CC) -m68020-60 -DMCDOCK_API=2 -c $< -o $@

build/dk_entry3.o: sdk/mcdock_entry.S | build
	$(CC) -m68020-60 -DMCDOCK_API=3 -c $< -o $@

build/dk_%.o: sdk/mcdock_%.c sdk/mcdock.h | build
	$(CC) $(CFLAGS) -MF build/dk_$*.d -Isdk -c $< -o $@

build/dkplugin_%.o: plugins/dock/%.c sdk/mcdock.h | build
	$(CC) $(CFLAGS) -MF build/dkplugin_$*.d -Isdk -c $< -o $@

$(PLUGINS2:%=dist/Plugins/%.mcdock): dist/Plugins/%.mcdock: build/dk_entry2.o build/dk_lib.o build/dk_draw.o build/dkplugin_%.o amiga.ld
	mkdir -p dist/Plugins
	$(CC) $(LDFLAGS) build/dk_entry2.o build/dk_lib.o build/dk_draw.o build/dkplugin_$*.o -o build/$*.elf
	$(ELF2HUNK) build/$*.elf $@ -s

SDK3 = build/dk_entry3.o build/dk_lib.o build/dk_draw.o build/dk_proc.o
# those that write; the letters take 20 KB
WRITE3 = DigitalClock Timer

$(PLUGINS3:%=dist/Plugins/%.mcdock): dist/Plugins/%.mcdock: $(SDK3) build/dk_type.o build/dkplugin_%.o amiga.ld
	mkdir -p dist/Plugins
	$(CC) $(LDFLAGS) $(SDK3) $(if $(filter $*,$(WRITE3)),build/dk_type.o) build/dkplugin_$*.o -o build/$*.elf
	$(ELF2HUNK) build/$*.elf $@ -s

dist/Plugins/%.mcdock: build/dk_entry.o build/dk_lib.o build/dk_draw.o build/dkplugin_%.o amiga.ld
	mkdir -p dist/Plugins
	$(CC) $(LDFLAGS) build/dk_entry.o build/dk_lib.o build/dk_draw.o build/dkplugin_$*.o -o build/$*.elf
	$(ELF2HUNK) build/$*.elf $@ -s

build:
	mkdir -p build

src/entry.o: src/entry.S
	$(CC) -m68020-60 -c $< -o $@

src/%.o: src/%.c
	$(CC) $(CFLAGS) -c $< -o $@

-include $(DEPS) $(wildcard build/*.d)

$(ELF): build $(OBJS) amiga.ld
	$(CC) $(LDFLAGS) $(OBJS) -o $(ELF)

$(TARGET): $(ELF)
	$(ELF2HUNK) $(ELF) $(TARGET) -s

clean:
	rm -rf build $(OBJS) $(DEPS) $(TARGET) $(PLUGINS)
