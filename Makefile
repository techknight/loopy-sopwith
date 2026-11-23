# Sopwith for the Casio Loopy
#
# Produces:
#   LoopySopwith.bin               - native big-endian (LoopyMSE, Floopy Drive)
#   LoopySopwith-little-endian.bin - little-endian 16-bit words (MAME)
#   obj/LoopySopwith.elf           - the same with its debug info
#
# scripts/build.sh with no arguments also files the ROMs under release/ by
# the No-Intro convention.
#
# Layout follows the loopy-homebrew-template: boot/ is the SH-1 startup and
# vector table, src/ is the unmodified-as-possible Sopwith core, and
# platform/ is the Loopy backend that replaces the game's SDL layer.

# Cart battery-backed save RAM (used for config + high scores).
SRAMSIZE  = 8K
# The game recurses through its object lists; give it room.
STACKSIZE = 8K
ROMSIZE   = 4M

# SuperH cross-compiler, from the Wonderful Toolchain. The default is the
# standard system-wide install location; override WONDERFUL_TOOLCHAIN if you
# installed it elsewhere, e.g. into your home directory when root was not
# available:
#
#   make WONDERFUL_TOOLCHAIN=$HOME/wonderful
#
# Also required: python3 (ROM checksum fixer, version) and dd (little-endian
# image).
WONDERFUL_TOOLCHAIN ?= /opt/wonderful
TOOLBIN ?= $(WONDERFUL_TOOLCHAIN)/toolchain/gcc-sh-elf/bin/
PREFIX  ?= sh-elf-
CC  = $(TOOLBIN)$(PREFIX)gcc
OBJ = $(TOOLBIN)$(PREFIX)objcopy

FIXROM = /usr/bin/env python3 ./tools/fixrom.py

OBJDIR = ./obj
# An AUTOPLAY=1 build is named for it, so it can never be taken for (or
# overwrite) the release ROM.
ROMSUF = $(if $(filter 1,$(AUTOPLAY)),-autoplay,)
ROM    = ./LoopySopwith$(ROMSUF).bin
ROMSWP = ./LoopySopwith$(ROMSUF)-little-endian.bin
# Carries the DWARF info for debugging; kept in obj/, out of players' way.
ELF    = $(OBJDIR)/LoopySopwith$(ROMSUF).elf

LDSCRIPT = ./tools/loopy.ld

SRCS_S = $(wildcard boot/*.s)
SRCS_C = $(wildcard boot/*.c) $(wildcard platform/*.c) $(wildcard src/*.c)

OBJS = $(patsubst %.s,$(OBJDIR)/%.o,$(SRCS_S)) \
       $(patsubst %.c,$(OBJDIR)/%.o,$(SRCS_C))

OPTIMIZE = -O2

INCLUDES = -Iinclude -Iplatform -Isrc

CFLAGS  = $(OPTIMIZE) -g -gdwarf-4
CFLAGS += -m1 -mrenesas
# Emit header dependencies alongside each object. Without these, editing a
# header rebuilds nothing -- a version change once left a stale title screen
# baked into swtitle.o, which is exactly the kind of bug that survives all
# the way to hardware.
CFLAGS += -MMD -MP
CFLAGS += -ffreestanding
CFLAGS += -falign-functions=4 -ffunction-sections -fdata-sections
CFLAGS += -fomit-frame-pointer -fno-asynchronous-unwind-tables -fno-unwind-tables
CFLAGS += $(INCLUDES)
# The game is built for this target only; make that visible to the sources.
CFLAGS += -DCASIO_LOOPY
# Changing any of the switches below rebuilds everything: see obj/.flags.

# Boot checkpoint trace via a scratch VDP register; see lp_platform.h.
TRACE ?= 0
ifeq ($(TRACE),1)
CFLAGS += -DLP_TRACE_BOOT
endif
# On-screen frame-time breakdown; see platform/lp_profile.c. Off by default --
# it costs a text line and a handful of clock reads per frame, and the numbers
# only mean anything on real hardware anyway.
PROFILE ?= 0
ifeq ($(PROFILE),1)
CFLAGS += -DLP_PROFILE
endif
# Present the frame with the CPU instead of the on-chip DMAC. The DMA path is
# the default, is several times faster, and has been run on hardware clean --
# but a burst stalls the CPU, so the DMAC is the first thing to suspect if
# sound or input ever go wrong. This is the escape hatch: build with it and see
# whether the symptom goes away.
LP_BLIT_CPU ?= 0
ifeq ($(LP_BLIT_CPU),1)
CFLAGS += -DLP_BLIT_CPU
endif
# Synth voice overrides for platform/lp_sound.c. The uPD937's instrument list
# is undocumented, so the defaults are guesses; the shortlists offered in the
# options menu can be replaced from here without editing the source, e.g.
#
#   make SNDDEFS='-DLPSND_TONE_VOICE=1 -DLPSND_PULSE_VOICE=3'
SNDDEFS ?=
CFLAGS  += $(SNDDEFS)
# The Sticker Shock splash at power-on (platform/lp_splash.c). SPLASH=0 leaves
# it out, for a test ROM that should get to the title at once.
SPLASH ?= 1
ifeq ($(SPLASH),0)
CFLAGS += -DLP_NO_SPLASH
endif
# The cartridge plays a level by itself from power-on, for filming on the
# console: the splash and title, "player vs. computer" picked on the menu,
# the first level flown by platform/lp_autoplay.c until every enemy target
# is down, then the title and round again. No pad is read, and the
# cartridge's SRAM is neither read nor written. Writes
# LoopySopwith-autoplay.bin, never the release ROMs. The host harness checks
# the run still wins the level: make -f Makefile.host check.
AUTOPLAY ?= 0
ifeq ($(AUTOPLAY),1)
CFLAGS += -DLP_AUTOPLAY
endif

# make compares timestamps, not flags, so a switch changed on its own would
# rebuild nothing -- and scripts/build.sh keeps obj/ between runs, so a
# PROFILE=1 object would quietly survive into the next ordinary ROM. The set
# of switches is stamped into a sentinel every object depends on; its
# timestamp moves only when the set changes.
.DEFAULT_GOAL := all
FLAGSIG := SRAMSIZE=$(SRAMSIZE) STACKSIZE=$(STACKSIZE) OPTIMIZE=$(OPTIMIZE) TRACE=$(TRACE) PROFILE=$(PROFILE) LP_BLIT_CPU=$(LP_BLIT_CPU) SPLASH=$(SPLASH) AUTOPLAY=$(AUTOPLAY) SNDDEFS=$(SNDDEFS)
.PHONY: force
force:
$(OBJDIR)/.flags: force
	@mkdir -p $(OBJDIR)
	@printf '%s\n' '$(FLAGSIG)' | cmp -s - $@ 2>/dev/null || printf '%s\n' '$(FLAGSIG)' > $@

SIZEDEFS  = -Wl,--defsym=SRAMSIZE=$(SRAMSIZE)
SIZEDEFS += -Wl,--defsym=STACKSIZE=$(STACKSIZE)

LDFLAGS  = -nostartfiles -Wl,--gc-sections -Wl,--no-warn-rwx-segment
LDFLAGS += -Wl,--orphan-handling=error -Wl,--print-memory-usage
LDFLAGS += $(SIZEDEFS) -Wl,-T $(LDSCRIPT)

# picolibc supplies string/memory routines, snprintf and malloc. It must come
# after the objects; the stdio FILE layer is never referenced (see lp_sys.c).
LIBS = -lc

# Note: the printf family comes from platform/lp_printf.c, not picolibc --
# this toolchain's default picolibc printf silently drops %s and field widths.
# See that file for details. picolibc still supplies string/memory and malloc.

# The version: the newest v* tag in the git history, by tools/version.py,
# which rewrites the header only when the text changes. `make gen` refreshes
# it every time, in the source tree where .git is; the file rule is for a
# build that starts without one.
GEN_VERSION = platform/lp_version.h

.PHONY: all clean rom dump gen version

all: rom

version:
	python3 tools/version.py $(GEN_VERSION)

$(GEN_VERSION):
	python3 tools/version.py $@

gen: version

rom: $(ROM) $(ROMSWP)

# The header must exist before anything that includes it is compiled.
$(OBJS): $(GEN_VERSION)

# The linker scripts decide the layout, so an edit to one has to relink; so do
# the sizes, which only the link sees.
$(ELF): $(OBJS) $(wildcard tools/*.ld) $(OBJDIR)/.flags
	$(CC) $(LDFLAGS) $(OBJS) $(LIBS) -o $@

$(ROM): $(ELF)
	$(OBJ) -O binary $< $@
	$(FIXROM) $@

# The little-endian image MAME takes: each 16-bit word's two bytes swapped
# (the cartridge bus is 16 bits wide).
$(ROMSWP): $(ROM)
	dd if=$< of=$@ conv=swab status=none

$(OBJDIR)/%.o: %.s $(OBJDIR)/.flags
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJDIR)/%.o: %.c $(OBJDIR)/.flags
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

dump:
	@echo "size: $$(stat -c%s $(ROM)) bytes"
	@od -Ax -tx1 $(ROM) | head -2

clean:
	rm -rf $(OBJDIR) $(ELF) $(ROM) $(ROMSWP)

# Pull in the generated header dependencies. Must come last, and the dash
# suppresses the "no such file" noise on a clean tree.
-include $(OBJS:.o=.d)
